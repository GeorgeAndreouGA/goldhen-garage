// PS4 NetSave - the system save database (/system_data/savedata/<userhex>/db/user/savedata.db)
//
// The PS4 lists saves (in games and in Settings > Saved Data) from this SQLite database, not from the
// files in /user/home/<user>/savedata. A restored save with no row in it stays invisible. So a backup
// also stores the game's rows, and a restore writes them back. The schema is read at run time
// (PRAGMA table_info), so no column names are hard-coded beyond finding the title id column.
#pragma once

#include "common.h"
#include "platform.h"

std::string savedb_path(const PsUser& u);

// Rows for one game, serialised as text (column names and hex values). Returns false if the database or
// table can't be read; text is then empty. rows = number of rows found (may be 0).
bool savedb_export(const PsUser& u, const std::string& title_id, std::string& text, int& rows, std::string& err);

// One restored save folder, as the system save list needs it.
struct SaveDirInfo {
    std::string dir_name;        // SAVEDATA00 (from sdimg_SAVEDATA00)
    uint32_t blocks = 0;         // image size / 32 KiB
    bool has_details = false;    // the fields below came from the save's own sce_sys/param.sfo
    std::string main_title, sub_title, detail;
    uint32_t user_param = 0;
};

// Makes sure the system save list has an entry for each restored folder, the way Apollo Save Tool does it:
// an existing entry is kept, a missing one is taken from the backup's stored rows (stored_rows, may be "")
// or else created fresh. Titles and details are then refreshed from the save's param.sfo when known.
// The database is edited as a copy (no journal files next to the live one) and written back in one go,
// after a safety copy goes to undo_dir. report says what was done.
bool savedb_register(const PsUser& u, const std::string& title_id, const std::vector<SaveDirInfo>& dirs,
                     const std::string& stored_rows, const std::string& undo_dir, std::string& report, std::string& err);

// Does the database have at least one row for this game?
bool savedb_has_title(const PsUser& u, const std::string& title_id);

// Writes the table layout and the row count to the log (for diagnosing a console we haven't seen).
void savedb_log_schema(const PsUser& u);
