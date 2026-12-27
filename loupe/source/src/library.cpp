#include "library.h"
#include "appdb.h"
#include "platform.h"
#include "sfo.h"
#include "timeutil.h"

#include <algorithm>
#include <map>
#include <set>
#include <string.h>
#include <stdlib.h>
#include <sys/stat.h>

uint32_t g_library_gen = 1;

// A store game's title id: CUSA00419, PCAS00001 and the other regional prefixes. Homebrew ids look different.
bool is_store_title(const std::string& id)
{
    if (id.size() != 9) return false;
    static const char* pre[] = {"CUSA", "PCAS", "PCJS", "PLAS", "PLJS", "PCKS", "PLKS", "PCAB", "PCAD", "PCED", "PCES", "PCEA", "PCEB", "PCEC", "PCEE", "PCEF", "PCEG", "PCJM", "PLJM"};
    for (const char* p : pre)
        if (id.compare(0, 4, p) == 0) {
            for (int i = 4; i < 9; i++) if (id[i] < '0' || id[i] > '9') return false;
            return true;
        }
    return false;
}

// ---------------------------------------------------------------- history (what was seen when a file was last proofed)

namespace {
struct Hist {
    uint64_t size = 0;
    int64_t mtime = 0;
    int depth = 0;
    int verdict = 0;
    int64_t when = 0;
    std::string pfs_hex;
    std::string headline;
    std::string advice;
    bool pfs_only = false;
    bool is_pkg = false;
    std::string title, title_id, category, app_ver;
    uint32_t sys_ver = 0;
    std::string checks;       // the check list, packed: v \x1f name \x1f detail, checks separated by \x1e
    int64_t seal_when = 0;    // when the proof that pfs_hex belongs to was made
    std::string prior_hex;    // the fingerprint of the proof before that one
    int64_t prior_when = 0;
};
std::map<std::string, Hist> g_hist;
std::string hist_path() { return path_join(platform_data_dir(), "history.tsv"); }

std::string clean(std::string s)
{
    for (auto& c : s) if (c == '\t' || c == '\n' || c == '\r') c = ' ';
    return s;
}

std::string pack_checks(const std::vector<Check>& v)
{
    std::string s;
    for (const Check& c : v) {
        if (!s.empty()) s += '\x1e';
        s += std::to_string((int)c.v) + '\x1f' + clean(c.name) + '\x1f' + clean(c.detail);
    }
    return s;
}
void unpack_checks(const std::string& s, std::vector<Check>& out)
{
    out.clear();
    size_t p = 0;
    while (p <= s.size() && !s.empty()) {
        size_t e = s.find('\x1e', p);
        std::string item = s.substr(p, e == std::string::npos ? std::string::npos : e - p);
        size_t a = item.find('\x1f');
        size_t b = a == std::string::npos ? a : item.find('\x1f', a + 1);
        if (b != std::string::npos) out.push_back({(Verdict)atoi(item.substr(0, a).c_str()), item.substr(a + 1, b - a - 1), item.substr(b + 1)});
        if (e == std::string::npos) break;
        p = e + 1;
    }
}
std::vector<std::string> split_tabs(const std::string& line)
{
    std::vector<std::string> f;
    size_t s = 0;
    for (;;) {
        size_t t = line.find('\t', s);
        f.push_back(line.substr(s, t == std::string::npos ? std::string::npos : t - s));
        if (t == std::string::npos) break;
        s = t + 1;
    }
    return f;
}
} // namespace

void history_load()
{
    g_library_gen++;
    g_hist.clear();
    std::string t;
    if (!read_text_file(hist_path(), t)) return;
    size_t p = 0;
    while (p < t.size()) {
        size_t e = t.find('\n', p);
        if (e == std::string::npos) e = t.size();
        std::vector<std::string> f = split_tabs(t.substr(p, e - p));
        p = e + 1;
        if (f.size() < 16 || f[0].empty()) continue;
        Hist h;
        h.size = strtoull(f[1].c_str(), nullptr, 10);
        h.mtime = atoll(f[2].c_str());
        h.depth = atoi(f[3].c_str());
        h.verdict = atoi(f[4].c_str());
        h.when = atoll(f[5].c_str());
        h.pfs_hex = f[6];
        h.headline = f[7];
        h.advice = f[8];
        h.pfs_only = f[9] == "1";
        h.is_pkg = f[10] == "1";
        h.title = f[11]; h.title_id = f[12]; h.category = f[13]; h.app_ver = f[14];
        h.sys_ver = (uint32_t)strtoul(f[15].c_str(), nullptr, 10);
        if (f.size() > 16) h.checks = f[16];
        if (f.size() > 19) { h.seal_when = atoll(f[17].c_str()); h.prior_hex = f[18]; h.prior_when = atoll(f[19].c_str()); }
        else if (h.depth == D_PROOF) h.seal_when = h.when;   // written by 1.02 and earlier
        g_hist[f[0]] = h;
    }
}

void history_save()
{
    std::string t;
    for (auto& kv : g_hist) {
        const Hist& h = kv.second;
        t += strf("%s\t%llu\t%lld\t%d\t%d\t%lld\t%s\t%s\t%s\t%d\t%d\t%s\t%s\t%s\t%s\t%u\t%s\t%lld\t%s\t%lld\n", clean(kv.first).c_str(), (unsigned long long)h.size, (long long)h.mtime, h.depth, h.verdict,
                  (long long)h.when, h.pfs_hex.c_str(), clean(h.headline).c_str(), clean(h.advice).c_str(), h.pfs_only ? 1 : 0, h.is_pkg ? 1 : 0, clean(h.title).c_str(),
                  clean(h.title_id).c_str(), clean(h.category).c_str(), clean(h.app_ver).c_str(), h.sys_ver, h.checks.c_str(), (long long)h.seal_when, h.prior_hex.c_str(), (long long)h.prior_when);
    }
    write_text_file(hist_path(), t);
}

static void proof_from_hist(const std::string& path, const Hist& h, FileProof& p)
{
    p = FileProof();
    p.path = path;
    p.size = h.size;
    p.mtime = h.mtime;
    p.depth = (Depth)h.depth;
    p.verdict = (Verdict)h.verdict;
    p.headline = h.headline;
    p.advice = h.advice;
    p.pfs_only = h.pfs_only;
    p.pfs_hex = h.pfs_hex;
    p.is_pkg = h.is_pkg;
    p.pkg.valid = h.is_pkg;
    p.pkg.title = h.title; p.pkg.title_id = h.title_id; p.pkg.category = h.category; p.pkg.app_ver = h.app_ver; p.pkg.sys_ver = h.sys_ver;
    unpack_checks(h.checks, p.checks);
}

// The record of a new result. A full proof moves the last fingerprint to "the one before"; a quick look computes none, so it
// leaves both as they were. (Keeping them in the record is what lets the note on the loupe page survive a restart.)
static Hist remember(const std::string& path, const FileProof& p, int64_t when)
{
    Hist nh;
    nh.size = p.size; nh.mtime = p.mtime; nh.depth = (int)p.depth; nh.verdict = (int)p.verdict; nh.when = when;
    nh.headline = p.headline; nh.advice = p.advice; nh.pfs_only = p.pfs_only; nh.is_pkg = p.is_pkg;
    nh.title = p.pkg.title; nh.title_id = p.pkg.title_id; nh.category = p.pkg.category; nh.app_ver = p.pkg.app_ver; nh.sys_ver = p.pkg.sys_ver;
    nh.checks = pack_checks(p.checks);
    auto it = g_hist.find(path);
    const Hist* old = it == g_hist.end() ? nullptr : &it->second;
    if (p.depth == D_PROOF) {
        nh.pfs_hex = p.pfs_hex;
        nh.seal_when = when;
        if (old) {
            bool had = !old->pfs_hex.empty();   // a proof that could not make one (cut short, unreadable) passes on the older one
            nh.prior_hex = had ? old->pfs_hex : old->prior_hex;
            nh.prior_when = had ? old->seal_when : old->prior_when;
        }
    } else if (old) {
        nh.pfs_hex = old->pfs_hex; nh.seal_when = old->seal_when; nh.prior_hex = old->prior_hex; nh.prior_when = old->prior_when;
    }
    return nh;
}

// ---------------------------------------------------------------- titles

Verdict Title::verdict() const
{
    Verdict w = V_NONE;
    bool any = false;
    for (const Part& p : parts)
        if (p.eff != V_NONE) { any = true; if (p.eff > w) w = p.eff; }
    if (!any) return V_NONE;
    for (const Check& c : inventory) if (c.v > w) w = c.v;
    return w;
}

bool Title::looked() const
{
    for (const Part& p : parts) if (p.eff != V_NONE) return true;
    return false;
}

bool Title::full() const
{
    bool any = false;
    for (const Part& p : parts) {
        if (!p.missing.empty()) continue;
        if (p.eff == V_NONE) return false;
        if (p.proof.depth != D_PROOF) return false;
        any = true;
    }
    return any;
}

int64_t Title::checked_at() const
{
    int64_t t = 0;
    for (const Part& p : parts) if (p.eff != V_NONE) t = std::max(t, p.proof_when);
    return t;
}

int Title::problems() const
{
    int n = 0;
    for (const Part& p : parts) if (p.eff == V_FLAW) n++;
    for (const Check& c : inventory) if (c.v == V_FLAW) n++;
    return n;
}

const Part* Title::worst_part() const
{
    const Part* w = nullptr;
    for (const Part& p : parts) if (p.eff != V_NONE && (!w || p.eff > w->eff)) w = &p;
    return w;
}

// ---------------------------------------------------------------- scanning

static bool looks_like_title_id(const std::string& s)
{
    if (s.size() != 9) return false;
    for (int i = 0; i < 4; i++) if (s[i] < 'A' || s[i] > 'Z') return false;
    for (int i = 4; i < 9; i++) if (s[i] < '0' || s[i] > '9') return false;
    return true;
}

static bool wanted_category(const std::string& cat)
{
    // gp = patch, ac / gdac = add-on content, gdc = game data content, gdd = system daemon: not games of their own
    return !(cat == "gp" || cat == "ac" || cat == "gdac" || cat == "gdc" || cat == "gdd");
}

static std::string lower(std::string s) { for (auto& c : s) c = (char)tolower((unsigned char)c); return s; }

static void add_files(std::vector<Part>& parts, PartKind kind, const std::string& dir, const std::string& label_prefix, bool first_is_main)
{
    std::vector<LocalEntry> ents;
    if (!local_list(dir, ents)) return;
    std::sort(ents.begin(), ents.end(), [](const LocalEntry& a, const LocalEntry& b) { return a.name < b.name; });
    int n = 0;
    for (const LocalEntry& e : ents) {
        if (e.dir) continue;
        if (!e.name.empty() && e.name[0] == '.') continue;
        Part p;
        p.kind = kind;
        p.path = path_join(dir, e.name);
        p.size = e.size;
        std::string l = lower(e.name);
        if (l == "app.pkg" || l == "patch.pkg" || l == "ac.pkg") p.label = label_prefix;
        else p.label = label_prefix + ": " + e.name;
        (void)first_is_main;
        parts.push_back(p);
        if (++n >= 40) break;   // a folder with hundreds of files is not a game folder
    }
}

// What the console's database says about one title.
struct DbRow { std::string name, cat; uint64_t bytes = 0; bool external = false; };

// The console keeps one browse table PER USER: tbl_appbrowse_0279637799 (the user's id as ten decimal digits). Some notes and
// tools call it plain tbl_appbrowse, so both count.
static bool is_browse_table(const std::string& name) { return lower(name).compare(0, 13, "tbl_appbrowse") == 0; }

static bool hidden_db_id(const std::string& id) { return id.size() < 4 || id.compare(0, 4, "NPXS") == 0; }

// The same title is listed once per user: keep the first name, the biggest size.
static void merge_db_row(std::map<std::string, DbRow>& db, const std::string& id, const DbRow& row)
{
    auto it = db.find(id);
    if (it == db.end()) { db[id] = row; return; }
    DbRow& o = it->second;
    if (o.name.empty()) o.name = row.name;
    if (o.cat.empty()) o.cat = row.cat;
    if (row.bytes > o.bytes) o.bytes = row.bytes;
    o.external = o.external || row.external;
}

// Adds the games of one browse table. False if the table has no titleId column.
static bool read_game_table(const SqliteFile& f, const DbTable& t, std::map<std::string, DbRow>& db, std::set<std::string>& seen)
{
    int cId = t.col("titleId"), cName = t.col("titleName"), cSize = t.col("contentSize"), cCat = t.col("category"), cVis = t.col("visible");
    int cHdd = t.col("hddLocation"), cMeta = t.col("metaDataPath");
    if (cId < 0) return false;
    f.scan(t, [&](const std::vector<DbValue>& r) {
        std::string id = trim(r[cId].text());
        seen.insert(id);   // hidden or not a game, the console still knows this title: its folder is no leftover
        if (hidden_db_id(id)) return true;
        std::string cat = cCat >= 0 ? r[cCat].text() : "";
        if (cCat >= 0 && !wanted_category(cat)) return true;
        if (cVis >= 0 && !r[cVis].is_null() && r[cVis].integer() == 0) return true;
        DbRow row;
        row.name = cName >= 0 ? trim(r[cName].text()) : "";
        row.cat = cat;
        if (cSize >= 0 && r[cSize].integer() > 0) row.bytes = (uint64_t)r[cSize].integer();
        row.external = (cHdd >= 0 && r[cHdd].integer() > 0) || (cMeta >= 0 && r[cMeta].text().find("/appmeta/external/") != std::string::npos);
        merge_db_row(db, id, row);
        return true;
    });
    return true;
}

// tbl_appinfo is a key/value list per title (titleId, key, val): TITLE, CATEGORY, ... Used when no browse table is there.
static bool read_appinfo(const SqliteFile& f, std::map<std::string, DbRow>& db, std::set<std::string>& seen)
{
    const DbTable* t = f.table("tbl_appinfo");
    if (!t) return false;
    int cId = t->col("titleId"), cKey = t->col("key"), cVal = t->col("val");
    if (cId < 0 || cKey < 0 || cVal < 0) return false;
    std::map<std::string, DbRow> rows;
    f.scan(*t, [&](const std::vector<DbValue>& r) {
        std::string key = r[cKey].text();
        if (key != "TITLE" && key != "CATEGORY") return true;
        DbRow& row = rows[trim(r[cId].text())];
        (key == "TITLE" ? row.name : row.cat) = trim(r[cVal].text());
        return true;
    });
    bool any = false;
    for (auto& kv : rows) {
        seen.insert(kv.first);
        if (hidden_db_id(kv.first)) continue;
        if (!kv.second.cat.empty() && !wanted_category(kv.second.cat)) continue;
        merge_db_row(db, kv.first, kv.second);
        any = true;
    }
    return any;
}

void library_scan(Library& lib, const Library* old)
{
    g_library_gen++;
    Library fresh;
    (void)old;

    // 1. what the console's own database lists
    std::map<std::string, DbRow> db;
    std::set<std::string> listed;
    int db_tables = 0;
    {
        SqliteFile f;
        std::string err;
        if (f.open(platform_path("/system_data/priv/mms/app.db"), err)) {
            fresh.db_ok = true;
            // one browse table per user (tbl_appbrowse_0279637799), every user's list counts
            for (const DbTable& t : f.tables())
                if (is_browse_table(t.name) && read_game_table(f, t, db, listed)) db_tables++;
            if (!db_tables)
                if (const DbTable* ci = f.table("tbl_contentinfo")) { if (read_game_table(f, *ci, db, listed)) db_tables++; }
            if (!db_tables && read_appinfo(f, db, listed)) db_tables++;   // the title list: TITLE + CATEGORY per titleId
            fresh.db_listed = db_tables > 0;
            fresh.db_games = (int)db.size();
            if (!fresh.db_listed) {
                // say what the file holds, so a report from a console shows what to adapt to
                std::string names;
                for (const DbTable& t : f.tables()) names += (names.empty() ? "" : ", ") + t.name;
                fresh.notes.push_back("database tables: " + (names.empty() ? std::string("none") : names));
            }
        } else {
            fresh.db_err = err;
        }
    }

    // 2. the folders, on the internal drive and on extended storage
    const std::vector<std::string> app_roots = platform_storage_roots("app"), patch_roots = platform_storage_roots("patch"), add_roots = platform_storage_roots("addcont");
    std::vector<std::string> ids;
    auto add_id = [&](const std::string& id) { if (std::find(ids.begin(), ids.end(), id) == ids.end()) ids.push_back(id); };
    for (auto& kv : db) add_id(kv.first);
    std::vector<LocalEntry> ents;
    for (const std::string& root : app_roots)
        if (local_list(root, ents))
            for (auto& e : ents)
                if (e.dir && looks_like_title_id(e.name) && e.name.compare(0, 4, "NPXS") != 0) add_id(e.name);
    fresh.notes.push_back(strf("/user/app: %s", local_is_dir(app_roots[0]) ? "found" : "not found"));
    fresh.notes.push_back(strf("/user/patch: %s", local_is_dir(patch_roots[0]) ? "found" : "not found"));
    fresh.notes.push_back(strf("/user/addcont: %s", local_is_dir(add_roots[0]) ? "found" : "not found"));
    for (size_t i = 1; i < app_roots.size(); i++)
        if (local_is_dir(app_roots[i])) fresh.notes.push_back(strf("extended storage: found /mnt/ext%d", (int)i - 1));
    fresh.notes.push_back(strf("database: %s", !fresh.db_ok ? (fresh.db_err.empty() ? "unreadable" : fresh.db_err.c_str())
                               : fresh.db_listed ? strf("%d titles in %d list%s", fresh.db_games, db_tables, db_tables == 1 ? "" : "s").c_str()
                               : "opened, but no list of games in it"));

    int layout_logged = 0;
    for (const std::string& id : ids) {
        if (id == "LOUP00001") continue;   // ourselves
        Title t;
        t.id = id;
        auto it = db.find(id);
        t.in_db = it != db.end();
        std::vector<std::string> app_dirs;
        for (const std::string& root : app_roots)
            if (local_is_dir(path_join(root, id))) app_dirs.push_back(path_join(root, id));
        t.has_folder = !app_dirs.empty();
        std::string app_dir = t.has_folder ? app_dirs[0] : path_join(app_roots[0], id);

        // title info: param.sfo and icon0.png from the metadata folders
        std::string sfo, meta_dir;
        for (auto& root : platform_appmeta_roots()) {
            std::string d = path_join(root, id);
            if (local_is_dir(d)) {
                if (meta_dir.empty()) meta_dir = d;
                if (sfo.empty() && read_text_file(path_join(d, "param.sfo"), sfo)) meta_dir = d;
                if (t.icon.empty() && local_exists(path_join(d, "icon0.png"))) t.icon = path_join(d, "icon0.png");
            }
        }
        std::string title_name;
        if (!sfo.empty()) {
            sfo_string(sfo, "TITLE", title_name);
            sfo_string(sfo, "CATEGORY", t.cat);
            sfo_string(sfo, "APP_VER", t.app_ver);
            sfo_uint(sfo, "SYSTEM_VER", t.need_fw);
        }
        if (t.cat.empty() && t.in_db) t.cat = it->second.cat;
        if (!t.cat.empty() && !wanted_category(t.cat)) continue;
        for (auto& ch : title_name) if (ch == '\n' || ch == '\r') ch = ' ';
        t.name = t.in_db && !it->second.name.empty() ? it->second.name : (!title_name.empty() ? title_name : id);
        t.retail = is_store_title(id);

        // the files
        for (const std::string& d : app_dirs) add_files(t.parts, PK_GAME, d, "Game data", true);
        for (const std::string& root : patch_roots) {
            std::string pd = path_join(root, id);
            if (local_is_dir(pd)) add_files(t.parts, PK_PATCH, pd, "Update", true);
        }
        int shown = 0;
        for (const std::string& root : add_roots) {
            std::string ad = path_join(root, id);
            std::vector<LocalEntry> labels;
            if (!local_is_dir(ad) || !local_list(ad, labels)) continue;
            std::sort(labels.begin(), labels.end(), [](const LocalEntry& a, const LocalEntry& b) { return a.name < b.name; });
            for (auto& lb : labels) {
                if (!lb.dir) continue;
                if (shown >= 60) break;
                std::string name = lb.name;
                for (auto& meta : platform_appmeta_roots()) {
                    std::string s;
                    if (read_text_file(path_join(path_join(path_join(meta, "addcont"), id), lb.name + "/param.sfo"), s) || read_text_file(path_join(path_join(ad, lb.name), "param.sfo"), s)) {
                        std::string tt;
                        if (sfo_string(s, "TITLE", tt) && !tt.empty()) { name = tt; break; }
                    }
                }
                for (auto& ch : name) if (ch == '\n' || ch == '\r') ch = ' ';
                add_files(t.parts, PK_ADDON, path_join(ad, lb.name), "Add-on " + name, true);
                shown++;
            }
        }
        if (layout_logged < 4 && t.has_folder) {
            layout_logged++;
            std::string s;
            std::vector<LocalEntry> le;
            if (local_list(app_dir, le)) for (size_t i = 0; i < le.size() && i < 10; i++) s += (i ? ", " : "") + le[i].name + (le[i].dir ? "/" : strf(" (%llu)", (unsigned long long)le[i].size));
            fresh.notes.push_back(strf("layout %s: %s", app_dir.c_str(), s.c_str()));
        }

        for (const Part& p : t.parts) t.bytes += p.size;
        if (t.bytes == 0 && t.in_db) t.bytes = it->second.bytes;

        // what is missing, without reading a file
        if (!t.has_folder) {
            Part m;
            m.kind = PK_GAME;
            m.label = "Game data";
            m.away = t.in_db && it->second.external;
            m.missing = m.away ? "The console keeps this game on an external drive, and it cannot be found there. Is the drive plugged in?"
                        : t.in_db ? "The console lists this game, but its folder /user/app/" + id + " is not there." : "There is no folder for this title in /user/app.";
            t.parts.insert(t.parts.begin(), m);
        } else {
            bool any_game_file = false;
            for (const Part& p : t.parts) if (p.kind == PK_GAME) any_game_file = true;
            if (!any_game_file) {
                Part m;
                m.kind = PK_GAME;
                m.label = "Game data";
                m.missing = "The folder " + app_dir.substr(platform_path("").size()) + " is empty: the game files are gone.";
                t.parts.insert(t.parts.begin(), m);
            }
        }
        bool away = false;
        for (const Part& pt : t.parts) away = away || pt.away;
        // (a game on a drive that cannot be seen: what is not found about it is no fault of its own)
        if (sfo.empty()) { if (!away) t.inventory.push_back({V_FLAW, "Title info", "param.sfo is missing, so the console cannot show or start this title properly"}); }
        else if (t.icon.empty()) t.inventory.push_back({V_UNSURE, "Title info", "icon0.png is missing: the title shows without its picture"});
        if (fresh.db_listed && !listed.count(id) && t.has_folder) t.inventory.push_back({V_UNSURE, "Database", "the folder exists but the console does not list this title (left over from an interrupted install or delete)"});

        fresh.titles.push_back(std::move(t));
    }

    // proofs from the history, where the file has not changed since
    for (Title& t : fresh.titles) {
        for (Part& p : t.parts) {
            if (p.path.empty()) continue;
            auto h = g_hist.find(p.path);
            if (h == g_hist.end()) continue;
            FileProof tmp;
            proof_from_hist(p.path, h->second, tmp);
            p.proof = tmp;
            p.have_proof = true;
            p.proof_when = h->second.when;
            p.prior_hex = h->second.prior_hex;
            p.prior_when = h->second.prior_when;
            struct stat st;
            p.stale = h->second.size != p.size || (stat(p.path.c_str(), &st) == 0 && (int64_t)st.st_mtime != h->second.mtime);
        }
    }
    std::sort(fresh.titles.begin(), fresh.titles.end(), [](const Title& a, const Title& b) {
        std::string x = lower(a.name), y = lower(b.name);
        return x != y ? x < y : a.id < b.id;
    });
    // app version from the base game's own package when the metadata gave none, or from the update package when it is newer
    for (Title& t : fresh.titles) {
        for (Part& p : t.parts) {
            if (p.kind == PK_PATCH && p.have_proof && p.proof.pkg.valid && !p.proof.pkg.app_ver.empty() && version_num(p.proof.pkg.app_ver) > version_num(t.app_ver)) t.app_ver = p.proof.pkg.app_ver;
        }
    }
    lib = std::move(fresh);
    library_recompute(lib);
}

// ---------------------------------------------------------------- results

void library_accept(Library& lib, const std::string& id, int idx, const FileProof& p)
{
    g_library_gen++;
    if (p.cancelled || p.verdict == V_NONE) return;
    for (Title& t : lib.titles) {
        if (t.id != id) continue;
        if (idx < 0 || idx >= (int)t.parts.size()) return;
        Part& part = t.parts[(size_t)idx];
        // a quick look that finds nothing wrong must not wipe out the result of a full proof of the same, unchanged file
        bool weaker = p.depth == D_LOOK && p.verdict == V_SOUND && part.have_proof && part.proof.depth == D_PROOF && !part.stale && part.proof.size == p.size && part.proof.mtime == p.mtime;
        if (!weaker) {
            part.proof = p;
            part.have_proof = true;
            part.stale = false;
            part.proof_when = platform_now();
            Hist nh = remember(p.path, p, part.proof_when);
            part.prior_hex = nh.prior_hex;
            part.prior_when = nh.prior_when;
            g_hist[p.path] = nh;
        }
        if (part.kind == PK_PATCH && p.pkg.valid && version_num(p.pkg.app_ver) > version_num(t.app_ver)) t.app_ver = p.pkg.app_ver;
        break;
    }
    library_recompute(lib);
}

static std::string date_text(int64_t when)
{
    if (!when) return "an earlier proof";
    int64_t day = day_of(when);
    Civil c = civil_from_days(day);
    return strf("%d %s %d", c.d, month_short(c.m), c.y);
}

void library_recompute(Library& lib)
{
    g_library_gen++;
    // "every package disagrees with its header the same way" points at the console, not at damage. One title's files are not
    // "every package": it takes two different titles, and none sound.
    int sound_pkgs = 0, pfs_only_titles = 0;
    for (const Title& t : lib.titles) {
        bool odd = false;
        for (const Part& p : t.parts) {
            if (!p.have_proof || p.stale || !p.proof.is_pkg || p.proof.depth != D_PROOF) continue;
            if (p.proof.verdict == V_SOUND) sound_pkgs++;
            else if (p.proof.verdict == V_FLAW && p.proof.pfs_only) odd = true;
        }
        if (odd) pfs_only_titles++;
    }
    bool systemic = sound_pkgs == 0 && pfs_only_titles >= 2;

    for (Title& t : lib.titles) {
        for (Part& p : t.parts) {
            p.note.clear();
            if (!p.missing.empty()) { p.eff = p.away ? V_UNSURE : V_FLAW; continue; }
            if (!p.have_proof || p.proof.verdict == V_NONE) { p.eff = V_NONE; continue; }
            // what was found in the old bytes says nothing about the new ones
            if (p.stale) { p.eff = V_NONE; p.note = "The file has changed since it was checked."; continue; }
            p.eff = p.proof.verdict;
            if (p.proof.verdict == V_FLAW && p.proof.pfs_only && p.proof.depth == D_PROOF) {
                // Comparing with the proof before says whether this is new. It never softens the verdict: damage stays put too.
                bool known = !p.prior_hex.empty() && !p.proof.pfs_hex.empty();
                if (systemic) {
                    p.eff = V_UNSURE;
                    p.note = "Every package on this console disagrees with its header the same way. That points at the console rewriting installed copies, not at damage. Loupe keeps its fingerprint and will tell you if it changes.";
                } else if (known && p.prior_hex == p.proof.pfs_hex) {
                    p.note = "The same bytes as at your proof on " + date_text(p.prior_when) + ": nothing changed since then.";
                } else if (known) {
                    p.note = "It differs from your proof on " + date_text(p.prior_when) + ": the data changed since.";
                }
            }
        }
    }
}

// ---------------------------------------------------------------- loose packages

static bool ends_pkg(const std::string& n)
{
    std::string l = lower(n);
    return l.size() > 4 && l.compare(l.size() - 4, 4, ".pkg") == 0;
}

static void scan_dir(const std::string& dir, const std::string& where, int depth, std::vector<Loose>& out)
{
    std::vector<LocalEntry> ents;
    if (!local_list(dir, ents)) return;
    std::sort(ents.begin(), ents.end(), [](const LocalEntry& a, const LocalEntry& b) { return a.name < b.name; });
    int folders = 0;
    for (const LocalEntry& e : ents) {
        if (out.size() >= 120) return;
        if (e.name.empty() || e.name[0] == '.') continue;
        std::string full = path_join(dir, e.name);
        if (e.dir) {
            // folders are what costs time (each is listed again); files already have been, however many there are
            if (depth < 2 && e.name != "System Volume Information" && e.name != "$RECYCLE.BIN" && ++folders <= 200) scan_dir(full, where, depth + 1, out);
            continue;
        }
        if (!ends_pkg(e.name)) continue;
        Loose l;
        l.path = full;
        l.name = e.name.substr(0, e.name.size() - 4);
        l.where = where;
        l.size = e.size;
        auto h = g_hist.find(full);
        if (h != g_hist.end()) {
            proof_from_hist(full, h->second, l.proof);
            l.have_proof = true;
            l.when = h->second.when;
            struct stat st;
            l.stale = h->second.size != l.size || (stat(full.c_str(), &st) == 0 && (int64_t)st.st_mtime != h->second.mtime);
        }
        out.push_back(l);
    }
}

void loose_scan(std::vector<Loose>& out)
{
    g_library_gen++;
    std::vector<Loose> fresh;
    int u = 0;
    for (const std::string& root : platform_usb_roots(false)) {
        scan_dir(root, strf("USB %d", u), 0, fresh);
        u++;
    }
    scan_dir(platform_path("/data/pkg"), "/data/pkg", 0, fresh);
    scan_dir(platform_path("/data/handset/inbox"), "Handset inbox", 0, fresh);
    // keep the icons an earlier scan of this session read (results come from the history alone, so that forgetting forgets)
    for (Loose& n : fresh)
        for (const Loose& o : out)
            if (o.path == n.path && o.size == n.size) n.icon = o.icon;
    out = std::move(fresh);
}

void loose_accept(std::vector<Loose>& v, const FileProof& p)
{
    g_library_gen++;
    if (p.cancelled || p.verdict == V_NONE) return;
    for (Loose& l : v) {
        if (l.path != p.path) continue;
        if (!p.pkg.icon_png.empty()) l.icon = p.pkg.icon_png;
        bool weaker = p.depth == D_LOOK && p.verdict == V_SOUND && l.have_proof && l.proof.depth == D_PROOF && !l.stale && l.proof.size == p.size && l.proof.mtime == p.mtime;
        if (weaker) return;
        l.proof = p;
        l.proof.pkg.icon_png.clear();
        l.have_proof = true;
        l.stale = false;
        l.when = platform_now();
        g_hist[p.path] = remember(p.path, p, l.when);
        return;
    }
}
