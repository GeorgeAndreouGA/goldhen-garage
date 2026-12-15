#include "cloud.h"
#include "net.h"
#include "store.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>
#include <mbedtls/sha256.h>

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
        return ensure_folder(err);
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

    bool ensure_folder(std::string& err)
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
            if (rs.status != 200) { err = "Dropbox: " + api_error(rs); return false; }
            if (uc.progress) uc.progress(size, size);
            return true;
        }
        // big file: upload session
        std::string sid;
        uint64_t off = 0;
        int fails = 0;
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
                    fails = 0;
                    if (uc.progress) uc.progress(off, size);
                    continue;
                }
            } else if (!last) {
                got = call("POST", cloud_endpoints().dropbox_content + "/2/files/upload_session/append_v2", content_headers(session_arg(sid, off, false)), buf.data(), buf.size(), rs, err, uc.cancel, 1, 120000, prog);
                if (got && rs.status == 200) { off += n; fails = 0; if (uc.progress) uc.progress(off, size); continue; }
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
            if (got && rs.status == 401) { access_.clear(); continue; }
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
    std::string destination() const override { return "MEGA folder \"PS4 Uplink\""; }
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
            if (err.find("expired") != std::string::npos) sign_out();
            return false;
        }
        if (store_get("mega.folder").empty()) {
            std::string h;
            if (!mega_.find_or_create_folder("PS4 Uplink", h, err)) return false;
            store_set("mega.folder", h);
        }
        return true;
    }

    bool upload(const std::string& path, const std::string& name, UploadControl& uc, std::string& err) override
    {
        hook(mega_, uc);
        bool refound_folder = false, dropped_state = false;
        for (int attempt = 0; attempt < 3; attempt++) {
            // resume an interrupted upload of this same file if we have its state
            MegaUploadState st;
            bool have = false;
            if (store_get("mega.resume.path") == path) have = MegaUploadState::from_json(store_get("mega.resume.state"), st);
            if (!have) { store_set("mega.resume.path", path); }
            auto checkpoint = [&](const MegaUploadState& s) { store_set("mega.resume.state", s.to_json()); };
            auto prog = [&](uint64_t d, uint64_t t) { if (uc.progress) uc.progress(d, t); };
            if (mega_.upload_file(path, store_get("mega.folder"), safe_remote_name(name), prog, &st, checkpoint, nullptr, err)) {
                store_remove_prefix("mega.resume.");
                return true;
            }
            if (uc.cancelled()) return false;
            // the folder may have been deleted on MEGA: look it up again once
            if (!refound_folder && (err.find("not found") != std::string::npos || err.find("access denied") != std::string::npos)) {
                refound_folder = true;
                store_remove_prefix("mega.resume.");
                store_set("mega.folder", "");
                std::string h;
                if (!mega_.find_or_create_folder("PS4 Uplink", h, err)) return false;
                store_set("mega.folder", h);
                continue;
            }
            // A saved upload address can go stale. If this was a resume and the failure is not just a dropped connection,
            // forget the saved state and send the file again from the start, once, so one bad address cannot block it for good.
            if (have && !dropped_state && !cloud_error_is_transient(err)) {
                dropped_state = true;
                logf("MEGA: the saved upload state did not work (%s), starting the file again", err.c_str());
                store_remove_prefix("mega.resume.");
                continue;
            }
            return false;
        }
        return false;
    }

private:
    Mega mega_;     // used for uploads
    Mega signin_;   // keeps a sign-in that is waiting for a two-factor code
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
