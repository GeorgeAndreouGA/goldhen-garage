#include "store.h"
#include "platform.h"
#include "../third_party/cJSON.h"

namespace {
const int BUFFER_MS[] = {1500, 2500, 4000, 6500};
const char* BUFFER_NAME[] = {"Short  1.5 s", "Normal  2.5 s", "Long  4 s", "Very long  6.5 s"};
const int BLANK_MIN[] = {0, 10, 30, 60};
const char* BLANK_NAME[] = {"Never", "After 10 minutes", "After 30 minutes", "After an hour"};
const size_t MAX_FAVS = 48, MAX_RECENT = 30;

std::string path() { return path_join(platform_data_dir(), "settings.json"); }

cJSON* station_json(const Station& s)
{
    cJSON* o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "id", s.uuid.c_str());
    cJSON_AddStringToObject(o, "name", s.name.c_str());
    cJSON_AddStringToObject(o, "url", s.url.c_str());
    cJSON_AddStringToObject(o, "country", s.country.c_str());
    cJSON_AddStringToObject(o, "cc", s.cc.c_str());
    cJSON_AddStringToObject(o, "codec", s.codec.c_str());
    cJSON_AddStringToObject(o, "tags", s.tags.c_str());
    cJSON_AddNumberToObject(o, "kbps", s.bitrate);
    cJSON_AddNumberToObject(o, "hls", s.hls);
    return o;
}

std::string gs(cJSON* o, const char* k)
{
    cJSON* v = cJSON_GetObjectItemCaseSensitive(o, k);
    return cJSON_IsString(v) && v->valuestring ? v->valuestring : "";
}
int gi(cJSON* o, const char* k, int d = 0)
{
    cJSON* v = cJSON_GetObjectItemCaseSensitive(o, k);
    return cJSON_IsNumber(v) ? (int)v->valuedouble : d;
}

Station station_from(cJSON* o)
{
    Station s;
    s.uuid = gs(o, "id"); s.name = gs(o, "name"); s.url = gs(o, "url"); s.country = gs(o, "country"); s.cc = gs(o, "cc");
    s.codec = gs(o, "codec"); s.tags = gs(o, "tags"); s.bitrate = gi(o, "kbps"); s.hls = gi(o, "hls");
    return s;
}

void read_list(cJSON* root, const char* key, std::vector<Station>& out, size_t cap)
{
    cJSON* a = cJSON_GetObjectItemCaseSensitive(root, key);
    if (!cJSON_IsArray(a)) return;
    cJSON* it;
    cJSON_ArrayForEach(it, a)
    {
        Station s = station_from(it);
        if (s.valid() && out.size() < cap) out.push_back(s);
    }
}
} // namespace

int store_max_favs() { return (int)MAX_FAVS; }
int store_buffer_ms(int i) { return BUFFER_MS[i < 0 ? 0 : i > 3 ? 3 : i]; }
const char* store_buffer_name(int i) { return BUFFER_NAME[i < 0 ? 0 : i > 3 ? 3 : i]; }
int store_buffer_count() { return 4; }
int store_blank_minutes(int i) { return BLANK_MIN[i < 0 ? 0 : i > 3 ? 3 : i]; }
const char* store_blank_name(int i) { return BLANK_NAME[i < 0 ? 0 : i > 3 ? 3 : i]; }
int store_blank_count() { return 4; }

void store_load(Store& s)
{
    std::string text;
    if (!read_text_file(path(), text)) return;
    cJSON* root = cJSON_Parse(text.c_str());
    if (!root) return;
    cJSON* v = cJSON_GetObjectItemCaseSensitive(root, "volume");
    if (cJSON_IsNumber(v)) s.volume = (float)v->valuedouble < 0 ? 0 : (float)v->valuedouble > 1 ? 1 : (float)v->valuedouble;
    s.tuning_noise = gi(root, "noise", 1) != 0;
    s.buffer_idx = gi(root, "buffer", 1);
    if (s.buffer_idx < 0 || s.buffer_idx > 3) s.buffer_idx = 1;
    s.blank_idx = gi(root, "blank", 2);
    if (s.blank_idx < 0 || s.blank_idx > 3) s.blank_idx = 2;
    cJSON* last = cJSON_GetObjectItemCaseSensitive(root, "last");
    if (cJSON_IsObject(last)) { s.last = station_from(last); s.has_last = s.last.valid(); }
    read_list(root, "favs", s.favs, MAX_FAVS);
    read_list(root, "recent", s.recent, MAX_RECENT);
    cJSON_Delete(root);
}

void store_save(const Store& s)
{
    cJSON* root = cJSON_CreateObject();
    cJSON_AddNumberToObject(root, "volume", s.volume);
    cJSON_AddNumberToObject(root, "noise", s.tuning_noise ? 1 : 0);
    cJSON_AddNumberToObject(root, "buffer", s.buffer_idx);
    cJSON_AddNumberToObject(root, "blank", s.blank_idx);
    if (s.has_last) cJSON_AddItemToObject(root, "last", station_json(s.last));
    cJSON* f = cJSON_AddArrayToObject(root, "favs");
    for (auto& st : s.favs) cJSON_AddItemToArray(f, station_json(st));
    cJSON* r = cJSON_AddArrayToObject(root, "recent");
    for (auto& st : s.recent) cJSON_AddItemToArray(r, station_json(st));
    char* txt = cJSON_Print(root);
    if (txt) {
        // write beside, then rename: a power cut never leaves half a file
        std::string tmp = path() + ".tmp";
        if (write_text_file(tmp, txt)) rename(tmp.c_str(), path().c_str());
        cJSON_free(txt);
    }
    cJSON_Delete(root);
}

int store_find(const std::vector<Station>& v, const Station& st)
{
    for (size_t i = 0; i < v.size(); i++) if (v[i].same(st)) return (int)i;
    return -1;
}

bool store_toggle_fav(Store& s, const Station& st)
{
    int i = store_find(s.favs, st);
    if (i >= 0) { s.favs.erase(s.favs.begin() + i); return false; }
    if (s.favs.size() >= MAX_FAVS) return false;   // full: nothing kept earlier is thrown away
    s.favs.push_back(st);
    return true;
}

void store_note_played(Store& s, const Station& st)
{
    s.last = st;
    s.has_last = true;
    int i = store_find(s.recent, st);
    if (i >= 0) s.recent.erase(s.recent.begin() + i);
    s.recent.insert(s.recent.begin(), st);
    if (s.recent.size() > MAX_RECENT) s.recent.resize(MAX_RECENT);
}
