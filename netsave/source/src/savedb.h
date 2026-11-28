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

// Writes the rows from savedb_export back: deletes this game's rows with the same save folder names, then
// inserts the stored ones (only columns the current table still has). A copy of the database is kept in
// undo_dir first. rows = number of rows written.
bool savedb_import(const PsUser& u, const std::string& title_id, const std::string& text, const std::string& undo_dir,
                   int& rows, std::string& err);

// Does the database have at least one row for this game?
bool savedb_has_title(const PsUser& u, const std::string& title_id);

// Writes the table layout and the row count to the log (for diagnosing a console we haven't seen).
void savedb_log_schema(const PsUser& u);
