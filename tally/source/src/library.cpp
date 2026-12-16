#include "library.h"
#include "appdb.h"
#include "platform.h"
#include "timeutil.h"

#include <string.h>
#include <ctype.h>
#include <strings.h>
#include <algorithm>
#include <map>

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
    // gp = patch, ac / gdac = add-on content, gdc = game data content: not games of their own
    return !(cat == "gp" || cat == "ac" || cat == "gdac" || cat == "gdc");
}

static bool is_playtime_column(const std::string& c)
{
    std::string l = c;
    for (auto& ch : l) ch = (char)tolower((unsigned char)ch);
    if (l.find("last") != std::string::npos || l.find("date") != std::string::npos) return false;
    return l.find("played") != std::string::npos && l.find("time") != std::string::npos;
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
    const DbTable* browse = db.table("tbl_appbrowse");
    if (!browse) browse = db.table("tbl_contentinfo");
    if (browse) {
        int cId = browse->col("titleId"), cName = browse->col("titleName"), cLast = browse->col("lastAccessTime"), cInst = browse->col("installDate"),
            cSize = browse->col("contentSize"), cCat = browse->col("category"), cVis = browse->col("visible");
        if (cId >= 0) {
            db.scan(*browse, [&](const std::vector<DbValue>& r) {
                std::string id = trim(r[cId].text());
                if (id.size() < 4 || id.compare(0, 4, "NPXS") == 0 || id == "TALY00001") return true;
                if (cCat >= 0 && !wanted_category(r[cCat].text())) return true;
                if (cVis >= 0 && !r[cVis].is_null() && r[cVis].integer() == 0) return true;
                Game g;
                g.id = id;
                g.name = cName >= 0 ? trim(r[cName].text()) : "";
                if (g.name.empty()) g.name = id;
                if (cLast >= 0) g.last_access = parse_db_time(r[cLast].text());
                if (cInst >= 0) g.installed_at = parse_db_time(r[cInst].text());
                if (cSize >= 0 && r[cSize].integer() > 0) g.bytes = (uint64_t)r[cSize].integer();
                g.retail = is_retail_id(id);
                auto it = index.find(id);
                if (it == index.end()) { index[id] = games.size(); games.push_back(std::move(g)); }
                else {
                    Game& o = games[it->second];
                    o.last_access = std::max(o.last_access, g.last_access);
                    if (!o.bytes) o.bytes = g.bytes;
                }
                return true;
            });
        }
    }

    // What every table with a titleId looks like, and whether the console keeps play time itself.
    for (const DbTable& t : db.tables()) {
        int cId = t.col("titleId");
        if (cId < 0 && t.name != "tbl_appbrowse") continue;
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
    logf("app.db: %zu bytes%s, %d games, console play time: %s", facts.db_bytes, facts.wal ? " (+wal)" : "", facts.games,
         facts.console_playtime ? facts.console_playtime_col.c_str() : "not kept");
    return games;
}
