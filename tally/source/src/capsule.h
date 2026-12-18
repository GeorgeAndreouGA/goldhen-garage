// Tally - the time capsule: a month told from three records the console keeps (play history, trophies, screenshots and clips).
//
// Trophies come from each user's /user/home/<id>/trophy/db/trophy_local.db (read-only, with the same small SQLite reader as app.db).
// Pictures come from /user/av_contents/photo and /video. Neither is documented by Sony, so everything here is tolerant: a missing table,
// a folder of an unexpected shape or a file that does not parse only means that part of the story is left out, and the Notes page says why.
#pragma once

#include "common.h"
#include "ledger.h"
#include "library.h"

struct Trophy {
    std::string set_id;      // NPWR12345_00, the trophy set's id
    std::string set_title;   // the trophy set's name (usually the game's)
    std::string title, desc;
    int grade = 4;           // 1 platinum, 2 gold, 3 silver, 4 bronze
    int64_t when = 0;        // UTC epoch of the unlock
    std::string game;        // the id of the game in Tally's list that the set belongs to, or ""
};

struct Capture {
    std::string path;        // real path of the file
    std::string name;
    int64_t when = 0;        // UTC epoch it was taken
    bool video = false;
    std::string game;        // game it was taken in, when that could be worked out
};

// What the scan found, for the Notes page.
struct CapsuleFacts {
    bool loaded = false;
    int trophy_dbs = 0;        // trophy databases opened
    int trophy_sets = 0;       // sets with at least one unlocked trophy
    int trophy_unlocked = 0;   // unlocked trophies with a usable date
    int trophy_matched = 0;    // ...tied to a game in Tally's list
    std::string trophy_note;   // why nothing was found, when that is so
    int photos = 0, clips = 0;
    int photos_matched = 0;    // pictures tied to a game
    std::string capture_note;
};

// Reads the trophy databases and the capture folders. `games` and the ledger are used to tie trophies and pictures to games.
void capsule_load(const std::vector<Game>& games, const Ledger& ledger);
const std::vector<Trophy>& capsule_trophies();
const std::vector<Capture>& capsule_captures();
const CapsuleFacts& capsule_facts();

struct MonthKey { int y = 0, m = 0; };
inline bool operator<(const MonthKey& a, const MonthKey& b) { return a.y != b.y ? a.y < b.y : a.m < b.m; }
inline bool operator==(const MonthKey& a, const MonthKey& b) { return a.y == b.y && a.m == b.m; }
// Months that have any trace of play, a trophy or a picture, oldest first.
std::vector<MonthKey> capsule_months(const Ledger& ledger);

struct MonthStory {
    int year = 0, month = 0;
    int64_t first_day = 0, last_day = 0;               // local days, inclusive
    bool any = false;                                  // anything at all to tell
    // play
    int64_t secs = 0;
    int games = 0;                                     // games with tracked time
    int days_played = 0;
    std::vector<std::pair<std::string, int64_t>> top;  // best first, at most five
    std::vector<std::string> newcomers;                // games played for the first time this month (only once the counter has been on for longer)
    MonthKey prev;                                     // the month before
    int64_t prev_secs = 0;
    int64_t best_day = 0, best_day_secs = 0;
    Streak streak;
    int64_t dsecs[32] = {0};                           // tracked seconds on day 1..31
    bool dseen[32] = {false};                          // a launch the console showed, no time known
    int dtrophies[32] = {0};
    int dphotos[32] = {0};
    // trophies
    std::vector<Trophy> trophies;                      // best first: platinum, gold, silver, bronze, newest first within a grade
    int tcount[5] = {0};                               // [1]..[4] by grade
    int trophy_games = 0;                              // different trophy sets touched
    // pictures
    int photos = 0, clips = 0;
    std::vector<Capture> picks;                        // up to six screenshots spread over the month (empty when pictures are switched off)
    bool pictures_hidden = false;                      // there are some, but the setting leaves them out
    int pages() const;
};

MonthStory capsule_month(const Ledger& ledger, int year, int month, bool with_pictures);

// ---- exposed for the tests
std::string capsule_norm(const std::string& s);                   // lower case letters and digits only
int capsule_name_score(const std::string& a_norm, const std::string& b_norm);
bool capsule_parse_stamp(const std::string& name, int64_t& utc_epoch);   // 20261203_211505 or 2026-12-03_21-15-05 inside a file name, taken as console local time
int64_t capsule_parse_iso(const std::string& s);                  // "2026-12-03T21:15:05.00Z" -> epoch, 0 when it is the "never" date or does not parse
std::string capsule_title_id_in(const std::string& rel_path);     // CUSA12345 found in a path, or ""
