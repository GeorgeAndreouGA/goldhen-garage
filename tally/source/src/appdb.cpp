#include "appdb.h"

#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <ctype.h>
#include <algorithm>

namespace {

inline uint32_t be32(const uint8_t* p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }
inline uint32_t be16(const uint8_t* p) { return ((uint32_t)p[0] << 8) | p[1]; }

// SQLite varint: 1-9 bytes, big-endian, 7 bits each (the ninth byte has all 8).
bool read_varint(const uint8_t* p, const uint8_t* end, uint64_t& v, int& n)
{
    v = 0;
    for (int i = 0; i < 9; i++) {
        if (p + i >= end) return false;
        if (i == 8) { v = (v << 8) | p[i]; n = 9; return true; }
        v = (v << 7) | (p[i] & 0x7F);
        if (!(p[i] & 0x80)) { n = i + 1; return true; }
    }
    return false;
}

std::string utf16_to_utf8(const uint8_t* p, size_t n, bool big)
{
    std::string o;
    for (size_t i = 0; i + 1 < n; i += 2) {
        uint32_t cp = big ? be16(p + i) : (uint32_t)(p[i] | (p[i + 1] << 8));
        if (cp >= 0xD800 && cp < 0xDC00 && i + 3 < n) {
            uint32_t lo = big ? be16(p + i + 2) : (uint32_t)(p[i + 2] | (p[i + 3] << 8));
            if (lo >= 0xDC00 && lo < 0xE000) { cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00); i += 2; }
        }
        if (cp < 0x80) o += (char)cp;
        else if (cp < 0x800) { o += (char)(0xC0 | (cp >> 6)); o += (char)(0x80 | (cp & 0x3F)); }
        else if (cp < 0x10000) { o += (char)(0xE0 | (cp >> 12)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
        else { o += (char)(0xF0 | (cp >> 18)); o += (char)(0x80 | ((cp >> 12) & 0x3F)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
    }
    return o;
}

std::string upper(std::string s)
{
    for (auto& c : s) c = (char)toupper((unsigned char)c);
    return s;
}

// Column names out of a CREATE TABLE statement.
void parse_columns(const std::string& sql, DbTable& t)
{
    size_t open = sql.find('(');
    if (open == std::string::npos) return;
    std::vector<std::string> parts;
    std::string cur;
    int depth = 0;
    char quote = 0;
    for (size_t i = open + 1; i < sql.size(); i++) {
        char c = sql[i];
        if (quote) {
            cur += c;
            if (c == quote) quote = 0;
            continue;
        }
        if (c == '"' || c == '\'' || c == '`') { quote = c; cur += c; continue; }
        if (c == '[') { quote = ']'; cur += c; continue; }
        if (c == '(') { depth++; cur += c; continue; }
        if (c == ')') {
            if (depth == 0) break;
            depth--;
            cur += c;
            continue;
        }
        if (c == ',' && depth == 0) { parts.push_back(cur); cur.clear(); continue; }
        cur += c;
    }
    if (!trim(cur).empty()) parts.push_back(cur);
    for (const std::string& raw : parts) {
        std::string seg = trim(raw);
        if (seg.empty()) continue;
        std::string name;
        size_t i = 0;
        if (seg[0] == '"' || seg[0] == '`' || seg[0] == '[' || seg[0] == '\'') {
            char close = seg[0] == '[' ? ']' : seg[0];
            size_t e = seg.find(close, 1);
            if (e == std::string::npos) continue;
            name = seg.substr(1, e - 1);
            i = e + 1;
        } else {
            while (i < seg.size() && !isspace((unsigned char)seg[i])) i++;
            name = seg.substr(0, i);
            std::string kw = upper(name);
            if (kw == "PRIMARY" || kw == "UNIQUE" || kw == "CHECK" || kw == "FOREIGN" || kw == "CONSTRAINT") continue;
        }
        std::string rest = upper(trim(seg.substr(i)));
        if (rest.compare(0, 7, "INTEGER") == 0 && rest.find("PRIMARY KEY") != std::string::npos && rest.find("DESC") == std::string::npos)
            t.rowid_col = (int)t.cols.size();
        t.cols.push_back(name);
    }
}

} // namespace

std::string DbValue::text() const
{
    switch (kind) {
    case Null: return "";
    case Int: return strf("%lld", (long long)i);
    case Real: return strf("%.15g", r);
    default: return s;
    }
}

int64_t DbValue::integer() const
{
    switch (kind) {
    case Int: return i;
    case Real: return (int64_t)r;
    case Text: return (int64_t)strtoll(s.c_str(), nullptr, 10);
    default: return 0;
    }
}

int DbTable::col(const std::string& c) const
{
    for (size_t k = 0; k < cols.size(); k++)
        if (strcasecmp(cols[k].c_str(), c.c_str()) == 0) return (int)k;
    return -1;
}

const DbTable* SqliteFile::table(const std::string& name) const
{
    for (auto& t : tables_)
        if (strcasecmp(t.name.c_str(), name.c_str()) == 0) return &t;
    return nullptr;
}

bool SqliteFile::open(const std::string& path, std::string& err)
{
    tables_.clear();
    wal_pages_.clear();
    wal_index_.clear();
    wal_frames_ = 0;
    if (!read_binary_file(path, main_)) { err = "cannot read " + path; return false; }
    if (main_.size() < 512 || memcmp(main_.data(), "SQLite format 3", 16) != 0) { err = "not an SQLite file: " + path; return false; }
    const uint8_t* h = (const uint8_t*)main_.data();
    page_size_ = be16(h + 16);
    if (page_size_ == 1) page_size_ = 65536;
    if (page_size_ < 512 || (page_size_ & (page_size_ - 1))) { err = "bad page size"; return false; }
    usable_ = page_size_ - h[20];
    if (usable_ < 480) { err = "bad reserved space"; return false; }
    npages_ = (uint32_t)(main_.size() / page_size_);
    uint32_t hdr_pages = be32(h + 28);
    if (hdr_pages && hdr_pages < npages_ && be32(h + 24) == be32(h + 92)) npages_ = hdr_pages;

    // Write-ahead log: the committed frames are newer than the main file.
    std::string wal;
    if (read_binary_file(path + "-wal", wal) && wal.size() >= 32) {
        const uint8_t* w = (const uint8_t*)wal.data();
        uint32_t magic = be32(w);
        if ((magic == 0x377f0682 || magic == 0x377f0683) && be32(w + 8) == page_size_) {
            uint32_t salt1 = be32(w + 16), salt2 = be32(w + 20);
            size_t fs = 24 + page_size_;
            std::vector<std::pair<uint32_t, std::string>> pending;
            uint32_t db_pages = npages_;
            for (size_t off = 32; off + fs <= wal.size(); off += fs) {
                const uint8_t* f = w + off;
                if (be32(f + 8) != salt1 || be32(f + 12) != salt2) break;
                uint32_t pg = be32(f), after = be32(f + 4);
                if (pg == 0) break;
                pending.emplace_back(pg, std::string((const char*)f + 24, page_size_));
                if (after != 0) {   // a commit frame: everything pending is now part of the database
                    for (auto& pp : pending) {
                        if (wal_index_.size() <= pp.first) wal_index_.resize(pp.first + 1, -1);
                        if (wal_index_[pp.first] >= 0) wal_pages_[(size_t)wal_index_[pp.first]].second = std::move(pp.second);
                        else { wal_index_[pp.first] = (int)wal_pages_.size(); wal_pages_.push_back(std::move(pp)); }
                        wal_frames_++;
                    }
                    pending.clear();
                    db_pages = after;
                }
            }
            if (wal_frames_) npages_ = db_pages;
        }
    }
    load_schema();
    if (tables_.empty()) { err = "no tables found (damaged or empty database)"; return false; }
    return true;
}

const uint8_t* SqliteFile::page(uint32_t n) const
{
    if (n == 0) return nullptr;
    if (n < wal_index_.size() && wal_index_[n] >= 0) return (const uint8_t*)wal_pages_[(size_t)wal_index_[n]].second.data();
    size_t off = (size_t)(n - 1) * page_size_;
    if (off + page_size_ > main_.size()) return nullptr;
    return (const uint8_t*)main_.data() + off;
}

bool SqliteFile::read_cell(const uint8_t* cell, const uint8_t* page_end, uint32_t& rowid, std::string& payload) const
{
    uint64_t plen = 0, rid = 0;
    int n1 = 0, n2 = 0;
    if (!read_varint(cell, page_end, plen, n1)) return false;
    if (!read_varint(cell + n1, page_end, rid, n2)) return false;
    rowid = (uint32_t)rid;
    const uint8_t* body = cell + n1 + n2;
    uint32_t U = usable_, X = U - 35;
    uint64_t local = plen;
    if (plen > X) {
        uint32_t M = ((U - 12) * 32 / 255) - 23;
        uint64_t K = M + ((plen - M) % (U - 4));
        local = K <= X ? K : M;
    }
    if (body + local > page_end) return false;
    payload.assign((const char*)body, (size_t)local);
    if (local < plen) {
        if (body + local + 4 > page_end) return false;
        uint32_t ovf = be32(body + local);
        uint64_t left = plen - local;
        int guard = 0;
        while (left > 0 && ovf && guard++ < 100000) {
            const uint8_t* op = page(ovf);
            if (!op) return false;
            uint32_t next = be32(op);
            size_t take = (size_t)std::min<uint64_t>(left, U - 4);
            payload.append((const char*)op + 4, take);
            left -= take;
            ovf = next;
        }
        if (left > 0) return false;
    }
    return true;
}

bool SqliteFile::parse_record(const std::string& payload, uint32_t rowid, const DbTable& t, std::vector<DbValue>& row) const
{
    const uint8_t* p = (const uint8_t*)payload.data();
    const uint8_t* end = p + payload.size();
    uint64_t hs = 0;
    int n = 0;
    if (!read_varint(p, end, hs, n) || hs > payload.size() || hs < (uint64_t)n) return false;
    const uint8_t* hp = p + n;
    const uint8_t* hend = p + hs;
    const uint8_t* body = hend;
    row.clear();
    while (hp < hend) {
        uint64_t st = 0;
        int m = 0;
        if (!read_varint(hp, hend, st, m)) return false;
        hp += m;
        DbValue v;
        size_t len = 0;
        if (st == 0) { v.kind = DbValue::Null; }
        else if (st >= 1 && st <= 6) {
            static const int sz[7] = {0, 1, 2, 3, 4, 6, 8};
            len = (size_t)sz[st];
            if (body + len > end) return false;
            int64_t x = (int8_t)body[0];
            for (size_t k = 1; k < len; k++) x = (x << 8) | body[k];
            v.kind = DbValue::Int; v.i = x;
        } else if (st == 7) {
            len = 8;
            if (body + len > end) return false;
            uint64_t bits = 0;
            for (int k = 0; k < 8; k++) bits = (bits << 8) | body[k];
            memcpy(&v.r, &bits, 8);
            v.kind = DbValue::Real;
        } else if (st == 8) { v.kind = DbValue::Int; v.i = 0; }
        else if (st == 9) { v.kind = DbValue::Int; v.i = 1; }
        else if (st >= 12) {
            len = (size_t)((st - 12) / 2);
            if (body + len > end) return false;
            if (st & 1) {
                v.kind = DbValue::Text;
                int enc = (int)be32((const uint8_t*)main_.data() + 56);
                if (enc == 2) v.s = utf16_to_utf8(body, len, false);
                else if (enc == 3) v.s = utf16_to_utf8(body, len, true);
                else v.s.assign((const char*)body, len);
            } else {
                v.kind = DbValue::Blob;
                v.s.assign((const char*)body, len);
            }
        } else return false;
        body += len;
        row.push_back(std::move(v));
    }
    if (t.rowid_col >= 0 && (size_t)t.rowid_col < row.size() && row[t.rowid_col].is_null()) {
        row[t.rowid_col].kind = DbValue::Int;
        row[t.rowid_col].i = rowid;
    }
    row.resize(t.cols.size());   // columns added later by ALTER TABLE read as NULL
    return true;
}

bool SqliteFile::walk(uint32_t pg, int depth, const DbTable& t, const std::function<bool(const std::vector<DbValue>&)>& fn, size_t& count, bool& stop) const
{
    if (depth > 24 || stop) return false;
    const uint8_t* p = page(pg);
    if (!p) return false;
    const uint8_t* pend = p + page_size_;
    int base = pg == 1 ? 100 : 0;
    uint8_t type = p[base];
    uint32_t ncells = be16(p + base + 3);
    if (type == 0x0d) {
        const uint8_t* ptrs = p + base + 8;
        std::vector<DbValue> row;
        for (uint32_t c = 0; c < ncells && !stop; c++) {
            if (ptrs + 2 * c + 2 > pend) return false;
            uint32_t off = be16(ptrs + 2 * c);
            if (off >= page_size_) continue;
            uint32_t rowid = 0;
            std::string payload;
            if (!read_cell(p + off, pend, rowid, payload)) continue;
            if (!parse_record(payload, rowid, t, row)) continue;
            count++;
            if (!fn(row)) stop = true;
        }
        return true;
    }
    if (type == 0x05) {
        const uint8_t* ptrs = p + base + 12;
        for (uint32_t c = 0; c < ncells && !stop; c++) {
            if (ptrs + 2 * c + 2 > pend) return false;
            uint32_t off = be16(ptrs + 2 * c);
            if (off + 4 > page_size_) continue;
            walk(be32(p + off), depth + 1, t, fn, count, stop);
        }
        if (!stop) walk(be32(p + base + 8), depth + 1, t, fn, count, stop);
        return true;
    }
    return false;
}

size_t SqliteFile::scan(const DbTable& t, const std::function<bool(const std::vector<DbValue>&)>& fn) const
{
    size_t count = 0;
    bool stop = false;
    if (t.root) walk(t.root, 0, t, fn, count, stop);
    return count;
}

void SqliteFile::load_schema()
{
    DbTable master;
    master.name = "sqlite_master";
    master.cols = {"type", "name", "tbl_name", "rootpage", "sql"};
    master.root = 1;
    std::vector<DbTable> found;
    scan(master, [&](const std::vector<DbValue>& r) {
        if (r[0].text() != "table") return true;
        std::string name = r[1].text(), sql = r[4].text();
        if (name.compare(0, 7, "sqlite_") == 0 || upper(sql).find("VIRTUAL") != std::string::npos) return true;
        DbTable t;
        t.name = name;
        t.root = (uint32_t)r[3].integer();
        parse_columns(sql, t);
        found.push_back(std::move(t));
        return true;
    });
    tables_ = std::move(found);
}
