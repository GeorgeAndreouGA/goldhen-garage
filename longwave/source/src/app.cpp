// Longwave - the radio itself: the tuner screen, the Station Book, and the loop that ties the pad to the stream.
#include "ui.h"
#include "art.h"
#include "layout.h"
#include "audio.h"
#include "stream.h"
#include "radio.h"
#include "store.h"
#include "net.h"
#include "platform.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <algorithm>

namespace {

// ---------------------------------------------------------------- colours and small helpers

const uint32_t INK = ARGB(238, 43, 27, 14);
const uint32_t INK_SOFT = ARGB(200, 74, 52, 28);
const uint32_t INK_FAINT = ARGB(120, 74, 52, 28);
const uint32_t GILT = ARGB(238, 226, 190, 112);
const uint32_t GILT_DIM = ARGB(170, 200, 164, 92);
const float PI_F = 3.14159265f;

inline float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
inline uint32_t with_alpha(uint32_t c, float k) { return (c & 0x00FFFFFFu) | ((uint32_t)clampf(((c >> 24) & 255) * k, 0, 255) << 24); }
inline float smoothstep(float a, float b, float v) { float t = clampf((v - a) / (b - a), 0, 1); return t * t * (3 - 2 * t); }

std::string upper(std::string s)
{
    for (auto& c : s) if (c >= 'a' && c <= 'z') c = (char)(c - 32);
    return s;
}

// Lettering cut into brass: a pale edge under dark ink.
void engraved(int x, int y, const std::string& s, int size, int face, int tracking)
{
    ui_text(x, y + 1, s, size, ARGB(140, 255, 238, 180), face, 0, tracking);
    ui_text(x, y, s, size, ARGB(235, 44, 28, 8), face, 0, tracking);
}
// Gilt lettering on the wood, with a shadow.
void gilt(int x, int y, const std::string& s, int size, int face, int tracking, uint32_t color = GILT)
{
    ui_text(x + 1, y + 2, s, size, ARGB(190, 0, 0, 0), face, 0, tracking);
    ui_text(x, y, s, size, color, face, 0, tracking);
}
void gilt_right(int rx, int y, const std::string& s, int size, int face, int tracking, uint32_t color = GILT)
{
    gilt(rx - ui_text_width(s, size, face, tracking), y, s, size, face, tracking, color);
}

// "ABC" for a station: the first letters of its first words.
std::string monogram(const std::string& name)
{
    std::string m;
    bool start = true;
    int words = 0;
    for (size_t i = 0; i < name.size() && words < 3; i++) {
        unsigned char c = (unsigned char)name[i];
        if (c == ' ' || c == '-' || c == '_' || c == '.' || c == '/') { start = true; continue; }
        if (start) {
            if (c >= 'a' && c <= 'z') c = (unsigned char)(c - 32);
            if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) { m += (char)c; words++; }
            start = false;
        }
    }
    if (m.empty()) m = "FM";
    return m;
}

// Text for the screen: characters no typeface here can draw (Arabic, Chinese ...) are dropped, never shown as question marks.
std::string shown(const std::string& s)
{
    std::string t = ui_printable(s, F_COND), out;
    bool sp = true;
    for (char c : t) {
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') { if (!sp) out += ' '; sp = true; }
        else { out += c; sp = false; }
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}
std::string shown_name(const Station& st)
{
    std::string n = shown(st.name);
    int letters = 0;
    for (unsigned char c : n) if (isalnum(c) || c >= 0x80) letters++;
    if (letters >= 2) return n;
    std::string where = st.country.empty() ? "" : shown(country_name_title(st.country));
    return where.empty() ? "Radio station" : "Radio \xC2\xB7 " + where;
}

std::string title_case(std::string s)
{
    bool start = true;
    for (auto& c : s) {
        if (c == ' ' || c == '-') start = true;
        else if (start) { if (c >= 'a' && c <= 'z') c = (char)(c - 32); start = false; }
    }
    return s;
}

std::string stations_text(int n) { return strf("%d %s", n, n == 1 ? "station" : "stations"); }

// "jazz,srg ssr" -> "JAZZ  \xC2\xB7  SRG SSR" (the first few tags only)
std::string tags_line(const std::string& tags)
{
    std::string out, cur;
    int n = 0;
    auto flush = [&]() {
        std::string t = trim(cur);
        cur.clear();
        if (t.empty() || n >= 4) return;
        out += (out.empty() ? "" : "  \xC2\xB7  ") + t;
        n++;
    };
    for (char c : tags) { if (c == ',') flush(); else cur += c; }
    flush();
    return out;
}

// The bit rate to show: what was measured once it has settled, else what the directory says.
int shown_kbps(const StreamInfo& si, const Station& st)
{
    if (si.state == ST_PLAYING && si.kbps >= 8 && si.kbps <= 700) return si.kbps;
    return st.bitrate > 0 ? st.bitrate : 0;
}

std::string clock_text()
{
    int64_t t = wall_time() + (int64_t)utc_offset_minutes() * 60;
    int mins = (int)((t / 60) % (24 * 60));
    if (mins < 0) mins += 24 * 60;
    return strf("%02d:%02d", mins / 60, mins % 60);
}

// ---------------------------------------------------------------- the set's state

enum Screen { S_TUNER, S_BOOK };

Store g_store;
Screen g_screen = S_TUNER;
Layer g_bg_tuner, g_bg_book, g_fade_snap;
double g_fade_t0 = -10;

// the dial: a list of stations laid out along the scale
std::vector<Station> g_dial;
int g_idx = 0;
float g_dial_pos = 0;
std::string g_dial_title = "";
bool g_dial_startup = false;         // still the list made at start-up; the directory may extend it

bool g_power = true;
float g_power_k = 1.0f;             // glass brightness (1 on, fades)
double g_pending_at = 0;            // > 0: the dial moved; the station starts at this time
bool g_have_played = false;         // a station was started since power on
std::string g_playing_uuid;
int g_click_gen = -1;               // stream generation already reported to the directory
double g_sleep_end = 0;
int g_sleep_idx = 0;
const int SLEEP_MIN[] = {0, 15, 30, 45, 60, 90};
double g_last_input = 0;
bool g_blank = false;
double g_store_dirty = 0;
std::string g_toast;
double g_toast_until = 0;
float g_eye = 0.1f, g_eye_glow = 1.0f;
float g_key_press[KEY_N] = {0};
int g_surprise_serial = 0;          // the "surprise me" still awaited (0: none, or overtaken by another choice)
std::string g_startup_err;          // why the start-up list did not come
double g_startup_retry_at = 0;      // > 0: ask for it again at this time
int g_startup_fails = 0;
int g_tune_streak = 0;
double g_last_tune = 0;
uint64_t g_frame = 0;
double g_draw_ms = 0, g_perf_t0 = 0;

void toast(const std::string& s, double secs = 2.3) { g_toast = s; g_toast_until = now_s() + secs; }
void save_soon() { if (g_store_dirty == 0) g_store_dirty = now_s() + 1.5; }

bool dial_valid() { return !g_dial.empty() && g_idx >= 0 && g_idx < (int)g_dial.size(); }
const Station& dial_station() { static Station none; return dial_valid() ? g_dial[g_idx] : none; }

// ---------------------------------------------------------------- directory jobs (run on threads of their own)

enum JobKind { J_STATIONS, J_COUNTRIES, J_TAGS, J_SURPRISE };
struct JobArg { int serial; JobKind kind; Query q; bool append; };
struct JobResult {
    int serial = 0;
    JobKind kind = J_STATIONS;
    bool append = false, ok = false, more = false;
    int offset = 0;
    std::string err;
    std::vector<Station> st;
    std::vector<NamedCount> nc;
};
Mutex g_jm;
std::vector<JobResult> g_results;
int g_next_serial = 10;
const int SERIAL_STARTUP = 1;
std::vector<NamedCount> g_countries, g_genres;
bool g_countries_loaded = false, g_genres_loaded = false;

void* job_main(void* p)
{
    JobArg* a = (JobArg*)p;
    JobResult r;
    r.serial = a->serial; r.kind = a->kind; r.append = a->append; r.offset = a->q.offset;
    if (a->kind == J_STATIONS || a->kind == J_SURPRISE) {
        std::vector<Station> raw;
        r.ok = rb_stations(a->q, raw, r.more, r.err);
        for (auto& s : raw) if (station_playable(s)) r.st.push_back(s);
    } else if (a->kind == J_COUNTRIES) r.ok = rb_countries(r.nc, r.err);
    else r.ok = rb_tags(r.nc, r.err);
    {
        Guard g(g_jm);
        g_results.push_back(std::move(r));
    }
    delete a;
    return nullptr;
}

void start_job(int serial, JobKind kind, const Query& q, bool append)
{
    JobArg* a = new JobArg{serial, kind, q, append};
    if (!thread_start(job_main, a, 1u << 20, "lw_job")) {
        JobResult r;
        r.serial = serial; r.kind = kind; r.err = "could not start a thread";
        Guard g(g_jm);
        g_results.push_back(r);
        delete a;
    }
}

// ---------------------------------------------------------------- playing

void start_station(const Station& st)
{
    g_surprise_serial = 0;
    g_playing_uuid = st.uuid;
    g_have_played = true;
    g_pending_at = 0;
    g_click_gen = -1;
    store_note_played(g_store, st);
    save_soon();
    logf("tune: %s  %s", st.name.c_str(), st.url.c_str());
    stream_play(st.url, st.hls != 0, store_buffer_ms(g_store.buffer_idx), st.cc);
}

void settle_now()
{
    if (dial_valid()) start_station(dial_station());
}

// Puts a new list on the dial. play: start the chosen station at once.
void dial_set(const std::vector<Station>& list, int idx, const std::string& title, bool play)
{
    // the dial holds 500: from a longer list take the stretch around the chosen station, not the first 500
    const int n = (int)list.size(), MAX_DIAL = 500;
    idx = idx < 0 || n == 0 ? 0 : idx >= n ? n - 1 : idx;
    int from = n > MAX_DIAL ? std::max(0, std::min(idx - MAX_DIAL / 2, n - MAX_DIAL)) : 0;
    g_dial.assign(list.begin() + from, list.begin() + std::min(n, from + MAX_DIAL));
    g_idx = idx - from;
    g_dial_title = title;
    g_dial_startup = false;
    g_dial_pos = (float)g_idx;
    if (play && dial_valid()) {
        if (!g_power) { g_power = true; }
        start_station(dial_station());
    }
}

void set_volume(float v)
{
    g_store.volume = clampf(v, 0, 1);
    audio_set_volume(g_store.volume);
    save_soon();
}

void power_set(bool on)
{
    if (on == g_power) return;
    g_power = on;
    audio_click(1.0f);
    if (!on) {
        stream_stop();
        g_pending_at = 0;
        g_surprise_serial = 0;   // an answer that arrives later must not switch the set on again
        g_sleep_end = 0; g_sleep_idx = 0;
        audio_set_static(0);
        audio_set_master(1.0f);
        g_have_played = false;
        toast("Switched off", 1.2);
    } else {
        g_toast_until = 0;
        if (dial_valid()) start_station(dial_station());
    }
}

void step_sleep()
{
    g_sleep_idx = (g_sleep_idx + 1) % 6;
    if (SLEEP_MIN[g_sleep_idx] == 0) { g_sleep_end = 0; toast("Sleep timer off"); }
    else {
        g_sleep_end = now_s() + SLEEP_MIN[g_sleep_idx] * 60.0;
        toast(strf("Sleeping in %d minutes", SLEEP_MIN[g_sleep_idx]));
    }
    audio_click(0.8f);
}

// Moves the needle. The station starts once it rests.
void tune_by(int step)
{
    if (g_dial.empty()) return;
    int n = clampf((float)(g_idx + step), 0, (float)g_dial.size() - 1);
    if (n == g_idx) { audio_click(0.9f); return; }   // the end stop
    g_idx = n;
    g_surprise_serial = 0;
    audio_click(0.35f);
    if (g_power) {
        if (g_pending_at == 0) stream_stop();
        g_pending_at = now_s() + 0.55;
    }
}

// Left/right on the dial: one station at a time, faster while the button is held.
void tune_step(int dir)
{
    double t = now_s();
    g_tune_streak = (t - g_last_tune < 0.22) ? g_tune_streak + 1 : 0;
    g_last_tune = t;
    tune_by(dir * (g_tune_streak < 10 ? 1 : g_tune_streak < 26 ? 3 : 7));
}

void step_preset(int dir)
{
    int n = (int)std::min<size_t>(g_store.favs.size(), KEY_N);
    if (n == 0) { toast("No presets yet: press Square on a station to keep it"); return; }
    int cur = -1;
    for (int i = 0; i < n; i++) if (dial_valid() && g_store.favs[i].same(dial_station()) && g_have_played) cur = i;
    int next = cur < 0 ? (dir > 0 ? 0 : n - 1) : (cur + dir + n) % n;
    dial_set(g_store.favs, next, "PRESETS", true);
    audio_click(1.0f);
}

void toggle_favourite(const Station& st)
{
    if (store_find(g_store.favs, st) < 0 && (int)g_store.favs.size() >= store_max_favs()) {
        toast(strf("The shelf is full (%d): remove one first", store_max_favs()), 3.5);
        audio_click(0.9f);
        return;
    }
    bool now_fav = store_toggle_fav(g_store, st);
    if (now_fav) {
        int i = store_find(g_store.favs, st);
        toast(i < KEY_N ? strf("Stored on key %d", i + 1) : "Kept on the shelf (past the 8 keys)");
    } else toast("Removed from your stations");
    audio_click(0.8f);
    save_soon();
}

// ---------------------------------------------------------------- the tuner screen

const int NEEDLE_X = GL_X + GL_W / 2;
const float PITCH = 98.0f;
const int SC_LINE_Y = GL_Y + 100;           // the scale line
const int RAIL_TOP = GL_Y + 58, RAIL_BOT = GL_Y + 270;
const int ROW_Y[3] = {GL_Y + 146, GL_Y + 186, GL_Y + 226};   // the three rows of names

// a button glyph for the legend plates, ink on brass; returns its width
int legend_glyph(int x, int cy, int kind)
{
    uint32_t ink = ARGB(235, 44, 28, 8);
    switch (kind) {
    case 0: {   // d-pad left/right
        float t1[] = {(float)x, (float)cy, x + 11.f, cy - 8.f, x + 11.f, cy + 8.f};
        float t2[] = {x + 36.f, (float)cy, x + 25.f, cy - 8.f, x + 25.f, cy + 8.f};
        ui_poly(t1, 3, ink); ui_poly(t2, 3, ink);
        ui_rrect(x + 14, cy - 3, 8, 6, 2, ink);
        return 36;
    }
    case 1: {   // d-pad up/down
        float t1[] = {x + 9.f, cy - 12.f, x + 1.f, cy - 2.f, x + 17.f, cy - 2.f};
        float t2[] = {x + 9.f, cy + 12.f, x + 1.f, cy + 2.f, x + 17.f, cy + 2.f};
        ui_poly(t1, 3, ink); ui_poly(t2, 3, ink);
        return 18;
    }
    case 2: ui_button_icon(x - 3, cy - 15, 30, BTN_CROSS, ink); return 24;
    case 3: ui_button_icon(x - 3, cy - 15, 30, BTN_SQUARE, ink); return 24;
    case 4: ui_button_icon(x - 3, cy - 15, 30, BTN_TRIANGLE, ink); return 24;
    case 5: ui_button_icon(x - 3, cy - 15, 30, BTN_CIRCLE, ink); return 24;
    }
    return 0;
}
int legend_cap(int x, int cy, const std::string& s)
{
    int w = ui_text_width(s, 14, F_LABEL, 1) + 14;
    ui_rrect_outline(x, cy - 12, w, 24, 6, 1.6f, ARGB(235, 44, 28, 8));
    ui_text(x + 7, cy - 9, s, 14, ARGB(235, 44, 28, 8), F_LABEL, 0, 1);
    return w;
}

struct LegendItem { int glyph; const char* cap; const char* label; };
// glyph >= 0: a drawn glyph; glyph == -1: a text keycap (cap)
void legend(int x, int y, int w, int h, const LegendItem* items, int n)
{
    int cy = y + h / 2;
    std::vector<int> widths(n);
    int total = 0;
    for (int i = 0; i < n; i++) {
        int gw = items[i].glyph >= 0 ? (items[i].glyph == 0 ? 36 : items[i].glyph == 1 ? 18 : 24) : ui_text_width(items[i].cap, 14, F_LABEL, 1) + 14;
        widths[i] = gw + 9 + ui_text_width(items[i].label, 15, F_LABEL, 2);
        total += widths[i];
    }
    int pad = 34;
    float gap = n > 1 ? (float)(w - 2 * pad - total) / (n - 1) : 0;
    float cx = (float)(x + pad);
    for (int i = 0; i < n; i++) {
        int gw = items[i].glyph >= 0 ? legend_glyph((int)cx, cy, items[i].glyph) : legend_cap((int)cx, cy, items[i].cap);
        engraved((int)cx + gw + 9, cy - 10, items[i].label, 15, F_LABEL, 2);
        cx += widths[i] + gap;
    }
}

std::string state_line(const StreamInfo& si, bool pending, bool welcome)
{
    if (!g_power) return "";
    if (pending) return "TUNING";
    if (welcome) return "";
    switch (si.state) {
    case ST_CONNECTING: return "CONNECTING";
    case ST_BUFFERING: return "BUFFERING";
    case ST_RECONNECTING: return "RETUNING";
    case ST_PLAYING: return "ON AIR";
    case ST_ERROR: return "NO SIGNAL";
    default: return "";
    }
}

void draw_scale(const Layer& bg, double t)
{
    float pos = g_dial_pos;
    int n = (int)g_dial.size();
    int first = std::max(0, (int)floorf(pos - 9.2f)), last = std::min(n - 1, (int)ceilf(pos + 9.2f));
    float half = GL_W / 2.0f - 70;
    // scale line and minor ticks
    ui_fill(GL_X + 36, SC_LINE_Y, GL_W - 72, 2, ARGB(205, 43, 27, 14));
    for (int i = first - 1; i <= last + 1; i++) {
        for (int k = 0; k < 4; k++) {
            float x = NEEDLE_X + ((float)i + k * 0.25f - pos) * PITCH;
            if (i < 0 || i >= n) continue;
            if (i == n - 1 && k > 0) continue;
            float fade = 1.0f - smoothstep(0.55f, 1.0f, fabsf(x - NEEDLE_X) / half);
            if (k == 0) continue;
            float len = k == 2 ? 17.f : 10.f;
            ui_line(x, (float)SC_LINE_Y + 2, x, SC_LINE_Y + 2 + len, k == 2 ? 1.5f : 1.1f, with_alpha(ARGB(200, 43, 27, 14), fade));
        }
    }
    // long ticks, leader lines, numerals
    for (int i = first; i <= last; i++) {
        float x = NEEDLE_X + ((float)i - pos) * PITCH;
        float dist = fabsf(x - NEEDLE_X);
        float fade = 1.0f - smoothstep(0.55f, 1.0f, dist / half);
        int row = i % 3;
        float y1 = (float)ROW_Y[row] + 4;
        uint32_t ink = with_alpha(ARGB(215, 43, 27, 14), fade);
        ui_line(x, (float)SC_LINE_Y + 1, x, y1 + 26, 1.2f, with_alpha(ARGB(170, 43, 27, 14), fade));
        ui_line(x, (float)SC_LINE_Y + 1, x, (float)SC_LINE_Y + 30, 2.6f, ink);
        ui_text_center((int)x, GL_Y + 62, strf("%d", i + 1), 17, with_alpha(INK_SOFT, fade), F_LABEL, 1);
        if (store_find(g_store.favs, g_dial[i]) >= 0) ui_circle(x, (float)SC_LINE_Y - 9, 4.0f, with_alpha(C_NEEDLE, fade));
    }
    // names go over the leader lines; a patch of the glass behind each one hides the lines it crosses
    for (int i = first; i <= last; i++) {
        float x = NEEDLE_X + ((float)i - pos) * PITCH;
        float dist = fabsf(x - NEEDLE_X);
        float fade = 1.0f - smoothstep(0.55f, 1.0f, dist / half);
        if (fade <= 0.02f) continue;
        bool near = fabsf((float)i - pos) < 0.5f;
        int row = i % 3;
        int face = near ? F_COND_BOLD : F_COND;
        int size = near ? 30 : 27;
        int tx = (int)x + 8, ty = ROW_Y[row];
        std::string name = ui_fit(shown_name(g_dial[i]), size, face, std::min((int)(3 * PITCH - 26), GL_X + GL_W - 40 - tx));
        int w = ui_text_width(name, size, face);
        ui_blit(bg, tx - 4, ty - 1, w + 8, size + 6);
        ui_text(tx, ty, name, size, with_alpha(near ? INK : ARGB(220, 56, 38, 18), fade), face);
    }
    // the needle rides on its two rails
    float nx = (float)NEEDLE_X + (float)sin(t * 1.7) * 0.35f;
    ui_line(nx + 7, (float)RAIL_TOP - 4, nx + 7, (float)RAIL_BOT + 8, 5.0f, ARGB(46, 60, 25, 0));
    ui_line(nx, (float)RAIL_TOP - 6, nx, (float)RAIL_BOT + 12, 3.0f, C_NEEDLE);
    ui_line(nx - 0.8f, (float)RAIL_TOP, nx - 0.8f, (float)RAIL_BOT + 6, 1.0f, ARGB(150, 255, 210, 190));
    for (int k = 0; k < 2; k++) {
        int ry = k == 0 ? RAIL_TOP : RAIL_BOT;
        ui_shadow(NEEDLE_X - 16, ry - 7, 32, 18, 4, 8, 3, 120);
        ui_rrect_vgrad(NEEDLE_X - 16, ry - 7, 32, 18, 4, RGB(0xEE, 0xD6, 0x8C), RGB(0x8E, 0x6A, 0x24));
        ui_rrect_outline(NEEDLE_X - 16, ry - 7, 32, 18, 4, 1.0f, ARGB(170, 50, 30, 6));
        ui_circle((float)NEEDLE_X, (float)ry + 2, 2.2f, ARGB(220, 60, 36, 8));
    }
}

void draw_lamps(const StreamInfo& si, bool pending, double t)
{
    struct L { const char* label; float on; } lamps[4];
    bool buffering = si.state == ST_CONNECTING || si.state == ST_BUFFERING || si.state == ST_RECONNECTING;
    lamps[0] = {"ON AIR", (!pending && si.state == ST_PLAYING) ? 1.0f : 0.0f};
    lamps[1] = {"BUFFERING", (pending || buffering) ? 0.55f + 0.45f * (float)sin(t * 7) : 0.0f};
    lamps[2] = {"PRESET", (dial_valid() && store_find(g_store.favs, dial_station()) >= 0) ? 1.0f : 0.0f};
    lamps[3] = {"SLEEP", g_sleep_end > 0 ? 1.0f : 0.0f};
    int total = 0;
    for (int i = 0; i < 4; i++) total += 24 + ui_text_width(lamps[i].label, 14, F_LABEL, 3) + (i < 3 ? 44 : 0);
    int x = NEEDLE_X - total / 2 + 9;
    for (int i = 0; i < 4; i++) {
        art_lamp((float)x, (float)(GL_Y + 36), 8.5f, g_power ? lamps[i].on : 0.0f);
        ui_text(x + 18, GL_Y + 28, lamps[i].label, 14, INK_SOFT, F_LABEL, 0, 3);
        x += 24 + ui_text_width(lamps[i].label, 14, F_LABEL, 3) + 44;
    }
}

void draw_nameplate(const StreamInfo& si, bool pending, double t)
{
    bool welcome = !dial_valid() || (!g_have_played && !pending);
    int nx = GL_X + 60;
    // title and position, above the scale
    ui_text(nx, GL_Y + 28, ui_fit(g_dial_title, 15, F_LABEL, 460, 5), 15, INK_SOFT, F_LABEL, 0, 5);
    if (!g_dial.empty()) ui_text_right(GL_X + GL_W - 60, GL_Y + 22, strf("%d  /  %d", g_idx + 1, (int)g_dial.size()), 24, INK_SOFT, F_COND);
    if (g_dial.empty()) {
        if (g_startup_err.empty()) ui_text(nx, GL_Y + 320, "Opening the station list\xE2\x80\xA6", 44, INK_SOFT, F_COND_LIGHT);
        else {
            ui_text(nx, GL_Y + 296, "The station directory did not answer.", 44, RGB(0x9A, 0x22, 0x14), F_COND_LIGHT);
            ui_text(nx, GL_Y + 350, ui_fit(g_startup_err, 26, F_COND_LIGHT, GL_W - 120), 26, INK_SOFT, F_COND_LIGHT);
            ui_text(nx, GL_Y + 384, "Trying again by itself. Check the console's internet connection.", 26, INK_SOFT, F_COND_LIGHT);
        }
        return;
    }
    const Station& st = dial_station();
    int right_w = 420;
    std::string name = ui_fit(shown_name(st), 58, F_COND_BOLD, GL_W - 120 - right_w);
    ui_text(nx, GL_Y + 305, name, 58, INK, F_COND_BOLD);

    // right block: where from, what kind, and what state
    int rx = GL_X + GL_W - 60;
    std::string where = st.country.empty() ? "" : shown(country_name_title(st.country));
    if (!where.empty()) ui_text_right(rx, GL_Y + 312, ui_fit(where, 30, F_COND, right_w), 30, INK, F_COND);
    std::string fmt;
    int kb = shown_kbps(si, st);
    if (si.state == ST_PLAYING && !si.format.empty()) fmt = si.format + (kb > 0 ? strf("  \xC2\xB7  %d KBPS", kb) : "");
    else {   // what the directory says about it
        std::string c = st.hls ? "HLS" : st.codec == "UNKNOWN" ? "" : st.codec;
        if (!c.empty()) fmt = upper(c) + (st.bitrate > 0 ? strf(" %d", st.bitrate) : "");
    }
    if (!fmt.empty()) ui_text_right(rx, GL_Y + 352, fmt, 15, INK_SOFT, F_LABEL, 3);
    std::string sl = state_line(si, pending, welcome);
    if (!sl.empty()) {
        bool bad = si.state == ST_ERROR && !pending;
        uint32_t c = bad ? RGB(0x9A, 0x22, 0x14) : INK;
        int w = ui_text_width(sl, 15, F_LABEL, 4);
        int bx = rx - w - 22, by = GL_Y + 380;
        ui_rrect_outline(bx, by, w + 22, 32, 4, 2.0f, with_alpha(c, 0.9f));
        ui_rrect_outline(bx + 3, by + 3, w + 16, 26, 2, 0.8f, with_alpha(c, 0.55f));
        ui_text(bx + 11, by + 8, sl, 15, c, F_LABEL, 0, 4);
    }

    // now playing
    int ny = GL_Y + 384, nx2 = nx + 40, nw = 1080;
    if (!g_power) return;
    if (welcome) {
        ui_text(nx, ny, "Turn the dial, or press Cross for the Station Book.", 30, INK_SOFT, F_COND_LIGHT);
        return;
    }
    std::string line;
    bool bad = false;
    if (pending) line = ui_fit(st.tags.empty() ? "" : upper(tags_line(shown(st.tags))), 24, F_COND_LIGHT, nw);
    else if (si.state == ST_ERROR) { line = si.error; bad = true; }
    else if (si.state == ST_PLAYING && !si.title.empty()) line = shown(si.title);
    else if (si.state == ST_PLAYING) line = shown(si.name);
    else if (si.state == ST_BUFFERING) {
        float want = store_buffer_ms(g_store.buffer_idx) / 1000.0f;
        line = strf("Filling the buffer: %d %%", (int)clampf(si.buffer_s / want * 100.0f, 0, 99));
    } else if (si.state == ST_RECONNECTING) line = "The signal dropped. Trying again\xE2\x80\xA6";
    else if (si.state == ST_CONNECTING) line = "Reaching for the transmitter\xE2\x80\xA6";
    if (line.empty()) return;
    if (!bad && !pending) art_note((float)nx + 14, (float)ny + 18, 26, INK_SOFT);
    int lx = (bad || pending) ? nx : nx2;
    int w = ui_text_width(line, 32, F_COND_LIGHT);
    uint32_t col = bad ? RGB(0x9A, 0x22, 0x14) : INK;
    static std::string ticker;
    static double ticker_t0 = 0;
    if (line != ticker) { ticker = line; ticker_t0 = t; }   // a new title starts from its first letter
    if (w <= nw) ui_text(lx, ny, line, 32, col, F_COND_LIGHT);
    else {   // a long title scrolls past like a ticker
        ui_clip(lx, ny - 4, nw, 48);
        double cyc = w + 140;
        double off = fmod(std::max(0.0, t - ticker_t0 - 1.5) * 46.0, cyc);
        ui_text(lx - (int)off, ny, line, 32, col, F_COND_LIGHT);
        ui_text(lx - (int)off + (int)cyc, ny, line, 32, col, F_COND_LIGHT);
        ui_unclip();
    }
}

void draw_wood_info(const StreamInfo& si)
{
    int kb = shown_kbps(si, dial_station());
    if (!g_power) { gilt(600, 72, clock_text(), 46, F_BRAND, 2, GILT_DIM); return; }
    gilt(600, 70, clock_text(), 46, F_BRAND, 2);
    gilt(602, 122, "LOCAL TIME", 12, F_LABEL, 4, GILT_DIM);
    int x = 820;
    if (g_sleep_end > 0) {
        int rem = (int)std::max(0.0, g_sleep_end - now_s());
        gilt(x, 70, strf("%d:%02d", rem / 60, rem % 60), 40, F_COND_BOLD, 1);
        gilt(x + 2, 122, "SLEEP TIMER", 12, F_LABEL, 4, GILT_DIM);
        x += 190;
    }
    if (si.state == ST_PLAYING) {
        std::string a = si.format.empty() ? "SIGNAL" : si.format;
        if (kb > 0) a += strf("  \xC2\xB7  %d KBPS", kb);
        gilt(x, 70, a, 32, F_COND_BOLD, 1);
        std::string b = strf("%.1f KHZ  \xC2\xB7  %s  \xC2\xB7  BUFFER %.1f S", si.rate / 1000.0, si.channels == 1 ? "MONO" : "STEREO", si.buffer_s);
        gilt(x + 2, 122, b, 12, F_LABEL, 3, GILT_DIM);
    } else if (si.state == ST_ERROR) gilt(x, 70, "NO SIGNAL", 32, F_COND_BOLD, 1, RGB(0xE0, 0x6A, 0x4A));
}

void draw_keys(double dt)
{
    for (int i = 0; i < KEY_N; i++) {
        int kx = KEY_X0 + i * (KEY_W + KEY_GAP);
        bool has = i < (int)g_store.favs.size();
        bool active = has && g_power && g_have_played && dial_valid() && g_pending_at == 0 && g_store.favs[i].same(dial_station());
        float target = active ? 1.0f : 0.0f;
        g_key_press[i] += (target - g_key_press[i]) * (1.0f - expf(-(float)dt * 18.0f));
        float p = g_key_press[i];
        art_key(kx, KEY_Y, KEY_W, KEY_H, p, active);
        int dy = (int)(p * 12);
        uint32_t ink = ARGB(has ? 225 : 120, 52, 34, 14);
        ui_text_center(kx + KEY_W / 2, KEY_Y + dy + 16, strf("%d", i + 1), 30, ink, F_COND_BOLD);
        if (has) ui_text_center(kx + KEY_W / 2, KEY_Y + dy + 62, monogram(shown_name(g_store.favs[i])), 34, ARGB(215, 70, 40, 14), F_BRAND, 1);
        else ui_text_center(kx + KEY_W / 2, KEY_Y + dy + 64, "\xE2\x80\x94", 28, ARGB(90, 52, 34, 14), F_COND);
        if (has) ui_text_center(kx + KEY_W / 2, STRIP_Y + 6, ui_fit(shown_name(g_store.favs[i]), 20, F_COND, KEY_W - 8), 20, ARGB(235, 44, 30, 14), F_COND);
    }
}

void draw_tuner(double t, double dt)
{
    StreamInfo si = stream_info();
    bool pending = g_pending_at > 0;
    ui_begin_frame(g_bg_tuner);
    ui_clip(GL_X, GL_Y, GL_W, GL_H);
    draw_scale(g_bg_tuner, t);
    draw_lamps(si, pending, t);
    draw_nameplate(si, pending, t);
    ui_unclip();
    if (g_power_k < 0.999f) ui_shade(GL_X, GL_Y, GL_W, GL_H, 0.26f + 0.74f * g_power_k);
    draw_wood_info(si);

    // the eye: closes on a strong signal, flickers while searching
    float sig = 0.06f;
    if (g_power) {
        if (pending) sig = 0.10f + 0.08f * (float)sin(t * 9);
        else if (si.state == ST_PLAYING) sig = 0.66f + 0.34f * clampf(audio_level() * 2.4f, 0, 1);
        else if (si.state == ST_ERROR) sig = 0.05f;
        else if (si.state != ST_IDLE) sig = 0.18f + 0.22f * (0.5f + 0.5f * (float)sin(t * 3.4));
    }
    g_eye += (sig - g_eye) * (1.0f - expf(-(float)dt * 10.0f));
    g_eye_glow += ((g_power ? 1.0f : 0.0f) - g_eye_glow) * (1.0f - expf(-(float)dt * 5.0f));
    art_eye((float)EYE_X, (float)EYE_Y, (float)EYE_R, g_eye, g_eye_glow);

    art_knob((float)KNOB_L_X, (float)KNOB_Y, (float)KNOB_R, -135.0f + 270.0f * g_store.volume);
    art_knob((float)KNOB_R_X, (float)KNOB_Y, (float)KNOB_R, g_dial_pos * 24.0f);
    draw_keys(dt);

    static const LegendItem items[] = {
        {0, nullptr, "TUNE"}, {-1, "L1 R1", "PRESETS"}, {1, nullptr, "VOLUME"}, {2, nullptr, "BOOK"},
        {3, nullptr, "STORE"}, {4, nullptr, "SLEEP"}, {5, nullptr, "POWER"}, {-1, "OPTIONS", "SET-UP"},
    };
    legend(LEG_X, LEG_Y, LEG_W, LEG_H, items, 8);

    if (g_toast_until > t) {
        float k = clampf((float)(g_toast_until - t) / 0.3f, 0, 1);
        int w = ui_text_width(upper(g_toast), 16, F_LABEL, 3) + 56;
        int bx = GL_X + GL_W / 2 - w / 2, by = GL_Y + GL_H - 52;
        ui_shadow(bx, by, w, 36, 4, 10, 4, (int)(130 * k));
        ui_rrect(bx, by, w, 36, 4, with_alpha(RGB(0xF0, 0xE4, 0xBE), k));
        ui_rrect_outline(bx, by, w, 36, 4, 1.6f, with_alpha(RGB(0x8E, 0x6A, 0x24), k));
        ui_text_center(GL_X + GL_W / 2, by + 9, upper(g_toast), 16, with_alpha(INK, k), F_LABEL, 3);
    }
}

// ---------------------------------------------------------------- the Station Book

enum RowKind { R_STATION, R_OPEN, R_SET, R_TEXT };
enum OpenId { OP_FAVS, OP_RECENT, OP_POPULAR, OP_TREND, OP_COUNTRIES, OP_GENRES, OP_SEARCH, OP_RANDOM, OP_SETTINGS, OP_ABOUT, OP_COUNTRY, OP_TAG };
enum SetId { SET_NOISE, SET_BUFFER, SET_BLANK, SET_CLEAR_RECENT };
enum PageKind { PG_ROOT, PG_STATIONS, PG_LIST, PG_SETTINGS, PG_ABOUT, PG_FAVS };

struct Row {
    RowKind kind = R_TEXT;
    int id = 0;
    std::string text, detail, arg;
    Station st;
};
struct Page {
    PageKind kind = PG_ROOT;
    std::string title, crumb;
    std::vector<Row> rows;
    int sel = 0, top = 0;
    int serial = 0;
    bool loading = false, more = false;
    std::string err;
    Query q;
    std::string empty_note;
};
std::vector<Page> g_pages;

const int BK_L = BK_GL_X + 70, BK_R = BK_GL_X + BK_GL_W - 70;
const int BK_ROW0 = BK_GL_Y + 150, BK_ROW_H = 56, BK_VIS = 12;

Row open_row(const std::string& text, const std::string& detail, OpenId id, const std::string& arg = "")
{
    Row r; r.kind = R_OPEN; r.id = id; r.text = text; r.detail = detail; r.arg = arg; return r;
}
Row text_row(const std::string& text, const std::string& detail = "")
{
    Row r; r.kind = R_TEXT; r.text = text; r.detail = detail; return r;
}
Row station_row(const Station& s)
{
    Row r; r.kind = R_STATION; r.text = shown_name(s); r.st = s; return r;
}

void fill_root(Page& p)
{
    p.rows.clear();
    p.rows.push_back(open_row("Favourites", strf("%d kept", (int)g_store.favs.size()), OP_FAVS));
    p.rows.push_back(open_row("Recently played", strf("%d", (int)g_store.recent.size()), OP_RECENT));
    p.rows.push_back(open_row("Popular", "voted up by listeners", OP_POPULAR));
    p.rows.push_back(open_row("Trending now", "what the world is tuning in to", OP_TREND));
    p.rows.push_back(open_row("Countries", "a dial for every nation", OP_COUNTRIES));
    p.rows.push_back(open_row("Genres", "jazz, rock, news, talk and more", OP_GENRES));
    p.rows.push_back(open_row("Search by name", "type with the keyboard", OP_SEARCH));
    p.rows.push_back(open_row("Surprise me", "a station picked at random", OP_RANDOM));
    p.rows.push_back(open_row("Set-up", "sound, screen, credits", OP_SETTINGS));
}

void fill_settings(Page& p)
{
    p.rows.clear();
    Row a; a.kind = R_SET; a.id = SET_NOISE; a.text = "Static between stations"; a.detail = g_store.tuning_noise ? "On" : "Off"; p.rows.push_back(a);
    Row b; b.kind = R_SET; b.id = SET_BUFFER; b.text = "Buffer before the sound starts"; b.detail = store_buffer_name(g_store.buffer_idx); p.rows.push_back(b);
    Row c; c.kind = R_SET; c.id = SET_BLANK; c.text = "Darken the screen when idle"; c.detail = store_blank_name(g_store.blank_idx); p.rows.push_back(c);
    Row d; d.kind = R_SET; d.id = SET_CLEAR_RECENT; d.text = "Forget the recently played list"; d.detail = strf("%d stations", (int)g_store.recent.size()); p.rows.push_back(d);
    p.rows.push_back(open_row("About Longwave", "credits and licences", OP_ABOUT));
}

void fill_about(Page& p)
{
    p.rows.clear();
    const char* L[] = {
        "Longwave " APP_VERSION " is an internet radio set for the PlayStation 4, made for GoldHEN.",
        "",
        "Stations: radio-browser.info, a free directory kept by its listeners. Votes and clicks are theirs.",
        "MP3: minimp3 (public domain).  AAC and HE-AAC: Fraunhofer FDK AAC (its licence is in the README).",
        "Lettering: Limelight, Barlow Condensed and Jost, under the SIL Open Font Licence.",
        "Also: mbedTLS, cJSON and the stb libraries.  Built with the OpenOrbis toolchain.",
        "",
        "Not affiliated with Sony or with any station.  Source and releases: github.com/GeorgeAndreouGA/goldhen-garage",
    };
    for (const char* l : L) p.rows.push_back(text_row(l));
}

void request_stations(Page& p, bool append)
{
    p.loading = true;
    p.err.clear();
    if (!append) { p.rows.clear(); p.sel = p.top = 0; p.q.offset = 0; }
    p.serial = g_next_serial++;
    start_job(p.serial, J_STATIONS, p.q, append);
}

void push_page(const Page& p) { g_pages.push_back(p); }

// The next 200 from the directory. The page's offset only moves on when they arrive, so a failed request skips nothing.
void load_more(Page& p)
{
    Query q = p.q;
    q.offset += q.limit;
    p.loading = true;
    p.err.clear();
    p.serial = g_next_serial++;
    start_job(p.serial, J_STATIONS, q, true);
}

void open_stations_page(const std::string& crumb, const std::string& title, const Query& q)
{
    Page p; p.kind = PG_STATIONS; p.crumb = crumb; p.title = title; p.q = q; p.q.limit = 200;
    request_stations(p, false);
    push_page(p);
}

void open_favs_page(bool recent)
{
    Page p; p.kind = recent ? PG_STATIONS : PG_FAVS;
    p.crumb = "THE STATION BOOK";
    p.title = recent ? "Recently played" : "Favourites";
    p.empty_note = recent ? "Nothing played yet. Stations you listen to show up here." : "Nothing kept yet. Press Square on a station to keep it.\nThe first eight sit on the preset keys.";
    for (auto& s : (recent ? g_store.recent : g_store.favs)) p.rows.push_back(station_row(s));
    push_page(p);
}

void open_countries()
{
    Page p; p.kind = PG_LIST; p.crumb = "THE STATION BOOK"; p.title = "Countries";
    if (g_countries_loaded) { for (auto& c : g_countries) { Row r = open_row(shown(c.name), stations_text(c.count), OP_COUNTRY, c.code); p.rows.push_back(r); } }
    else { p.loading = true; p.serial = g_next_serial++; start_job(p.serial, J_COUNTRIES, Query(), false); }
    push_page(p);
}
void open_genres()
{
    Page p; p.kind = PG_LIST; p.crumb = "THE STATION BOOK"; p.title = "Genres";
    if (g_genres_loaded) { for (auto& c : g_genres) { std::string nm = title_case(c.name); p.rows.push_back(open_row(nm, stations_text(c.count), OP_TAG, c.code)); } }
    else { p.loading = true; p.serial = g_next_serial++; start_job(p.serial, J_TAGS, Query(), false); }
    push_page(p);
}

void open_book()
{
    ui_snapshot(g_fade_snap);
    g_fade_t0 = now_s();
    g_screen = S_BOOK;
    if (g_pages.empty()) { Page p; p.kind = PG_ROOT; p.title = "Station Book"; p.crumb = "LONGWAVE"; fill_root(p); g_pages.push_back(p); }
}
void close_book()
{
    ui_snapshot(g_fade_snap);
    g_fade_t0 = now_s();
    g_screen = S_TUNER;
    g_pages.clear();
}

void open_settings()
{
    if (g_screen != S_BOOK) open_book();
    Page p; p.kind = PG_SETTINGS; p.crumb = "THE STATION BOOK"; p.title = "Set-up";
    fill_settings(p);
    push_page(p);
}

void surprise()
{
    toast("Searching the airwaves\xE2\x80\xA6", 4);
    Query q; q.kind = Q_RANDOM; q.limit = 24;
    g_surprise_serial = g_next_serial++;
    start_job(g_surprise_serial, J_SURPRISE, q, false);
}

// the stations of a page, as a dial list; returns where `row` sits in it
int page_to_dial(const Page& p, int row, std::vector<Station>& out)
{
    int at = 0;
    for (int i = 0; i < (int)p.rows.size(); i++) {
        if (p.rows[i].kind != R_STATION) continue;
        if (i == row) at = (int)out.size();
        out.push_back(p.rows[i].st);
    }
    return at;
}

void book_activate()
{
    Page& p = g_pages.back();
    if (p.rows.empty() || p.sel >= (int)p.rows.size()) return;
    Row r = p.rows[p.sel];
    audio_click(0.6f);
    if (r.kind == R_STATION) {
        std::vector<Station> list;
        int at = page_to_dial(p, p.sel, list);
        std::string title = p.kind == PG_FAVS ? "FAVOURITES" : upper(p.title);
        if (p.q.kind == Q_SEARCH) title = "SEARCH: " + upper(p.q.arg);
        dial_set(list, at, title, true);
        close_book();
    } else if (r.kind == R_OPEN) {
        Query q;
        switch (r.id) {
        case OP_FAVS: open_favs_page(false); break;
        case OP_RECENT: open_favs_page(true); break;
        case OP_POPULAR: q.kind = Q_VOTES; open_stations_page("THE STATION BOOK", "Popular", q); break;
        case OP_TREND: q.kind = Q_TREND; open_stations_page("THE STATION BOOK", "Trending now", q); break;
        case OP_COUNTRIES: open_countries(); break;
        case OP_GENRES: open_genres(); break;
        case OP_SEARCH: {
            std::string text;
            if (ui_text_input("Search stations by name", text)) {
                text = trim(text);
                if (!text.empty()) { q.kind = Q_SEARCH; q.arg = text; open_stations_page("SEARCH", "\xE2\x80\x9C" + text + "\xE2\x80\x9D", q); }
            }
            break;
        }
        case OP_RANDOM: surprise(); break;
        case OP_SETTINGS: { Page s; s.kind = PG_SETTINGS; s.crumb = "THE STATION BOOK"; s.title = "Set-up"; fill_settings(s); push_page(s); break; }
        case OP_ABOUT: { Page s; s.kind = PG_ABOUT; s.crumb = "SET-UP"; s.title = "About Longwave"; fill_about(s); push_page(s); break; }
        case OP_COUNTRY: q.kind = Q_COUNTRY; q.arg = r.arg; open_stations_page("COUNTRIES", r.text, q); break;
        case OP_TAG: q.kind = Q_TAG; q.arg = r.arg; open_stations_page("GENRES", r.text, q); break;
        }
    } else if (r.kind == R_SET) {
        switch (r.id) {
        case SET_NOISE: g_store.tuning_noise = !g_store.tuning_noise; break;
        case SET_BUFFER: g_store.buffer_idx = (g_store.buffer_idx + 1) % store_buffer_count(); break;
        case SET_BLANK: g_store.blank_idx = (g_store.blank_idx + 1) % store_blank_count(); break;
        case SET_CLEAR_RECENT: g_store.recent.clear(); toast("Recently played cleared"); break;
        }
        fill_settings(p);
        save_soon();
    }
}

void book_back()
{
    if (g_pages.size() <= 1) { close_book(); return; }
    g_pages.pop_back();
    audio_click(0.5f);
    if (g_pages.back().kind == PG_ROOT) fill_root(g_pages.back());
}

void book_move(int d)
{
    Page& p = g_pages.back();
    int n = (int)p.rows.size();
    if (n == 0) return;
    int s = p.sel;
    int step = d > 0 ? 1 : -1;
    int cnt = d > 0 ? d : -d;
    for (int k = 0; k < cnt; k++) {
        int nx = s + step;
        // skip the plain text rows
        while (nx >= 0 && nx < n && p.rows[nx].kind == R_TEXT) nx += step;
        if (nx < 0 || nx >= n) break;
        s = nx;
    }
    if (s != p.sel) audio_click(0.18f);
    p.sel = s;
    if (p.sel < p.top) p.top = p.sel;
    if (p.sel >= p.top + BK_VIS) p.top = p.sel - BK_VIS + 1;
    // the directory pages in 200 at a time
    if (p.kind == PG_STATIONS && p.more && !p.loading && p.sel >= n - 4) load_more(p);
}

// The list the dial opens with: the most voted stations.
void request_startup_list()
{
    Query q; q.kind = Q_VOTES; q.limit = 120;
    start_job(SERIAL_STARTUP, J_STATIONS, q, false);
}

// results coming back from the directory
void take_results()
{
    std::vector<JobResult> got;
    {
        Guard g(g_jm);
        got.swap(g_results);
    }
    for (auto& r : got) {
        if (r.serial == SERIAL_STARTUP) {
            if ((!r.ok || r.st.empty()) && g_dial_startup) {
                g_startup_err = r.err.empty() ? "it sent no stations" : r.err;
                g_startup_retry_at = now_s() + std::min(60, 5 << std::min(g_startup_fails, 4));
                g_startup_fails++;
                logf("startup list: %s", g_startup_err.c_str());
            } else if (g_dial_startup) {
                g_startup_err.clear();
                if (g_dial.empty()) { g_dial = r.st; g_idx = 0; g_dial_pos = 0; g_dial_title = "POPULAR"; }
                else {
                    for (auto& s : r.st) if (store_find(g_dial, s) < 0) g_dial.push_back(s);
                    g_dial_title = "POPULAR";
                }
            }
            continue;
        }
        if (r.kind == J_SURPRISE) {
            if (r.serial != g_surprise_serial) continue;   // something else was chosen meanwhile, or the set was switched off
            g_surprise_serial = 0;
            if (!r.ok || r.st.empty()) { toast("The directory did not answer. Try again.", 3); continue; }
            // the best-voted of the batch keeps the dial from landing on dead air every time
            int best = 0;
            for (int i = 1; i < (int)r.st.size(); i++) if (r.st[i].votes > r.st[best].votes) best = i;
            dial_set(r.st, best, "SURPRISE", true);
            if (g_screen == S_BOOK) close_book();
            continue;
        }
        Page* p = nullptr;
        for (auto& pg : g_pages) if (pg.serial == r.serial) p = &pg;
        if (!p) {
            if (r.kind == J_COUNTRIES && r.ok) { g_countries = r.nc; g_countries_loaded = true; }
            if (r.kind == J_TAGS && r.ok) { g_genres = r.nc; g_genres_loaded = true; }
            continue;
        }
        p->loading = false;
        if (!r.ok) { p->err = r.err.empty() ? "no answer" : r.err; continue; }
        if (r.kind == J_COUNTRIES) {
            g_countries = r.nc; g_countries_loaded = true;
            for (auto& c : r.nc) p->rows.push_back(open_row(shown(c.name), stations_text(c.count), OP_COUNTRY, c.code));
        } else if (r.kind == J_TAGS) {
            g_genres = r.nc; g_genres_loaded = true;
            for (auto& c : r.nc) {
                std::string nm = title_case(c.name);
                p->rows.push_back(open_row(nm, stations_text(c.count), OP_TAG, c.code));
            }
        } else {
            for (auto& s : r.st) p->rows.push_back(station_row(s));
            p->q.offset = r.offset;
            p->more = r.more;
            if (p->rows.empty() && !p->more) p->empty_note = "No stations found.";
            if (p->rows.empty() && p->more) load_more(*p);   // a whole page of formats the radio cannot play: ask for the next
        }
    }
}

// ---- drawing

// a little printed dial that a needle sweeps across while the directory is asked
void draw_waiting(const char* line, double t)
{
    int cx = BK_GL_X + BK_GL_W / 2, cy = BK_GL_Y + 440;
    ui_fill(cx - 300, cy, 600, 2, ARGB(200, 43, 27, 14));
    for (int i = 0; i <= 30; i++) ui_line((float)(cx - 300 + i * 20), (float)cy + 2, (float)(cx - 300 + i * 20), (float)cy + (i % 5 == 0 ? 26 : 12), i % 5 == 0 ? 2.0f : 1.2f, ARGB(190, 43, 27, 14));
    float sweep = 0.5f + 0.5f * (float)sin(t * 1.9);
    float nx = cx - 300 + 600 * sweep;
    ui_line(nx + 5, (float)cy - 36, nx + 5, (float)cy + 50, 4.0f, ARGB(46, 60, 25, 0));
    ui_line(nx, (float)cy - 40, nx, (float)cy + 46, 3.0f, C_NEEDLE);
    ui_text_center(cx, cy + 90, line, 34, INK_SOFT, F_COND_LIGHT);
}

void draw_row(const Page& p, int i, int y, bool sel)
{
    const Row& r = p.rows[i];
    int w = BK_R - BK_L;
    if (sel && r.kind != R_TEXT) {
        ui_rrect(BK_L - 16, y + 2, w + 32, BK_ROW_H - 4, 5, ARGB(70, 170, 100, 14));
        ui_rrect_outline(BK_L - 16, y + 2, w + 32, BK_ROW_H - 4, 5, 1.2f, ARGB(110, 120, 70, 10));
        float tri[] = {(float)BK_L - 44, (float)y + 14, (float)BK_L - 44, (float)y + 42, (float)BK_L - 24, (float)y + 28};
        ui_poly(tri, 3, C_NEEDLE);
    }
    int face = sel ? F_COND_BOLD : F_COND;
    uint32_t ink = sel ? INK : ARGB(225, 52, 34, 16);
    int ty = y + 9;
    if (r.kind == R_TEXT) {
        ui_text(BK_L, y + 12, r.text, 28, INK_SOFT, F_COND_LIGHT);
        return;
    }
    if (r.kind == R_STATION) {
        bool fav = store_find(g_store.favs, r.st) >= 0;
        if (fav) {   // a little brass-red star
            float cx = (float)BK_L + 12, cy = (float)y + 28;
            float pts[20];
            for (int k = 0; k < 10; k++) { float a = -PI_F / 2 + k * PI_F / 5; float rr = (k & 1) ? 4.6f : 11.f; pts[k * 2] = cx + cosf(a) * rr; pts[k * 2 + 1] = cy + sinf(a) * rr; }
            ui_poly(pts, 10, C_NEEDLE);
        }
        int nx = BK_L + 38;
        int right_w = 230, mid_w = 330;
        std::string name = ui_fit(r.text, 34, face, w - 38 - right_w - mid_w - 30);
        int nw = ui_text_width(name, 34, face);
        ui_text(nx, ty, name, 34, ink, face);
        std::string where = r.st.country.empty() ? "" : shown(country_name_title(r.st.country));
        std::string fmt = r.st.codec == "UNKNOWN" ? "" : r.st.codec;
        if (r.st.hls) fmt = "HLS";
        if (!fmt.empty() && r.st.bitrate > 0) fmt += strf("  %d", r.st.bitrate);
        int mx = BK_R - right_w - mid_w;
        if (mx - (nx + nw) > 40) ui_dotted((float)nx + nw + 14, (float)y + 38, (float)mx - 14, (float)y + 38, 1.1f, 7.0f, ARGB(110, 43, 27, 14));
        if (!where.empty()) ui_text(mx, ty + 2, ui_fit(where, 28, F_COND_LIGHT, mid_w - 12), 28, INK_SOFT, F_COND_LIGHT);
        if (!fmt.empty()) ui_text_right(BK_R, ty + 8, upper(fmt), 15, INK_SOFT, F_LABEL, 3);
        return;
    }
    // entries and settings: a name, a dotted leader, a value
    std::string label = ui_fit(r.text, 36, face, 760);
    int lw = ui_text_width(label, 36, face);
    ui_text(BK_L + 4, y + 7, label, 36, ink, face);
    if (!r.detail.empty()) {
        bool setting = r.kind == R_SET;
        std::string d = setting ? (sel ? "\xE2\x80\xB9  " + r.detail + "  \xE2\x80\xBA" : r.detail) : r.detail;
        int dw = ui_text_width(d, setting ? 32 : 26, setting ? F_COND_BOLD : F_COND_LIGHT);
        int gx0 = BK_L + 4 + lw + 16, gx1 = BK_R - dw - 18;
        if (gx1 - gx0 > 30) ui_dotted((float)gx0, (float)y + 38, (float)gx1, (float)y + 38, 1.1f, 7.0f, ARGB(110, 43, 27, 14));
        ui_text_right(BK_R, y + (setting ? 11 : 13), d, setting ? 32 : 26, setting ? ink : INK_SOFT, setting ? F_COND_BOLD : F_COND_LIGHT);
    } else if (r.kind == R_OPEN && sel) {
        ui_text_right(BK_R, y + 12, "\xE2\x80\xBA", 34, INK_SOFT, F_COND_BOLD);
    }
}

void draw_book(double t)
{
    ui_begin_frame(g_bg_book);
    if (g_pages.empty()) return;
    Page& p = g_pages.back();
    ui_clip(BK_GL_X, BK_GL_Y, BK_GL_W, BK_GL_H);
    // head: where we are, the title in the set's own lettering, how many there are
    ui_text(BK_L, BK_GL_Y + 36, p.crumb, 14, INK_SOFT, F_LABEL, 0, 5);
    ui_text(BK_L, BK_GL_Y + 56, ui_fit(p.title, 46, F_BRAND, 1000, 1), 46, INK, F_BRAND, 0, 1);
    int count = 0;
    for (auto& r : p.rows) if (r.kind != R_TEXT) count++;
    if (p.kind == PG_STATIONS || p.kind == PG_FAVS || p.kind == PG_LIST) {
        std::string c = strf("%d%s %s", count, p.more ? "+" : "", p.kind == PG_LIST ? "ENTRIES" : count == 1 ? "STATION" : "STATIONS");
        if (p.loading || count > 0) ui_text_right(BK_R, BK_GL_Y + 78, c, 15, INK_SOFT, F_LABEL, 4);
    }
    ui_fill(BK_L, BK_GL_Y + 126, BK_R - BK_L, 2, ARGB(185, 43, 27, 14));
    ui_fill(BK_L, BK_GL_Y + 132, BK_R - BK_L, 1, ARGB(120, 43, 27, 14));

    int n = (int)p.rows.size();
    if (n == 0 && p.loading) draw_waiting(p.kind == PG_LIST ? "Reading the directory\xE2\x80\xA6" : "Tuning in to the directory\xE2\x80\xA6", t);
    else if (n == 0 && !p.err.empty()) {
        ui_text_center((BK_L + BK_R) / 2, BK_GL_Y + 360, "The station directory did not answer.", 40, RGB(0x9A, 0x22, 0x14), F_COND_BOLD);
        ui_text_center((BK_L + BK_R) / 2, BK_GL_Y + 420, ui_fit(p.err, 28, F_COND_LIGHT, 1300), 28, INK_SOFT, F_COND_LIGHT);
        ui_text_center((BK_L + BK_R) / 2, BK_GL_Y + 480, "Check the console's internet connection. Circle goes back.", 28, INK_SOFT, F_COND_LIGHT);
    } else if (n == 0) {
        std::string note = p.empty_note.empty() ? "Nothing here." : p.empty_note;
        int y = BK_GL_Y + 360;
        size_t a = 0;
        while (a <= note.size()) {
            size_t e = note.find('\n', a);
            if (e == std::string::npos) e = note.size();
            ui_text_center((BK_L + BK_R) / 2, y, note.substr(a, e - a), 34, INK_SOFT, F_COND_LIGHT);
            y += 48;
            a = e + 1;
        }
    } else {
        for (int k = 0; k < BK_VIS; k++) {
            int i = p.top + k;
            if (i >= n) break;
            if (p.kind == PG_FAVS && i == KEY_N) {   // the line under the last preset key
                int ly = BK_ROW0 + k * BK_ROW_H;
                ui_fill(BK_L, ly + 1, BK_R - BK_L, 2, ARGB(170, 43, 27, 14));
                ui_text_right(BK_R, ly - 18, "BELOW THIS LINE: OFF THE KEYS", 12, INK_SOFT, F_LABEL, 3);
            }
            draw_row(p, i, BK_ROW0 + k * BK_ROW_H, i == p.sel);
        }
        if (p.loading) {
            int y = BK_ROW0 + std::min(n - p.top, BK_VIS) * BK_ROW_H;
            if (y < BK_GL_Y + BK_GL_H - 70) ui_text(BK_L + 38, y + 8, "More stations arriving\xE2\x80\xA6", 28, INK_FAINT, F_COND_LIGHT);
        }
        if (!p.err.empty()) ui_text_right(BK_R, BK_GL_Y + BK_GL_H - 60, "The directory stopped answering: " + p.err, 18, RGB(0x9A, 0x22, 0x14), F_COND);
        // slider
        if (n > BK_VIS) {
            int sx = BK_R + 38, sy = BK_ROW0 + 6, sh = BK_VIS * BK_ROW_H - 12;
            ui_rrect(sx - 2, sy, 5, sh, 2, ARGB(90, 43, 27, 14));
            int th = std::max(30, sh * BK_VIS / n);
            int ty = sy + (int)((long long)(sh - th) * p.top / std::max(1, n - BK_VIS));
            ui_rrect_vgrad(sx - 6, ty, 13, th, 5, RGB(0xEE, 0xD6, 0x8C), RGB(0x8E, 0x6A, 0x24));
            ui_rrect_outline(sx - 6, ty, 13, th, 5, 1.0f, ARGB(170, 50, 30, 6));
        }
    }
    ui_unclip();

    static const LegendItem items_station[] = {
        {1, nullptr, "BROWSE"}, {-1, "L1 R1", "PAGE"}, {2, nullptr, "PLAY"}, {3, nullptr, "KEEP"}, {5, nullptr, "BACK"},
    };
    static const LegendItem items_menu[] = {
        {1, nullptr, "BROWSE"}, {-1, "L1 R1", "PAGE"}, {2, nullptr, "OPEN"}, {5, nullptr, "BACK"}, {-1, "OPTIONS", "SET-UP"},
    };
    static const LegendItem items_favs[] = {
        {1, nullptr, "BROWSE"}, {2, nullptr, "PLAY"}, {3, nullptr, "REMOVE"}, {4, nullptr, "TO KEY 1"}, {5, nullptr, "BACK"},
    };
    static const LegendItem items_set[] = {
        {1, nullptr, "BROWSE"}, {0, nullptr, "CHANGE"}, {2, nullptr, "SELECT"}, {5, nullptr, "BACK"},
    };
    static const LegendItem items_about[] = {{5, nullptr, "BACK"}};
    bool stations_here = p.kind == PG_STATIONS;
    if (p.kind == PG_ABOUT) legend(BK_LEG_X, BK_LEG_Y, BK_LEG_W, BK_LEG_H, items_about, 1);
    else if (p.kind == PG_SETTINGS) legend(BK_LEG_X, BK_LEG_Y, BK_LEG_W, BK_LEG_H, items_set, 4);
    else if (p.kind == PG_FAVS) legend(BK_LEG_X, BK_LEG_Y, BK_LEG_W, BK_LEG_H, items_favs, 5);
    else if (stations_here) legend(BK_LEG_X, BK_LEG_Y, BK_LEG_W, BK_LEG_H, items_station, 5);
    else legend(BK_LEG_X, BK_LEG_Y, BK_LEG_W, BK_LEG_H, items_menu, 5);

    if (g_toast_until > t) {
        float k = clampf((float)(g_toast_until - t) / 0.3f, 0, 1);
        int w = ui_text_width(upper(g_toast), 16, F_LABEL, 3) + 56;
        int bx = BK_GL_X + BK_GL_W / 2 - w / 2, by = BK_GL_Y + BK_GL_H - 62;
        ui_shadow(bx, by, w, 36, 4, 10, 4, (int)(130 * k));
        ui_rrect(bx, by, w, 36, 4, with_alpha(RGB(0xF0, 0xE4, 0xBE), k));
        ui_rrect_outline(bx, by, w, 36, 4, 1.6f, with_alpha(RGB(0x8E, 0x6A, 0x24), k));
        ui_text_center(BK_GL_X + BK_GL_W / 2, by + 9, upper(g_toast), 16, with_alpha(INK, k), F_LABEL, 3);
    }
}

// ---------------------------------------------------------------- the dark screen (keeps a TV from burning in)

Layer g_black;
void draw_blank(double t)
{
    ui_begin_frame(g_black);
    // a dim line that moves to a new place every minute
    uint32_t h = ui_hash((int)(t / 60), 7);
    int x = 120 + (int)(h % 1100), y = 160 + (int)((h >> 12) % 700);
    StreamInfo si = stream_info();
    std::string a = g_power && dial_valid() ? shown_name(dial_station()) : "Longwave";
    ui_text(x, y, ui_fit(a, 34, F_COND, 640), 34, ARGB(255, 120, 98, 52), F_COND);
    if (g_power && si.state == ST_PLAYING && !si.title.empty()) ui_text(x, y + 44, ui_fit(shown(si.title), 24, F_COND_LIGHT, 640), 24, ARGB(255, 82, 66, 36), F_COND_LIGHT);
    ui_text(x, y + 84, clock_text(), 22, ARGB(255, 82, 66, 36), F_LABEL, 0, 3);
}

// ---------------------------------------------------------------- input

void handle_tuner(uint32_t b)
{
    if (!g_power) {
        if (b & (BTN_CIRCLE | BTN_CROSS)) power_set(true);
        else if (b & BTN_OPTIONS) open_settings();
        return;
    }
    if (b & BTN_LEFT) tune_step(-1);
    if (b & BTN_RIGHT) tune_step(+1);
    if (b & BTN_L2) tune_by(-10);
    if (b & BTN_R2) tune_by(+10);
    if (b & BTN_UP) { set_volume(g_store.volume + 0.05f); toast(strf("Volume %.1f", g_store.volume * 10), 1.1); }
    if (b & BTN_DOWN) { set_volume(g_store.volume - 0.05f); toast(strf("Volume %.1f", g_store.volume * 10), 1.1); }
    if (b & BTN_L1) step_preset(-1);
    if (b & BTN_R1) step_preset(+1);
    if (b & BTN_CROSS) open_book();
    if (b & BTN_SQUARE) { if (dial_valid()) toggle_favourite(dial_station()); }
    if (b & BTN_TRIANGLE) step_sleep();
    if (b & BTN_CIRCLE) power_set(false);
    if (b & BTN_OPTIONS) open_settings();
    if (b & BTN_TOUCH) surprise();
}

void handle_book(uint32_t b)
{
    if (g_pages.empty()) { close_book(); return; }
    Page& p = g_pages.back();
    if (b & BTN_UP) book_move(-1);
    if (b & BTN_DOWN) book_move(+1);
    if (b & (BTN_L1 | BTN_L2)) book_move(-BK_VIS);
    if (b & (BTN_R1 | BTN_R2)) book_move(+BK_VIS);
    if ((b & (BTN_LEFT | BTN_RIGHT)) && !p.rows.empty() && p.sel < (int)p.rows.size() && p.rows[p.sel].kind == R_SET) {
        Row& r = p.rows[p.sel];
        int d = (b & BTN_RIGHT) ? 1 : -1;
        if (r.id == SET_BUFFER) g_store.buffer_idx = (g_store.buffer_idx + d + store_buffer_count()) % store_buffer_count();
        else if (r.id == SET_BLANK) g_store.blank_idx = (g_store.blank_idx + d + store_blank_count()) % store_blank_count();
        else if (r.id == SET_NOISE) g_store.tuning_noise = !g_store.tuning_noise;
        else { book_activate(); return; }
        fill_settings(p);
        save_soon();
        audio_click(0.3f);
    }
    if (b & BTN_CROSS) { book_activate(); return; }
    if (b & BTN_CIRCLE) { book_back(); return; }
    if (b & BTN_SQUARE) {
        if (!p.rows.empty() && p.sel < (int)p.rows.size() && p.rows[p.sel].kind == R_STATION) {
            Station st = p.rows[p.sel].st;
            toggle_favourite(st);
            if (p.kind == PG_FAVS) {
                p.rows.erase(p.rows.begin() + p.sel);
                if (p.sel >= (int)p.rows.size()) p.sel = std::max(0, (int)p.rows.size() - 1);
                if (p.top > p.sel) p.top = p.sel;
                if (p.rows.empty()) p.empty_note = "Nothing kept yet. Press Square on a station to keep it.\nThe first eight sit on the preset keys.";
            }
        }
    }
    if ((b & BTN_TRIANGLE) && p.kind == PG_FAVS && p.sel > 0 && p.sel < (int)p.rows.size()) {
        Row r = p.rows[p.sel];
        p.rows.erase(p.rows.begin() + p.sel);
        p.rows.insert(p.rows.begin(), r);
        Station st = g_store.favs[p.sel];
        g_store.favs.erase(g_store.favs.begin() + p.sel);
        g_store.favs.insert(g_store.favs.begin(), st);
        p.sel = 0; p.top = 0;
        toast("Moved to key 1");
        audio_click(0.8f);
        save_soon();
    }
    if (b & BTN_OPTIONS) { if (p.kind != PG_SETTINGS) { Page s; s.kind = PG_SETTINGS; s.crumb = "THE STATION BOOK"; s.title = "Set-up"; fill_settings(s); push_page(s); } }
    if (b & BTN_TOUCH) surprise();
}

} // namespace

// ---------------------------------------------------------------- start-up and the loop

int main()
{
    setvbuf(stdout, NULL, _IONBF, 0);
    std::string err;
    const std::string assets = platform_asset_dir();
    std::string ca_pem;
    bool ca_ok = false;
#ifndef __PS4__
    if (const char* c = getenv("LONGWAVE_CA")) ca_ok = read_text_file(c, ca_pem);
#endif
    if (!ca_ok) ca_ok = read_text_file(path_join(assets, "cacert.pem"), ca_pem);
    log_init(path_join(platform_data_dir(), "log.txt"));   // first, so that the set-up's own complaints are in it
    bool ok = platform_init(err);
    logf("Longwave %s starting", APP_VERSION);
    std::string uerr;
    if (!ui_init(path_join(assets, "fonts"), uerr)) {
        logf("UI init failed: %s", uerr.c_str());
        platform_notify("Longwave: " + uerr);
        platform_close_app();
        return 1;
    }
    if (!ok) logf("Platform init: %s", err.c_str());
    std::string cerr;
    if (!ca_ok || !net_load_ca(ca_pem, cerr)) logf("CA bundle: %s", ca_ok ? cerr.c_str() : "cacert.pem missing from the package");

    // the cabinet fronts: pictures in the package, or painted now if they are missing
    double t_art = now_s();
    if (!ui_load_picture(path_join(assets, "tuner.jpg"), g_bg_tuner)) { logf("painting the tuner"); g_bg_tuner = ui_new_layer(); art_paint_tuner(g_bg_tuner); }
    if (!ui_load_picture(path_join(assets, "book.jpg"), g_bg_book)) { logf("painting the book"); g_bg_book = ui_new_layer(); art_paint_book(g_bg_book); }
    g_black = ui_new_layer();
    g_fade_snap = ui_new_layer();
    logf("art ready in %.2f s", now_s() - t_art);

    store_load(g_store);
    audio_set_volume(g_store.volume);
    bool sound = audio_start();
    stream_init();
    if (!sound) toast("The console gave no sound output", 8);

    if (g_store.has_last) {
        int fi = store_find(g_store.favs, g_store.last);
        if (fi >= 0) dial_set(g_store.favs, fi, "FAVOURITES", false);
        else { dial_set(std::vector<Station>{g_store.last}, 0, "LAST HEARD", false); g_dial_startup = true; }
        start_station(dial_station());
    } else g_dial_startup = true;
    if (g_dial_startup) request_startup_list();

    double t_prev = now_s();
    g_perf_t0 = t_prev;   // (it started at 0, so the first "frames:" line in the log showed the console's uptime / 600)
    g_last_input = t_prev;
    bool splash_hidden = false;
    bool hold = false;
    std::string hold_what;
    double hold_until = 0;
    for (;;) {
        double t = now_s();
        double dt = std::min(0.1, t - t_prev);
        t_prev = t;
        g_frame++;

        uint32_t b = hold ? 0 : ui_buttons();
        std::string cmd;
        while (ui_script_command(cmd)) {   // host test scripts: "!wait-playing", "!wait-list", "!wait-dial", "!pause"
            if (cmd.rfind("wait-", 0) == 0) { hold = true; hold_what = cmd.substr(5); hold_until = t + 25; }
        }
        if (hold) {
            StreamInfo si = stream_info();
            bool done = (hold_what == "playing" && (si.state == ST_PLAYING || si.state == ST_ERROR)) ||
                        (hold_what == "list" && (g_pages.empty() || !g_pages.back().loading)) ||
                        (hold_what == "dial" && !g_dial.empty()) || t > hold_until;
            if (done) hold = false;
        }
        take_results();

        if (b) {
            g_last_input = t;
            if (g_blank) { g_blank = false; b = 0; }
        }
        if (b) {
            if (g_screen == S_TUNER) handle_tuner(b);
            else handle_book(b);
        }

        // things that happen with time
        audio_set_static_enabled(g_store.tuning_noise);
        if (g_startup_retry_at > 0 && t >= g_startup_retry_at) {
            g_startup_retry_at = 0;
            if (g_dial_startup) request_startup_list();
        }
        if (g_pending_at > 0) {
            audio_set_static(0.45f);
            if (t >= g_pending_at) settle_now();
        }
        if (g_sleep_end > 0) {
            double rem = g_sleep_end - t;
            if (rem <= 0) { power_set(false); audio_set_master(1.0f); }
            else audio_set_master(rem < 60 ? (float)(rem / 60.0) : 1.0f);
        } else audio_set_master(1.0f);
        if (g_store_dirty > 0 && t >= g_store_dirty) { g_store_dirty = 0; store_save(g_store); }
        {
            StreamInfo si = stream_info();
            if (g_power && g_pending_at == 0 && si.state == ST_PLAYING && si.generation != g_click_gen) {
                g_click_gen = si.generation;
                if (!g_playing_uuid.empty()) rb_click_async(g_playing_uuid);
            }
        }
        g_power_k += ((g_power ? 1.0f : 0.0f) - g_power_k) * (1.0f - expf(-(float)dt * 6.0f));
        // the needle glides to the chosen station
        g_dial_pos += ((float)g_idx - g_dial_pos) * (1.0f - expf(-(float)dt * 12.0f));
        if (fabsf((float)g_idx - g_dial_pos) < 0.002f) g_dial_pos = (float)g_idx;

        int blank_min = store_blank_minutes(g_store.blank_idx);
        if (!g_power && (blank_min == 0 || blank_min > 2)) blank_min = 2;
        if (blank_min > 0 && t - g_last_input > blank_min * 60.0 && !hold) g_blank = true;

        double t_draw0 = now_s();
        if (g_blank) draw_blank(t);
        else {
            if (g_screen == S_TUNER) draw_tuner(t, dt);
            else draw_book(t);
            double since = t - g_fade_t0;
            if (since < 0.28) ui_blend_layer(g_fade_snap, (int)(256 * (1.0 - since / 0.28)));
        }
        g_draw_ms += (now_s() - t_draw0) * 1000.0;
        ui_end_frame();
        if (g_frame % 600 == 0) {
            logf("frames: %.1f ms drawing, %.1f ms per frame (%d fps)", g_draw_ms / 600, (now_s() - g_perf_t0) * 1000.0 / 600, (int)(600 / std::max(0.001, now_s() - g_perf_t0)));
            g_draw_ms = 0;
            g_perf_t0 = now_s();
        }
        if (!splash_hidden) { platform_hide_splash(); splash_hidden = true; }
    }
    return 0;
}
