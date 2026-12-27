// Tally - the games the console knows about, read from its app database (/system_data/priv/mms/app.db).
#pragma once

#include "common.h"

struct Game {
    std::string id;            // CUSA12345
    std::string name;
    int64_t last_access = 0;   // UTC epoch of the console's "last played", 0 = never / unknown
    int64_t installed_at = 0;  // UTC epoch
    uint64_t bytes = 0;        // install size, 0 = unknown
    bool retail = true;        // looks like a store/disc game (CUSA...), not homebrew
    bool present = true;       // still installed (false: only the ledger remembers it)
    bool app = false;          // a video or system app, not a game (by the console's category for it)
    int64_t console_secs = -1; // hours counted by the console itself (-1: this console does not keep them)
    std::string icon;          // path of icon0.png, or ""
};

// What the database turned out to hold. Shown on the Notes page, so a report from a console tells us what to adapt.
struct ConsoleFacts {
    bool db_ok = false;
    std::string db_err;
    size_t db_bytes = 0;
    bool wal = false;
    int games = 0;
    std::string source;                      // where the game list came from: "1 browse table", "tbl_appinfo", "install folders"
    bool console_playtime = false;           // a per-user table with a play-time column was found
    std::string console_playtime_col;        // e.g. "tbl_iconinfo_0123.playedTimeOnConsole"
    std::vector<std::string> tables;         // "tbl_appbrowse (45 columns, 212 rows)"
};

bool is_retail_id(const std::string& id);

// Reads the installed games. Never fails hard: on trouble `facts.db_ok` is false and the list is empty.
std::vector<Game> library_load(ConsoleFacts& facts);

// First icon0.png found for a title, or "".
std::string library_icon_path(const std::string& id);
