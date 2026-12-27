// Handset - what the app knows: titles, notes, transfers, who is connected. Shared by the TV pages and the web server.
#pragma once

#include "common.h"
#include "print.h"
#include <pthread.h>
#include <deque>

struct Lock {
    pthread_mutex_t* m;
    explicit Lock(pthread_mutex_t& mu) : m(&mu) { pthread_mutex_lock(m); }
    ~Lock() { pthread_mutex_unlock(m); }
};

struct Game {
    std::string id, name, cat, dir;      // dir = the appmeta folder (param.sfo, icon0.png)
    bool icon_ready = false;
    std::shared_ptr<const std::string> icon;   // the icon as game_icon_rgb() makes it (null if there is none)
};

// What the phone app keeps as its copy of one title: versions, patch and add-ons (see library_scan()).
struct Dlc { std::string id, name; uint64_t size = 0; };
struct LibEntry {
    std::string id, name, cat;
    std::string app_ver, ver, sys_ver;   // "01.05", "01.00", "5.05" (empty when the console doesn't say)
    uint64_t size = 0;                   // the game's own files
    bool patch = false;
    uint64_t patch_size = 0;
    std::vector<Dlc> dlc;
};

struct Note {
    int id = 0;
    int64_t ts = 0;
    bool from_phone = true;
    std::string who, text;
};

struct Transfer {
    int id = 0;
    std::string name, where, who;        // file name, destination label, device
    uint64_t total = 0, done = 0;
    double t0 = 0, t_last = 0;
    bool finished = false, failed = false;
    std::string err, path;               // path = final location on the console
};

struct Event {
    int64_t ts = 0;
    int colour = W;
    std::string text;
    double born = 0;
};

struct Client {
    std::string ip, name;
    double last_seen = 0, first_seen = 0;
    bool gone = false;
};

struct Root {
    std::string id, label, path;        // path as the console sees it
    bool write = false;
    uint64_t free_b = 0, total_b = 0;
};

struct App {
    pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER;
    std::string key, ip, fw;
    int port = 7410;
    std::string self_title = "HNDS00001";
    std::vector<Game> games;
    double games_scanned = 0;
    std::deque<Note> notes;
    int next_note = 1;
    std::vector<Transfer> transfers;
    int next_transfer = 1;
    std::deque<Event> events;
    std::vector<Client> clients;
    std::string launching;               // title being launched (cleared on failure)
    double launch_t = 0;
    uint32_t rev = 1;                    // bumped on every change the TV should redraw for
    int bad_keys = 0;
    double started = 0;
    int tz_min = 0;                      // phone's offset from UTC, so the TV clock shows local time
    bool tz_known = false;
};
extern App g;

double now_s();   // seconds since the app started
std::string clock_hhmm();

void app_init(const std::string& ip, int port);
std::string make_key();                  // six digits
void app_new_key();

void ev_add(const std::string& text, int colour = W);
void touch_rev();

// ---- titles
void games_scan(bool force = false);
bool game_find(const std::string& id, Game& out);
// Every launchable title with its versions, patch and add-ons. Reads a few folders per title, so call it on request only.
// The answer is kept for 8 seconds so several pages asking together share one pass; `fresh` skips that.
std::vector<LibEntry> library_scan(bool fresh = false);
// Loads the icons (shrunk, for the TV to print as halftone) in the background.
void games_load_icons_async();
bool app_launch(const std::string& id, const std::string& who, std::string& err);

// ---- notes
void notes_load();
int note_add(bool from_phone, const std::string& who, const std::string& text);
void note_delete(int id);

// ---- clients
void client_seen(const std::string& ip, const std::string& ua);
int clients_online();

// ---- files
std::vector<Root> roots_list(bool with_space);
// Resolves a path the phone sent (or ""), refusing anything that isn't under a known root or that climbs out with "..".
bool path_allowed(const std::string& p, bool write);
std::string clean_name(const std::string& n);
std::string pretty_ua(const std::string& ua);

struct Capture { std::string path, name; uint64_t size = 0; int64_t mtime = 0; bool video = false; };
std::vector<Capture> captures_list(int max, const std::string& kind = "");   // kind: "photo", "video" or both
// A picture shrunk to fit maxw x maxh, for the phone to print itself: 4 bytes (width and height, 16-bit little endian) then
// width * height * 3 bytes of RGB. Transparent parts come out white. `real_path` is a path on the console as it is.
bool thumb_rgb(const std::string& real_path, int maxw, int maxh, std::string& out);
bool game_icon_rgb(const std::string& id, std::string& out);

// transfers
int transfer_begin(const std::string& name, const std::string& where, const std::string& who, uint64_t total, uint64_t at);
void transfer_progress(int id, uint64_t done);
void transfer_end(int id, bool ok, const std::string& err, const std::string& final_path);
void transfers_expire();   // uploads that stopped arriving are marked failed
void transfer_forget(const std::string& name, const std::string& where, uint64_t total);   // the phone dropped it
