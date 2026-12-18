// Trophy Book - a small read-only reader for SQLite database files (the console's app.db).
//
// Why not link SQLite? The PS4 build of libc is not what SQLite's file locking expects, and app.db is only ever read here.
// The file format is public and small enough: pages, b-trees, records. This reader loads the file (and its write-ahead log if
// the console left one) into memory and walks the tables. It never writes and never locks.
#pragma once

#include <functional>

#include "common.h"

struct DbValue {
    enum Kind { Null, Int, Real, Text, Blob } kind = Null;
    int64_t i = 0;
    double r = 0;
    std::string s;   // Text and Blob

    bool is_null() const { return kind == Null; }
    std::string text() const;      // anything as text
    int64_t integer() const;       // anything as a number (text is parsed)
};

struct DbTable {
    std::string name;
    std::vector<std::string> cols;
    int rowid_col = -1;            // INTEGER PRIMARY KEY column (stored as the row id), or -1
    uint32_t root = 0;
    int col(const std::string& c) const;   // index of a column, case-insensitive, or -1
};

class SqliteFile {
public:
    // Reads path (and path-wal when present). On failure returns false and err says why.
    bool open(const std::string& path, std::string& err);
    // Every table in sqlite_master, with its column names.
    const std::vector<DbTable>& tables() const { return tables_; }
    const DbTable* table(const std::string& name) const;
    // Calls fn(row) for each row, in row id order; row[k] belongs to table.cols[k]. fn returns false to stop.
    // Returns the number of rows visited.
    size_t scan(const DbTable& t, const std::function<bool(const std::vector<DbValue>&)>& fn) const;
    bool used_wal() const { return wal_frames_ > 0; }
    size_t file_size() const { return main_.size(); }
    uint32_t page_count() const { return npages_; }

private:
    const uint8_t* page(uint32_t n) const;     // 1-based; nullptr if out of range
    bool walk(uint32_t pg, int depth, const DbTable& t, const std::function<bool(const std::vector<DbValue>&)>& fn, size_t& count, bool& stop) const;
    bool read_cell(const uint8_t* cell, const uint8_t* page_end, uint32_t& rowid, std::string& payload) const;
    bool parse_record(const std::string& payload, uint32_t rowid, const DbTable& t, std::vector<DbValue>& row) const;
    void load_schema();

    std::string main_;
    std::vector<std::pair<uint32_t, std::string>> wal_pages_;   // committed WAL pages, last one wins
    std::vector<int> wal_index_;                                 // page number -> index into wal_pages_ or -1
    size_t wal_frames_ = 0;
    uint32_t page_size_ = 0, usable_ = 0, npages_ = 0;
    std::vector<DbTable> tables_;
};
