#include "cloud.h"
#include <map>
#include "net.h"
#include "store.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>
#include <mbedtls/sha256.h>
#include <mbedtls/sha1.h>
#include <mbedtls/md5.h>
#include <algorithm>
#include <memory>

#include "../third_party/cJSON.h"

CloudEndpoints& cloud_endpoints()
{
    static CloudEndpoints e;
    return e;
}

std::string safe_remote_name(const std::string& name)
{
    std::string o;
    for (unsigned char c : name) {
        if (c < 32 || c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') o += '_';
        else o += (char)c;
    }
    while (!o.empty() && (o.back() == ' ' || o.back() == '.')) o.pop_back();
    while (!o.empty() && o[0] == ' ') o.erase(0, 1);
    if (o.empty()) o = "file";
    return o;
}

bool cloud_error_is_transient(const std::string& e)
{
    static const char* words[] = {"timed out", "closed", "reset", "busy", "HTTP 5", "HTTP 429", "HTTP 408", "DNS", "connect", "receive", "send",
                                  "rate limited", "temporarily"};
    for (const char* w : words) if (e.find(w) != std::string::npos) return true;
    return false;
}

bool cloud_error_needs_the_user(const std::string& e)
{
    static const char* words[] = {"session expired", "ign in again", "Not signed in", "account blocked", "account is blocked"};
    for (const char* w : words) if (e.find(w) != std::string::npos) return true;
    return false;
}

bool cloud_error_hits_everything(const std::string& e)
{
    // trouble with a file on the console says nothing about the next one, whatever words its path happens to contain
    static const char* local[] = {"cannot open ", "cannot create ", "cannot write ", "read error", "write error", "cannot stat", "cannot seek"};
    for (const char* w : local) if (e.compare(0, strlen(w), w) == 0) return false;
    if (cloud_error_is_transient(e) || cloud_error_needs_the_user(e)) return true;
    static const char* words[] = {"storage full", "quota", "Quota", "insufficient", "Could not reach", "certificate"};
    for (const char* w : words) if (e.find(w) != std::string::npos) return true;
    return false;
}

std::string safe_local_name(const std::string& name)
{
    std::string o = safe_remote_name(name);   // no slashes, colons, control characters, trailing dots ("." and ".." become "file")
    const size_t kMax = 150;                   // bytes; the console's file system allows 255 and we add " (2)" and ".uplink-part"
    if (o.size() > kMax) {
        size_t dot = o.rfind('.');
        std::string ext = (dot != std::string::npos && o.size() - dot <= 12) ? o.substr(dot) : "";
        size_t keep = kMax - ext.size();
        while (keep > 0 && ((unsigned char)o[keep] & 0xC0) == 0x80) keep--;   // do not cut a UTF-8 character in half
        o = o.substr(0, keep) + ext;
    }
    return o;
}

namespace {

typedef std::vector<std::pair<std::string, std::string>> Headers;

int64_t now_s() { return (int64_t)time(nullptr); }

cJSON* parse_json(const std::string& s) { return s.empty() ? nullptr : cJSON_Parse(s.c_str()); }

std::string jstr(cJSON* o, const char* key)
{
    cJSON* v = o ? cJSON_GetObjectItem(o, key) : nullptr;
    return cJSON_IsString(v) ? v->valuestring : "";
}

double jnum(cJSON* o, const char* key, double dflt = 0)
{
    cJSON* v = o ? cJSON_GetObjectItem(o, key) : nullptr;
    return cJSON_IsNumber(v) ? v->valuedouble : dflt;
}

std::string json_text(cJSON* o)
{
    char* s = cJSON_PrintUnformatted(o);
    std::string r = s ? s : "";
    if (s) cJSON_free(s);
    return r;
}

// One HTTP call with retries on transport trouble. Returns true when a response (any status) came back.
bool call(const std::string& method, const std::string& url, const Headers& hdr, const uint8_t* body, size_t blen, HttpResponse& rs,
          std::string& err, const std::function<bool()>& cancel = nullptr, int tries = 3, int timeout_ms = 60000,
          const std::function<void(uint64_t, uint64_t)>& sendprog = nullptr)
{
    for (int a = 0; a < tries; a++) {
        if (cancel && cancel()) { err = "cancelled"; return false; }
        HttpRequest rq;
        rq.method = method;
        rq.url = url;
        rq.headers = hdr;
        rq.body = body;
        rq.body_len = blen;
        rq.timeout_ms = timeout_ms;
        rq.cancel = cancel;
        rq.on_send_progress = sendprog;
        if (http_do(rq, rs, err)) return true;
        if (err == "cancelled") return false;
        logf("HTTP %s %.80s failed (%s), attempt %d", method.c_str(), url.c_str(), err.c_str(), a + 1);
        net_close_all();
        if (a + 1 < tries) sleep(1u << a);
    }
    return false;
}

bool form_post(const std::string& url, const std::vector<std::pair<std::string, std::string>>& kv, HttpResponse& rs, std::string& err,
               const Headers& extra = Headers())
{
    std::string body = form_encode(kv);
    Headers h = extra;
    h.push_back({"Content-Type", "application/x-www-form-urlencoded"});
    return call("POST", url, h, (const uint8_t*)body.data(), body.size(), rs, err);
}

// Human-readable reason out of an error reply (each service words it differently).
std::string api_error(const HttpResponse& rs)
{
    cJSON* o = parse_json(rs.body);
    std::string m;
    if (o) {
        cJSON* e = cJSON_GetObjectItem(o, "error");
        if (cJSON_IsString(e)) {
            m = e->valuestring;
            std::string d = jstr(o, "error_description");
            if (!d.empty()) m += ": " + d.substr(0, d.find('\r'));
        } else if (cJSON_IsObject(e)) {
            m = jstr(e, "message");
            if (m.empty()) m = jstr(e, "code");
            if (m.empty()) { cJSON* errs = cJSON_GetObjectItem(e, "errors"); if (cJSON_IsArray(errs)) m = jstr(cJSON_GetArrayItem(errs, 0), "message"); }
        }
        if (m.empty()) m = jstr(o, "error_summary");
        cJSON_Delete(o);
    }
    if (m.empty()) m = rs.body.substr(0, 120);
    return strf("HTTP %d%s%s", rs.status, m.empty() ? "" : " - ", m.c_str());
}

bool read_chunk(FILE* f, uint64_t off, size_t n, std::vector<uint8_t>& buf, std::string& err)
{
    buf.resize(n);
    if (fseeko(f, (off_t)off, SEEK_SET) != 0) { err = "cannot seek in the file"; return false; }
    size_t got = fread(buf.data(), 1, n, f);
    if (got != n) { err = "read error (the file changed while uploading?)"; return false; }
    return true;
}

// Escapes non-ASCII for headers like Dropbox-API-Arg.
std::string ascii_json(const std::string& json)
{
    std::string o;
    for (size_t i = 0; i < json.size();) {
        unsigned char c = (unsigned char)json[i];
        if (c < 0x80) { o += (char)c; i++; continue; }
        uint32_t cp = 0;
        int extra = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : 1;
        cp = c & (0x3F >> extra);
        i++;
        for (int k = 0; k < extra && i < json.size(); k++) cp = (cp << 6) | ((unsigned char)json[i++] & 0x3F);
        char b[16];
        if (cp >= 0x10000) {
            cp -= 0x10000;
            snprintf(b, sizeof(b), "\\u%04x\\u%04x", 0xD800 + (cp >> 10), 0xDC00 + (cp & 0x3FF));
        } else snprintf(b, sizeof(b), "\\u%04x", cp);
        o += b;
    }
    return o;
}

// ---------------------------------------------------------------- Receive helpers

bool nap_s(UploadControl& uc, int seconds)
{
    for (int i = 0; i < seconds * 4; i++) {
        if (uc.cancelled()) return false;
        usleep(250000);
    }
    return true;
}

std::string hex_of(const uint8_t* d, size_t n)
{
    static const char* h = "0123456789abcdef";
    std::string o;
    for (size_t i = 0; i < n; i++) { o += h[d[i] >> 4]; o += h[d[i] & 15]; }
    return o;
}

// Checksums the services publish, worked out while the bytes arrive.
struct Hasher {
    virtual ~Hasher() {}
    virtual void update(const uint8_t* d, size_t n) = 0;
    virtual std::string finish() = 0;   // lower-case hex
};

struct Md5Hasher : Hasher {
    mbedtls_md5_context c;
    Md5Hasher() { mbedtls_md5_init(&c); mbedtls_md5_starts(&c); }
    ~Md5Hasher() override { mbedtls_md5_free(&c); }
    void update(const uint8_t* d, size_t n) override { mbedtls_md5_update(&c, d, n); }
    std::string finish() override { uint8_t o[16]; mbedtls_md5_finish(&c, o); return hex_of(o, 16); }
};

struct Sha1Hasher : Hasher {
    mbedtls_sha1_context c;
    Sha1Hasher() { mbedtls_sha1_init(&c); mbedtls_sha1_starts(&c); }
    ~Sha1Hasher() override { mbedtls_sha1_free(&c); }
    void update(const uint8_t* d, size_t n) override { mbedtls_sha1_update(&c, d, n); }
    std::string finish() override { uint8_t o[20]; mbedtls_sha1_finish(&c, o); return hex_of(o, 20); }
};

// Dropbox's content hash: SHA-256 of every 4 MiB block, then SHA-256 of those digests joined together.
struct DropboxHasher : Hasher {
    static const size_t kBlock = 4u << 20;
    mbedtls_sha256_context all, blk;
    size_t in_blk = 0;
    DropboxHasher() { mbedtls_sha256_init(&all); mbedtls_sha256_init(&blk); mbedtls_sha256_starts(&all, 0); mbedtls_sha256_starts(&blk, 0); }
    ~DropboxHasher() override { mbedtls_sha256_free(&all); mbedtls_sha256_free(&blk); }
    void close_block()
    {
        uint8_t d[32];
        mbedtls_sha256_finish(&blk, d);
        mbedtls_sha256_update(&all, d, 32);
        mbedtls_sha256_starts(&blk, 0);
        in_blk = 0;
    }
    void update(const uint8_t* d, size_t n) override
    {
        while (n > 0) {
            size_t take = std::min(n, kBlock - in_blk);
            mbedtls_sha256_update(&blk, d, take);
            in_blk += take; d += take; n -= take;
            if (in_blk == kBlock) close_block();
        }
    }
    std::string finish() override
    {
        if (in_blk > 0) close_block();
        uint8_t o[32];
        mbedtls_sha256_finish(&all, o);
        return hex_of(o, 32);
    }
};

// "md5:<hex>", "sha1:<hex>" or "dbx:<hex>" as CloudEntry::hash has it.
std::unique_ptr<Hasher> make_hasher(const std::string& want)
{
    if (want.compare(0, 4, "md5:") == 0) return std::unique_ptr<Hasher>(new Md5Hasher());
    if (want.compare(0, 5, "sha1:") == 0) return std::unique_ptr<Hasher>(new Sha1Hasher());
    if (want.compare(0, 4, "dbx:") == 0) return std::unique_ptr<Hasher>(new DropboxHasher());
    return nullptr;
}

std::string lower_str(std::string s)
{
    for (auto& c : s) if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
    return s;
}

uint64_t file_size_of(const std::string& path)
{
    struct stat st;
    return stat(path.c_str(), &st) == 0 ? (uint64_t)st.st_size : 0;
}

// Folders first, then files, each by name without regard to case.
void sort_entries(std::vector<CloudEntry>& v)
{
    std::sort(v.begin(), v.end(), [](const CloudEntry& a, const CloudEntry& b) {
        if (a.dir != b.dir) return a.dir;
        return lower_str(a.name) < lower_str(b.name);
    });
}

enum class Fetch { Ok, Failed, Unauthorized };

// Streams one download into `path`. If the file is already there part-way (from a dropped connection) it carries on with a
// Range request. `expected` (0 = not known) is the size the service reported; `want_hash` the checksum it reported, checked
// at the end. On Failed, `err` says why; Unauthorized means the token needs refreshing and the call can be repeated.
Fetch fetch_to_file(const std::string& method, const std::string& url, const Headers& hdr, const std::string& path, uint64_t expected,
                    const std::string& want_hash, UploadControl& uc, std::string& err)
{
    uint64_t have = file_size_of(path);
    std::unique_ptr<Hasher> h = make_hasher(want_hash);
    auto prime = [&](uint64_t n) {   // feed the part already on disk to the checksum
        FILE* in = fopen(path.c_str(), "rb");
        if (!in) return;
        std::vector<uint8_t> b(1 << 20);
        while (n > 0) {
            size_t got = fread(b.data(), 1, (size_t)std::min<uint64_t>(n, b.size()), in);
            if (got == 0) break;
            if (h) h->update(b.data(), got);
            n -= got;
        }
        fclose(in);
    };
    if (have > 0 && expected > 0 && have > expected) { have = 0; unlink(path.c_str()); }
    if (have > 0 && h) prime(have);

    int fails = 0;
    for (;;) {
        if (uc.cancelled()) { err = "cancelled"; return Fetch::Failed; }
        if (expected > 0 && have == expected) break;
        Headers hh = hdr;
        if (have > 0) hh.push_back({"Range", strf("bytes=%llu-", (unsigned long long)have)});
        FILE* f = fopen(path.c_str(), have > 0 ? "ab" : "wb");
        if (!f) { err = strf("cannot write %s: %s", path.c_str(), sys_err(errno)); return Fetch::Failed; }
        HttpRequest rq;
        rq.method = method;
        rq.url = url;
        rq.headers = hh;
        rq.timeout_ms = 60000;
        rq.cancel = uc.cancel;
        rq.max_redirects = 4;
        HttpResponse rs;
        std::string errbody;
        bool started = false, write_failed = false;
        rq.on_body = [&](const uint8_t* d, size_t n) -> bool {
            if (rs.status != 200 && rs.status != 206) {   // an error page, not file data
                if (errbody.size() < 2048) errbody.append((const char*)d, std::min<size_t>(n, 2048 - errbody.size()));
                return true;
            }
            if (!started) {
                started = true;
                if (rs.status == 200 && have > 0) {   // the server ignored the Range: start the file over
                    fclose(f);
                    f = fopen(path.c_str(), "wb");
                    if (!f) { write_failed = true; return false; }
                    have = 0;
                    h = make_hasher(want_hash);
                }
            }
            if (fwrite(d, 1, n, f) != n) { write_failed = true; return false; }
            if (h) h->update(d, n);
            have += n;
            if (uc.progress) uc.progress(have, expected);
            return true;
        };
        bool ok = http_do(rq, rs, err);
        if (f) { if (fclose(f) != 0) write_failed = true; }
        if (write_failed) { err = "write error (the disk is full, or the drive cannot hold a file this big)"; return Fetch::Failed; }
        if (uc.cancelled()) { err = "cancelled"; return Fetch::Failed; }
        if (ok && (rs.status == 200 || rs.status == 206)) {
            if (expected == 0 || have == expected) break;
            err = "the connection ended before the whole file had arrived";
        } else if (ok) {
            if (rs.status == 401) return Fetch::Unauthorized;
            if (rs.status == 416 && expected > 0 && have == expected) break;
            HttpResponse er;
            er.status = rs.status;
            er.body = errbody;
            err = api_error(er);
            bool again = rs.status >= 500 || rs.status == 429 || rs.status == 408;
            if (!again) return Fetch::Failed;
        }
        // dropped connection or a busy server: wait a little and carry on from where the file ends
        if (++fails > 6) return Fetch::Failed;
        logf("download: retry %d at %llu (%s)", fails, (unsigned long long)have, err.c_str());
        net_close_all();
        if (!nap_s(uc, 2 * fails)) { err = "cancelled"; return Fetch::Failed; }
    }
    if (h && !want_hash.empty()) {
        size_t colon = want_hash.find(':');
        std::string got = h->finish(), want = lower_str(want_hash.substr(colon + 1));
        if (got != want) {
            unlink(path.c_str());
            err = "the file did not match the checksum the service reported (damaged on the way); try again";
            return Fetch::Failed;
        }
    }
    if (uc.progress) uc.progress(have, have);
    return Fetch::Ok;
}

// ---------------------------------------------------------------- shared OAuth plumbing

class OAuthProvider : public Provider {
public:
    bool signed_in() const override { return !store_get(key("refresh")).empty(); }
    std::string account() const override
    {
        std::string a = store_get(key("account"));
        return a.empty() ? "connected" : a;
    }
    void sign_out() override
    {
        store_remove_prefix(std::string(id()) + ".");
        access_.clear();
        exp_ = 0;
    }

protected:
    std::string key(const char* k) const { return std::string(id()) + "." + k; }
    std::string access_;
    int64_t exp_ = 0;

    virtual bool refresh(std::string& err) = 0;
    bool token(std::string& err)
    {
        if (!access_.empty() && now_s() < exp_ - 60) return true;
        return refresh(err);
    }
    void keep_tokens(cJSON* o, int64_t default_ttl = 3600)
    {
        std::string a = jstr(o, "access_token");
        if (!a.empty()) {
            access_ = a;
            exp_ = now_s() + (int64_t)jnum(o, "expires_in", (double)default_ttl);
        }
        std::string r = jstr(o, "refresh_token");
        if (!r.empty()) store_set(key("refresh"), r);
    }
    Headers bearer() const { return Headers{{"Authorization", "Bearer " + access_}}; }
    // One API call with the bearer token; a 401 gets one refresh and a second try.
    bool authed(const std::string& method, const std::string& url, const Headers& extra, const uint8_t* body, size_t n, HttpResponse& rs,
                std::string& err, UploadControl& uc)
    {
        for (int a = 0; a < 2; a++) {
            if (!token(err)) return false;
            Headers h = bearer();
            h.insert(h.end(), extra.begin(), extra.end());
            if (!call(method, url, h, body, n, rs, err, uc.cancel)) return false;
            if (rs.status == 401) { access_.clear(); continue; }
            return true;
        }
        return true;   // rs holds the second 401
    }
    // One download with the bearer token. A 401 (token ran out during a long download) refreshes the token and carries on from
    // the bytes already on disk; three refusals in a row mean the service really does not want us to read this.
    bool fetch_authed(const std::string& method, const std::string& url, const Headers& extra, const CloudEntry& e, const std::string& path,
                      UploadControl& uc, std::string& err)
    {
        int refused = 0;
        uint64_t seen = 0;
        for (;;) {
            if (!token(err)) return false;
            Headers h = bearer();
            h.insert(h.end(), extra.begin(), extra.end());
            Fetch r = fetch_to_file(method, url, h, path, e.size, e.hash, uc, err);
            if (r == Fetch::Ok) return true;
            if (r == Fetch::Failed) return false;
            uint64_t now = file_size_of(path);
            if (now > seen) { seen = now; refused = 0; }
            if (++refused > 2) { err = std::string(title()) + " refused to give out this file. Sign out and in again on the Accounts screen."; return false; }
            access_.clear();
        }
    }
    // Sleep that wakes for cancel.
    static bool nap(UploadControl& uc, int seconds)
    {
        for (int i = 0; i < seconds * 4; i++) {
            if (uc.cancelled()) return false;
            usleep(250000);
        }
        return true;
    }
    // Device-flow polling state
    std::string device_code_;
    int interval_ = 5;
    int64_t device_expires_ = 0;
};

// ---------------------------------------------------------------- Google Drive

class GoogleDrive : public OAuthProvider {
public:
    const char* id() const override { return "gdrive"; }
    std::string title() const override { return "Google Drive"; }
    SignInKind kind() const override { return SignInKind::DeviceCode; }
    std::string destination() const override { return "Drive folder \"PS4 Uplink\""; }
    std::vector<std::pair<std::string, std::string>> setup_keys() const override
    {
        return {{"google.client_id", "Google client ID"}, {"google.client_secret", "Google client secret"}};
    }
    bool configured(std::string& why) const override
    {
        if (client_id("google.client_id").empty() || client_id("google.client_secret").empty()) {
            why = "needs a Google client ID and secret in clients.json (see SETUP.md)";
            return false;
        }
        return true;
    }

    bool begin_device(DevicePrompt& p, std::string& err) override
    {
        HttpResponse rs;
        if (!form_post(cloud_endpoints().google_device, {{"client_id", client_id("google.client_id")}, {"scope", "https://www.googleapis.com/auth/drive.file"}}, rs, err)) return false;
        cJSON* o = parse_json(rs.body);
        if (rs.status != 200 || !o) { err = "Google: " + api_error(rs); if (o) cJSON_Delete(o); return false; }
        device_code_ = jstr(o, "device_code");
        p.code = jstr(o, "user_code");
        p.url = jstr(o, "verification_url");
        if (p.url.empty()) p.url = jstr(o, "verification_uri");
        p.expires_s = (int)jnum(o, "expires_in", 900);
        interval_ = p.interval_s = (int)jnum(o, "interval", 5);
        cJSON_Delete(o);
        if (device_code_.empty() || p.code.empty()) { err = "Google sent no code"; return false; }
        return true;
    }

    Poll poll_device(std::string& err) override
    {
        HttpResponse rs;
        if (!form_post(cloud_endpoints().google_token,
                       {{"client_id", client_id("google.client_id")}, {"client_secret", client_id("google.client_secret")},
                        {"device_code", device_code_}, {"grant_type", "urn:ietf:params:oauth:grant-type:device_code"}}, rs, err))
            return Poll::Pending;   // network blip: keep polling
        cJSON* o = parse_json(rs.body);
        std::string e = jstr(o, "error");
        if (rs.status == 200 && o && !jstr(o, "access_token").empty()) {
            keep_tokens(o);
            cJSON_Delete(o);
            fetch_account();
            return Poll::Done;
        }
        if (o) cJSON_Delete(o);
        if (e == "authorization_pending") return Poll::Pending;
        if (e == "slow_down") return Poll::SlowDown;
        if (e == "access_denied") err = "You declined the request on the phone.";
        else if (e == "expired_token" || e == "invalid_grant") err = "The code expired. Start again.";
        else err = "Google: " + api_error(rs);
        return Poll::Failed;
    }

    bool prepare(UploadControl& uc, std::string& err) override
    {
        if (!token(err)) return false;
        uc.say("Finding the PS4 Uplink folder...");
        return forget_trashed_folder(uc, err) && ensure_folder(err);
    }

    bool upload(const std::string& path, const std::string& name_in, UploadControl& uc, std::string& err) override
    {
        std::string name = name_in;
        FILE* f = fopen(path.c_str(), "rb");
        if (!f) { err = strf("cannot open %s: %s", path.c_str(), sys_err(errno)); return false; }
        struct stat st;
        fstat(fileno(f), &st);
        uint64_t size = (uint64_t)st.st_size;
        bool ok = send(f, size, name, uc, err);
        fclose(f);
        return ok;
    }

    // Receive. The sign-in scope is drive.file (the only Drive scope the device-code sign-in allows), so only files that
    // Uplink itself put into "PS4 Uplink" are visible here.
    std::string receive_root() const override { return "PS4 Uplink"; }
    bool browse_open(UploadControl& uc, std::string& err) override
    {
        if (!token(err)) return false;
        uc.say("Finding the PS4 Uplink folder...");
        return forget_trashed_folder(uc, err) && ensure_folder(err, false);
    }
    bool list(const std::string& folder_id, std::vector<CloudEntry>& out, UploadControl& uc, std::string& err) override
    {
        out.clear();
        std::string parent = folder_id.empty() ? store_get(key("folder")) : folder_id;
        if (parent.empty()) return true;   // nothing has been sent to Drive from this console yet
        if (parent.find_first_of("'\\") != std::string::npos) { err = "bad folder id"; return false; }
        std::string q = "'" + parent + "' in parents and trashed=false";
        std::string page;
        for (int guard = 0; guard < 200; guard++) {
            std::string url = cloud_endpoints().google_api + "/drive/v3/files?pageSize=500&fields=" +
                              url_encode("nextPageToken,files(id,name,mimeType,size,md5Checksum)") + "&q=" + url_encode(q);
            if (!page.empty()) url += "&pageToken=" + url_encode(page);
            HttpResponse rs;
            if (!authed("GET", url, Headers(), nullptr, 0, rs, err, uc)) return false;
            if (rs.status == 404) return true;   // folder gone
            if (rs.status != 200) { err = "Google Drive: " + api_error(rs); return false; }
            cJSON* o = parse_json(rs.body);
            cJSON* files = o ? cJSON_GetObjectItem(o, "files") : nullptr;
            for (cJSON* f = cJSON_IsArray(files) ? files->child : nullptr; f; f = f->next) {
                std::string mime = jstr(f, "mimeType");
                CloudEntry e;
                e.id = jstr(f, "id");
                e.name = jstr(f, "name");
                if (e.id.empty()) continue;
                if (e.name.empty()) e.name = "unnamed";
                if (mime == "application/vnd.google-apps.folder") e.dir = true;
                else if (mime.compare(0, 28, "application/vnd.google-apps.") == 0) continue;   // Docs, Sheets, shortcuts: no file to copy
                else {
                    e.size = (uint64_t)strtoull(jstr(f, "size").c_str(), nullptr, 10);
                    std::string md5 = jstr(f, "md5Checksum");
                    if (!md5.empty()) e.hash = "md5:" + md5;
                }
                out.push_back(e);
            }
            page = jstr(o, "nextPageToken");
            if (o) cJSON_Delete(o);
            if (page.empty()) break;
            if (uc.cancelled()) { err = "cancelled"; return false; }
        }
        sort_entries(out);
        return true;
    }
    bool download(const CloudEntry& e, const std::string& path, UploadControl& uc, std::string& err) override
    {
        return fetch_authed("GET", cloud_endpoints().google_api + "/drive/v3/files/" + url_encode(e.id) + "?alt=media", Headers(), e, path, uc, err);
    }

protected:
    bool refresh(std::string& err) override
    {
        std::string rt = store_get(key("refresh"));
        if (rt.empty()) { err = "Not signed in to Google Drive."; return false; }
        HttpResponse rs;
        if (!form_post(cloud_endpoints().google_token, {{"client_id", client_id("google.client_id")}, {"client_secret", client_id("google.client_secret")},
                                                         {"refresh_token", rt}, {"grant_type", "refresh_token"}}, rs, err)) return false;
        cJSON* o = parse_json(rs.body);
        if (rs.status != 200 || !o || jstr(o, "access_token").empty()) {
            bool revoked = jstr(o, "error") == "invalid_grant";
            err = revoked ? "Google sign-in expired or was revoked. Sign in again." : "Google: " + api_error(rs);
            if (revoked) sign_out();
            if (o) cJSON_Delete(o);
            return false;
        }
        keep_tokens(o);
        cJSON_Delete(o);
        return true;
    }

private:
    void fetch_account()
    {
        HttpResponse rs;
        std::string err;
        if (!call("GET", cloud_endpoints().google_api + "/drive/v3/about?fields=user(emailAddress)", bearer(), nullptr, 0, rs, err, nullptr, 1)) return;
        cJSON* o = parse_json(rs.body);
        cJSON* u = o ? cJSON_GetObjectItem(o, "user") : nullptr;
        std::string mail = jstr(u, "emailAddress");
        if (!mail.empty()) store_set(key("account"), mail);
        if (o) cJSON_Delete(o);
    }

    // The user can bin or delete the folder at any time, and Drive accepts uploads into a binned folder: they would land in
    // the trash and be emptied with it. So the remembered id is checked before each batch.
    bool forget_trashed_folder(UploadControl& uc, std::string& err)
    {
        std::string cached = store_get(key("folder"));
        if (cached.empty()) return true;
        HttpResponse rs;
        if (!authed("GET", cloud_endpoints().google_api + "/drive/v3/files/" + url_encode(cached) + "?fields=trashed", Headers(), nullptr, 0, rs, err, uc)) return false;
        if (rs.status == 200) {
            cJSON* o = parse_json(rs.body);
            bool binned = cJSON_IsTrue(o ? cJSON_GetObjectItem(o, "trashed") : nullptr);
            if (o) cJSON_Delete(o);
            if (binned) store_set(key("folder"), "");
            return true;
        }
        if (rs.status == 404) { store_set(key("folder"), ""); return true; }
        err = "Google Drive: " + api_error(rs);
        return false;
    }

    // Finds the "PS4 Uplink" folder and remembers its id. With create = false it does not make the folder when it is missing
    // (browsing must not leave anything behind); the stored id then stays empty.
    bool ensure_folder(std::string& err, bool create = true)
    {
        std::string cached = store_get(key("folder"));
        if (!cached.empty()) return true;
        std::string q = "name='PS4 Uplink' and mimeType='application/vnd.google-apps.folder' and trashed=false";
        HttpResponse rs;
        if (!call("GET", cloud_endpoints().google_api + "/drive/v3/files?pageSize=1&fields=files(id)&q=" + url_encode(q), bearer(), nullptr, 0, rs, err)) return false;
        if (rs.status != 200) { err = "Google Drive: " + api_error(rs); return false; }
        cJSON* o = parse_json(rs.body);
        cJSON* files = o ? cJSON_GetObjectItem(o, "files") : nullptr;
        std::string fid = cJSON_IsArray(files) && cJSON_GetArraySize(files) > 0 ? jstr(cJSON_GetArrayItem(files, 0), "id") : "";
        if (o) cJSON_Delete(o);
        if (fid.empty() && !create) return true;
        if (fid.empty()) {
            std::string body = "{\"name\":\"PS4 Uplink\",\"mimeType\":\"application/vnd.google-apps.folder\"}";
            Headers h = bearer();
            h.push_back({"Content-Type", "application/json; charset=UTF-8"});
            if (!call("POST", cloud_endpoints().google_api + "/drive/v3/files?fields=id", h, (const uint8_t*)body.data(), body.size(), rs, err)) return false;
            if (rs.status != 200) { err = "Google Drive: " + api_error(rs); return false; }
            o = parse_json(rs.body);
            fid = jstr(o, "id");
            if (o) cJSON_Delete(o);
        }
        if (fid.empty()) { err = "Google Drive did not return a folder"; return false; }
        store_set(key("folder"), fid);
        return true;
    }

    // Starts a resumable session; returns its URL.
    bool start_session(uint64_t size, const std::string& name, std::string& url, std::string& err)
    {
        for (int attempt = 0; attempt < 3; attempt++) {
            cJSON* o = cJSON_CreateObject();
            cJSON_AddStringToObject(o, "name", name.c_str());
            cJSON* parents = cJSON_AddArrayToObject(o, "parents");
            cJSON_AddItemToArray(parents, cJSON_CreateString(store_get(key("folder")).c_str()));
            std::string body = json_text(o);
            cJSON_Delete(o);
            Headers h = bearer();
            h.push_back({"Content-Type", "application/json; charset=UTF-8"});
            h.push_back({"X-Upload-Content-Type", "application/octet-stream"});
            h.push_back({"X-Upload-Content-Length", strf("%llu", (unsigned long long)size)});
            HttpResponse rs;
            if (!call("POST", cloud_endpoints().google_api + "/upload/drive/v3/files?uploadType=resumable&fields=id", h, (const uint8_t*)body.data(), body.size(), rs, err)) return false;
            if (rs.status == 200 && !rs.header("location").empty()) { url = rs.header("location"); return true; }
            if (rs.status == 401) { access_.clear(); if (!token(err)) return false; continue; }
            if (rs.status == 404) { store_set(key("folder"), ""); if (!ensure_folder(err)) return false; continue; }   // folder was deleted
            err = "Google Drive: " + api_error(rs);
            return false;
        }
        err = "Google Drive refused the upload";
        return false;
    }

    bool send(FILE* f, uint64_t size, const std::string& name, UploadControl& uc, std::string& err)
    {
        if (size == 0) {
            // empty file: metadata only
            cJSON* o = cJSON_CreateObject();
            cJSON_AddStringToObject(o, "name", name.c_str());
            cJSON* parents = cJSON_AddArrayToObject(o, "parents");
            cJSON_AddItemToArray(parents, cJSON_CreateString(store_get(key("folder")).c_str()));
            std::string body = json_text(o);
            cJSON_Delete(o);
            HttpResponse rs;
            for (int attempt = 0; attempt < 2; attempt++) {   // the token may have run out during a long batch
                if (!token(err)) return false;
                Headers h = bearer();
                h.push_back({"Content-Type", "application/json; charset=UTF-8"});
                if (!call("POST", cloud_endpoints().google_api + "/drive/v3/files?fields=id", h, (const uint8_t*)body.data(), body.size(), rs, err, uc.cancel)) return false;
                if (rs.status == 401) { access_.clear(); continue; }
                break;
            }
            if (rs.status != 200) { err = "Google Drive: " + api_error(rs); return false; }
            if (uc.progress) uc.progress(0, 0);
            return true;
        }
        std::string session;
        if (!start_session(size, name, session, err)) return false;
        const uint64_t kChunk = 8u << 20;   // multiple of 256 KiB, as the API requires
        uint64_t off = 0;
        int fails = 0, stalls = 0;
        std::vector<uint8_t> buf;
        while (off < size) {
            if (uc.cancelled()) { err = "cancelled"; return false; }
            if (access_.empty() || now_s() >= exp_ - 60) { if (!token(err)) return false; }
            uint64_t n = size - off < kChunk ? size - off : kChunk;
            if (!read_chunk(f, off, (size_t)n, buf, err)) return false;
            Headers h = {{"Content-Type", "application/octet-stream"},
                         {"Content-Range", strf("bytes %llu-%llu/%llu", (unsigned long long)off, (unsigned long long)(off + n - 1), (unsigned long long)size)}};
            HttpResponse rs;
            uint64_t base = off;
            bool got = call("PUT", session, h, buf.data(), buf.size(), rs, err, uc.cancel, 1, 120000,
                            [&](uint64_t sent, uint64_t) { if (uc.progress) uc.progress(base + sent, size); });
            if (got && (rs.status == 200 || rs.status == 201)) { off = size; break; }
            if (got && rs.status == 308) {
                uint64_t before = off;
                off = parse_range_end(rs.header("range"));
                fails = 0;
                if (uc.progress) uc.progress(off, size);
                if (off <= before) {   // the server took nothing new: do not spin on it for ever
                    if (++stalls > 8) { err = "Google Drive is not taking the data"; return false; }
                    if (!nap(uc, 1)) { err = "cancelled"; return false; }
                } else stalls = 0;
                continue;
            }
            if (err == "cancelled") return false;
            // anything else: ask the server how far it got, then carry on
            if (got && rs.status >= 400 && rs.status < 500 && rs.status != 404 && rs.status != 408 && rs.status != 429) { err = "Google Drive: " + api_error(rs); return false; }
            if (got && (rs.status == 404 || rs.status == 410)) { err = "The upload session expired."; return false; }
            if (++fails > 6) { if (!got) {} else err = "Google Drive: " + api_error(rs); return false; }
            logf("Drive upload: retry %d at %llu", fails, (unsigned long long)off);
            if (!nap(uc, 2 * fails)) { err = "cancelled"; return false; }
            net_close_all();
            HttpResponse st;
            Headers sh = {{"Content-Range", strf("bytes */%llu", (unsigned long long)size)}};
            std::string e2;
            if (call("PUT", session, sh, nullptr, 0, st, e2, uc.cancel, 1, 30000)) {
                if (st.status == 200 || st.status == 201) { off = size; break; }
                if (st.status == 308) off = parse_range_end(st.header("range"));
            }
        }
        if (uc.progress) uc.progress(size, size);
        return true;
    }

    static uint64_t parse_range_end(const std::string& r)
    {
        // "bytes=0-524287" -> next offset 524288; no header -> nothing received
        size_t dash = r.find('-');
        if (dash == std::string::npos) return 0;
        return strtoull(r.c_str() + dash + 1, nullptr, 10) + 1;
    }
};

// ---------------------------------------------------------------- OneDrive

class OneDrive : public OAuthProvider {
public:
    const char* id() const override { return "onedrive"; }
    std::string title() const override { return "OneDrive"; }
    SignInKind kind() const override { return SignInKind::DeviceCode; }
    std::string destination() const override { return "OneDrive app folder (under Apps)"; }
    std::vector<std::pair<std::string, std::string>> setup_keys() const override { return {{"microsoft.client_id", "Microsoft application (client) ID"}}; }
    bool configured(std::string& why) const override
    {
        if (client_id("microsoft.client_id").empty()) { why = "needs a Microsoft app ID in clients.json (see SETUP.md)"; return false; }
        return true;
    }

    bool begin_device(DevicePrompt& p, std::string& err) override
    {
        HttpResponse rs;
        if (!form_post(cloud_endpoints().ms_oauth + "/devicecode", {{"client_id", client_id("microsoft.client_id")}, {"scope", scope()}}, rs, err)) return false;
        cJSON* o = parse_json(rs.body);
        if (rs.status != 200 || !o) { err = "Microsoft: " + api_error(rs); if (o) cJSON_Delete(o); return false; }
        device_code_ = jstr(o, "device_code");
        p.code = jstr(o, "user_code");
        p.url = jstr(o, "verification_uri");
        p.expires_s = (int)jnum(o, "expires_in", 900);
        interval_ = p.interval_s = (int)jnum(o, "interval", 5);
        cJSON_Delete(o);
        if (device_code_.empty() || p.code.empty()) { err = "Microsoft sent no code"; return false; }
        return true;
    }

    Poll poll_device(std::string& err) override
    {
        HttpResponse rs;
        if (!form_post(cloud_endpoints().ms_oauth + "/token",
                       {{"client_id", client_id("microsoft.client_id")}, {"device_code", device_code_},
                        {"grant_type", "urn:ietf:params:oauth:grant-type:device_code"}}, rs, err))
            return Poll::Pending;
        cJSON* o = parse_json(rs.body);
        std::string e = jstr(o, "error");
        if (rs.status == 200 && o && !jstr(o, "access_token").empty()) {
            keep_tokens(o);
            cJSON_Delete(o);
            fetch_account();
            return Poll::Done;
        }
        if (o) cJSON_Delete(o);
        if (e == "authorization_pending") return Poll::Pending;
        if (e == "slow_down") return Poll::SlowDown;
        if (e == "authorization_declined") err = "You declined the request on the phone.";
        else if (e == "expired_token" || e == "bad_verification_code") err = "The code expired. Start again.";
        else err = "Microsoft: " + api_error(rs);
        return Poll::Failed;
    }

    bool prepare(UploadControl&, std::string& err) override { return token(err); }

    bool upload(const std::string& path, const std::string& name_in, UploadControl& uc, std::string& err) override
    {
        std::string name = safe_remote_name(name_in);
        FILE* f = fopen(path.c_str(), "rb");
        if (!f) { err = strf("cannot open %s: %s", path.c_str(), sys_err(errno)); return false; }
        struct stat st;
        fstat(fileno(f), &st);
        bool ok = send(f, (uint64_t)st.st_size, name, uc, err);
        fclose(f);
        return ok;
    }

    // Receive: the app folder (Apps/Uplink in OneDrive), which is all the sign-in's Files.ReadWrite.AppFolder permission covers.
    std::string receive_root() const override { return "Apps / Uplink"; }
    bool browse_open(UploadControl&, std::string& err) override { return token(err); }
    bool list(const std::string& folder_id, std::vector<CloudEntry>& out, UploadControl& uc, std::string& err) override
    {
        out.clear();
        if (folder_id.find_first_of("/?#&% ") != std::string::npos) { err = "bad folder id"; return false; }
        std::string url = cloud_endpoints().ms_graph +
                          (folder_id.empty() ? std::string("/me/drive/special/approot/children") : "/me/drive/items/" + folder_id + "/children") +
                          "?$select=id,name,size,folder,file&$top=200";
        for (int guard = 0; guard < 500 && !url.empty(); guard++) {   // 500 pages of 200 = 100,000 entries
            HttpResponse rs;
            if (!authed("GET", url, Headers(), nullptr, 0, rs, err, uc)) return false;
            if (rs.status == 404) return true;   // the app folder does not exist until something has been sent
            if (rs.status != 200) { err = "OneDrive: " + api_error(rs); return false; }
            cJSON* o = parse_json(rs.body);
            cJSON* items = o ? cJSON_GetObjectItem(o, "value") : nullptr;
            for (cJSON* f = cJSON_IsArray(items) ? items->child : nullptr; f; f = f->next) {
                CloudEntry e;
                e.id = jstr(f, "id");
                e.name = jstr(f, "name");
                if (e.id.empty()) continue;
                if (e.name.empty()) e.name = "unnamed";
                if (cJSON_GetObjectItem(f, "folder")) e.dir = true;
                else {
                    e.size = (uint64_t)jnum(f, "size");
                    cJSON* file = cJSON_GetObjectItem(f, "file");
                    cJSON* hashes = file ? cJSON_GetObjectItem(file, "hashes") : nullptr;
                    std::string sha1 = jstr(hashes, "sha1Hash");   // personal accounts; work accounts only have quickXorHash
                    if (!sha1.empty()) e.hash = "sha1:" + sha1;
                }
                out.push_back(e);
            }
            url = jstr(o, "@odata.nextLink");
            if (o) cJSON_Delete(o);
            if (uc.cancelled()) { err = "cancelled"; return false; }
        }
        sort_entries(out);
        return true;
    }
    bool download(const CloudEntry& e, const std::string& path, UploadControl& uc, std::string& err) override
    {
        // /content answers with a redirect to a one-hour address; the redirect (and a fresh address on every resume) is handled by
        // the HTTP layer, which also leaves the token off when the host changes.
        return fetch_authed("GET", cloud_endpoints().ms_graph + "/me/drive/items/" + url_encode(e.id) + "/content", Headers(), e, path, uc, err);
    }

protected:
    bool refresh(std::string& err) override
    {
        std::string rt = store_get(key("refresh"));
        if (rt.empty()) { err = "Not signed in to OneDrive."; return false; }
        HttpResponse rs;
        if (!form_post(cloud_endpoints().ms_oauth + "/token", {{"client_id", client_id("microsoft.client_id")}, {"refresh_token", rt},
                                                                {"grant_type", "refresh_token"}, {"scope", scope()}}, rs, err)) return false;
        cJSON* o = parse_json(rs.body);
        if (rs.status != 200 || !o || jstr(o, "access_token").empty()) {
            bool revoked = jstr(o, "error") == "invalid_grant";
            err = revoked ? "OneDrive sign-in expired. Sign in again." : "Microsoft: " + api_error(rs);
            if (revoked) sign_out();
            if (o) cJSON_Delete(o);
            return false;
        }
        keep_tokens(o);
        cJSON_Delete(o);
        return true;
    }

private:
    static const char* scope() { return "Files.ReadWrite.AppFolder offline_access User.Read"; }

    void fetch_account()
    {
        HttpResponse rs;
        std::string err;
        if (!call("GET", cloud_endpoints().ms_graph + "/me?$select=userPrincipalName,displayName", bearer(), nullptr, 0, rs, err, nullptr, 1)) return;
        cJSON* o = parse_json(rs.body);
        std::string who = jstr(o, "userPrincipalName");
        if (who.empty()) who = jstr(o, "displayName");
        if (!who.empty()) store_set(key("account"), who);
        if (o) cJSON_Delete(o);
    }

    bool send(FILE* f, uint64_t size, const std::string& name, UploadControl& uc, std::string& err)
    {
        std::string item = cloud_endpoints().ms_graph + "/me/drive/special/approot:/" + url_encode(name);
        HttpResponse rs;
        if (size == 0) {
            for (int attempt = 0; attempt < 2; attempt++) {   // the token may have run out during a long batch
                if (!token(err)) return false;
                Headers h = bearer();
                h.push_back({"Content-Type", "application/octet-stream"});
                if (!call("PUT", item + ":/content?@microsoft.graph.conflictBehavior=rename", h, nullptr, 0, rs, err, uc.cancel)) return false;
                if (rs.status == 401) { access_.clear(); continue; }
                break;
            }
            if (rs.status != 200 && rs.status != 201) { err = "OneDrive: " + api_error(rs); return false; }
            if (uc.progress) uc.progress(0, 0);
            return true;
        }
        std::string session;
        for (int attempt = 0; attempt < 2 && session.empty(); attempt++) {
            if (!token(err)) return false;
            std::string body = "{\"item\":{\"@microsoft.graph.conflictBehavior\":\"rename\"}}";
            Headers h = bearer();
            h.push_back({"Content-Type", "application/json"});
            if (!call("POST", item + ":/createUploadSession", h, (const uint8_t*)body.data(), body.size(), rs, err, uc.cancel)) return false;
            if (rs.status == 401) { access_.clear(); continue; }
            if (rs.status != 200) { err = "OneDrive: " + api_error(rs); return false; }
            cJSON* o = parse_json(rs.body);
            session = jstr(o, "uploadUrl");
            if (o) cJSON_Delete(o);
        }
        if (session.empty()) { err = "OneDrive gave no upload address"; return false; }

        const uint64_t kUnit = 327680;              // fragments must be multiples of 320 KiB
        const uint64_t kChunk = kUnit * 32;         // 10 MiB
        uint64_t off = 0;
        int fails = 0, stalls = 0;
        std::vector<uint8_t> buf;
        while (off < size) {
            if (uc.cancelled()) { err = "cancelled"; return false; }
            uint64_t n = size - off < kChunk ? size - off : kChunk;
            if (!read_chunk(f, off, (size_t)n, buf, err)) return false;
            Headers h = {{"Content-Range", strf("bytes %llu-%llu/%llu", (unsigned long long)off, (unsigned long long)(off + n - 1), (unsigned long long)size)},
                         {"Content-Type", "application/octet-stream"}};
            uint64_t base = off;
            // note: no Authorization header on the upload URL
            bool got = call("PUT", session, h, buf.data(), buf.size(), rs, err, uc.cancel, 1, 120000,
                            [&](uint64_t sent, uint64_t) { if (uc.progress) uc.progress(base + sent, size); });
            if (got && (rs.status == 200 || rs.status == 201)) { off = size; break; }
            if (got && rs.status == 202) {
                uint64_t before = off;
                off = next_expected(rs.body, off + n);
                fails = 0;
                if (uc.progress) uc.progress(off, size);
                if (off <= before) {   // nothing new was taken: do not spin on it for ever
                    if (++stalls > 8) { err = "OneDrive is not taking the data"; return false; }
                    if (!nap(uc, 1)) { err = "cancelled"; return false; }
                } else stalls = 0;
                continue;
            }
            if (err == "cancelled") return false;
            if (got && rs.status == 416) {   // fragment already there
                uint64_t before = off;
                off = query_offset(session, off, uc);
                if (off <= before && ++stalls > 8) { err = "OneDrive upload is stuck"; return false; }
                continue;
            }
            if (got && (rs.status == 404 || rs.status == 410)) { err = "The upload session expired."; return false; }
            if (got && rs.status >= 400 && rs.status < 500 && rs.status != 408 && rs.status != 429) { err = "OneDrive: " + api_error(rs); return false; }
            if (++fails > 6) { if (got) err = "OneDrive: " + api_error(rs); return false; }
            logf("OneDrive upload: retry %d at %llu", fails, (unsigned long long)off);
            if (!nap(uc, 2 * fails)) { err = "cancelled"; return false; }
            net_close_all();
            off = query_offset(session, off, uc);
        }
        if (uc.progress) uc.progress(size, size);
        return true;
    }

    // "nextExpectedRanges":["26-"] -> 26
    static uint64_t next_expected(const std::string& body, uint64_t dflt)
    {
        cJSON* o = parse_json(body);
        cJSON* r = o ? cJSON_GetObjectItem(o, "nextExpectedRanges") : nullptr;
        uint64_t v = dflt;
        if (cJSON_IsArray(r) && cJSON_GetArraySize(r) > 0) {
            cJSON* first = cJSON_GetArrayItem(r, 0);
            if (cJSON_IsString(first)) v = strtoull(first->valuestring, nullptr, 10);
        }
        if (o) cJSON_Delete(o);
        return v;
    }

    uint64_t query_offset(const std::string& session, uint64_t dflt, UploadControl& uc)
    {
        HttpResponse rs;
        std::string e;
        if (call("GET", session, Headers(), nullptr, 0, rs, e, uc.cancel, 1, 30000) && rs.status == 200) return next_expected(rs.body, dflt);
        return dflt;
    }
};

// ---------------------------------------------------------------- Dropbox

class Dropbox : public OAuthProvider {
public:
    const char* id() const override { return "dropbox"; }
    std::string title() const override { return "Dropbox"; }
    SignInKind kind() const override { return SignInKind::PasteCode; }
    std::string destination() const override { return "Dropbox app folder (under Apps)"; }
    std::vector<std::pair<std::string, std::string>> setup_keys() const override { return {{"dropbox.app_key", "Dropbox app key"}}; }
    bool configured(std::string& why) const override
    {
        if (client_id("dropbox.app_key").empty()) { why = "needs a Dropbox app key in clients.json (see SETUP.md)"; return false; }
        return true;
    }

    // Dropbox has no device flow: the user approves on a phone and types the code the page shows. PKCE, so no secret.
    bool begin_paste(DevicePrompt& p, std::string& err) override
    {
        uint8_t v[48];
        if (!net_random(v, sizeof(v))) { err = "no random numbers"; return false; }
        verifier_ = base64url_encode(v, sizeof(v));
        uint8_t digest[32];
        mbedtls_sha256((const unsigned char*)verifier_.data(), verifier_.size(), digest, 0);
        std::string challenge = base64url_encode(digest, 32);
        p.url = cloud_endpoints().dropbox_authorize + "?" +
                form_encode({{"client_id", client_id("dropbox.app_key")}, {"response_type", "code"}, {"code_challenge", challenge},
                             {"code_challenge_method", "S256"}, {"token_access_type", "offline"}});
        p.expires_s = 600;
        return true;
    }

    bool finish_paste(const std::string& code_in, std::string& err) override
    {
        std::string code = trim(code_in);
        if (code.empty()) { err = "No code typed."; return false; }
        HttpResponse rs;
        if (!form_post(cloud_endpoints().dropbox_api + "/oauth2/token", {{"code", code}, {"grant_type", "authorization_code"}, {"code_verifier", verifier_},
                                                                          {"client_id", client_id("dropbox.app_key")}}, rs, err)) return false;
        cJSON* o = parse_json(rs.body);
        if (rs.status != 200 || !o || jstr(o, "access_token").empty()) {
            err = "Dropbox: " + api_error(rs);
            if (o) cJSON_Delete(o);
            return false;
        }
        keep_tokens(o, 14400);
        if (store_get(key("refresh")).empty()) { err = "Dropbox gave no long-lived sign-in. Check that the app allows offline access."; cJSON_Delete(o); return false; }
        cJSON_Delete(o);
        fetch_account();
        return true;
    }

    bool prepare(UploadControl&, std::string& err) override { return token(err); }

    bool upload(const std::string& path, const std::string& name_in, UploadControl& uc, std::string& err) override
    {
        std::string name = safe_remote_name(name_in);
        FILE* f = fopen(path.c_str(), "rb");
        if (!f) { err = strf("cannot open %s: %s", path.c_str(), sys_err(errno)); return false; }
        struct stat st;
        fstat(fileno(f), &st);
        bool ok = send(f, (uint64_t)st.st_size, name, uc, err);
        fclose(f);
        return ok;
    }

    // Receive: the app folder (Apps/Uplink in Dropbox). Needs the files.metadata.read and files.content.read permissions on the
    // Dropbox app, and a fresh sign-in after they are turned on (see SETUP.md).
    std::string receive_root() const override { return "Apps / Uplink"; }
    bool browse_open(UploadControl&, std::string& err) override { return token(err); }
    bool list(const std::string& folder_id, std::vector<CloudEntry>& out, UploadControl& uc, std::string& err) override
    {
        out.clear();
        cJSON* req = cJSON_CreateObject();
        cJSON_AddStringToObject(req, "path", folder_id.c_str());
        cJSON_AddNumberToObject(req, "limit", 2000);
        std::string body = json_text(req);
        cJSON_Delete(req);
        std::string url = cloud_endpoints().dropbox_api + "/2/files/list_folder";
        for (int guard = 0; guard < 200; guard++) {
            HttpResponse rs;
            Headers h = {{"Content-Type", "application/json"}};
            if (!authed("POST", url, h, (const uint8_t*)body.data(), body.size(), rs, err, uc)) return false;
            if (rs.status == 401 && rs.body.find("missing_scope") != std::string::npos) { err = missing_read_scope(); return false; }
            if (rs.status == 409 && rs.body.find("not_found") != std::string::npos) { out.clear(); return true; }   // nothing sent yet
            if (rs.status != 200) { err = "Dropbox: " + api_error(rs); return false; }
            cJSON* o = parse_json(rs.body);
            cJSON* entries = o ? cJSON_GetObjectItem(o, "entries") : nullptr;
            for (cJSON* f = cJSON_IsArray(entries) ? entries->child : nullptr; f; f = f->next) {
                std::string tag = jstr(f, ".tag");
                if (tag != "file" && tag != "folder") continue;
                CloudEntry e;
                e.id = jstr(f, "id");
                e.name = jstr(f, "name");
                if (e.id.empty()) continue;
                if (e.name.empty()) e.name = "unnamed";
                if (tag == "folder") e.dir = true;
                else {
                    e.size = (uint64_t)jnum(f, "size");
                    std::string ch = jstr(f, "content_hash");
                    if (!ch.empty()) e.hash = "dbx:" + ch;
                }
                out.push_back(e);
            }
            bool more = cJSON_IsTrue(o ? cJSON_GetObjectItem(o, "has_more") : nullptr);
            std::string cursor = jstr(o, "cursor");
            if (o) cJSON_Delete(o);
            if (!more || cursor.empty()) break;
            cJSON* c = cJSON_CreateObject();
            cJSON_AddStringToObject(c, "cursor", cursor.c_str());
            body = json_text(c);
            cJSON_Delete(c);
            url = cloud_endpoints().dropbox_api + "/2/files/list_folder/continue";
            if (uc.cancelled()) { err = "cancelled"; return false; }
        }
        sort_entries(out);
        return true;
    }
    bool download(const CloudEntry& e, const std::string& path, UploadControl& uc, std::string& err) override
    {
        cJSON* a = cJSON_CreateObject();
        cJSON_AddStringToObject(a, "path", e.id.c_str());
        std::string arg = ascii_json(json_text(a));
        cJSON_Delete(a);
        if (fetch_authed("POST", cloud_endpoints().dropbox_content + "/2/files/download", Headers{{"Dropbox-API-Arg", arg}}, e, path, uc, err)) return true;
        if (err.find("refused to give out") != std::string::npos) err = missing_read_scope();
        return false;
    }

protected:
    bool refresh(std::string& err) override
    {
        std::string rt = store_get(key("refresh"));
        if (rt.empty()) { err = "Not signed in to Dropbox."; return false; }
        HttpResponse rs;
        if (!form_post(cloud_endpoints().dropbox_api + "/oauth2/token", {{"grant_type", "refresh_token"}, {"refresh_token", rt}, {"client_id", client_id("dropbox.app_key")}}, rs, err)) return false;
        cJSON* o = parse_json(rs.body);
        if (rs.status != 200 || !o || jstr(o, "access_token").empty()) {
            bool revoked = jstr(o, "error") == "invalid_grant";
            err = revoked ? "Dropbox sign-in expired. Sign in again." : "Dropbox: " + api_error(rs);
            if (revoked) sign_out();
            if (o) cJSON_Delete(o);
            return false;
        }
        keep_tokens(o, 14400);
        cJSON_Delete(o);
        return true;
    }

private:
    std::string verifier_;

    static std::string missing_write_scope()
    {
        return "Dropbox has not allowed uploading yet. Turn on files.content.write for the app, then sign out and in again (SETUP.md).";
    }
    static std::string refusal(const HttpResponse& rs)
    {
        return rs.status == 401 && rs.body.find("missing_scope") != std::string::npos ? missing_write_scope() : "Dropbox: " + api_error(rs);
    }

    static std::string missing_read_scope()
    {
        return "Dropbox has not allowed reading yet. Turn on files.metadata.read and files.content.read for the app, then sign out and in again (SETUP.md).";
    }

    void fetch_account()
    {
        HttpResponse rs;
        std::string err;
        Headers h = bearer();
        if (!call("POST", cloud_endpoints().dropbox_api + "/2/users/get_current_account", h, nullptr, 0, rs, err, nullptr, 1)) return;
        cJSON* o = parse_json(rs.body);
        std::string mail = jstr(o, "email");
        if (!mail.empty()) store_set(key("account"), mail);
        if (o) cJSON_Delete(o);
    }

    Headers content_headers(const std::string& arg_json)
    {
        Headers h = bearer();
        h.push_back({"Content-Type", "application/octet-stream"});
        h.push_back({"Dropbox-API-Arg", ascii_json(arg_json)});
        return h;
    }

    static std::string session_arg(const std::string& sid, uint64_t off, bool close)
    {
        cJSON* o = cJSON_CreateObject();
        cJSON* c = cJSON_AddObjectToObject(o, "cursor");
        cJSON_AddStringToObject(c, "session_id", sid.c_str());
        cJSON_AddNumberToObject(c, "offset", (double)off);
        cJSON_AddBoolToObject(o, "close", close);
        std::string s = json_text(o);
        cJSON_Delete(o);
        return s;
    }

    static std::string commit_arg(const std::string& name)
    {
        cJSON* o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "path", ("/" + name).c_str());
        cJSON_AddStringToObject(o, "mode", "add");
        cJSON_AddBoolToObject(o, "autorename", 1);
        cJSON_AddBoolToObject(o, "mute", 1);
        std::string s = json_text(o);
        cJSON_Delete(o);
        return s;
    }

    // Dropbox says where it really is when an append lands at the wrong offset.
    static bool correct_offset(const HttpResponse& rs, uint64_t& off)
    {
        cJSON* o = parse_json(rs.body);
        cJSON* e = o ? cJSON_GetObjectItem(o, "error") : nullptr;
        cJSON* nested = e ? cJSON_GetObjectItem(e, "lookup_failed") : nullptr;   // how upload_session/finish words it
        if (nested) e = nested;
        cJSON* c = e ? cJSON_GetObjectItem(e, "correct_offset") : nullptr;
        bool ok = cJSON_IsNumber(c);
        if (ok) off = (uint64_t)c->valuedouble;
        if (o) cJSON_Delete(o);
        return ok;
    }

    bool send(FILE* f, uint64_t size, const std::string& name, UploadControl& uc, std::string& err)
    {
        const uint64_t kChunk = 8u << 20;
        std::vector<uint8_t> buf;
        HttpResponse rs;
        if (size <= kChunk) {
            if (!read_chunk(f, 0, (size_t)size, buf, err)) return false;
            for (int attempt = 0; attempt < 2; attempt++) {
                if (!token(err)) return false;
                if (!call("POST", cloud_endpoints().dropbox_content + "/2/files/upload", content_headers(commit_arg(name)), buf.data(), buf.size(), rs, err, uc.cancel, 3, 120000,
                          [&](uint64_t sent, uint64_t) { if (uc.progress) uc.progress(sent, size); })) return false;
                if (rs.status == 401) { access_.clear(); continue; }
                break;
            }
            if (rs.status != 200) { err = refusal(rs); return false; }
            if (uc.progress) uc.progress(size, size);
            return true;
        }
        // big file: upload session
        std::string sid;
        uint64_t off = 0;
        int fails = 0, refused = 0;
        while (true) {
            if (uc.cancelled()) { err = "cancelled"; return false; }
            if (!token(err)) return false;
            uint64_t n = size - off < kChunk ? size - off : kChunk;
            bool last = off + n >= size;
            if (!read_chunk(f, off, (size_t)n, buf, err)) return false;
            uint64_t base = off;
            auto prog = [&](uint64_t sent, uint64_t) { if (uc.progress) uc.progress(base + sent, size); };
            bool got;
            if (sid.empty()) {
                got = call("POST", cloud_endpoints().dropbox_content + "/2/files/upload_session/start", content_headers("{\"close\":false}"), buf.data(), buf.size(), rs, err, uc.cancel, 1, 120000, prog);
                if (got && rs.status == 200) {
                    cJSON* o = parse_json(rs.body);
                    sid = jstr(o, "session_id");
                    if (o) cJSON_Delete(o);
                    if (sid.empty()) { err = "Dropbox gave no session"; return false; }
                    off += n;
                    fails = refused = 0;
                    if (uc.progress) uc.progress(off, size);
                    continue;
                }
            } else if (!last) {
                got = call("POST", cloud_endpoints().dropbox_content + "/2/files/upload_session/append_v2", content_headers(session_arg(sid, off, false)), buf.data(), buf.size(), rs, err, uc.cancel, 1, 120000, prog);
                if (got && rs.status == 200) { off += n; fails = refused = 0; if (uc.progress) uc.progress(off, size); continue; }
            } else {
                cJSON* o = cJSON_CreateObject();
                cJSON* c = cJSON_AddObjectToObject(o, "cursor");
                cJSON_AddStringToObject(c, "session_id", sid.c_str());
                cJSON_AddNumberToObject(c, "offset", (double)off);
                cJSON* cm = cJSON_Parse(commit_arg(name).c_str());
                cJSON_AddItemToObject(o, "commit", cm);
                std::string arg = json_text(o);
                cJSON_Delete(o);
                got = call("POST", cloud_endpoints().dropbox_content + "/2/files/upload_session/finish", content_headers(arg), buf.data(), buf.size(), rs, err, uc.cancel, 1, 120000, prog);
                if (got && rs.status == 200) { if (uc.progress) uc.progress(size, size); return true; }
            }
            if (err == "cancelled") return false;
            if (got && rs.status == 401) {
                // one refusal can be a token that ran out; a second with a new token is the service saying no
                if (++refused > 1 || rs.body.find("missing_scope") != std::string::npos) { err = refusal(rs); return false; }
                access_.clear();
                continue;
            }
            uint64_t fix;
            if (got && rs.status == 409 && correct_offset(rs, fix)) {
                // the server already has more (or less) than we thought
                if (fix > off && fix <= size) { off = fix; continue; }
                if (fix < off) { off = fix; continue; }
            }
            if (got && rs.status >= 400 && rs.status < 500 && rs.status != 429 && rs.status != 408) { err = "Dropbox: " + api_error(rs); return false; }
            if (++fails > 6) { if (got) err = "Dropbox: " + api_error(rs); return false; }
            logf("Dropbox upload: retry %d at %llu", fails, (unsigned long long)off);
            if (!nap(uc, 2 * fails)) { err = "cancelled"; return false; }
            net_close_all();
        }
    }
};

// ---------------------------------------------------------------- MEGA

class MegaProvider : public Provider {
public:
    const char* id() const override { return "mega"; }
    std::string title() const override { return "MEGA"; }
    SignInKind kind() const override { return SignInKind::Password; }
    std::string destination() const override { return "MEGA folder \"" + (dest_.empty() ? std::string("PS4 Uplink") : dest_label_) + "\""; }
    bool configured(std::string&) const override { return true; }   // the optional app key just helps with rate limits
    bool signed_in() const override { return !store_get("mega.sid").empty(); }
    std::string account() const override { return store_get("mega.email", "connected"); }
    void sign_out() override { store_remove_prefix("mega."); }

    MegaLogin password_signin(const std::string& email, const std::string& password, const std::string& mfa, UploadControl& uc, std::string& err) override
    {
        hook(signin_, uc);
        MegaLogin r;
        if (!mfa.empty() && signin_.has_pending_2fa(email)) r = signin_.login_2fa(mfa, err);
        else r = signin_.login(email, password, mfa, err);
        if (r != MegaLogin::Ok) return r;
        const MegaSession& s = signin_.session();
        store_remove_prefix("mega.");
        store_set("mega.email", s.email);
        store_set("mega.sid", s.sid);
        store_set("mega.master", base64url_encode(s.master.data(), s.master.size()));
        return MegaLogin::Ok;
    }

    bool prepare(UploadControl& uc, std::string& err) override
    {
        mega_ = Mega();
        hook(mega_, uc);
        MegaSession s;
        s.email = store_get("mega.email");
        s.sid = store_get("mega.sid");
        base64url_decode(store_get("mega.master"), s.master);
        uc.say("Reconnecting to MEGA...");
        if (!mega_.resume(s, err)) {
            if (mega_.session_lost()) sign_out();
            return false;
        }
        rel_.clear();
        made_.clear();
        names_.clear();
        tree_ready_ = false;
        if (dest_.empty()) {
            if (!find_folder(err)) return false;
            base_ = store_get("mega.folder");
        } else {   // a folder picked on the Files screen: it has to be still there
            if (!need_tree(err)) return false;
            if (!mega_.is_inside(dest_, mega_.root_handle())) { err = "that MEGA folder is not there any more"; return false; }
            base_ = dest_;
        }
        parent_ = base_;
        return true;
    }

    bool keeps_folders() const override { return true; }
    bool enter_folder(const std::string& rel, UploadControl& uc, std::string& err) override
    {
        hook(mega_, uc);
        std::string at = base_, path;
        for (size_t p = 0; p < rel.size();) {
            size_t e = rel.find('/', p);
            if (e == std::string::npos) e = rel.size();
            std::string part = safe_remote_name(rel.substr(p, e - p));
            p = e + 1;
            path += "/" + part;
            auto it = made_.find(path);
            if (it != made_.end()) { at = it->second; continue; }
            if (!need_tree(err)) return false;
            std::string h = mega_.find_child(at, part, true);   // send into a folder of that name that is already there
            if (h.empty() && !mega_.make_folder(at, part, h, err)) return false;
            made_[path] = at = h;
        }
        rel_ = rel;
        parent_ = at;
        return true;
    }
    bool already_there(const std::string& path, const std::string& name, UploadControl& uc) override
    {
        hook(mega_, uc);
        std::string err;
        if (!need_tree(err)) return false;
        auto it = names_.find(parent_);
        if (it == names_.end()) {   // each folder's names are read once per batch
            it = names_.emplace(parent_, std::multimap<std::string, std::string>()).first;
            std::vector<MegaNodeInfo> kids;
            if (mega_.list_children(parent_, kids, err))
                for (const MegaNodeInfo& n : kids) if (!n.dir) it->second.emplace(n.name, n.handle);
        }
        auto range = it->second.equal_range(safe_remote_name(name));
        for (auto i = range.first; i != range.second; ++i) if (mega_.file_matches(i->second, path)) return true;
        return false;
    }

    bool upload(const std::string& path, const std::string& name, UploadControl& uc, std::string& err) override
    {
        hook(mega_, uc);
        bool refound_folder = false, dropped_state = false;
        for (int attempt = 0; attempt < 3; attempt++) {
            // resume an interrupted upload of this same file if we have its state
            MegaUploadState st;
            bool have = store_get("mega.resume.path") == path && MegaUploadState::from_json(store_get("mega.resume.state"), st);
            // A half-sent upload must never trap the app. States written by 1.05 and earlier are not trusted (that version could
            // damage its own memory before saving one), and one that the app has twice failed to come back from is dropped.
            int tries = atoi(store_get("mega.resume.tries").c_str());
            if (have && (store_get("mega.resume.format") != "2" || tries >= 2)) {
                logf("MEGA: not carrying on the earlier upload of this file, starting it again");
                have = false;
                st = MegaUploadState();
            }
            // another file's state must never be left standing under this file's name
            if (!have) store_remove_prefix("mega.resume.");
            else store_set("mega.resume.tries", strf("%d", tries + 1));   // counted before the risk, cleared by any progress
            auto checkpoint = [&](const MegaUploadState& s) {
                store_set("mega.resume.path", path);
                store_set("mega.resume.state", s.to_json());
                store_set("mega.resume.format", "2");
                store_set("mega.resume.tries", "0");
            };
            auto prog = [&](uint64_t d, uint64_t t) { if (uc.progress) uc.progress(d, t); };
            if (mega_.upload_file(path, parent_, safe_remote_name(name), prog, &st, checkpoint, nullptr, err)) {
                store_remove_prefix("mega.resume.");
                return true;
            }
            if (have) store_set("mega.resume.tries", "0");   // it came back with an answer: not a crash
            if (uc.cancelled()) return false;
            // the folder may have been deleted on MEGA: look it up again once
            if (!refound_folder && (err.find("not found") != std::string::npos || err.find("access denied") != std::string::npos)) {
                refound_folder = true;
                store_remove_prefix("mega.resume.");
                // only the usual folder can be made again; a picked folder or a sub-folder that went away is reported
                if (dest_.empty() && rel_.empty()) {
                    if (!find_folder(err)) return false;
                    parent_ = base_ = store_get("mega.folder");
                    continue;
                }
                err = "that MEGA folder is not there any more";
                return false;
            }
            // A saved upload address can go stale. If this was a resume and the failure is not one that will pass by itself
            // (network, clock, a full or signed-out account), forget the saved state and send the file again from the start,
            // once, so one bad address cannot block it for good.
            if (have && !dropped_state && !cloud_error_is_transient(err) && !keeps_upload(err)) {
                dropped_state = true;
                logf("MEGA: the saved upload state did not work (%s), starting the file again", err.c_str());
                store_remove_prefix("mega.resume.");
                continue;
            }
            return false;
        }
        return false;
    }

    // Receive: the whole Cloud Drive. The file tree is read once when the browser opens and answered from memory after that.
    std::string receive_root() const override { return "Cloud Drive"; }
    bool browse_open(UploadControl& uc, std::string& err) override
    {
        Mega fresh;   // recv_ keeps its listing until this one is complete: the Files screen may be showing it
        hook(fresh, uc);
        MegaSession s;
        s.email = store_get("mega.email");
        s.sid = store_get("mega.sid");
        base64url_decode(store_get("mega.master"), s.master);
        uc.say("Reconnecting to MEGA...");
        if (!fresh.resume(s, err)) {
            if (fresh.session_lost()) sign_out();
            return false;
        }
        uc.say("Reading your MEGA files...");
        if (!fresh.load_tree(err)) return false;
        recv_ = std::move(fresh);
        return true;
    }
    bool list(const std::string& folder_id, std::vector<CloudEntry>& out, UploadControl& uc, std::string& err) override
    {
        out.clear();
        hook(recv_, uc);
        std::vector<MegaNodeInfo> nodes;
        if (!recv_.list_children(folder_id, nodes, err)) return false;
        for (const MegaNodeInfo& n : nodes) {
            CloudEntry e;
            e.id = n.handle;
            e.name = n.name.empty() ? "unnamed" : n.name;
            e.dir = n.dir;
            e.size = n.size;
            out.push_back(e);
        }
        return true;
    }
    bool download(const CloudEntry& e, const std::string& path, UploadControl& uc, std::string& err) override
    {
        hook(recv_, uc);
        auto prog = [&](uint64_t d, uint64_t t) { if (uc.progress) uc.progress(d, t); };
        return recv_.download_file(e.id, path, prog, err);
    }
    bool same_as_local(const CloudEntry& e, const std::string& path, UploadControl& uc) override
    {
        hook(recv_, uc);
        return recv_.file_matches(e.id, path);
    }

    Mega& drive() { return recv_; }
    void set_upload_folder(const std::string& handle, const std::string& label) { dest_ = handle; dest_label_ = label; }

private:
    Mega mega_;     // used for uploads
    Mega recv_;     // used for browsing and downloads
    Mega signin_;   // keeps a sign-in that is waiting for a two-factor code
    std::string dest_, dest_label_;   // upload folder picked on the Files screen ("" = PS4 Uplink)
    std::string base_, parent_, rel_; // this batch: the destination, the folder files go into now, and its sub-path
    std::map<std::string, std::string> made_;   // sub-path -> folder handle
    std::map<std::string, std::multimap<std::string, std::string>> names_;   // folder -> file name -> handle
    bool tree_ready_ = false;
    bool need_tree(std::string& err)
    {
        if (!tree_ready_) tree_ready_ = mega_.load_tree(err);
        return tree_ready_;
    }
    // failures that say nothing against the saved upload: what was sent is still good once the cause is gone
    static bool keeps_upload(const std::string& err)
    {
        static const char* words[] = {"Could not reach", "certificate", "storage full", "session expired", "blocked", "cannot open"};
        for (const char* w : words) if (err.find(w) != std::string::npos) return true;
        return false;
    }
    bool find_folder(std::string& err)
    {
        std::string h = store_get("mega.folder");
        if (!mega_.find_or_create_folder("PS4 Uplink", h, err)) return false;
        store_set("mega.folder", h);
        return true;
    }
    void hook(Mega& m, UploadControl& uc)
    {
        m.on_status = uc.status;
        m.cancel = uc.cancel;
        m.app_key = client_id("mega.app_key");
        m.pow_threads = cloud_pow_threads();
    }
};

} // namespace

int& cloud_pow_threads()
{
    static int n = 6;
    return n;
}

std::vector<Provider*>& cloud_providers()
{
    static std::vector<Provider*> v;
    if (v.empty()) {
        v.push_back(new GoogleDrive());
        v.push_back(new Dropbox());
        v.push_back(new OneDrive());
        v.push_back(new MegaProvider());
    }
    return v;
}

Provider* cloud_provider(const std::string& id)
{
    for (Provider* p : cloud_providers()) if (id == p->id()) return p;
    return nullptr;
}

Mega& mega_drive() { return static_cast<MegaProvider*>(cloud_provider("mega"))->drive(); }

void mega_set_upload_folder(const std::string& handle, const std::string& label)
{
    static_cast<MegaProvider*>(cloud_provider("mega"))->set_upload_folder(handle, label);
}

bool Provider::same_as_local(const CloudEntry& e, const std::string& local_path, UploadControl& uc)
{
    std::unique_ptr<Hasher> h = make_hasher(e.hash);
    if (!h) return false;
    struct stat st;
    if (stat(local_path.c_str(), &st) != 0 || (uint64_t)st.st_size != e.size) return false;
    FILE* f = fopen(local_path.c_str(), "rb");
    if (!f) return false;
    std::vector<uint8_t> buf(1 << 16);
    size_t n;
    while ((n = fread(buf.data(), 1, buf.size(), f)) > 0) {
        if (uc.cancelled()) { fclose(f); return false; }
        h->update(buf.data(), n);
    }
    bool ok = !ferror(f);
    fclose(f);
    return ok && lower_str(h->finish()) == lower_str(e.hash.substr(e.hash.find(':') + 1));
}
