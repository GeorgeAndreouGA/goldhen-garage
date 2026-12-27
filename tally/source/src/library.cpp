#include "library.h"
#include "appdb.h"
#include "platform.h"
#include "timeutil.h"

#include <string.h>
#include <ctype.h>
#include <strings.h>
#include <algorithm>
#include <map>
#include <set>

bool is_retail_id(const std::string& id)
{
    static const char* pre[] = {"CUSA", "PLAS", "PCAS", "PCJS", "PLJS", "PCKS", "PLJM", "PLKS", "PCJM", "PCAB", "PCAD", "PCED", "PCES", "PCEA", "PCEB", "PCEC", "PCEE", "PCEF", "PCEG"};
    if (id.size() != 9) return false;
    for (const char* p : pre)
        if (id.compare(0, 4, p) == 0) return true;
    return false;
}

std::string library_icon_path(const std::string& id)
{
    for (const std::string& root : platform_appmeta_roots()) {
        std::string p = path_join(path_join(root, id), "icon0.png");
        if (local_exists(p)) return p;
    }
    return "";
}

static bool wanted_category(const std::string& cat)
{
    // gp* = patches, ac / gdac = add-on content: not titles of their own
    return !(cat.compare(0, 2, "gp") == 0 || cat == "ac" || cat == "gdac");
}

// Titles the console files as something other than a game: video apps (gde, gdk), big and background apps (gdc, gdd),
// system apps (gda) and cloud betas (gdl). Netflix and friends have CUSA ids like any game.
static bool app_category(const std::string& cat)
{
    return cat == "gda" || cat == "gdc" || cat == "gdd" || cat == "gde" || cat == "gdk" || cat == "gdl";
}

static bool is_playtime_column(const std::string& c)
{
    std::string l = c;
    for (auto& ch : l) ch = (char)tolower((unsigned char)ch);
    if (l.find("last") != std::string::npos || l.find("date") != std::string::npos) return false;
    return l.find("played") != std::string::npos && l.find("time") != std::string::npos;
}

// The console keeps one browse table PER USER: tbl_appbrowse_0279637799 (the user's id as ten decimal digits). Older notes and
// some tools call it plain tbl_appbrowse, so both count.
static bool is_browse_table(const std::string& name)
{
    static const char* p = "tbl_appbrowse";
    return strncasecmp(name.c_str(), p, strlen(p)) == 0;
}

struct InfoRow { std::string title, category; };

// tbl_appinfo is a key/value list per title (titleId, key, val): TITLE, CATEGORY, ... Present on every console that has any games.
static std::map<std::string, InfoRow> read_appinfo(const SqliteFile& db)
{
    std::map<std::string, InfoRow> info;
    const DbTable* t = db.table("tbl_appinfo");
    if (!t) return info;
    int cId = t->col("titleId"), cKey = t->col("key"), cVal = t->col("val");
    if (cId < 0 || cKey < 0 || cVal < 0) return info;
    db.scan(*t, [&](const std::vector<DbValue>& r) {
        std::string key = r[cKey].text();
        if (key != "TITLE" && key != "CATEGORY") return true;
        InfoRow& row = info[trim(r[cId].text())];
        (key == "TITLE" ? row.title : row.category) = trim(r[cVal].text());
        return true;
    });
    return info;
}

static bool is_hidden_id(const std::string& id) { return id.size() < 4 || id.compare(0, 4, "NPXS") == 0 || id == "TALY00001"; }

// Adds (or merges) one game; the same title shows up once per user.
static void add_game(std::vector<Game>& games, std::map<std::string, size_t>& index, Game&& g)
{
    auto it = index.find(g.id);
    if (it == index.end()) { index[g.id] = games.size(); games.push_back(std::move(g)); return; }
    Game& o = games[it->second];
    o.last_access = std::max(o.last_access, g.last_access);
    if (!o.bytes) o.bytes = g.bytes;
    if (!o.installed_at || (g.installed_at && g.installed_at < o.installed_at)) o.installed_at = g.installed_at;
    o.app = o.app || g.app;
}

static void read_browse_table(const SqliteFile& db, const DbTable& t, const std::map<std::string, InfoRow>& info, std::vector<Game>& games, std::map<std::string, size_t>& index)
{
    int cId = t.col("titleId"), cName = t.col("titleName"), cLast = t.col("lastAccessTime"), cInst = t.col("installDate"),
        cSize = t.col("contentSize"), cCat = t.col("category"), cVis = t.col("visible");
    if (cId < 0) return;
    db.scan(t, [&](const std::vector<DbValue>& r) {
        std::string id = trim(r[cId].text());
        if (is_hidden_id(id)) return true;
        if (cCat >= 0 && !wanted_category(r[cCat].text())) return true;
        if (cVis >= 0 && !r[cVis].is_null() && r[cVis].integer() == 0) return true;
        Game g;
        g.id = id;
        g.name = cName >= 0 ? trim(r[cName].text()) : "";
        if (g.name.empty()) { auto n = info.find(id); if (n != info.end()) g.name = n->second.title; }
        if (g.name.empty()) g.name = id;
        if (cLast >= 0) g.last_access = parse_db_time(r[cLast].text());
        if (cInst >= 0) g.installed_at = parse_db_time(r[cInst].text());
        if (cSize >= 0 && r[cSize].integer() > 0) g.bytes = (uint64_t)r[cSize].integer();
        g.retail = is_retail_id(id);
        std::string cat = cCat >= 0 ? trim(r[cCat].text()) : "";
        if (cat.empty()) { auto n = info.find(id); if (n != info.end()) cat = n->second.category; }
        g.app = app_category(cat);
        add_game(games, index, std::move(g));
        return true;
    });
}

// One text value out of a param.sfo (PSF: header, key table, data table). "" if it is not one or has no such key.
static std::string sfo_value(const std::string& d, const char* key)
{
    auto u16 = [&](size_t o) { return (uint32_t)((uint8_t)d[o] | ((uint8_t)d[o + 1] << 8)); };
    auto u32 = [&](size_t o) { return u16(o) | (u16(o + 2) << 16); };
    if (d.size() < 20 || d.compare(0, 4, std::string("\0PSF", 4)) != 0) return "";
    uint32_t kt = u32(8), dt = u32(12), n = u32(16);
    for (uint32_t i = 0; i < n && 20 + (size_t)i * 16 + 16 <= d.size(); i++) {
        size_t e = 20 + (size_t)i * 16;
        size_t k = (size_t)kt + u16(e);
        if (k >= d.size() || strncmp(d.c_str() + k, key, strlen(key) + 1) != 0) continue;
        size_t at = (size_t)dt + u32(e + 12), len = u32(e + 4);
        if (at >= d.size()) return "";
        len = std::min(len, d.size() - at);
        std::string v = d.substr(at, len);
        size_t z = v.find('\0');
        return trim(z == std::string::npos ? v : v.substr(0, z));
    }
    return "";
}

// Last resort when the database names no games at all: the installed folders (/user/app/<id>/app.pkg) and their param.sfo.
static void read_install_folders(std::vector<Game>& games, std::map<std::string, size_t>& index)
{
    std::vector<LocalEntry> ents;
    if (!local_list(platform_path("/user/app"), ents)) return;
    std::vector<std::string> roots = platform_appmeta_roots();
    roots.push_back(platform_path("/system_data/priv/appmeta"));
    for (const LocalEntry& e : ents) {
        if (!e.dir || e.name.size() != 9 || is_hidden_id(e.name) || !isupper((unsigned char)e.name[0])) continue;
        bool digits = true;
        for (size_t k = 4; k < 9; k++) if (!isdigit((unsigned char)e.name[k])) digits = false;
        if (!digits) continue;
        Game g;
        g.id = e.name;
        for (const std::string& root : roots) {
            std::string sfo;
            if (read_binary_file(path_join(path_join(root, e.name), "param.sfo"), sfo)) {
                g.name = sfo_value(sfo, "TITLE");
                const std::string cat = sfo_value(sfo, "CATEGORY");
                if (!cat.empty()) g.app = app_category(cat);
                if (!g.name.empty()) break;
            }
        }
        if (g.name.empty()) g.name = e.name;
        std::vector<LocalEntry> inside;
        if (local_list(path_join(platform_path("/user/app"), e.name), inside))
            for (const LocalEntry& f : inside)
                if (!f.dir && f.name == "app.pkg") g.bytes = f.size;
        g.retail = is_retail_id(e.name);
        add_game(games, index, std::move(g));
    }
}

std::vector<Game> library_load(ConsoleFacts& facts)
{
    facts = ConsoleFacts();
    std::vector<Game> games;
    SqliteFile db;
    std::string path = platform_path("/system_data/priv/mms/app.db");
    if (!db.open(path, facts.db_err)) {
        logf("app.db: %s", facts.db_err.c_str());
        return games;
    }
    facts.db_ok = true;
    facts.db_bytes = db.file_size();
    facts.wal = db.used_wal();

    std::map<std::string, size_t> index;
    std::map<std::string, InfoRow> info = read_appinfo(db);

    // 1. the browse tables (one per user; every user's list is merged)
    int browse_tables = 0;
    for (const DbTable& t : db.tables())
        if (is_browse_table(t.name) && t.col("titleId") >= 0) { read_browse_table(db, t, info, games, index); browse_tables++; }
    if (browse_tables) facts.source = strf("%d browse table%s", browse_tables, browse_tables == 1 ? "" : "s");
    else if (const DbTable* ci = db.table("tbl_contentinfo")) { read_browse_table(db, *ci, info, games, index); facts.source = "tbl_contentinfo"; }

    // 2. no browse table gave a game: the title list (tbl_appinfo: TITLE + CATEGORY per titleId)
    if (games.empty() && !info.empty()) {
        for (auto& kv : info) {
            if (is_hidden_id(kv.first) || kv.second.title.empty()) continue;
            if (!kv.second.category.empty() && !wanted_category(kv.second.category)) continue;
            Game g;
            g.id = kv.first;
            g.name = kv.second.title;
            g.retail = is_retail_id(g.id);
            g.app = app_category(kv.second.category);
            add_game(games, index, std::move(g));
        }
        if (!games.empty()) facts.source = "tbl_appinfo";
    }

    // 3. the database names nothing: the install folders
    if (games.empty()) {
        read_install_folders(games, index);
        if (!games.empty()) facts.source = "install folders";
    }
    if (games.empty()) facts.source = "nothing found";

    // What every table with a titleId looks like, and whether the console keeps play time itself.
    for (const DbTable& t : db.tables()) {
        int cId = t.col("titleId");
        if (cId < 0 && !is_browse_table(t.name)) continue;
        size_t rows = 0;
        int pcol = -1;
        for (size_t k = 0; k < t.cols.size(); k++)
            if (is_playtime_column(t.cols[k])) { pcol = (int)k; break; }
        if (pcol >= 0 && cId >= 0) {
            db.scan(t, [&](const std::vector<DbValue>& r) {
                rows++;
                auto it = index.find(trim(r[cId].text()));
                int64_t v = r[pcol].integer();
                if (it != index.end() && v > 0) {
                    Game& g = games[it->second];
                    g.console_secs = (g.console_secs < 0 ? 0 : g.console_secs) + v;
                }
                return true;
            });
            facts.console_playtime = true;
            if (facts.console_playtime_col.empty()) facts.console_playtime_col = t.name + "." + t.cols[(size_t)pcol];
        } else {
            rows = db.scan(t, [](const std::vector<DbValue>&) { return true; });
        }
        facts.tables.push_back(strf("%s (%zu columns, %zu rows)", t.name.c_str(), t.cols.size(), rows));
    }
    for (Game& g : games) g.icon = library_icon_path(g.id);
    facts.games = (int)games.size();
    logf("app.db: %zu bytes%s, %d games (%s), console play time: %s", facts.db_bytes, facts.wal ? " (+wal)" : "", facts.games, facts.source.c_str(),
         facts.console_playtime ? facts.console_playtime_col.c_str() : "not kept");
    // The tables are logged when no game turned up, so a report from a console says what to adapt.
    if (games.empty())
        for (const DbTable& t : db.tables()) logf("app.db table: %s (%zu columns)", t.name.c_str(), t.cols.size());
    return games;
}
