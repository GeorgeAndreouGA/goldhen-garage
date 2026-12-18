// Loupe - "is there a newer version of this game?" The console asks Sony's patch server for a small XML file per title; so does Loupe.
//   https://gs-sec.ww.np.dl.playstation.net/plo/np/<TITLEID>/<HMAC-SHA256 of "np_<TITLEID>">/<TITLEID>-ver.xml
// The HMAC key is the one every PlayStation client uses (it only stops guessing of addresses; nothing secret travels).
#pragma once

#include <functional>

#include "common.h"

struct Edition {
    enum State { UNKNOWN = 0, CURRENT, BEHIND, NOUPDATE, FAILED };
    bool looked = false;          // asked the server (now or in an earlier session, from the saved copy)
    bool found = false;           // the server lists at least one update package
    std::string latest;           // "01.57"
    uint32_t sys_ver = 0;         // firmware that update asks for (0x13520000 = 13.52)
    uint64_t size = 0;            // download size of the newest package
    std::string kind;             // "cumulative" / "patch"
    int64_t when = 0;             // UTC moment of the lookup
    std::string err;              // why the last lookup failed
};

// Pure helpers (tested without a network)
std::string updates_url(const std::string& title_id, const std::string& base = "");
// Pulls the newest <package> out of the XML. Returns false when the text holds no package.
bool updates_parse(const std::string& xml, Edition& out);
// Titles the server can know about (store games): CUSA#####, PCAS... Homebrew has no updates there.
bool updates_eligible(const std::string& title_id);
// installed vs latest: -1 behind, 0 same, 1 ahead (an older server copy), 2 cannot compare
int updates_compare(const std::string& installed, const std::string& latest);

// One lookup. base overrides the server (tests); LOUPE_UPDATE_BASE does the same on host builds.
bool updates_fetch(const std::string& title_id, Edition& out, const std::function<bool()>& cancel);
// Remembered answers: /data/loupe/updates.tsv
void updates_load(const std::string& path, std::vector<std::pair<std::string, Edition>>& out);
void updates_save(const std::string& path, const std::vector<std::pair<std::string, Edition>>& in);
