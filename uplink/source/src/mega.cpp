#include "mega.h"
#include "net.h"
#include "hashcash.h"

#include <stdio.h>
#include <algorithm>
#include <map>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

#include <mbedtls/aes.h>
#include <mbedtls/bignum.h>
#include <mbedtls/md.h>
#include <mbedtls/pkcs5.h>

#include "../third_party/cJSON.h"

std::string& mega_api_url()
{
    static std::string url = "https://g.api.mega.co.nz/cs";
    return url;
}

namespace {

// ---- small crypto helpers (AES-128 as MEGA uses it)

struct AesKey {
    mbedtls_aes_context enc, dec;
    explicit AesKey(const uint8_t* key16)
    {
        mbedtls_aes_init(&enc);
        mbedtls_aes_init(&dec);
        mbedtls_aes_setkey_enc(&enc, key16, 128);
        mbedtls_aes_setkey_dec(&dec, key16, 128);
    }
    ~AesKey() { mbedtls_aes_free(&enc); mbedtls_aes_free(&dec); }
    AesKey(const AesKey&) = delete;
    AesKey& operator=(const AesKey&) = delete;
};

// ECB over a multiple of 16 bytes.
void ecb(const uint8_t* key16, const uint8_t* in, size_t n, uint8_t* out, bool encrypt)
{
    AesKey k(key16);
    for (size_t i = 0; i + 16 <= n; i += 16)
        mbedtls_aes_crypt_ecb(encrypt ? &k.enc : &k.dec, encrypt ? MBEDTLS_AES_ENCRYPT : MBEDTLS_AES_DECRYPT, in + i, out + i);
}

std::vector<uint8_t> ecb_vec(const std::vector<uint8_t>& key, const std::vector<uint8_t>& in, bool encrypt)
{
    std::vector<uint8_t> out(in.size() / 16 * 16);
    ecb(key.data(), in.data(), out.size(), out.data(), encrypt);
    return out;
}

// CBC with a zero IV, input padded with zeros to a multiple of 16 when encrypting.
std::vector<uint8_t> cbc_zero(const uint8_t* key16, std::vector<uint8_t> in, bool encrypt)
{
    if (encrypt) while (in.size() % 16) in.push_back(0);
    in.resize(in.size() / 16 * 16);
    std::vector<uint8_t> out(in.size());
    AesKey k(key16);
    uint8_t iv[16] = {0};
    if (!in.empty())
        mbedtls_aes_crypt_cbc(encrypt ? &k.enc : &k.dec, encrypt ? MBEDTLS_AES_ENCRYPT : MBEDTLS_AES_DECRYPT, in.size(), iv, in.data(), out.data());
    return out;
}

std::string b64(const std::vector<uint8_t>& v) { return base64url_encode(v.data(), v.size()); }
std::string b64(const uint8_t* d, size_t n) { return base64url_encode(d, n); }

std::string json_escape_name(const std::string& name)
{
    cJSON* o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "n", name.c_str());
    char* s = cJSON_PrintUnformatted(o);
    std::string r = s ? s : "{}";
    if (s) cJSON_free(s);
    cJSON_Delete(o);
    return r;
}

std::string make_attr(const std::string& name, const uint8_t* key16)
{
    std::string txt = "MEGA" + json_escape_name(name);
    std::vector<uint8_t> v(txt.begin(), txt.end());
    return b64(cbc_zero(key16, v, true));
}

bool parse_attr_name(const std::string& a_b64, const uint8_t* key16, std::string& name)
{
    std::vector<uint8_t> raw;
    if (!base64url_decode(a_b64, raw) || raw.size() < 16) return false;
    std::vector<uint8_t> pt = cbc_zero(key16, raw, false);
    if (pt.size() < 5 || memcmp(pt.data(), "MEGA", 4) != 0) return false;
    std::string js((const char*)pt.data() + 4, pt.size() - 4);
    while (!js.empty() && js.back() == 0) js.pop_back();
    cJSON* o = cJSON_Parse(js.c_str());
    if (!o) return false;
    cJSON* n = cJSON_GetObjectItem(o, "n");
    bool ok = cJSON_IsString(n);
    if (ok) name = n->valuestring;
    cJSON_Delete(o);
    return ok;
}

std::string json_print(cJSON* o)
{
    char* s = cJSON_PrintUnformatted(o);
    std::string r = s ? s : "";
    if (s) cJSON_free(s);
    return r;
}

// Legacy (v1) accounts: 65536 rounds of AES keyed by the password, then a hash of the e-mail address.
std::vector<uint8_t> v1_prepare_key(const std::string& password)
{
    std::vector<uint8_t> pw(password.begin(), password.end());
    while (pw.size() % 16) pw.push_back(0);
    uint8_t pkey[16] = {0x93, 0xC4, 0x67, 0xE3, 0x7D, 0xB0, 0xC7, 0xA4, 0xD1, 0xBE, 0x3F, 0x81, 0x01, 0x52, 0xCB, 0x56};
    std::vector<AesKey*> keys;
    for (size_t j = 0; j < pw.size(); j += 16) keys.push_back(new AesKey(pw.data() + j));
    for (int r = 0; r < 0x10000; r++)
        for (AesKey* k : keys) mbedtls_aes_crypt_ecb(&k->enc, MBEDTLS_AES_ENCRYPT, pkey, pkey);
    for (AesKey* k : keys) delete k;
    return std::vector<uint8_t>(pkey, pkey + 16);
}

std::string v1_user_hash(const std::string& email, const std::vector<uint8_t>& pw_key)
{
    uint8_t h[16] = {0};
    std::vector<uint8_t> e(email.begin(), email.end());
    while (e.size() % 4) e.push_back(0);
    // XOR the e-mail, as big-endian 32-bit words, into four accumulators (word i goes into accumulator i % 4).
    for (size_t i = 0; i < e.size(); i += 4)
        for (int b = 0; b < 4; b++) h[((i / 4) % 4) * 4 + b] ^= e[i + b];
    AesKey k(pw_key.data());
    for (int r = 0; r < 0x4000; r++) mbedtls_aes_crypt_ecb(&k.enc, MBEDTLS_AES_ENCRYPT, h, h);
    uint8_t out[8];
    memcpy(out, h, 4);          // words 0 and 2
    memcpy(out + 4, h + 8, 4);
    return b64(out, 8);
}

// MEGA multi-precision integer: 2-byte bit length, then the big-endian bytes.
bool read_mpi(const std::vector<uint8_t>& d, size_t& pos, mbedtls_mpi* out)
{
    if (pos + 2 > d.size()) return false;
    size_t bits = (size_t)d[pos] << 8 | d[pos + 1];
    size_t n = (bits + 7) / 8;
    pos += 2;
    if (pos + n > d.size()) return false;
    int rc = mbedtls_mpi_read_binary(out, d.data() + pos, n);
    pos += n;
    return rc == 0;
}

// The storage server answers the last request with a 36-byte binary token (older servers sent it as base64 text).
std::string upload_token(const std::string& raw)
{
    if (raw.size() == 36) return base64url_encode((const uint8_t*)raw.data(), raw.size());
    return trim(raw);
}

std::string b64_of_random(size_t n)
{
    std::vector<uint8_t> r(n);
    net_random(r.data(), n);
    return b64(r);
}

} // namespace

// ---------------------------------------------------------------- state (de)serialisation

std::string MegaUploadState::to_json() const
{
    cJSON* o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "url", url.c_str());
    cJSON_AddStringToObject(o, "key", b64(key).c_str());
    cJSON_AddStringToObject(o, "nonce", b64(nonce).c_str());
    cJSON_AddStringToObject(o, "mac", b64(file_mac).c_str());
    cJSON_AddNumberToObject(o, "offset", (double)offset);
    cJSON_AddNumberToObject(o, "size", (double)size);
    cJSON_AddNumberToObject(o, "mtime", (double)mtime);
    if (!completion.empty()) cJSON_AddStringToObject(o, "done", completion.c_str());
    std::string s = json_print(o);
    cJSON_Delete(o);
    return s;
}

bool MegaUploadState::from_json(const std::string& s, MegaUploadState& out)
{
    cJSON* o = cJSON_Parse(s.c_str());
    if (!o) return false;
    MegaUploadState st;
    auto str = [&](const char* k) { cJSON* v = cJSON_GetObjectItem(o, k); return cJSON_IsString(v) ? std::string(v->valuestring) : std::string(); };
    auto num = [&](const char* k) { cJSON* v = cJSON_GetObjectItem(o, k); return cJSON_IsNumber(v) ? v->valuedouble : 0.0; };
    st.url = str("url");
    base64url_decode(str("key"), st.key);
    base64url_decode(str("nonce"), st.nonce);
    base64url_decode(str("mac"), st.file_mac);
    st.offset = (uint64_t)num("offset");
    st.size = (uint64_t)num("size");
    st.mtime = (int64_t)num("mtime");
    st.completion = str("done");
    cJSON_Delete(o);
    if (!st.valid()) return false;
    out = st;
    return true;
}

std::string Mega::error_text(int c)
{
    switch (c) {
    case -1: return "internal error";
    case -2: return "invalid arguments";
    case -3: return "MEGA is busy, try again";
    case -4: return "rate limited by MEGA";
    case -5: return "upload failed";
    case -6: return "too many connections or sign-ins";
    case -7: return "out of range";
    case -8: return "expired";
    case -9: return "not found";
    case -10: return "circular link";
    case -11: return "access denied";
    case -12: return "already exists";
    case -13: return "incomplete";
    case -14: return "invalid key";
    case -15: return "session expired, sign in again";
    case -16: return "account blocked";
    case -17: return "storage full or transfer quota exceeded";
    case -18: return "temporarily unavailable";
    case -19: return "connection limit";
    case -20: return "write error";
    case -21: return "read error";
    case -22: return "invalid application key";
    case -26: return "two-factor code required or wrong";
    default: return strf("MEGA error %d", c);
    }
}

// ---------------------------------------------------------------- API transport

int Mega::api(const std::string& command_json, cJSON** out, std::string& err, bool solve_pow)
{
    if (out) *out = nullptr;
    std::string body = "[" + command_json + "]";
    std::string hashcash_header;
    int busy_tries = 0;
    // The challenge answer is tied to the request id and the body, so every resend of this call keeps both.
    const unsigned req_id = (unsigned)(++seq_ + (uint32_t)0x1000);
    for (int attempt = 0; attempt < 12; attempt++) {
        if (cancel && cancel()) { err = "cancelled"; return kMegaLocalError; }
        std::string url = strf("%s?id=%u&lang=en", mega_api_url().c_str(), req_id);
        if (!app_key.empty()) url += "&ak=" + url_encode(app_key);
        if (!sess_.sid.empty()) url += "&sid=" + url_encode(sess_.sid);
        HttpRequest rq;
        rq.method = "POST";
        rq.url = url;
        rq.body = (const uint8_t*)body.data();
        rq.body_len = body.size();
        rq.headers.push_back({"Content-Type", "application/json"});
        if (!hashcash_header.empty()) rq.headers.push_back({"X-Hashcash", hashcash_header});
        rq.cancel = cancel;
        HttpResponse rs;
        if (!http_do(rq, rs, err)) {
            // transport trouble: a couple of quick retries before giving up
            if (attempt < 2 && !(cancel && cancel())) { usleep(500000); continue; }
            if (err != "cancelled") err = "Could not reach MEGA: " + err;
            return kMegaLocalError;
        }
        if (getenv("MEGA_DEBUG")) fprintf(stderr, "MEGA http %d (sent hashcash: %s) %s\n", rs.status, hashcash_header.empty() ? "no" : "yes", body.substr(0, 60).c_str());
        if (rs.status != 200) logf("MEGA: the API answered HTTP %d", rs.status);
        if (rs.status == 402) {
            if (!solve_pow) { err = "MEGA asked for a sign-in challenge"; return kMegaLocalError; }
            if (!solve_hashcash(rs, hashcash_header, err)) return kMegaLocalError;
            continue;
        }
        hashcash_header.clear();
        if (rs.status == 429 || rs.status == 500 || rs.status == 502 || rs.status == 503 || rs.status == 504) {
            if (++busy_tries > 6) { err = strf("MEGA answered HTTP %d", rs.status); return kMegaLocalError; }
            usleep(400000u << (busy_tries > 4 ? 4 : busy_tries));
            continue;
        }
        if (rs.status != 200) { err = strf("MEGA answered HTTP %d", rs.status); return kMegaLocalError; }
        if (getenv("MEGA_DEBUG")) fprintf(stderr, "MEGA -> %s\nMEGA <- %.300s\n", body.substr(0, 200).c_str(), rs.body.c_str());
        cJSON* root = cJSON_Parse(rs.body.c_str());
        if (!root) { err = "unreadable reply from MEGA"; return kMegaLocalError; }
        cJSON* first = cJSON_IsArray(root) ? cJSON_DetachItemFromArray(root, 0) : root;
        if (first != root) cJSON_Delete(root);
        if (!first) { err = "empty reply from MEGA"; return kMegaLocalError; }
        if (cJSON_IsNumber(first) && first->valuedouble < 0) {
            int code = (int)first->valuedouble;
            cJSON_Delete(first);
            last_api_code_ = code;
            logf("MEGA: the API answered error %d (%s)", code, error_text(code).c_str());
            if (code == -3 || code == -4 || code == -18) {   // EAGAIN / rate limit / temporarily unavailable
                if (++busy_tries > 6) { err = error_text(code); return code; }
                usleep(300000u << busy_tries);
                continue;
            }
            err = error_text(code);
            return code;
        }
        last_api_code_ = 0;
        if (out) *out = first; else cJSON_Delete(first);
        return 0;
    }
    err = "MEGA did not accept the request";
    return kMegaLocalError;
}

bool Mega::solve_hashcash(const HttpResponse& rs, std::string& header_out, std::string& err)
{
    // "1:<easiness>:<timestamp>:<64 char token>"
    std::string hc = rs.header("x-hashcash");
    int ver = 0, easy = 0;
    long long ts = 0;
    char tok[96] = {0};
    if (sscanf(hc.c_str(), "%d:%d:%lld:%90[A-Za-z0-9_-]", &ver, &easy, &ts, tok) != 4 || ver != 1 || strlen(tok) != 64) {
        err = "MEGA asked for a challenge this app does not understand";
        return false;
    }
    std::vector<uint8_t> tokraw;
    base64url_decode(tok, tokraw);
    status("Solving MEGA's sign-in challenge...");
    logf("MEGA: hashcash easiness %d", easy);
    if (getenv("MEGA_DEBUG")) fprintf(stderr, "MEGA hashcash header: %s\n", hc.c_str());
    std::string nonce;
    uint64_t tries = 0;
    if (!hashcash_solve(tokraw, easy, pow_threads, cancel, nonce, &tries)) {
        err = (cancel && cancel()) ? "cancelled" : "could not solve the MEGA challenge";
        return false;
    }
    logf("MEGA: challenge solved in %llu tries", (unsigned long long)tries);
    if (getenv("MEGA_DEBUG")) fprintf(stderr, "MEGA nonce %s tok %s\n", nonce.c_str(), tok);
    header_out = strf("1:%s:%s", tok, nonce.c_str());
    return true;
}

// ---------------------------------------------------------------- login

bool Mega::finish_login(cJSON* r, const std::vector<uint8_t>& pw_key, std::string& err)
{
    cJSON* k = cJSON_GetObjectItem(r, "k");
    if (!cJSON_IsString(k)) { err = "MEGA reply has no master key"; return false; }
    std::vector<uint8_t> kb;
    base64url_decode(k->valuestring, kb);
    if (kb.size() < 16) { err = "bad master key length"; return false; }
    std::vector<uint8_t> master(16);
    ecb(pw_key.data(), kb.data(), 16, master.data(), false);

    std::string sid;
    cJSON* tsid = cJSON_GetObjectItem(r, "tsid");
    cJSON* csid = cJSON_GetObjectItem(r, "csid");
    if (cJSON_IsString(tsid)) {
        std::vector<uint8_t> t;
        base64url_decode(tsid->valuestring, t);
        if (t.size() < 32) { err = "bad session token"; return false; }
        uint8_t chk[16];
        ecb(master.data(), t.data(), 16, chk, true);
        if (memcmp(chk, t.data() + t.size() - 16, 16) != 0) { err = "session token check failed (wrong password?)"; return false; }
        sid = tsid->valuestring;
    } else if (cJSON_IsString(csid)) {
        cJSON* pk = cJSON_GetObjectItem(r, "privk");
        if (!cJSON_IsString(pk)) { err = "MEGA reply has no private key"; return false; }
        std::vector<uint8_t> pkb, cs;
        base64url_decode(pk->valuestring, pkb);
        base64url_decode(csid->valuestring, cs);
        std::vector<uint8_t> priv = ecb_vec(master, pkb, false);
        mbedtls_mpi p, q, d, n, m, res;
        mbedtls_mpi_init(&p); mbedtls_mpi_init(&q); mbedtls_mpi_init(&d); mbedtls_mpi_init(&n); mbedtls_mpi_init(&m); mbedtls_mpi_init(&res);
        size_t pos = 0;
        bool ok = read_mpi(priv, pos, &p) && read_mpi(priv, pos, &q) && read_mpi(priv, pos, &d);
        if (ok) {
            // csid is an MPI too: 2-byte bit length, then the RSA ciphertext
            size_t cp = 0;
            ok = read_mpi(cs, cp, &m) && mbedtls_mpi_mul_mpi(&n, &p, &q) == 0 && mbedtls_mpi_exp_mod(&res, &m, &d, &n, nullptr) == 0;
        }
        if (ok) {
            std::vector<uint8_t> plain(mbedtls_mpi_size(&res));
            mbedtls_mpi_write_binary(&res, plain.data(), plain.size());
            if (plain.size() < 43) ok = false;
            else sid = b64(plain.data(), 43);
        }
        mbedtls_mpi_free(&p); mbedtls_mpi_free(&q); mbedtls_mpi_free(&d); mbedtls_mpi_free(&n); mbedtls_mpi_free(&m); mbedtls_mpi_free(&res);
        if (!ok) { err = "could not decrypt the MEGA session (wrong password?)"; return false; }
    } else {
        err = "MEGA reply has no session id";
        return false;
    }
    sess_.sid = sid;
    sess_.master = master;
    return true;
}

bool Mega::derive_login_keys(int version, const std::string& email, const std::string& password, const std::string& salt_b64,
                             std::vector<uint8_t>& pw_key, std::string& uh, std::string& err)
{
    if (version >= 2 && !salt_b64.empty()) {
        std::vector<uint8_t> saltb;
        base64url_decode(salt_b64, saltb);
        uint8_t dk[32];
        int prc = mbedtls_pkcs5_pbkdf2_hmac_ext(MBEDTLS_MD_SHA512, (const unsigned char*)password.data(), password.size(), saltb.data(), saltb.size(),
                                                100000, 32, dk);
        if (prc != 0) { err = "password hashing failed"; return false; }
        pw_key.assign(dk, dk + 16);
        uh = b64(dk + 16, 16);
    } else {
        pw_key = v1_prepare_key(password);
        uh = v1_user_hash(email, pw_key);
    }
    return true;
}

bool Mega::login_from_reply(const std::string& reply_json, const std::vector<uint8_t>& pw_key, std::string& err)
{
    cJSON* r = cJSON_Parse(reply_json.c_str());
    if (!r) { err = "bad JSON"; return false; }
    bool ok = finish_login(r, pw_key, err);
    cJSON_Delete(r);
    return ok;
}

MegaLogin Mega::login(const std::string& email_in, const std::string& password, const std::string& mfa, std::string& err)
{
    std::string email = trim(email_in);
    for (auto& c : email) if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
    sess_ = MegaSession();
    sess_.email = email;

    status("Contacting MEGA...");
    cJSON* pre = nullptr;
    cJSON* c0 = cJSON_CreateObject();
    cJSON_AddStringToObject(c0, "a", "us0");
    cJSON_AddStringToObject(c0, "user", email.c_str());
    std::string cmd0 = json_print(c0);
    cJSON_Delete(c0);
    int rc = api(cmd0, &pre, err);
    if (rc != 0) return rc == -16 ? MegaLogin::Blocked : MegaLogin::Error;
    int version = 1;
    std::string salt;
    cJSON* v = cJSON_GetObjectItem(pre, "v");
    if (cJSON_IsNumber(v)) version = (int)v->valuedouble;
    cJSON* s = cJSON_GetObjectItem(pre, "s");
    if (cJSON_IsString(s)) salt = s->valuestring;
    cJSON_Delete(pre);

    status("Checking your password...");
    std::vector<uint8_t> pw_key;
    std::string uh;
    if (!derive_login_keys(version, email, password, salt, pw_key, uh, err)) return MegaLogin::Error;
    pend_pw_key_ = pw_key;
    pend_uh_ = uh;
    return finish_password_login(mfa, err);
}

bool Mega::has_pending_2fa(const std::string& email) const
{
    std::string e = trim(email);
    for (auto& c : e) if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
    return !pend_uh_.empty() && e == sess_.email;
}

MegaLogin Mega::login_2fa(const std::string& mfa, std::string& err)
{
    if (pend_uh_.empty()) { err = "no sign-in in progress"; return MegaLogin::Error; }
    return finish_password_login(mfa, err);
}

MegaLogin Mega::finish_password_login(const std::string& mfa, std::string& err)
{
    if (cancel && cancel()) { err = "cancelled"; return MegaLogin::Error; }
    const std::string& email = sess_.email;
    cJSON* c1 = cJSON_CreateObject();
    cJSON_AddStringToObject(c1, "a", "us");
    cJSON_AddStringToObject(c1, "user", email.c_str());
    cJSON_AddStringToObject(c1, "uh", pend_uh_.c_str());
    if (!mfa.empty()) cJSON_AddStringToObject(c1, "mfa", mfa.c_str());
    std::string cmd1 = json_print(c1);
    cJSON_Delete(c1);
    cJSON* reply = nullptr;
    status("Signing in...");
    int rc = api(cmd1, &reply, err);
    if (rc == -26) { err = mfa.empty() ? "MEGA wants your two-factor code" : "that two-factor code was not accepted"; return MegaLogin::Need2FA; }
    if (rc == -9 || rc == -8 || rc == -2) { err = "wrong e-mail or password"; return MegaLogin::BadCredentials; }
    if (rc == -16) { err = "this MEGA account is blocked"; return MegaLogin::Blocked; }
    if (rc != 0) return MegaLogin::Error;
    bool ok = finish_login(reply, pend_pw_key_, err);
    cJSON_Delete(reply);
    pend_pw_key_.clear();
    pend_uh_.clear();
    if (!ok) { sess_ = MegaSession(); return MegaLogin::BadCredentials; }
    return MegaLogin::Ok;
}

bool Mega::resume(const MegaSession& s, std::string& err)
{
    session_lost_ = false;
    if (!s.valid()) { err = "no saved MEGA session"; return false; }
    sess_ = s;
    cJSON* r = nullptr;
    int rc = api("{\"a\":\"ug\"}", &r, err);
    if (rc == 0) {
        cJSON* u = cJSON_GetObjectItem(r, "u");
        user_ = cJSON_IsString(u) ? u->valuestring : "";
    }
    if (r) cJSON_Delete(r);
    if (rc != 0) {
        if (rc == -15 || rc == -9 || rc == -8) { err = "MEGA session expired, sign in again"; session_lost_ = true; }
        sess_ = MegaSession();
        return false;
    }
    return true;
}

bool Mega::quota(uint64_t& used, uint64_t& total, std::string& err)
{
    cJSON* r = nullptr;
    int rc = api("{\"a\":\"uq\",\"strg\":1,\"v\":1}", &r, err);
    if (rc != 0) return false;
    cJSON* cs = cJSON_GetObjectItem(r, "cstrg");
    cJSON* ms = cJSON_GetObjectItem(r, "mstrg");
    used = cJSON_IsNumber(cs) ? (uint64_t)cs->valuedouble : 0;
    total = cJSON_IsNumber(ms) ? (uint64_t)ms->valuedouble : 0;
    cJSON_Delete(r);
    return true;
}

bool Mega::create_anonymous(std::string& err)
{
    std::vector<uint8_t> master(16), pwk(16), chal(16);
    net_random(master.data(), 16);
    net_random(pwk.data(), 16);
    net_random(chal.data(), 16);
    std::vector<uint8_t> k = ecb_vec(pwk, master, true);
    std::vector<uint8_t> ts = chal;
    std::vector<uint8_t> enc = ecb_vec(master, chal, true);
    ts.insert(ts.end(), enc.begin(), enc.end());
    cJSON* c = cJSON_CreateObject();
    cJSON_AddStringToObject(c, "a", "up");
    cJSON_AddStringToObject(c, "k", b64(k).c_str());
    cJSON_AddStringToObject(c, "ts", b64(ts).c_str());
    std::string cmd = json_print(c);
    cJSON_Delete(c);
    cJSON* r = nullptr;
    sess_ = MegaSession();
    int rc = api(cmd, &r, err);
    if (rc != 0) return false;
    // the reply is the user handle, either bare or as [0, "<handle>"]
    cJSON* hv = cJSON_IsArray(r) && cJSON_GetArraySize(r) >= 2 ? cJSON_GetArrayItem(r, 1) : r;
    if (!cJSON_IsString(hv)) { err = "unexpected reply to account creation: " + json_print(r); cJSON_Delete(r); return false; }
    std::string handle = hv->valuestring;
    cJSON_Delete(r);
    cJSON* c2 = cJSON_CreateObject();
    cJSON_AddStringToObject(c2, "a", "us");
    cJSON_AddStringToObject(c2, "user", handle.c_str());
    std::string cmd2 = json_print(c2);
    cJSON_Delete(c2);
    rc = api(cmd2, &r, err);
    if (rc != 0) return false;
    bool ok = finish_login(r, pwk, err);
    cJSON_Delete(r);
    sess_.email = "anonymous:" + handle;
    return ok;
}

// ---------------------------------------------------------------- folders

namespace {

// Pulls the objects of the "f" array out of a (possibly huge) node listing without keeping the whole reply in memory.
struct NodeScanner {
    int depth = 0;
    bool in_str = false, esc = false;
    std::string cur;
    std::function<void(const std::string&)> on_object;   // called for every object at depth 4: [ { "f": [ {HERE} ] } ]
    void feed(const uint8_t* d, size_t n)
    {
        for (size_t i = 0; i < n; i++) {
            char c = (char)d[i];
            bool capture = depth >= 4 || (depth == 3 && c == '{');
            if (in_str) {
                if (capture) cur += c;
                if (esc) esc = false;
                else if (c == '\\') esc = true;
                else if (c == '"') in_str = false;
                continue;
            }
            if (c == '"') { in_str = true; if (capture) cur += c; continue; }
            if (c == '{' || c == '[') {
                depth++;
                if (depth == 4 && c == '{') { cur.clear(); cur += c; }
                else if (depth > 4) cur += c;
                continue;
            }
            if (c == '}' || c == ']') {
                if (depth == 4 && c == '}') { cur += c; if (on_object) on_object(cur); cur.clear(); }
                else if (depth > 4) cur += c;
                depth--;
                continue;
            }
            if (depth >= 4) cur += c;
        }
    }
};

bool looks_like_folder(const std::string& o, int* t)
{
    for (int want = 1; want <= 2; want++) {
        std::string pat = strf("\"t\":%d", want);
        size_t p = o.find(pat);
        if (p != std::string::npos) {
            char nx = p + pat.size() < o.size() ? o[p + pat.size()] : ',';
            if (nx < '0' || nx > '9') { *t = want; return true; }
        }
    }
    return false;
}

} // namespace

bool Mega::fetch_nodes(const std::function<void(const std::string&)>& on_object, std::string& err)
{
    // The tree request is POSTed like any command but the answer can be tens of megabytes: stream it.
    std::string body = "[{\"a\":\"f\",\"c\":1,\"r\":1}]";
    int busy = 0;
    std::string hashcash_header;
    const unsigned req_id = (unsigned)(++seq_ + 0x2000);   // kept across resends: the challenge answer is tied to it
    for (;;) {
        if (cancel && cancel()) { err = "cancelled"; return false; }
        std::string url = strf("%s?id=%u&lang=en&sid=%s", mega_api_url().c_str(), req_id, url_encode(sess_.sid).c_str());
        if (!app_key.empty()) url += "&ak=" + url_encode(app_key);
        HttpRequest rq;
        rq.method = "POST";
        rq.url = url;
        rq.body = (const uint8_t*)body.data();
        rq.body_len = body.size();
        rq.headers.push_back({"Content-Type", "application/json"});
        if (!hashcash_header.empty()) rq.headers.push_back({"X-Hashcash", hashcash_header});
        rq.timeout_ms = 60000;
        rq.cancel = cancel;
        std::string head_bytes;
        bool first = true, is_err = false;
        NodeScanner sc;
        sc.on_object = on_object;
        rq.on_body = [&](const uint8_t* d, size_t n) {
            if (first) {
                first = false;
                size_t i = 0;
                while (i < n && (d[i] == ' ' || d[i] == '\n')) i++;
                if (i + 1 < n && d[i] == '[' && d[i + 1] != '{') is_err = true;   // an error reply looks like "[-3]"
            }
            if (is_err) { if (head_bytes.size() < 64) head_bytes.append((const char*)d, n > 64 ? 64 : n); return true; }
            sc.feed(d, n);
            return true;
        };
        HttpResponse rs;
        if (!http_do(rq, rs, err)) return false;
        hashcash_header.clear();
        if (rs.status == 402) {
            if (++busy > 4 || !solve_hashcash(rs, hashcash_header, err)) { if (err.empty()) err = "MEGA keeps asking for a challenge"; return false; }
            continue;
        }
        if (rs.status == 500 || rs.status == 503) {
            if (++busy > 4) { err = strf("MEGA answered HTTP %d", rs.status); return false; }
            usleep(500000);
            continue;
        }
        if (rs.status != 200) { err = strf("MEGA answered HTTP %d", rs.status); return false; }
        if (is_err) {
            int code = atoi(head_bytes.c_str() + 1);
            if (code == -3 && ++busy <= 6) { usleep(400000); continue; }
            err = error_text(code);
            return false;
        }
        return true;
    }
}

bool Mega::list_folders(std::vector<Folder>& folders, std::string& err)
{
    status("Looking at your MEGA folders...");
    folders.clear();
    std::function<void(const std::string&)> on_object = [&](const std::string& js) {
        int t = 0;
        if (!looks_like_folder(js, &t)) return;
        cJSON* o = cJSON_Parse(js.c_str());
        if (!o) return;
        Folder it;
        it.t = t;
        auto str = [&](const char* k) { cJSON* v = cJSON_GetObjectItem(o, k); return cJSON_IsString(v) ? std::string(v->valuestring) : std::string(); };
        it.h = str("h"); it.p = str("p"); it.k = str("k"); it.a = str("a"); it.u = str("u");
        cJSON_Delete(o);
        if (!it.h.empty()) folders.push_back(std::move(it));
    };
    return fetch_nodes(on_object, err);
}

// ---------------------------------------------------------------- browsing and download (Receive)

namespace {

// The key MEGA keeps for a node: "<handle>:<key, base64>", and for shared folders several of those separated by "/", one
// encrypted for each handle that may read it. Ours is the one under our own user handle (or the node owner's); it is encrypted
// with our master key. Gives the 16 (folder) or 32 (file) decrypted bytes.
bool decrypt_node_key(const std::string& k, const std::string& me, const std::string& owner, const std::vector<uint8_t>& master,
                      std::vector<uint8_t>& out)
{
    std::string mine, owners, first;
    for (size_t p = 0; p < k.size();) {
        size_t e = k.find_first_of("/,", p);
        if (e == std::string::npos) e = k.size();
        std::string part = k.substr(p, e - p);
        p = e + 1;
        size_t colon = part.find(':');
        if (colon == std::string::npos) continue;
        std::string who = part.substr(0, colon), value = part.substr(colon + 1);
        if (!me.empty() && who == me) mine = value;
        if (!owner.empty() && who == owner) owners = value;
        if (first.empty()) first = value;
    }
    const std::string& kk = !mine.empty() ? mine : !owners.empty() ? owners : first;
    std::vector<uint8_t> kb;
    if (!base64url_decode(kk, kb) || (kb.size() != 16 && kb.size() != 32) || master.size() != 16) return false;
    out = ecb_vec(master, kb, false);
    return out.size() == kb.size();
}

// A file key is 32 bytes: the AES key is the two halves XORed, then come the CTR nonce (8) and the meta MAC (8).
void fold_file_key(const std::vector<uint8_t>& key32, uint8_t out16[16])
{
    for (int i = 0; i < 16; i++) out16[i] = key32[i] ^ key32[16 + i];
}

uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }

} // namespace

bool Mega::load_tree(std::string& err)
{
    status("Reading your MEGA files...");
    std::vector<TreeNode> nodes;   // the old listing stays until the new one is complete
    std::function<void(const std::string&)> on_object = [&](const std::string& js) {
        cJSON* o = cJSON_Parse(js.c_str());
        if (!o) return;
        TreeNode n;
        auto str = [&](const char* k) { cJSON* v = cJSON_GetObjectItem(o, k); return cJSON_IsString(v) ? std::string(v->valuestring) : std::string(); };
        auto num = [&](const char* k) { cJSON* v = cJSON_GetObjectItem(o, k); return cJSON_IsNumber(v) ? v->valuedouble : 0.0; };
        n.h = str("h"); n.p = str("p"); n.k = str("k"); n.a = str("a"); n.u = str("u");
        n.t = (int)num("t"); n.s = (uint64_t)num("s"); n.ts = (int64_t)num("ts");
        // the reply also lists shares and share keys, which have a handle but no type
        bool typed = cJSON_IsNumber(cJSON_GetObjectItem(o, "t"));
        cJSON_Delete(o);
        if (typed && !n.h.empty() && n.t >= 0 && n.t <= 4) nodes.push_back(std::move(n));
    };
    if (!fetch_nodes(on_object, err)) return false;
    std::string root, bin;
    for (auto& n : nodes) {
        if (n.t == 2) root = n.h;
        if (n.t == 4) bin = n.h;
    }
    if (root.empty()) { err = "MEGA returned no Cloud Drive"; return false; }
    tree_.swap(nodes);
    tree_root_ = root;
    tree_bin_ = bin;
    at_.clear();
    for (size_t i = 0; i < tree_.size(); i++) at_.emplace(tree_[i].h, i);
    tree_loaded_ = true;
    logf("MEGA: file tree has %zu nodes", tree_.size());
    return true;
}

const Mega::TreeNode* Mega::find_node(const std::string& handle) const
{
    auto it = at_.find(handle);
    return it == at_.end() ? nullptr : &tree_[it->second];
}

// The decrypted node key (16 bytes for a folder, 32 for a file) and the 16-byte AES key made from it.
bool Mega::node_key(const TreeNode& n, std::vector<uint8_t>& key, uint8_t k16[16]) const
{
    if ((n.t != 0 && n.t != 1) || !decrypt_node_key(n.k, user_, n.u, sess_.master, key)) return false;
    if (n.t == 1) { if (key.size() != 16) return false; memcpy(k16, key.data(), 16); }
    else { if (key.size() != 32) return false; fold_file_key(key, k16); }
    return true;
}

bool Mega::node_info(const std::string& handle, MegaNodeInfo& out) const
{
    const TreeNode* n = find_node(handle);
    std::vector<uint8_t> key;
    uint8_t k16[16];
    if (!n || !node_key(*n, key, k16)) return false;
    MegaNodeInfo ni;
    if (!parse_attr_name(n->a, k16, ni.name) || ni.name.empty()) return false;
    ni.handle = n->h;
    ni.dir = n->t == 1;
    ni.size = ni.dir ? 0 : n->s;
    ni.mtime = n->ts;
    out = ni;
    return true;
}

bool Mega::list_children(const std::string& folder, std::vector<MegaNodeInfo>& out, std::string& err)
{
    out.clear();
    if (!tree_loaded_) { err = "MEGA's file list has not been read yet"; return false; }
    const std::string& parent = folder.empty() ? tree_root_ : folder;
    std::unordered_map<std::string, int> inside;
    for (const TreeNode& n : tree_)
        if (n.t == 0 || n.t == 1) inside[n.p]++;
    for (const TreeNode& n : tree_) {
        if (n.p != parent) continue;
        MegaNodeInfo ni;
        if (!node_info(n.h, ni)) continue;
        if (ni.dir) ni.items = inside.count(n.h) ? inside[n.h] : 0;
        out.push_back(ni);
    }
    auto lower = [](std::string s) { for (auto& c : s) if (c >= 'A' && c <= 'Z') c = (char)(c + 32); return s; };
    std::sort(out.begin(), out.end(), [&](const MegaNodeInfo& a, const MegaNodeInfo& b) {
        if (a.dir != b.dir) return a.dir;
        return lower(a.name) < lower(b.name);
    });
    return true;
}

bool Mega::download_file(const std::string& handle, const std::string& local_path, const std::function<void(uint64_t, uint64_t)>& progress,
                         std::string& err)
{
    const TreeNode* node = nullptr;
    for (const TreeNode& n : tree_) if (n.h == handle) { node = &n; break; }
    std::vector<uint8_t> key32;
    if (!node || node->t != 0 || !decrypt_node_key(node->k, user_, node->u, sess_.master, key32) || key32.size() != 32) { err = "cannot read this file's key"; return false; }
    uint8_t k16[16];
    fold_file_key(key32, k16);
    uint8_t nonce[8];
    memcpy(nonce, key32.data() + 16, 8);
    AesKey key(k16);

    FILE* f = fopen(local_path.c_str(), "wb");
    if (!f) { err = strf("cannot create %s: %s", local_path.c_str(), sys_err(errno)); return false; }
    if (node->s == 0) {   // nothing to fetch
        fclose(f);
        if (progress) progress(0, 0);
        return true;
    }

    // download address (valid for a while; asked for again if it lapses)
    std::string url;
    uint64_t size = node->s;
    auto ask = [&]() -> bool {
        cJSON* c = cJSON_CreateObject();
        cJSON_AddStringToObject(c, "a", "g");
        cJSON_AddNumberToObject(c, "g", 1);
        cJSON_AddStringToObject(c, "n", handle.c_str());
        cJSON_AddNumberToObject(c, "ssl", 2);
        std::string cmd = json_print(c);
        cJSON_Delete(c);
        cJSON* r = nullptr;
        if (api(cmd, &r, err) != 0) return false;
        cJSON* e = cJSON_GetObjectItem(r, "e");
        if (cJSON_IsNumber(e) && e->valuedouble < 0) {
            int code = (int)e->valuedouble;
            err = code == -17 ? "MEGA's transfer quota for this connection is used up for now, try again later" : error_text(code);
            cJSON_Delete(r);
            return false;
        }
        cJSON* g = cJSON_GetObjectItem(r, "g");
        cJSON* s = cJSON_GetObjectItem(r, "s");
        if (!cJSON_IsString(g)) { err = "MEGA gave no download address"; cJSON_Delete(r); return false; }
        url = g->valuestring;
        if (cJSON_IsNumber(s) && s->valuedouble > 0) size = (uint64_t)s->valuedouble;
        cJSON_Delete(r);
        return true;
    };
    if (!ask()) { fclose(f); return false; }

    // chunk schedule, as for uploads: 128K, 256K ... 1M, then 1M each; the checksum is built from the chunks
    auto chunk_len_at = [&](uint64_t off, uint64_t& chunk_start_out) -> uint64_t {
        uint64_t p = 0, s = 0x20000;
        while (p + s < size) {
            if (off < p + s) { chunk_start_out = p; return s; }
            p += s;
            if (s < 0x100000) s += 0x20000;
        }
        chunk_start_out = p;
        return size - p;
    };

    uint8_t mac[16] = {0};
    uint64_t offset = 0, cs = 0, clen = chunk_len_at(0, cs);
    std::vector<uint8_t> buf, plain, padded, scratch;
    bool write_failed = false;
    int retries = 0;
    while (offset < size) {
        if (cancel && cancel()) { err = "cancelled"; fclose(f); return false; }
        if (url.empty() && !ask()) { fclose(f); return false; }
        buf.clear();
        HttpRequest rq;
        rq.method = "GET";
        rq.url = strf("%s/%llu-%llu", url.c_str(), (unsigned long long)offset, (unsigned long long)(size - 1));
        rq.timeout_ms = 60000;
        rq.cancel = cancel;
        rq.max_redirects = 3;
        HttpResponse rs;
        rq.on_body = [&](const uint8_t* d, size_t n) -> bool {
            if (rs.status != 200 && rs.status != 206) return true;   // an error page, not file data
            buf.insert(buf.end(), d, d + n);
            while (offset < size && buf.size() >= clen) {
                // decrypt (AES-CTR, counter = 16-byte block number) and fold the chunk into the checksum
                plain.resize((size_t)clen);
                uint8_t ctr[16] = {0}, stream[16] = {0};
                size_t nc_off = 0;
                memcpy(ctr, nonce, 8);
                uint64_t blk = cs / 16;
                for (int i = 0; i < 8; i++) ctr[15 - i] = (uint8_t)(blk >> (8 * i));
                mbedtls_aes_crypt_ctr(&key.enc, (size_t)clen, &nc_off, ctr, stream, buf.data(), plain.data());
                padded.assign(plain.begin(), plain.end());
                padded.resize(((size_t)clen + 15) / 16 * 16, 0);
                scratch.resize(padded.size());
                uint8_t iv[16];
                memcpy(iv, nonce, 8); memcpy(iv + 8, nonce, 8);
                mbedtls_aes_crypt_cbc(&key.enc, MBEDTLS_AES_ENCRYPT, padded.size(), iv, padded.data(), scratch.data());
                for (int i = 0; i < 16; i++) mac[i] ^= iv[i];
                mbedtls_aes_crypt_ecb(&key.enc, MBEDTLS_AES_ENCRYPT, mac, mac);
                if (fwrite(plain.data(), 1, plain.size(), f) != plain.size()) { write_failed = true; return false; }
                buf.erase(buf.begin(), buf.begin() + (long)clen);
                offset += clen;
                if (offset < size) clen = chunk_len_at(offset, cs);
                if (progress) progress(offset, size);
            }
            return true;
        };
        bool ok = http_do(rq, rs, err);
        if (write_failed) { err = "write error (is the disk full?)"; fclose(f); return false; }
        if (cancel && cancel()) { err = "cancelled"; fclose(f); return false; }
        if (ok && (rs.status == 200 || rs.status == 206)) {
            if (offset >= size) break;
            err = "the connection ended before the whole file had arrived";   // truncated: ask again from the last whole chunk
        } else if (ok) {
            if (rs.status == 509 || rs.status == 429) { err = "MEGA's transfer quota for this connection is used up for now, try again later"; fclose(f); return false; }
            if (rs.status == 403 || rs.status == 404 || rs.status == 410) url.clear();   // the address lapsed: get a new one
            err = strf("MEGA storage answered HTTP %d", rs.status);
        }
        // whatever arrived is kept up to the last whole chunk; carry on from there
        if (++retries > 6) { fclose(f); return false; }
        logf("MEGA download: retry %d at %llu (%s)", retries, (unsigned long long)offset, err.c_str());
        net_close_all();
        usleep(1000000u * (unsigned)retries);
    }
    if (fclose(f) != 0) { err = "write error (is the disk full?)"; return false; }

    // the checksum MEGA keeps inside the file key: first half XOR second half of the file's chunk-MAC
    uint32_t m[4];
    for (int i = 0; i < 4; i++) m[i] = be32(mac + 4 * i);
    if ((m[0] ^ m[1]) != be32(key32.data() + 24) || (m[2] ^ m[3]) != be32(key32.data() + 28)) {
        err = "the file did not pass MEGA's checksum (damaged on the way); try again";
        return false;
    }
    if (progress) progress(size, size);
    return true;
}

bool Mega::find_or_create_folder(const std::string& name, std::string& handle, std::string& err)
{
    std::vector<Folder> folders;
    if (!list_folders(folders, err)) return false;
    std::string root;
    std::map<std::string, const Folder*> by_handle;
    for (auto& f : folders) {
        by_handle[f.h] = &f;
        if (f.t == 2) root = f.h;
    }
    if (root.empty()) { err = "MEGA returned no Cloud Drive"; return false; }

    // the folder used last time, as long as its parents still lead to the Cloud Drive
    std::string at = handle;
    for (int depth = 0; depth < 200 && !at.empty(); depth++) {
        auto it = by_handle.find(at);
        if (it == by_handle.end() || it->second->t != 1) break;
        at = it->second->p;
        if (at == root) return true;
    }

    for (auto& f : folders) {
        if (f.t != 1 || f.p != root) continue;
        std::vector<uint8_t> key;
        std::string found;
        if (decrypt_node_key(f.k, user_, f.u, sess_.master, key) && key.size() == 16 && parse_attr_name(f.a, key.data(), found) && found == name) {
            handle = f.h;
            return true;
        }
    }

    status("Creating the " + name + " folder...");
    uint8_t key[16];
    net_random(key, 16);
    std::vector<uint8_t> ek = ecb_vec(sess_.master, std::vector<uint8_t>(key, key + 16), true);
    cJSON* c = cJSON_CreateObject();
    cJSON_AddStringToObject(c, "a", "p");
    cJSON_AddStringToObject(c, "t", root.c_str());
    cJSON_AddStringToObject(c, "i", b64_of_random(8).c_str());
    cJSON* arr = cJSON_AddArrayToObject(c, "n");
    cJSON* n = cJSON_CreateObject();
    cJSON_AddStringToObject(n, "h", "xxxxxxxx");
    cJSON_AddNumberToObject(n, "t", 1);
    cJSON_AddStringToObject(n, "a", make_attr(name, key).c_str());
    cJSON_AddStringToObject(n, "k", b64(ek).c_str());
    cJSON_AddItemToArray(arr, n);
    std::string cmd = json_print(c);
    cJSON_Delete(c);
    cJSON* r = nullptr;
    int rc = api(cmd, &r, err);
    if (rc != 0) return false;
    cJSON* f = cJSON_GetObjectItem(r, "f");
    cJSON* f0 = cJSON_IsArray(f) ? cJSON_GetArrayItem(f, 0) : nullptr;
    cJSON* h = f0 ? cJSON_GetObjectItem(f0, "h") : nullptr;
    if (!cJSON_IsString(h)) { err = "MEGA did not return the new folder"; cJSON_Delete(r); return false; }
    handle = h->valuestring;
    cJSON_Delete(r);
    return true;
}

// ---------------------------------------------------------------- upload

bool Mega::upload_file(const std::string& local_path, const std::string& parent, const std::string& name,
                       const std::function<void(uint64_t, uint64_t)>& progress, MegaUploadState* state_io,
                       const std::function<void(const MegaUploadState&)>& checkpoint, MegaUploadResult* result, std::string& err)
{
    FILE* f = fopen(local_path.c_str(), "rb");
    if (!f) { err = strf("cannot open %s: %s", local_path.c_str(), sys_err(errno)); return false; }
    struct stat st;
    if (fstat(fileno(f), &st) != 0) { err = "cannot stat the file"; fclose(f); return false; }
    uint64_t size = (uint64_t)st.st_size;

    MegaUploadState us;
    bool resumed = false;
    if (state_io && state_io->valid() && state_io->size == size && state_io->mtime == (int64_t)st.st_mtime && state_io->offset <= size) {
        us = *state_io;
        resumed = true;
    }
    if (!resumed) {
        status("Asking MEGA for an upload slot...");
        cJSON* c = cJSON_CreateObject();
        cJSON_AddStringToObject(c, "a", "u");
        cJSON_AddNumberToObject(c, "s", (double)size);
        cJSON_AddNumberToObject(c, "ssl", 2);
        cJSON_AddNumberToObject(c, "v", 3);
        std::string cmd = json_print(c);
        cJSON_Delete(c);
        cJSON* r = nullptr;
        int rc = api(cmd, &r, err);
        if (rc != 0) { fclose(f); return false; }
        cJSON* p = cJSON_GetObjectItem(r, "p");
        if (!cJSON_IsString(p)) { err = "MEGA gave no upload address"; cJSON_Delete(r); fclose(f); return false; }
        us.url = p->valuestring;
        cJSON_Delete(r);
        status("");   // the slot is here: the note must not stay up for the whole transfer
        us.key.resize(16);
        us.nonce.resize(8);
        net_random(us.key.data(), 16);
        net_random(us.nonce.data(), 8);
        us.file_mac.assign(16, 0);
        us.offset = 0;
        us.completion.clear();
        us.size = size;
        us.mtime = (int64_t)st.st_mtime;
        if (state_io) *state_io = us;
    }

    AesKey key(us.key.data());
    uint8_t mac[16];
    memcpy(mac, us.file_mac.data(), 16);

    // CTR state (counter = block index of the current offset)
    uint8_t ctr[16] = {0}, stream[16] = {0};
    size_t nc_off = 0;
    memcpy(ctr, us.nonce.data(), 8);
    uint64_t blk = us.offset / 16;
    for (int i = 0; i < 8; i++) ctr[15 - i] = (uint8_t)(blk >> (8 * i));

    if (us.offset > 0 && fseeko(f, (off_t)us.offset, SEEK_SET) != 0) { err = "cannot seek in the file"; fclose(f); return false; }

    std::string completion = resumed && us.offset == size ? us.completion : std::string();
    if (size == 0 && completion.empty()) {
        HttpRequest rq;
        rq.method = "POST";
        rq.url = us.url + "/0";
        rq.cancel = cancel;
        rq.timeout_ms = 60000;
        HttpResponse rs;
        if (!http_do(rq, rs, err)) { fclose(f); return false; }
        if (rs.status != 200) { err = strf("MEGA storage answered HTTP %d", rs.status); fclose(f); return false; }
        completion = upload_token(rs.body);
    }

    // Chunk schedule: 128K, 256K, ... 1M, then 1M each. Several chunks go in one request to save round trips.
    auto chunk_len_at = [&](uint64_t off, uint64_t& chunk_start_out) -> uint64_t {
        uint64_t p = 0, s = 0x20000;
        while (p + s < size) {
            if (off < p + s) { chunk_start_out = p; return s; }
            p += s;
            if (s < 0x100000) s += 0x20000;
        }
        chunk_start_out = p;
        return size - p;
    };

    const size_t kPostTarget = 4u << 20;
    std::vector<uint8_t> plain, cipher, scratch;
    uint64_t offset = us.offset;
    int retries = 0;
    while (size > 0 && offset < size) {
        if (cancel && cancel()) { err = "cancelled"; fclose(f); return false; }
        // collect whole MAC chunks until the request is big enough
        uint64_t req_start = offset;
        std::vector<uint8_t> req_body;
        uint8_t mac_try[16];
        memcpy(mac_try, mac, 16);
        // (a failed request must not advance the CTR/MAC state, so work on copies and commit on success)
        uint8_t ctr_try[16], stream_try[16];
        memcpy(ctr_try, ctr, 16); memcpy(stream_try, stream, 16);
        size_t nc_try = nc_off;
        uint64_t cur = offset;
        if (fseeko(f, (off_t)cur, SEEK_SET) != 0) { err = "cannot seek in the file"; fclose(f); return false; }
        while (cur < size && req_body.size() < kPostTarget) {
            uint64_t cs;
            uint64_t len = chunk_len_at(cur, cs);
            if (cs != cur) { err = "internal error: upload offset is not on a chunk boundary"; fclose(f); return false; }
            plain.resize((size_t)len);
            size_t got = fread(plain.data(), 1, (size_t)len, f);
            if (got != len) { err = strf("read error on %s", local_path.c_str()); fclose(f); return false; }
            // chunk MAC: CBC over the plaintext, IV = nonce || nonce, last block zero padded
            size_t padded = ((size_t)len + 15) / 16 * 16;
            scratch.assign(padded, 0);
            std::vector<uint8_t> pp(plain);
            pp.resize(padded, 0);
            uint8_t iv[16];
            memcpy(iv, us.nonce.data(), 8); memcpy(iv + 8, us.nonce.data(), 8);
            mbedtls_aes_crypt_cbc(&key.enc, MBEDTLS_AES_ENCRYPT, padded, iv, pp.data(), scratch.data());
            for (int i = 0; i < 16; i++) mac_try[i] ^= iv[i];
            mbedtls_aes_crypt_ecb(&key.enc, MBEDTLS_AES_ENCRYPT, mac_try, mac_try);
            // encrypt
            size_t old = req_body.size();
            req_body.resize(old + (size_t)len);
            mbedtls_aes_crypt_ctr(&key.enc, (size_t)len, &nc_try, ctr_try, stream_try, plain.data(), req_body.data() + old);
            cur += len;
        }

        HttpRequest rq;
        rq.method = "POST";
        rq.url = strf("%s/%llu", us.url.c_str(), (unsigned long long)req_start);
        rq.body = req_body.data();
        rq.body_len = req_body.size();
        rq.headers.push_back({"Content-Type", "application/octet-stream"});
        rq.timeout_ms = 60000;
        rq.cancel = cancel;
        uint64_t base = req_start;
        if (progress) rq.on_send_progress = [&, base](uint64_t sent, uint64_t) { progress(base + sent, size); };
        HttpResponse rs;
        if (!http_do(rq, rs, err) || rs.status != 200) {
            if (rs.status && rs.status != 200) err = strf("MEGA storage answered HTTP %d", rs.status);
            if (cancel && cancel()) { fclose(f); return false; }
            if (++retries > 5) { fclose(f); return false; }
            logf("MEGA upload: retrying chunk at %llu (%s)", (unsigned long long)req_start, err.c_str());
            net_close_all();
            usleep(1000000u * (unsigned)retries);
            continue;
        }
        std::string body = rs.body.size() < 8 ? trim(rs.body) : rs.body;
        if (!body.empty() && (body[0] == '-' || (body[0] >= '0' && body[0] <= '9')) && body.size() < 8) {
            int code = atoi(body.c_str());
            err = "MEGA storage refused the data: " + error_text(code);
            if (code == -3 && ++retries <= 5) { net_close_all(); usleep(1000000u * (unsigned)retries); continue; }
            fclose(f);
            return false;
        }
        retries = 0;
        // accepted: commit state
        memcpy(mac, mac_try, 16);
        memcpy(ctr, ctr_try, 16); memcpy(stream, stream_try, 16);
        nc_off = nc_try;
        offset = cur;
        if (offset >= size) us.completion = completion = upload_token(rs.body);
        logf("MEGA upload: %llu of %llu bytes accepted", (unsigned long long)offset, (unsigned long long)size);
        us.offset = offset;
        us.file_mac.assign(mac, mac + 16);
        if (state_io) *state_io = us;
        if (checkpoint) checkpoint(us);
        if (progress) progress(offset, size);
    }
    fclose(f);
    if (completion.empty()) { err = "MEGA did not confirm the upload"; return false; }

    // meta MAC and node key
    uint32_t m[4], k[4], n[2];
    for (int i = 0; i < 4; i++) {
        m[i] = (uint32_t)mac[4 * i] << 24 | (uint32_t)mac[4 * i + 1] << 16 | (uint32_t)mac[4 * i + 2] << 8 | mac[4 * i + 3];
        k[i] = (uint32_t)us.key[4 * i] << 24 | (uint32_t)us.key[4 * i + 1] << 16 | (uint32_t)us.key[4 * i + 2] << 8 | us.key[4 * i + 3];
    }
    for (int i = 0; i < 2; i++)
        n[i] = (uint32_t)us.nonce[4 * i] << 24 | (uint32_t)us.nonce[4 * i + 1] << 16 | (uint32_t)us.nonce[4 * i + 2] << 8 | us.nonce[4 * i + 3];
    uint32_t meta0 = m[0] ^ m[1], meta1 = m[2] ^ m[3];
    uint32_t nk[8] = {k[0] ^ n[0], k[1] ^ n[1], k[2] ^ meta0, k[3] ^ meta1, n[0], n[1], meta0, meta1};
    std::vector<uint8_t> nodekey(32);
    for (int i = 0; i < 8; i++) {
        nodekey[4 * i] = (uint8_t)(nk[i] >> 24); nodekey[4 * i + 1] = (uint8_t)(nk[i] >> 16);
        nodekey[4 * i + 2] = (uint8_t)(nk[i] >> 8); nodekey[4 * i + 3] = (uint8_t)nk[i];
    }
    std::vector<uint8_t> enckey = ecb_vec(sess_.master, nodekey, true);

    cJSON* c = cJSON_CreateObject();
    cJSON_AddStringToObject(c, "a", "p");
    cJSON_AddStringToObject(c, "t", parent.c_str());
    cJSON_AddStringToObject(c, "i", b64_of_random(8).c_str());
    cJSON* arr = cJSON_AddArrayToObject(c, "n");
    cJSON* node = cJSON_CreateObject();
    cJSON_AddStringToObject(node, "h", completion.c_str());
    cJSON_AddNumberToObject(node, "t", 0);
    cJSON_AddStringToObject(node, "a", make_attr(name, us.key.data()).c_str());
    cJSON_AddStringToObject(node, "k", b64(enckey).c_str());
    cJSON_AddItemToArray(arr, node);
    std::string cmd = json_print(c);
    cJSON_Delete(c);
    status("Finishing the upload...");
    cJSON* r = nullptr;
    int rc = api(cmd, &r, err);
    if (rc != 0) return false;
    if (result) {
        cJSON* ff = cJSON_GetObjectItem(r, "f");
        cJSON* f0 = cJSON_IsArray(ff) ? cJSON_GetArrayItem(ff, 0) : nullptr;
        cJSON* hh = f0 ? cJSON_GetObjectItem(f0, "h") : nullptr;
        result->handle = cJSON_IsString(hh) ? hh->valuestring : "";
        result->node_key = nodekey;
    }
    cJSON_Delete(r);
    if (state_io) *state_io = MegaUploadState();
    return true;
}

bool Mega::export_link(const std::string& handle, const std::vector<uint8_t>& node_key, std::string& link, std::string& err)
{
    cJSON* c = cJSON_CreateObject();
    cJSON_AddStringToObject(c, "a", "l");
    cJSON_AddStringToObject(c, "n", handle.c_str());
    std::string cmd = json_print(c);
    cJSON_Delete(c);
    cJSON* r = nullptr;
    int rc = api(cmd, &r, err);
    if (rc != 0) return false;
    if (!cJSON_IsString(r)) { err = "MEGA did not return a link"; cJSON_Delete(r); return false; }
    link = std::string("https://mega.nz/file/") + r->valuestring + "#" + b64(node_key);
    cJSON_Delete(r);
    return true;
}

// ---------------------------------------------------------------- looking after the Cloud Drive (the Files screen)

bool Mega::file_matches(const std::string& handle, const std::string& local_path) const
{
    const TreeNode* node = find_node(handle);
    std::vector<uint8_t> key32;
    uint8_t k16[16];
    if (!node || node->t != 0 || !node_key(*node, key32, k16)) return false;
    struct stat st;
    if (stat(local_path.c_str(), &st) != 0 || !S_ISREG(st.st_mode) || (uint64_t)st.st_size != node->s) return false;
    FILE* f = fopen(local_path.c_str(), "rb");
    if (!f) return false;

    // MEGA's checksum: a CBC-MAC per chunk (128K, 256K ... 1M, then 1M each), folded into one, then halved
    AesKey key(k16);
    uint8_t mac[16] = {0};
    std::vector<uint8_t> plain, scratch;
    uint64_t left = node->s, chunk = 0x20000;
    while (left > 0) {
        if (cancel && cancel()) { fclose(f); return false; }
        size_t len = (size_t)std::min<uint64_t>(left, chunk);
        if (chunk < 0x100000) chunk += 0x20000;
        size_t padded = (len + 15) / 16 * 16;
        plain.assign(padded, 0);
        if (fread(plain.data(), 1, len, f) != len) { fclose(f); return false; }
        scratch.resize(padded);
        uint8_t iv[16];
        memcpy(iv, key32.data() + 16, 8);
        memcpy(iv + 8, key32.data() + 16, 8);
        mbedtls_aes_crypt_cbc(&key.enc, MBEDTLS_AES_ENCRYPT, padded, iv, plain.data(), scratch.data());
        for (int i = 0; i < 16; i++) mac[i] ^= iv[i];
        mbedtls_aes_crypt_ecb(&key.enc, MBEDTLS_AES_ENCRYPT, mac, mac);
        left -= len;
    }
    fclose(f);
    return (be32(mac) ^ be32(mac + 4)) == be32(key32.data() + 24) && (be32(mac + 8) ^ be32(mac + 12)) == be32(key32.data() + 28);
}

std::string Mega::parent_of(const std::string& handle) const
{
    const TreeNode* n = find_node(handle);
    return n ? n->p : std::string();
}

bool Mega::is_inside(const std::string& handle, const std::string& folder) const
{
    std::string at = handle;
    for (int depth = 0; depth < 500 && !at.empty(); depth++) {
        if (at == folder) return true;
        at = parent_of(at);
    }
    return false;
}

MegaTotals Mega::totals(const std::string& handle) const
{
    MegaTotals t;
    std::unordered_multimap<std::string, const TreeNode*> children;
    for (const TreeNode& n : tree_)
        if (n.t == 0 || n.t == 1) children.emplace(n.p, &n);
    std::vector<const TreeNode*> todo;
    if (const TreeNode* n = find_node(handle)) todo.push_back(n);
    for (size_t i = 0; i < todo.size() && todo.size() <= tree_.size(); i++) {
        const TreeNode* n = todo[i];
        if (n->t == 0) { t.files++; t.bytes += n->s; continue; }   // what hangs under a file is its older versions
        if (n->t == 1) t.folders++;
        auto range = children.equal_range(n->h);
        for (auto it = range.first; it != range.second; ++it) todo.push_back(it->second);
    }
    return t;
}

std::string Mega::find_child(const std::string& folder, const std::string& name, bool dir) const
{
    for (const TreeNode& n : tree_) {
        if (n.p != folder || n.t != (dir ? 1 : 0)) continue;
        MegaNodeInfo ni;
        if (node_info(n.h, ni) && ni.name == name) return n.h;
    }
    return "";
}

std::vector<std::string> Mega::child_handles(const std::string& folder) const
{
    std::vector<std::string> out;
    for (const TreeNode& n : tree_)
        if (n.p == folder && (n.t == 0 || n.t == 1)) out.push_back(n.h);
    return out;
}

bool Mega::valid_name(const std::string& name, std::string& why)
{
    if (trim(name).empty()) { why = "The name is empty."; return false; }
    if (name == "." || name == "..") { why = "That name is not allowed."; return false; }
    for (unsigned char c : name)
        if (c < 32 || c == '/') { why = "A name cannot contain a slash."; return false; }
    if (name.size() > 250) { why = "That name is too long."; return false; }
    return true;
}

std::string Mega::node_attrs(const TreeNode& n) const
{
    std::vector<uint8_t> key, raw;
    uint8_t k16[16];
    if (!node_key(n, key, k16) || !base64url_decode(n.a, raw) || raw.size() < 16) return "";
    std::vector<uint8_t> pt = cbc_zero(k16, raw, false);
    if (pt.size() < 5 || memcmp(pt.data(), "MEGA", 4) != 0) return "";
    std::string js((const char*)pt.data() + 4, pt.size() - 4);
    size_t end = js.find('\0');
    if (end != std::string::npos) js.resize(end);
    return js;
}

bool Mega::simple_command(cJSON* command, std::string& err)
{
    cJSON_AddStringToObject(command, "i", b64_of_random(8).c_str());
    std::string cmd = json_print(command);
    cJSON_Delete(command);
    cJSON* r = nullptr;
    int rc = api(cmd, &r, err);
    if (r) cJSON_Delete(r);
    return rc == 0;
}

bool Mega::set_attrs(const TreeNode& n, const std::string& json, std::string& err)
{
    std::vector<uint8_t> key;
    uint8_t k16[16];
    if (!node_key(n, key, k16)) { err = "cannot read this item's key"; return false; }
    std::string txt = "MEGA" + json;
    cJSON* c = cJSON_CreateObject();
    cJSON_AddStringToObject(c, "a", "a");
    cJSON_AddStringToObject(c, "n", n.h.c_str());
    cJSON_AddStringToObject(c, "at", b64(cbc_zero(k16, std::vector<uint8_t>(txt.begin(), txt.end()), true)).c_str());
    return simple_command(c, err);
}

bool Mega::make_folder(const std::string& parent, const std::string& name, std::string& handle, std::string& err)
{
    if (!valid_name(name, err)) return false;
    if (parent.empty() || sess_.master.size() != 16) { err = "not signed in"; return false; }
    uint8_t key[16];
    net_random(key, 16);
    std::vector<uint8_t> ek = ecb_vec(sess_.master, std::vector<uint8_t>(key, key + 16), true);
    cJSON* c = cJSON_CreateObject();
    cJSON_AddStringToObject(c, "a", "p");
    cJSON_AddStringToObject(c, "t", parent.c_str());
    cJSON_AddStringToObject(c, "i", b64_of_random(8).c_str());
    cJSON* arr = cJSON_AddArrayToObject(c, "n");
    cJSON* n = cJSON_CreateObject();
    cJSON_AddStringToObject(n, "h", "xxxxxxxx");
    cJSON_AddNumberToObject(n, "t", 1);
    cJSON_AddStringToObject(n, "a", make_attr(name, key).c_str());
    cJSON_AddStringToObject(n, "k", b64(ek).c_str());
    cJSON_AddItemToArray(arr, n);
    std::string cmd = json_print(c);
    cJSON_Delete(c);
    cJSON* r = nullptr;
    if (api(cmd, &r, err) != 0) return false;
    cJSON* f = cJSON_GetObjectItem(r, "f");
    cJSON* f0 = cJSON_IsArray(f) ? cJSON_GetArrayItem(f, 0) : nullptr;
    cJSON* h = f0 ? cJSON_GetObjectItem(f0, "h") : nullptr;
    bool ok = cJSON_IsString(h);
    if (ok) handle = h->valuestring;
    else err = "MEGA did not return the new folder";
    cJSON_Delete(r);
    return ok;
}

bool Mega::rename(const std::string& handle, const std::string& name, std::string& err)
{
    if (!valid_name(name, err)) return false;
    const TreeNode* n = find_node(handle);
    std::string js = n ? node_attrs(*n) : std::string();
    cJSON* o = js.empty() ? nullptr : cJSON_Parse(js.c_str());
    if (!o) { err = "cannot read this item"; return false; }
    // only the name changes: the other attributes (file date, label, favourite) stay as they were
    cJSON* v = cJSON_CreateString(name.c_str());
    if (cJSON_GetObjectItemCaseSensitive(o, "n")) cJSON_ReplaceItemInObjectCaseSensitive(o, "n", v);
    else cJSON_AddItemToObject(o, "n", v);
    std::string out = json_print(o);
    cJSON_Delete(o);
    return set_attrs(*n, out, err);
}

bool Mega::move(const std::string& handle, const std::string& folder, std::string& err)
{
    const TreeNode* n = find_node(handle);
    const TreeNode* to = find_node(folder);
    if (!n || (n->t != 0 && n->t != 1)) { err = "it is not there any more"; return false; }
    if (!to || (to->t != 1 && to->t != 2 && to->t != 4)) { err = "that folder is not there any more"; return false; }
    if (is_inside(folder, handle)) { err = "a folder cannot go inside itself"; return false; }
    if (n->p == folder) return true;
    cJSON* c = cJSON_CreateObject();
    cJSON_AddStringToObject(c, "a", "m");
    cJSON_AddStringToObject(c, "n", handle.c_str());
    cJSON_AddStringToObject(c, "t", folder.c_str());
    return simple_command(c, err);
}

bool Mega::copy(const std::string& handle, const std::string& folder, std::string& err)
{
    const TreeNode* n = find_node(handle);
    const TreeNode* to = find_node(folder);
    if (!n || (n->t != 0 && n->t != 1)) { err = "it is not there any more"; return false; }
    if (!to || (to->t != 1 && to->t != 2)) { err = "that folder is not there any more"; return false; }
    if (is_inside(folder, handle)) { err = "a folder cannot be copied into itself"; return false; }

    // the item and, for a folder, everything in it (parents first)
    std::unordered_multimap<std::string, const TreeNode*> children;
    for (const TreeNode& x : tree_)
        if (x.t == 0 || x.t == 1) children.emplace(x.p, &x);
    std::vector<const TreeNode*> all{n};
    for (size_t i = 0; i < all.size() && all.size() <= tree_.size(); i++) {
        if (all[i]->t != 1) continue;
        auto range = children.equal_range(all[i]->h);
        for (auto it = range.first; it != range.second; ++it) all.push_back(it->second);
    }
    cJSON* c = cJSON_CreateObject();
    cJSON_AddStringToObject(c, "a", "p");
    cJSON_AddStringToObject(c, "t", folder.c_str());
    cJSON_AddNumberToObject(c, "sm", 1);
    cJSON_AddNumberToObject(c, "v", 3);
    cJSON_AddStringToObject(c, "i", b64_of_random(8).c_str());
    cJSON* arr = cJSON_AddArrayToObject(c, "n");
    for (size_t i = 0; i < all.size(); i++) {
        std::vector<uint8_t> key;
        uint8_t k16[16];
        if (!node_key(*all[i], key, k16)) { err = "something inside cannot be read, so nothing was copied"; cJSON_Delete(c); return false; }
        cJSON* o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "h", all[i]->h.c_str());                // the node the data is taken from
        if (i > 0) cJSON_AddStringToObject(o, "p", all[i]->p.c_str());     // where it sits inside the copy
        cJSON_AddNumberToObject(o, "t", all[i]->t);
        cJSON_AddStringToObject(o, "a", all[i]->a.c_str());
        cJSON_AddStringToObject(o, "k", b64(ecb_vec(sess_.master, key, true)).c_str());
        cJSON_AddItemToArray(arr, o);
    }
    std::string cmd = json_print(c);
    cJSON_Delete(c);
    cJSON* r = nullptr;
    int rc = api(cmd, &r, err);
    if (r) cJSON_Delete(r);
    return rc == 0;
}

bool Mega::move_to_bin(const std::string& handle, std::string& err)
{
    const TreeNode* n = find_node(handle);
    if (!n || (n->t != 0 && n->t != 1)) { err = "it is not there any more"; return false; }
    if (tree_bin_.empty()) { err = "MEGA returned no Rubbish Bin"; return false; }
    if (is_inside(handle, tree_bin_)) return true;
    // MEGA's own apps note where a thing was deleted from ("rr") so that it can be put back; so does this
    std::string js = node_attrs(*n);
    cJSON* o = js.empty() ? nullptr : cJSON_Parse(js.c_str());
    if (o) {
        cJSON_DeleteItemFromObjectCaseSensitive(o, "rr");
        cJSON_AddStringToObject(o, "rr", n->p.c_str());
        std::string e2;
        if (!set_attrs(*n, json_print(o), e2)) logf("MEGA: could not note where the item came from (%s)", e2.c_str());
        cJSON_Delete(o);
    }
    return move(handle, tree_bin_, err);
}

std::string Mega::restore_target(const std::string& handle) const
{
    const TreeNode* n = find_node(handle);
    std::string js = n ? node_attrs(*n) : std::string();
    cJSON* o = js.empty() ? nullptr : cJSON_Parse(js.c_str());
    cJSON* rr = o ? cJSON_GetObjectItemCaseSensitive(o, "rr") : nullptr;
    std::string from = cJSON_IsString(rr) ? rr->valuestring : "";
    cJSON_Delete(o);
    const TreeNode* f = find_node(from);
    if (f && (f->t == 1 || f->t == 2) && is_inside(from, tree_root_)) return from;
    return tree_root_;
}

bool Mega::restore(const std::string& handle, std::string& err)
{
    const TreeNode* n = find_node(handle);
    if (!n || !is_inside(handle, tree_bin_) || handle == tree_bin_) { err = "it is not in the Rubbish Bin"; return false; }
    if (!move(handle, restore_target(handle), err)) return false;
    std::string js = node_attrs(*n);
    cJSON* o = js.empty() ? nullptr : cJSON_Parse(js.c_str());
    if (o && cJSON_GetObjectItemCaseSensitive(o, "rr")) {
        cJSON_DeleteItemFromObjectCaseSensitive(o, "rr");
        std::string e2;
        if (!set_attrs(*n, json_print(o), e2)) logf("MEGA: could not clear the note of where the item came from (%s)", e2.c_str());
    }
    cJSON_Delete(o);
    return true;
}

bool Mega::remove_for_ever(const std::string& handle, std::string& err)
{
    const TreeNode* n = find_node(handle);
    if (!n) { err = "it is not there any more"; return false; }
    // only what is already in the Rubbish Bin: a mistake elsewhere can then never destroy anything
    if (tree_bin_.empty() || handle == tree_bin_ || !is_inside(handle, tree_bin_)) { err = "only things in the Rubbish Bin can be deleted for good"; return false; }
    cJSON* c = cJSON_CreateObject();
    cJSON_AddStringToObject(c, "a", "d");
    cJSON_AddStringToObject(c, "n", handle.c_str());
    return simple_command(c, err);
}
