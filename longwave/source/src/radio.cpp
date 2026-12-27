#include "radio.h"
#include "net.h"
#include "platform.h"

#include <algorithm>
#include <stdlib.h>
#include <string.h>
#include "../third_party/cJSON.h"

namespace {

Mutex g_mx;
std::vector<std::string> g_hosts;       // api servers, current first
bool g_hosts_ready = false;

std::string jstr(cJSON* o, const char* k)
{
    cJSON* v = cJSON_GetObjectItemCaseSensitive(o, k);
    return cJSON_IsString(v) && v->valuestring ? v->valuestring : "";
}
int jint(cJSON* o, const char* k)
{
    cJSON* v = cJSON_GetObjectItemCaseSensitive(o, k);
    return cJSON_IsNumber(v) ? (int)v->valuedouble : 0;
}

void load_hosts()
{
    Guard g(g_mx);
    if (g_hosts_ready) return;
    g_hosts_ready = true;
    // The directory is served from several machines; the list is at all.api.radio-browser.info. These are the long-lived ones.
    g_hosts = {"de1.api.radio-browser.info", "de2.api.radio-browser.info", "fi1.api.radio-browser.info", "nl1.api.radio-browser.info"};
    HttpRequest req;
    req.url = "https://all.api.radio-browser.info/json/servers";
    req.timeout_ms = 8000;
    req.relax_on_cert_error = true;
    HttpResponse resp;
    std::string err;
    if (!http_do(req, resp, err) || resp.status != 200) return;
    cJSON* arr = cJSON_Parse(resp.body.c_str());
    if (!arr) return;
    std::vector<std::string> found;
    cJSON* it;
    cJSON_ArrayForEach(it, arr)
    {
        std::string n = jstr(it, "name");
        if (!n.empty() && std::find(found.begin(), found.end(), n) == found.end()) found.push_back(n);
    }
    cJSON_Delete(arr);
    if (found.empty()) return;
    // the listed ones first, in the order the directory gives them (they are rotated by DNS), then our fixed ones
    for (auto& h : g_hosts) if (std::find(found.begin(), found.end(), h) == found.end()) found.push_back(h);
    g_hosts = found;
}

// GET https://<server><path>; tries the servers in turn.
bool api_get(const std::string& path, std::string& body, std::string& err)
{
    std::vector<std::string> hosts;
    std::string scheme = "https://";
#ifndef __PS4__
    // test builds: LONGWAVE_API=http://127.0.0.1:8099 names a stand-in directory (tests/mock_radio.py)
    if (const char* e = getenv("LONGWAVE_API")) { scheme.clear(); hosts.push_back(e); }
#endif
    if (hosts.empty()) {
        load_hosts();
        Guard g(g_mx);
        hosts = g_hosts;
    }
    std::string last = "no server";
    for (size_t i = 0; i < hosts.size() && i < 4; i++) {
        HttpRequest req;
        req.url = scheme + hosts[i] + path;
        req.timeout_ms = 15000;
        req.max_body = 8u << 20;
        req.relax_on_cert_error = true;
        req.headers.push_back({"Accept", "application/json"});
        HttpResponse resp;
        if (http_do(req, resp, last) && resp.status == 200) {
            body.swap(resp.body);
            if (i > 0) { Guard g(g_mx); std::rotate(g_hosts.begin(), g_hosts.begin() + i, g_hosts.end()); }   // keep the one that works
            return true;
        }
        if (resp.status && resp.status != 200) last = strf("%s answered %d", hosts[i].c_str(), resp.status);
    }
    err = last;
    return false;
}

} // namespace

bool station_playable(const Station& s)
{
    if (s.url.empty()) return false;
    std::string c = s.codec;
    for (auto& ch : c) ch = (char)toupper((unsigned char)ch);
    if (c == "OGG" || c == "FLAC" || c == "FLV" || c == "WMA" || c == "MP4" || c.find("H.264") != std::string::npos) return false;
    return true;
}

std::string station_detail(const Station& s)
{
    std::string d;
    if (!s.country.empty()) d = country_name_title(s.country);
    std::string c = s.codec == "UNKNOWN" ? "" : s.codec;
    if (s.hls) c = "HLS";
    if (!c.empty()) d += (d.empty() ? "" : "  ·  ") + c + (s.bitrate > 0 ? strf(" %d", s.bitrate) : "");
    return d;
}

std::string country_name_title(const std::string& c)
{
    if (c == "The United States Of America") return "United States";
    if (c == "The United Kingdom Of Great Britain And Northern Ireland") return "United Kingdom";
    if (c == "The Russian Federation") return "Russia";
    if (c == "The Netherlands") return "Netherlands";
    return c;
}

bool rb_parse_stations(const std::string& json, std::vector<Station>& out)
{
    cJSON* arr = cJSON_Parse(json.c_str());
    if (!arr || !cJSON_IsArray(arr)) { if (arr) cJSON_Delete(arr); return false; }
    cJSON* it;
    cJSON_ArrayForEach(it, arr)
    {
        Station s;
        s.uuid = jstr(it, "stationuuid");
        s.name = trim(jstr(it, "name"));
        s.url = jstr(it, "url_resolved");
        if (s.url.empty()) s.url = jstr(it, "url");
        s.country = jstr(it, "country");
        s.cc = jstr(it, "countrycode");
        s.codec = jstr(it, "codec");
        s.tags = jstr(it, "tags");
        s.language = jstr(it, "language");
        s.bitrate = jint(it, "bitrate");
        s.votes = jint(it, "votes");
        s.hls = jint(it, "hls");
        s.trend = jint(it, "clicktrend");
        if (s.name.empty() || !station_playable(s)) continue;
        out.push_back(std::move(s));
    }
    cJSON_Delete(arr);
    return true;
}

bool rb_stations(const Query& q, std::vector<Station>& out, bool& more, std::string& err)
{
    std::string path = "/json/stations/search?hidebroken=true&limit=" + std::to_string(q.limit) + "&offset=" + std::to_string(q.offset);
    switch (q.kind) {
    case Q_VOTES: path += "&order=votes&reverse=true"; break;
    case Q_TREND: path += "&order=clicktrend&reverse=true"; break;
    case Q_CLICKS: path += "&order=clickcount&reverse=true"; break;
    case Q_COUNTRY: path += "&countrycodeexact=true&countrycode=" + url_encode(q.arg) + "&order=votes&reverse=true"; break;
    case Q_TAG: path += "&tagExact=true&tag=" + url_encode(q.arg) + "&order=votes&reverse=true"; break;
    case Q_SEARCH: path += "&name=" + url_encode(q.arg) + "&order=votes&reverse=true"; break;
    case Q_RANDOM: path += "&order=random"; break;
    }
    std::string body;
    if (!api_get(path, body, err)) return false;
    size_t before = out.size();
    // `more` = the directory still has pages (a full page came back, whatever we dropped from it)
    cJSON* probe = cJSON_Parse(body.c_str());
    int got = probe && cJSON_IsArray(probe) ? cJSON_GetArraySize(probe) : -1;
    if (probe) cJSON_Delete(probe);
    if (got < 0 || !rb_parse_stations(body, out)) { err = "the directory sent something unreadable"; return false; }
    more = got >= q.limit;
    (void)before;
    return true;
}

static bool counts(const std::string& path, const char* name_key, const char* code_key, std::vector<NamedCount>& out, int min_count, std::string& err)
{
    std::string body;
    if (!api_get(path, body, err)) return false;
    cJSON* arr = cJSON_Parse(body.c_str());
    if (!arr || !cJSON_IsArray(arr)) { if (arr) cJSON_Delete(arr); err = "the directory sent something unreadable"; return false; }
    cJSON* it;
    cJSON_ArrayForEach(it, arr)
    {
        NamedCount n;
        n.name = jstr(it, name_key);
        n.code = code_key ? jstr(it, code_key) : n.name;
        n.count = jint(it, "stationcount");
        if (n.name.empty() || n.code.empty() || n.count < min_count) continue;
        out.push_back(n);
    }
    cJSON_Delete(arr);
    return !out.empty();
}

bool rb_countries(std::vector<NamedCount>& out, std::string& err)
{
    if (!counts("/json/countries?order=name&hidebroken=true", "name", "iso_3166_1", out, 1, err)) return false;
    for (auto& c : out) c.name = country_name_title(c.name);
    std::sort(out.begin(), out.end(), [](const NamedCount& a, const NamedCount& b) { return a.name < b.name; });
    return true;
}

bool rb_tags(std::vector<NamedCount>& out, std::string& err)
{
    if (!counts("/json/tags?order=stationcount&reverse=true&hidebroken=true&limit=260", "name", nullptr, out, 25, err)) return false;
    // keep plain words: the directory's tags hold plenty of urls and one-off phrases
    std::vector<NamedCount> clean;
    for (auto& t : out) {
        if (t.name.size() < 2 || t.name.size() > 22) continue;
        // places, languages and filler words are not genres (the Countries page covers places)
        static const char* skip[] = {"music", "radio", "fm", "am", "online", "internet", "web", "stream", "usa", "us", "uk", "united states", "united kingdom",
                                     "europe", "america", "asia", "africa", "south-america", "north-america", "western-europe", "eastern-europe", "latin america",
                                     "english", "spanish", "german", "french", "italian", "portuguese", "russian", "top 40"};
        bool skipped = false;
        for (const char* k : skip) if (t.name == k) skipped = true;
        if (skipped) continue;
        bool ok = true;
        for (unsigned char ch : t.name) if (ch >= 0x80 ? false : !(isalnum(ch) || ch == ' ' || ch == '-' || ch == '&' || ch == '\'')) ok = false;
        if (ok) clean.push_back(t);
    }
    out.swap(clean);
    return !out.empty();
}

struct ClickJob { std::string uuid; };
static void* click_main(void* p)
{
    ClickJob* j = (ClickJob*)p;
    std::string body, err;
    api_get("/json/url/" + url_encode(j->uuid), body, err);
    delete j;
    return nullptr;
}

void rb_click_async(const std::string& uuid)
{
    if (uuid.empty()) return;
    ClickJob* j = new ClickJob{uuid};
    if (!thread_start(click_main, j, 384 << 10, "lw_click")) delete j;
}
