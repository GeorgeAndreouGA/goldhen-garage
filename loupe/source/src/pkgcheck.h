// Loupe - checks one file: does it open, is it all there, and (for a PS4 package) does it still match the fingerprints
// the package carries about itself?
//
// A PS4 package (.pkg, and the app.pkg / patch.pkg the console keeps for installed games) is a big-endian header, a table of
// entries and the game's file system image ("PFS"). The header stores SHA-256 digests of every part, so any damaged byte
// shows up as a digest that no longer matches. The layout follows OpenOrbis' PkgTool (pkg_validate), which the tests use as
// the reference. The RSA signatures are not checked (that needs Sony's keys, and they do not tell damage from tampering).
#pragma once

#include <functional>

#include "common.h"

enum Verdict { V_NONE = 0, V_SOUND = 1, V_UNSURE = 2, V_FLAW = 3 };
enum Depth { D_LOOK = 0, D_PROOF = 1 };

struct Check {
    Verdict v = V_NONE;
    std::string name;     // "Header digest"
    std::string detail;   // "matches" / "does not match: ..."
};

struct PkgFacts {
    bool valid = false;           // PS4 package magic found
    std::string content_id;       // IV0000-CUSA12345_00-NAME
    std::string title, title_id, category, app_ver, version;
    uint32_t sys_ver = 0;         // firmware the package asks for (0x09000000 = 9.00), 0 = not stated
    uint32_t content_type = 0, drm_type = 0;
    uint64_t pkg_size = 0, pfs_off = 0, pfs_size = 0, body_off = 0, body_size = 0;
    int entries = 0;
    std::string icon_png;         // ICON0_PNG, when asked for
};

struct ProofCtl {
    std::function<void(uint64_t done, uint64_t total)> progress;   // bytes of this file processed so far, and in all
    std::function<bool()> cancel;
};

struct FileProof {
    std::string path;
    uint64_t size = 0;
    int64_t mtime = 0;
    Depth depth = D_LOOK;
    bool is_pkg = false;
    PkgFacts pkg;
    std::vector<Check> checks;
    Verdict verdict = V_NONE;
    std::string headline;         // one sentence: what is wrong (or that nothing is)
    std::string advice;           // what to do about it, when something is wrong
    bool cancelled = false;
    bool pfs_only = false;        // nothing is wrong except the PFS image digest (and the start of it)
    std::string pfs_hex;          // SHA-256 we computed over the PFS image ("" = not computed). Whole file for non-packages.
    uint64_t bytes_read = 0;
    double seconds = 0;
};

// Checks one file. Never throws. With D_LOOK it reads a few KB (header, tables, the end of the file); with D_PROOF it reads
// everything the header has a digest for (all of it for a game package, so allow minutes for a big one).
void proof_file(const std::string& path, Depth depth, const ProofCtl& ctl, FileProof& out, bool want_icon = false);

// "ICON0_PNG" for entry id 0x1200 and so on.
std::string pkg_entry_name(uint32_t id);
// Content type 0x1A -> "game" and so on, for the file pages.
std::string pkg_type_name(uint32_t content_type);
const char* verdict_word(Verdict v, bool quick);   // SOUND / LOOKS FINE / UNSURE / FLAWED
