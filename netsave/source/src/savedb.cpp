#include "savedb.h"

#include <string.h>
#include <stdlib.h>
#include <algorithm>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include "../third_party/sqlite/sqlite3.h"

std::string savedb_path(const PsUser& u)
{
    return platform_system_data_root() + "/savedata/" + u.hex + "/db/user/savedata.db";
}

static std::string lower_s(std::string s)
{
    for (auto& c : s) if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
    return s;
}

static std::string quote_id(const std::string& s)
{
    std::string o = "\"";
    for (char c : s) { if (c == '"') o += '"'; o += c; }
    return o + "\"";
}

static std::string to_hex(const void* p, size_t n)
{
    static const char* d = "0123456789abcdef";
    std::string o;
    const unsigned char* b = (const unsigned char*)p;
    for (size_t i = 0; i < n; i++) { o += d[b[i] >> 4]; o += d[b[i] & 15]; }
    return o;
}

static std::string from_hex(const std::string& h)
{
    std::string o;
    auto v = [](char c) { return c >= 'a' ? c - 'a' + 10 : c >= 'A' ? c - 'A' + 10 : c - '0'; };
    for (size_t i = 0; i + 1 < h.size(); i += 2) o += (char)(v(h[i]) * 16 + v(h[i + 1]));
    return o;
}

struct Col { std::string name, type; bool pk = false; };
struct Layout { std::string table; std::vector<Col> cols; int title_col = -1, dir_col = -1; };

static bool read_layout(sqlite3* db, Layout& L, std::string& err)
{
    std::vector<std::string> tables;
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db, "SELECT name FROM sqlite_master WHERE type='table'", -1, &st, nullptr) != SQLITE_OK) {
        err = sqlite3_errmsg(db);
        return false;
    }
    while (sqlite3_step(st) == SQLITE_ROW) tables.push_back((const char*)sqlite3_column_text(st, 0));
    sqlite3_finalize(st);
    // Prefer a table called "savedata"; otherwise the first table with a title id column.
    std::sort(tables.begin(), tables.end(), [](const std::string& a, const std::string& b) {
        return (lower_s(a) == "savedata") > (lower_s(b) == "savedata");
    });
    for (auto& t : tables) {
        Layout c;
        c.table = t;
        if (sqlite3_prepare_v2(db, ("PRAGMA table_info(" + quote_id(t) + ")").c_str(), -1, &st, nullptr) != SQLITE_OK) continue;
        while (sqlite3_step(st) == SQLITE_ROW) {
            Col col;
            col.name = (const char*)sqlite3_column_text(st, 1);
            const unsigned char* ty = sqlite3_column_text(st, 2);
            col.type = ty ? (const char*)ty : "";
            col.pk = sqlite3_column_int(st, 5) != 0;
            c.cols.push_back(col);
        }
        sqlite3_finalize(st);
        for (size_t i = 0; i < c.cols.size(); i++) {
            std::string n = lower_s(c.cols[i].name);
            if (c.title_col < 0 && (n == "title_id" || n == "titleid")) c.title_col = (int)i;
            if (c.dir_col < 0 && (n == "dir_name" || n == "dirname" || n == "savedata_dir" || n == "save_dir")) c.dir_col = (int)i;
        }
        if (c.title_col < 0)
            for (size_t i = 0; i < c.cols.size(); i++)
                if (lower_s(c.cols[i].name).find("title_id") != std::string::npos) { c.title_col = (int)i; break; }
        if (c.title_col >= 0) { L = c; return true; }
    }
    err = "no table with a title_id column in the save database";
    return false;
}

// Never let SQLite touch the live system database file: the system keeps it open, and SQLite's locks and
// journal files can crash the console (0.1.4 did). Like Apollo Save Tool, read the whole file into memory,
// work on the in-memory copy, and (for a change) write the bytes back in one go. SQLite's file layer is
// never used.
static sqlite3* open_mem(const std::string& path, std::string& err)
{
    std::string bytes;
    if (!local_exists(path)) { err = "save database not found: " + path; return nullptr; }
    if (!read_text_file(path, bytes) || bytes.size() < 512) { err = "cannot read " + path; return nullptr; }
    logf("savedb: read %s (%zu bytes)", path.c_str(), bytes.size());
    sqlite3* db = nullptr;
    if (sqlite3_open(":memory:", &db) != SQLITE_OK) { err = "sqlite open failed"; if (db) sqlite3_close(db); return nullptr; }
    unsigned char* buf = (unsigned char*)sqlite3_malloc64(bytes.size());
    if (!buf) { err = "out of memory"; sqlite3_close(db); return nullptr; }
    memcpy(buf, bytes.data(), bytes.size());
    int rc = sqlite3_deserialize(db, "main", buf, (sqlite3_int64)bytes.size(), (sqlite3_int64)bytes.size(),
                                 SQLITE_DESERIALIZE_FREEONCLOSE | SQLITE_DESERIALIZE_RESIZEABLE);
    if (rc != SQLITE_OK) { err = std::string("cannot load the database: ") + sqlite3_errmsg(db); sqlite3_close(db); return nullptr; }
    sqlite3_exec(db, "PRAGMA temp_store=MEMORY", nullptr, nullptr, nullptr);
    return db;
}

static bool save_mem(sqlite3* db, const std::string& path, std::string& err)
{
    sqlite3_int64 n = 0;
    unsigned char* p = sqlite3_serialize(db, "main", &n, 0);
    if (!p || n <= 0) { err = "cannot serialise the database"; return false; }
    // Overwrite the file in place (same inode). Replacing it with a new file would leave the system reading
    // the old one it already has open, so the change would never show.
    int fd = open(path.c_str(), O_WRONLY | O_TRUNC);
    if (fd < 0) { sqlite3_free(p); err = "cannot open " + path + " for writing: " + sys_err(errno); return false; }
    sqlite3_int64 done = 0;
    while (done < n) {
        ssize_t w = write(fd, p + done, (size_t)(n - done));
        if (w <= 0) break;
        done += w;
    }
    fsync(fd);
    close(fd);
    sqlite3_free(p);
    if (done != n) { err = "short write to " + path; return false; }
    logf("savedb: wrote %s (%lld bytes)", path.c_str(), (long long)n);
    return true;
}

bool savedb_export(const PsUser& u, const std::string& title_id, std::string& text, int& rows, std::string& err)
{
    text.clear();
    rows = 0;
    sqlite3* db = open_mem(savedb_path(u), err);
    if (!db) return false;
    Layout L;
    bool ok = read_layout(db, L, err);
    if (ok) {
        sqlite3_stmt* st = nullptr;
        std::string q = "SELECT * FROM " + quote_id(L.table) + " WHERE " + quote_id(L.cols[L.title_col].name) + " = ?";
        if (sqlite3_prepare_v2(db, q.c_str(), -1, &st, nullptr) != SQLITE_OK) { err = sqlite3_errmsg(db); ok = false; }
        else {
            sqlite3_bind_text(st, 1, title_id.c_str(), -1, SQLITE_TRANSIENT);
            text = "netsave-savedb 1\ntable\t" + L.table + "\n";
            while (sqlite3_step(st) == SQLITE_ROW) {
                text += "row\n";
                int n = sqlite3_column_count(st);
                for (int i = 0; i < n; i++) {
                    int t = sqlite3_column_type(st, i);
                    const void* p = t == SQLITE_BLOB ? sqlite3_column_blob(st, i) : (const void*)sqlite3_column_text(st, i);
                    int len = sqlite3_column_bytes(st, i);
                    char tc = t == SQLITE_INTEGER ? 'i' : t == SQLITE_FLOAT ? 'f' : t == SQLITE_BLOB ? 'b' : t == SQLITE_NULL ? 'n' : 't';
                    text += strf("col\t%s\t%c\t%s\n", sqlite3_column_name(st, i), tc, t == SQLITE_NULL ? "" : to_hex(p, (size_t)len).c_str());
                }
                rows++;
            }
            sqlite3_finalize(st);
        }
    }
    sqlite3_close(db);
    return ok;
}

struct StoredRow { std::vector<std::string> name; std::vector<char> type; std::vector<std::string> val; };

static std::vector<StoredRow> parse_rows(const std::string& text)
{
    std::vector<StoredRow> out;
    size_t p = 0;
    while (p < text.size()) {
        size_t e = text.find('\n', p);
        if (e == std::string::npos) e = text.size();
        std::string line = text.substr(p, e - p);
        p = e + 1;
        if (line == "row") { out.emplace_back(); continue; }
        if (line.compare(0, 4, "col\t") != 0 || out.empty()) continue;
        size_t a = 4, b = line.find('\t', a);
        if (b == std::string::npos || b + 2 >= line.size() + 1) continue;
        std::string name = line.substr(a, b - a);
        char t = line[b + 1];
        std::string v = b + 3 <= line.size() ? from_hex(line.substr(b + 3)) : "";
        out.back().name.push_back(name);
        out.back().type.push_back(t);
        out.back().val.push_back(v);
    }
    return out;
}

static bool exec(sqlite3* db, const std::string& q, std::string& err)
{
    char* m = nullptr;
    if (sqlite3_exec(db, q.c_str(), nullptr, nullptr, &m) == SQLITE_OK) return true;
    err = m ? m : sqlite3_errmsg(db);
    sqlite3_free(m);
    return false;
}

static bool has_col(const Layout& L, const std::string& n)
{
    for (auto& c : L.cols) if (lower_s(c.name) == n) return true;
    return false;
}

// Insert values for the columns that exist. vals: column name -> (type, value).
static bool insert_row(sqlite3* db, const Layout& L, const std::vector<std::pair<std::string, std::pair<char, std::string>>>& vals, std::string& err)
{
    std::string cols, qs;
    std::vector<const std::pair<char, std::string>*> use;
    for (auto& v : vals) {
        const Col* c = nullptr;
        for (auto& x : L.cols) if (lower_s(x.name) == lower_s(v.first)) c = &x;
        if (!c || (c->pk && lower_s(c->type) == "integer")) continue;
        cols += (cols.empty() ? "" : ",") + quote_id(c->name);
        qs += qs.empty() ? "?" : ",?";
        use.push_back(&v.second);
    }
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db, ("INSERT INTO " + quote_id(L.table) + " (" + cols + ") VALUES (" + qs + ")").c_str(), -1, &st, nullptr) != SQLITE_OK) {
        err = sqlite3_errmsg(db);
        return false;
    }
    for (size_t k = 0; k < use.size(); k++) {
        const std::string& v = use[k]->second;
        int pi = (int)k + 1;
        switch (use[k]->first) {
        case 'i': sqlite3_bind_int64(st, pi, strtoll(v.c_str(), nullptr, 10)); break;
        case 'f': sqlite3_bind_double(st, pi, strtod(v.c_str(), nullptr)); break;
        case 'b': sqlite3_bind_blob(st, pi, v.data(), (int)v.size(), SQLITE_TRANSIENT); break;
        case 'n': sqlite3_bind_null(st, pi); break;
        default: sqlite3_bind_text(st, pi, v.data(), (int)v.size(), SQLITE_TRANSIENT); break;
        }
    }
    bool ok = sqlite3_step(st) == SQLITE_DONE;
    if (!ok) err = sqlite3_errmsg(db);
    sqlite3_finalize(st);
    return ok;
}

static int count_rows(sqlite3* db, const Layout& L, const std::string& title_id, const std::string& dir)
{
    sqlite3_stmt* st = nullptr;
    std::string q = "SELECT count(*) FROM " + quote_id(L.table) + " WHERE " + quote_id(L.cols[L.title_col].name) + "=?" +
                    (L.dir_col >= 0 ? " AND " + quote_id(L.cols[L.dir_col].name) + "=?" : "");
    if (sqlite3_prepare_v2(db, q.c_str(), -1, &st, nullptr) != SQLITE_OK) return -1;
    sqlite3_bind_text(st, 1, title_id.c_str(), -1, SQLITE_TRANSIENT);
    if (L.dir_col >= 0) sqlite3_bind_text(st, 2, dir.c_str(), -1, SQLITE_TRANSIENT);
    int n = sqlite3_step(st) == SQLITE_ROW ? sqlite3_column_int(st, 0) : -1;
    sqlite3_finalize(st);
    return n;
}

bool savedb_register(const PsUser& u, const std::string& title_id, const std::vector<SaveDirInfo>& dirs,
                     const std::string& stored_rows, const std::string& undo_dir, std::string& report, std::string& err)
{
    report.clear();
    std::string live = savedb_path(u);
    if (!local_exists(live)) { err = "save database not found: " + live; return false; }
    if (!undo_dir.empty()) {
        local_mkdirs(undo_dir);
        if (!local_copy_file(live, path_join(undo_dir, "savedata.db"), err)) { err = "safety copy of the save database failed: " + err; return false; }
    }
    sqlite3* db = open_mem(live, err);
    if (!db) return false;
    Layout L;
    bool ok = read_layout(db, L, err) && exec(db, "PRAGMA foreign_keys=OFF", err);
    std::vector<StoredRow> stored = parse_rows(stored_rows);
    int changed = 0;

    // account_id / user_id for a fresh row: copy them from another save of the same user.
    std::string acct = "0";
    if (ok && has_col(L, "account_id")) {
        sqlite3_stmt* st = nullptr;
        if (sqlite3_prepare_v2(db, ("SELECT account_id FROM " + quote_id(L.table) + " WHERE account_id IS NOT NULL AND account_id != 0 LIMIT 1").c_str(), -1, &st, nullptr) == SQLITE_OK) {
            if (sqlite3_step(st) == SQLITE_ROW) acct = strf("%lld", (long long)sqlite3_column_int64(st, 0));
            sqlite3_finalize(st);
        }
    }
    for (auto& d : dirs) {
        if (!ok) break;
        int have = count_rows(db, L, title_id, d.dir_name);
        if (have < 0) { err = sqlite3_errmsg(db); ok = false; break; }
        if (have == 0) {
            const StoredRow* sr = nullptr;
            for (auto& r : stored)
                for (size_t i = 0; i < r.name.size(); i++)
                    if (L.dir_col >= 0 && lower_s(r.name[i]) == lower_s(L.cols[L.dir_col].name) && r.val[i] == d.dir_name) sr = &r;
            std::vector<std::pair<std::string, std::pair<char, std::string>>> vals;
            if (sr) {
                for (size_t i = 0; i < sr->name.size(); i++) vals.push_back({sr->name[i], {sr->type[i], sr->val[i]}});
                report += d.dir_name + ": added the save list entry stored in the backup. ";
            } else {
                // Same fields Apollo Save Tool writes for a new save.
                time_t now = time(nullptr);
                struct tm tmv;
                gmtime_r(&now, &tmv);
                char mt[40];
                strftime(mt, sizeof(mt), "%Y-%m-%dT%H:%M:%S.00Z", &tmv);
                std::string b = strf("%u", d.blocks);
                vals = {{"title_id", {'t', title_id}}, {"dir_name", {'t', d.dir_name}}, {"main_title", {'t', d.main_title}},
                        {"sub_title", {'t', d.sub_title}}, {"detail", {'t', d.detail}}, {"tmp_dir_name", {'t', ""}},
                        {"is_broken", {'i', "0"}}, {"user_param", {'i', strf("%u", d.user_param)}}, {"blocks", {'i', b}},
                        {"free_blocks", {'i', b}}, {"size_kib", {'i', strf("%u", d.blocks * 32)}}, {"mtime", {'t', mt}},
                        {"fake_broken", {'i', "0"}}, {"account_id", {'i', acct}}, {"user_id", {'i', strf("%d", u.id)}},
                        {"faked_owner", {'i', "0"}}, {"cloud_icon_url", {'t', ""}}, {"cloud_revision", {'i', "0"}},
                        {"game_title_id", {'t', title_id}}};
                report += d.dir_name + ": created a new save list entry. ";
            }
            if (!insert_row(db, L, vals, err)) { ok = false; break; }
            changed++;
        } else report += d.dir_name + ": the save list already had it. ";
        if (d.has_details && L.dir_col >= 0 && has_col(L, "main_title")) {
            sqlite3_stmt* st = nullptr;
            bool hs = has_col(L, "sub_title"), hd = has_col(L, "detail"), hu = has_col(L, "user_param");
            std::string q = "UPDATE " + quote_id(L.table) + " SET main_title=?" + (hs ? ", sub_title=?" : "") + (hd ? ", detail=?" : "") +
                            (hu ? ", user_param=?" : "") + " WHERE " + quote_id(L.cols[L.title_col].name) + "=? AND " +
                            quote_id(L.cols[L.dir_col].name) + "=?";
            if (sqlite3_prepare_v2(db, q.c_str(), -1, &st, nullptr) != SQLITE_OK) { err = sqlite3_errmsg(db); ok = false; break; }
            int i = 1;
            sqlite3_bind_text(st, i++, d.main_title.c_str(), -1, SQLITE_TRANSIENT);
            if (hs) sqlite3_bind_text(st, i++, d.sub_title.c_str(), -1, SQLITE_TRANSIENT);
            if (hd) sqlite3_bind_text(st, i++, d.detail.c_str(), -1, SQLITE_TRANSIENT);
            if (hu) sqlite3_bind_int64(st, i++, d.user_param);
            sqlite3_bind_text(st, i++, title_id.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(st, i++, d.dir_name.c_str(), -1, SQLITE_TRANSIENT);
            if (sqlite3_step(st) != SQLITE_DONE) { err = sqlite3_errmsg(db); ok = false; }
            sqlite3_finalize(st);
            changed++;
        }
    }
    // Write the edited database back over the live file in one go.
    if (ok && changed > 0 && !save_mem(db, live, err)) { err = "writing the save database back failed: " + err; ok = false; }
    sqlite3_close(db);
    return ok;
}

bool savedb_has_title(const PsUser& u, const std::string& title_id)
{
    std::string text, err;
    int rows = 0;
    return savedb_export(u, title_id, text, rows, err) && rows > 0;
}

void savedb_log_schema(const PsUser& u)
{
    std::string err;
    sqlite3* db = open_mem(savedb_path(u), err);
    if (!db) {
        logf("savedata.db (%s): %s", u.hex.c_str(), err.c_str());
        // Show what is there, so the real location can be found from the log.
        for (std::string d : {platform_system_data_root() + "/savedata", platform_system_data_root() + "/savedata/" + u.hex,
                              platform_system_data_root() + "/savedata/" + u.hex + "/db", platform_system_data_root() + "/savedata/" + u.hex + "/db/user"}) {
            std::vector<LocalEntry> ents;
            std::string names;
            if (local_list(d, ents)) for (auto& e : ents) names += " " + e.name + (e.dir ? "/" : "");
            logf("  %s:%s", d.c_str(), names.empty() ? " (empty or unreadable)" : names.c_str());
        }
        return;
    }
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db, "SELECT name, sql FROM sqlite_master", -1, &st, nullptr) == SQLITE_OK) {
        while (sqlite3_step(st) == SQLITE_ROW) {
            const unsigned char* s = sqlite3_column_text(st, 1);
            logf("savedata.db %s: %s", (const char*)sqlite3_column_text(st, 0), s ? (const char*)s : "-");
        }
        sqlite3_finalize(st);
    } else logf("savedata.db: %s", sqlite3_errmsg(db));
    Layout L;
    if (read_layout(db, L, err) && sqlite3_prepare_v2(db, ("SELECT count(*) FROM " + quote_id(L.table)).c_str(), -1, &st, nullptr) == SQLITE_OK) {
        if (sqlite3_step(st) == SQLITE_ROW) logf("savedata.db: table %s, %d rows, title column %s, folder column %s", L.table.c_str(),
                                                 sqlite3_column_int(st, 0), L.cols[L.title_col].name.c_str(),
                                                 L.dir_col >= 0 ? L.cols[L.dir_col].name.c_str() : "(none)");
        sqlite3_finalize(st);
    } else logf("savedata.db: %s", err.c_str());
    sqlite3_close(db);
}
