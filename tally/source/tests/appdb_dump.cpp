// Dumps every table of an SQLite file through appdb.cpp, one row per line: table<TAB>col=value<TAB>... (checked against Python's sqlite3).
#include "../src/appdb.h"
#include <stdio.h>
#include <string.h>

static std::string esc(const DbValue& v)
{
    switch (v.kind) {
    case DbValue::Null: return "NULL";
    case DbValue::Int: return strf("i:%lld", (long long)v.i);
    case DbValue::Real: return strf("r:%.15g", v.r);
    case DbValue::Text: case DbValue::Blob: {
        std::string o = v.kind == DbValue::Text ? "t:" : "b:";
        for (unsigned char c : v.s) {
            if (c == '\\' || c < 0x20 || (v.kind == DbValue::Blob && c >= 0x7f)) o += strf("\\x%02x", c);
            else o += (char)c;
        }
        return o;
    }
    }
    return "";
}

int main(int argc, char** argv)
{
    if (argc < 2) return 2;
    SqliteFile db;
    std::string err;
    if (!db.open(argv[1], err)) { fprintf(stderr, "open: %s\n", err.c_str()); return 1; }
    fprintf(stderr, "wal=%d pages=%u\n", db.used_wal(), db.page_count());
    for (auto& t : db.tables()) {
        printf("#table %s %zu", t.name.c_str(), t.cols.size());
        for (auto& c : t.cols) printf(" %s", c.c_str());
        printf("\n");
        db.scan(t, [&](const std::vector<DbValue>& r) {
            printf("%s", t.name.c_str());
            for (auto& v : r) printf("\t%s", esc(v).c_str());
            printf("\n");
            return true;
        });
    }
    return 0;
}
