#include "savedb.h"

#include <string.h>
#include <stdlib.h>
#include <algorithm>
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

static sqlite3* open_db(const std::string& path, bool write, std::string& err)
{
    if (!local_exists(path)) { err = "save database not found: " + path; return nullptr; }
    sqlite3* db = nullptr;
    if (sqlite3_open_v2(path.c_str(), &db, write ? SQLITE_OPEN_READWRITE : SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK) {
        err = std::string("cannot open ") + path + ": " + (db ? sqlite3_errmsg(db) : "out of memory");
        if (db) sqlite3_close(db);
        return nullptr;
    }
    sqlite3_busy_timeout(db, 3000);
    return db;
}

bool savedb_export(const PsUser& u, const std::string& title_id, std::string& text, int& rows, std::string& err)
{
    text.clear();
    rows = 0;
    sqlite3* db = open_db(savedb_path(u), false, err);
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

bool savedb_import(const PsUser& u, const std::string& title_id, const std::string& text, const std::string& undo_dir,
                   int& rows, std::string& err)
{
    rows = 0;
    std::vector<StoredRow> stored = parse_rows(text);
    if (stored.empty()) { err = "the backup has no save database rows"; return false; }
    std::string path = savedb_path(u);
    if (!undo_dir.empty()) {
        local_mkdirs(undo_dir);
        if (!local_copy_file(path, path_join(undo_dir, "savedata.db"), err)) { err = "safety copy of the save database failed: " + err; return false; }
    }
    sqlite3* db = open_db(path, true, err);
    if (!db) return false;
    Layout L;
    if (!read_layout(db, L, err)) { sqlite3_close(db); return false; }
    std::string T = quote_id(L.table), tcol = quote_id(L.cols[L.title_col].name);
    bool ok = sqlite3_exec(db, "BEGIN IMMEDIATE", nullptr, nullptr, nullptr) == SQLITE_OK;
    if (!ok) err = std::string("database busy: ") + sqlite3_errmsg(db);
    for (auto& r : stored) {
        if (!ok) break;
        // Remove the row this one replaces: same game and, if known, same save folder.
        std::string dirv;
        bool have_dir = false;
        if (L.dir_col >= 0)
            for (size_t i = 0; i < r.name.size(); i++)
                if (lower_s(r.name[i]) == lower_s(L.cols[L.dir_col].name)) { dirv = r.val[i]; have_dir = true; }
        sqlite3_stmt* st = nullptr;
        std::string del = "DELETE FROM " + T + " WHERE " + tcol + " = ?" + (have_dir ? " AND " + quote_id(L.cols[L.dir_col].name) + " = ?" : "");
        if (sqlite3_prepare_v2(db, del.c_str(), -1, &st, nullptr) != SQLITE_OK) { err = sqlite3_errmsg(db); ok = false; break; }
        sqlite3_bind_text(st, 1, title_id.c_str(), -1, SQLITE_TRANSIENT);
        if (have_dir) sqlite3_bind_text(st, 2, dirv.data(), (int)dirv.size(), SQLITE_TRANSIENT);
        if (sqlite3_step(st) != SQLITE_DONE) { err = sqlite3_errmsg(db); ok = false; }
        sqlite3_finalize(st);
        if (!ok) break;
        // Insert the columns the table still has. An INTEGER PRIMARY KEY gets a fresh value.
        std::vector<size_t> use;
        std::string cols, qs;
        for (size_t i = 0; i < r.name.size(); i++) {
            const Col* c = nullptr;
            for (auto& x : L.cols) if (lower_s(x.name) == lower_s(r.name[i])) c = &x;
            if (!c || (c->pk && lower_s(c->type) == "integer")) continue;
            use.push_back(i);
            cols += (cols.empty() ? "" : ",") + quote_id(c->name);
            qs += qs.empty() ? "?" : ",?";
        }
        std::string ins = "INSERT INTO " + T + " (" + cols + ") VALUES (" + qs + ")";
        if (sqlite3_prepare_v2(db, ins.c_str(), -1, &st, nullptr) != SQLITE_OK) { err = sqlite3_errmsg(db); ok = false; break; }
        for (size_t k = 0; k < use.size(); k++) {
            size_t i = use[k];
            const std::string& v = r.val[i];
            int pi = (int)k + 1;
            switch (r.type[i]) {
            case 'i': sqlite3_bind_int64(st, pi, strtoll(v.c_str(), nullptr, 10)); break;
            case 'f': sqlite3_bind_double(st, pi, strtod(v.c_str(), nullptr)); break;
            case 'b': sqlite3_bind_blob(st, pi, v.data(), (int)v.size(), SQLITE_TRANSIENT); break;
            case 'n': sqlite3_bind_null(st, pi); break;
            default: sqlite3_bind_text(st, pi, v.data(), (int)v.size(), SQLITE_TRANSIENT); break;
            }
        }
        if (sqlite3_step(st) != SQLITE_DONE) { err = std::string("insert: ") + sqlite3_errmsg(db); ok = false; }
        sqlite3_finalize(st);
        if (ok) rows++;
    }
    if (ok && sqlite3_exec(db, "COMMIT", nullptr, nullptr, nullptr) != SQLITE_OK) { err = std::string("commit: ") + sqlite3_errmsg(db); ok = false; }
    if (!ok) { sqlite3_exec(db, "ROLLBACK", nullptr, nullptr, nullptr); rows = 0; }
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
    sqlite3* db = open_db(savedb_path(u), false, err);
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
