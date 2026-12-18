// Trophy Book - what the console knows about trophies.
//
// Where it all lives on a PS4 (found by the Apollo and TrophyForge projects, checked against a real console's database):
//   /user/home/<user id, 8 hex digits>/trophy/db/trophy_local.db   SQLite: the games, every trophy, who has it and when (UTC)
//   /user/home/<user id>/trophy/db/trophy_net.db                    Sony's numbers cached when the console was online (maybe rarity)
//   /user/trophy/conf/<NPWR id>/TROPHY.TRP                          the trophy pack: the pictures (PNG, not encrypted)
// The pack's texts and the per-profile "trophy.img" are encrypted; this app does not need them, the database has the texts.
// Nothing here ever writes to the console's files.
#pragma once

#include <map>
#include <memory>

#include "appdb.h"
#include "common.h"
#include "ui.h"   // Img

// Trophy grade as the database stores it.
enum Grade { G_PLATINUM = 1, G_GOLD = 2, G_SILVER = 3, G_BRONZE = 4 };
int grade_points(int grade);              // 300 / 90 / 30 / 15

struct Trophy {
    int id = 0;                // trophy number inside its set (0 = the platinum, usually)
    int group = -1;            // -1 / 0: the game itself, 1...: an extra pack (DLC)
    int grade = G_BRONZE;
    bool hidden = false;       // a secret trophy: the console hides its name and text until it is earned
    bool earned = false;
    int64_t when = 0;          // UTC seconds when earned, 0 if unknown or not earned
    std::string name, desc;
    double rate = -1;          // % of players who have it, when the console has cached Sony's number; -1 = not known
};

struct TrophyGroup {
    int id = -1;
    std::string name;
};

struct SetTotals {
    int n[5] = {0, 0, 0, 0, 0};       // trophies by grade (index = Grade), [0] = all
    int got[5] = {0, 0, 0, 0, 0};     // earned, same indexing
    int points = 0, points_got = 0;
};

struct TrophySet {
    int dbid = 0;                      // id inside trophy_local.db
    std::string npwr;                  // "NPWR13087_00"
    std::string name;
    std::vector<Trophy> t;             // in the game's own order
    std::vector<TrophyGroup> groups;   // base game first
    SetTotals tot;
    int64_t first_when = 0, last_when = 0;     // first and last time anything was earned
    std::string trp;                   // path of TROPHY.TRP, "" when the pack is not on the console

    int percent() const { return tot.n[0] ? tot.got[0] * 100 / tot.n[0] : 0; }
    int left() const { return tot.n[0] - tot.got[0]; }
    bool has_platinum() const { return tot.n[G_PLATINUM] > 0; }
    bool platinum_got() const { return tot.got[G_PLATINUM] > 0; }
    const std::string& group_name(int group_id) const;
    bool multi_group() const { return groups.size() > 1; }
};

struct UserBook {
    int user_id = 0;
    std::string name;                  // console account name
    std::string dir;                   // /user/home/<id>
    std::vector<TrophySet> sets;
    SetTotals tot;
    int64_t last_when = 0;
    bool net_db = false;               // trophy_net.db exists
    int rarity_found = 0;              // how many trophies got a % from trophy_net.db
    std::string net_report;            // what trophy_net.db looked like (for the "what the console said" card)
    std::string local_report;
};

// Users that have a trophy database, the controller's user first.
std::vector<UserBook> trophy_list_users();
// Reads one user's database into `book` (sets sorted: most recently earned first). Returns false and sets err on failure.
bool trophy_load(UserBook& book, std::string& err);

// ---- pictures
// The picture of trophy `id` (or the set's own cover for id = -1) scaled to size x size, from the set's TROPHY.TRP.
// Returns nullptr when the pack or the picture is missing. The result lives in a small cache.
const Img* trophy_picture(const TrophySet& s, int id, int size);
void trophy_pictures_clear();
// Entries of a TROPHY.TRP held in memory (exposed for tests).
struct TrpEntry { std::string name; uint64_t off = 0, size = 0; uint32_t flags = 0; };
bool trp_parse(const std::string& header, std::vector<TrpEntry>& out);

// ---- the hunt list: the player's own marks and notes, kept in /data/trophybook/hunt.tsv
struct HuntMark { bool want = false; std::string note; };
void hunt_load(const std::string& path);
HuntMark hunt_get(const std::string& npwr, int trophy_id);
void hunt_set(const std::string& npwr, int trophy_id, const HuntMark& m);
// Every marked trophy (want or a note), keyed "npwr#id".
std::vector<std::pair<std::string, int>> hunt_all();
std::string hunt_key(const std::string& npwr, int id);

// Small helpers the screens share
std::string trophy_grade_name(int grade);                  // "Platinum"
const char* rarity_label(double rate);                      // "Ultra rare" ... "Common", "" for unknown (rate < 0)
int rarity_tier(double rate);                               // 0 common ... 4 ultra rare, -1 unknown
// A web address that searches for a guide to a trophy (shown as a QR code to scan with a phone).
std::string guide_url(const std::string& game, const std::string& trophy);
std::string percent_text(double rate);                      // "2.4%" / "12%"
