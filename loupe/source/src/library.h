// Loupe - the console's library as Loupe sees it: titles, the files that belong to each, what was found when they were checked.
#pragma once

#include "common.h"
#include "pkgcheck.h"

enum PartKind { PK_GAME = 0, PK_PATCH, PK_ADDON, PK_INFO };

struct Part {
    PartKind kind = PK_GAME;
    std::string label;        // "Game data", "Update", "Add-on: Season Pass"
    std::string path;         // the file to check; "" when the part is missing altogether
    uint64_t size = 0;
    std::string missing;      // non-empty: expected but not there, and why
    bool away = false;        // ...because it is on a drive that cannot be seen right now: unsure, not damage

    FileProof proof;          // the last check of this file
    bool have_proof = false;
    bool stale = false;       // the file changed since `proof` was made (shown from the saved copy)
    int64_t proof_when = 0;
    std::string prior_hex;    // PFS fingerprint of the earlier full proof, when there was one
    int64_t prior_when = 0;

    // what the screens show: the proof after the seal and "every package does this" rules
    Verdict eff = V_NONE;
    std::string note;
};

struct Title {
    std::string id, name, cat;
    std::string app_ver;      // installed version ("01.05"), "" when unknown
    uint32_t need_fw = 0;     // firmware the installed game asks for
    bool in_db = false;       // the console's database lists it
    bool has_folder = false;  // /user/app/<id> exists
    bool retail = false;      // a store game (CUSA#####, PCAS#####...), as opposed to homebrew
    std::string icon;         // path of icon0.png
    uint64_t bytes = 0;
    std::vector<Part> parts;
    std::vector<Check> inventory;   // things found missing or odd without reading any file

    Verdict verdict() const;                 // worst of everything; V_NONE until something was checked
    bool full() const;                       // every file got a full proof
    bool looked() const;
    int64_t checked_at() const;
    int problems() const;                    // how many parts / inventory items are FLAWED
    const Part* worst_part() const;
};

struct Library {
    std::vector<Title> titles;
    bool db_ok = false;       // app.db opened
    bool db_listed = false;   // ...and a list of games was found in it (only then can a folder be "not listed")
    std::string db_err;
    int db_games = 0;
    std::vector<std::string> notes;  // layout facts for the log and the Notes page
};

bool is_store_title(const std::string& id);
// Counts every change to the library, the loose packages and the settings: screens keep pictures of themselves until it moves.
extern uint32_t g_library_gen;

// Reads the console. `old` (may be null) lends its checks to titles that are still there.
void library_scan(Library& lib, const Library* old);
// Marks a part's proof (after a job delivered it): applies the seal and the "every package" rule, stores it in the history.
void library_accept(Library& lib, const std::string& title_id, int part_index, const FileProof& p);
void library_recompute(Library& lib);
// History file with the last proof of each file (and its PFS fingerprint: the seal).
void history_load();
void history_save();

// ---- loose packages: .pkg files lying on a USB drive or in /data/pkg (not installed, so there is no title around them)
struct Loose {
    std::string path, name, where;   // where: "USB 0", "/data/pkg", "Handset inbox"
    uint64_t size = 0;
    FileProof proof;
    bool have_proof = false;
    bool stale = false;
    int64_t when = 0;
    std::string icon;                // ICON0.PNG bytes from the package
    Verdict verdict() const { return have_proof && !stale ? proof.verdict : V_NONE; }   // an old result says nothing about new bytes
};
void loose_scan(std::vector<Loose>& out);
void loose_accept(std::vector<Loose>& v, const FileProof& p);
// The proof of a part or loose file that history holds, "" fingerprint when none.
