// Tally - the ledger: every play session the tracker recorded, every launch the console showed us, and the numbers drawn from them.
#pragma once

#include <functional>
#include <map>
#include <set>

#include "common.h"
#include "library.h"

struct Session {
    std::string id;       // title id
    int64_t start = 0;    // UTC epoch
    int64_t secs = 0;     // time played (rest mode and menus' idle gaps are not counted by the tracker)
};

struct DayInfo {
    int64_t secs = 0;                           // tracked time on that local day
    bool seen = false;                          // the console showed a launch that day (no time known)
    std::map<std::string, int64_t> by_game;     // tracked seconds per game
    std::set<std::string> seen_games;
    int sessions = 0;
    bool played() const { return secs > 0 || seen; }
};

struct GameStats {
    int64_t secs = 0;
    int sessions = 0;
    int64_t longest = 0;
    int64_t first = 0, last = 0;   // UTC epoch of first/last tracked session start
    int days = 0;                  // days with evidence
    int64_t last_day = 0;          // last local day with evidence (tracked or seen), 0 = none
    int streak_cur = 0, streak_best = 0;
};

struct Streak { int len = 0; int64_t start = 0, end = 0; };

struct Wrapped {
    int year = 0;
    bool any = false;
    int64_t secs = 0;
    int games = 0;
    int days_played = 0;
    std::vector<std::pair<std::string, int64_t>> top;   // best first
    int64_t month_secs[12] = {0};
    int64_t weekday_secs[7] = {0};
    int64_t best_day = 0, best_day_secs = 0;
    int64_t longest_secs = 0, longest_start = 0;
    std::string longest_game;
    Streak streak;
    int late_nights = 0;                                 // sessions that began between midnight and 5 am
    int64_t first_day = 0, last_day = 0;                 // first and last tracked day of the year
};

class Ledger {
public:
    bool load(const std::string& dir);
    // The tracker plugin keeps its running session in live.txt; whatever is left over belongs to a finished game. Moves it into sessions.tsv.
    void ingest_live();
    // Remember the console's last-played times (new ones become "seen" days) and the names of the games.
    void observe(const std::vector<Game>& games);
    void rebuild();
    void clear_all();                          // forget everything (asks nothing: the caller must)
    // Video apps and homebrew are timed like games but left out of every figure unless this is on. Takes effect at rebuild().
    void show_hidden(bool on) { show_hidden_ = on; }
    bool is_app(const std::string& id) const { return apps_.count(id) > 0; }
    bool hidden(const std::string& id) const;  // an app or homebrew rather than a game

    const std::vector<Session>& sessions() const { return sessions_; }
    const std::map<int64_t, DayInfo>& days() const { return days_; }
    const DayInfo* day(int64_t d) const;
    const GameStats* game(const std::string& id) const;
    std::string name_of(const std::string& id) const;
    std::set<std::string> known_ids() const;
    bool has_tracked() const { return !sessions_.empty(); }
    int64_t tracked_since() const;             // UTC epoch of the first tracked session, 0 if none
    int64_t last_live_update() const { return live_seen_; }

    int64_t secs_in_days(int64_t first_day, int64_t last_day) const;   // tracked seconds, inclusive range
    std::vector<std::pair<std::string, int64_t>> top_in_days(int64_t first_day, int64_t last_day, size_t n) const;
    Streak current_streak(int64_t today) const;
    Streak best_streak(int64_t from_day = 0, int64_t to_day = 0) const;   // whole ledger when both are 0
    Wrapped wrapped(int year) const;
    std::vector<int> years() const;            // years that have any evidence, ascending

    std::string dir() const { return dir_; }

private:
    void write_names();
    std::string dir_;
    std::vector<Session> sessions_;
    std::vector<std::pair<std::string, int64_t>> seen_;   // (title, UTC epoch of its last-access time)
    std::map<std::string, std::string> names_;
    std::set<std::string> apps_;                           // ids seen marked as an app or homebrew
    bool show_hidden_ = false;
    std::map<int64_t, DayInfo> days_;
    std::map<std::string, GameStats> stats_;
    int64_t live_seen_ = 0;
};

// Settings kept in /data/tally/settings.ini ("key=value" lines).
void settings_open(const std::string& path);
std::string setting_get(const std::string& key, const std::string& def);
void setting_set(const std::string& key, const std::string& value);
