// PS4 NetSave - finding, backing up and restoring save data
//
// Layout on the console:  /user/home/<userhex>/savedata/<TITLEID>/
//     sdimg_<SAVEDIR>   encrypted save image (PFS)
//     <SAVEDIR>.bin     sealed key for that image (bound to this console)
// We copy these files exactly as they are. That means a backup can be restored on the SAME console.
//
// Layout on the share:    <folder the user picked>/<TITLEID> - <Game Name>/<YYYY-MM-DD_HHMMSS>/
//                          with a netsave.txt manifest (title id, user id) next to the save files.
#pragma once

#include <pthread.h>
#include "common.h"
#include "platform.h"
#include "remote.h"

struct SaveTitle {
    std::string title_id;     // CUSA12345
    std::string name;         // game name from param.sfo, or the title id
    std::string local_dir;    // full path on the console
    uint64_t bytes = 0;
    int files = 0;
};

// Read TITLE from an installed game's param.sfo (cached). Returns "" if unknown.
std::string game_name(const std::string& title_id);
bool parse_sfo_string(const std::string& sfo_path, const char* key, std::string& out);

std::vector<SaveTitle> saves_for_user(const PsUser& u);

// Shared state between a worker thread and the UI.
struct JobProgress {
    pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    std::string stage;          // "Uploading", "Checking", ...
    std::string current;        // current file
    uint64_t bytes_done = 0, bytes_total = 0;
    int items_done = 0, items_total = 0;
    volatile bool cancel = false;
    volatile bool finished = false;
    bool ok = false;
    std::vector<std::string> errors;
    std::string summary;

    void set(const std::string& st, const std::string& cur)
    {
        pthread_mutex_lock(&lock); stage = st; current = cur; pthread_mutex_unlock(&lock);
    }
    void add_error(const std::string& e)
    {
        pthread_mutex_lock(&lock); errors.push_back(e); pthread_mutex_unlock(&lock);
    }
};

// Back up the given titles into dest_dir (an existing folder on the server). Runs synchronously (call from a
// worker thread). Connects/disconnects itself. Never creates anything above dest_dir.
void run_backup(const ServerConfig& cfg, const PsUser& user, const std::vector<SaveTitle>& titles,
                const std::string& dest_dir, JobProgress& prog);

// ---- restore

struct RemoteSnapshot {
    std::string path;       // full remote path of the snapshot folder
    std::string when;       // folder name (timestamp)
};
struct RemoteTitle {
    std::string title_id;
    std::string label;      // folder name, "CUSA12345 - Game"
    std::string path;
};

bool list_snapshots(Remote& r, const std::string& title_path, std::vector<RemoteSnapshot>& out, std::string& err);

bool is_title_id(const std::string& s);   // starts with CUSA12345-style id

// What a folder on the server holds, for restoring from the browser.
struct BackupInfo {
    enum Kind { NONE, SNAPSHOT, GAME } kind = NONE;
    std::string title_id;     // from the manifest, or from the folder names
    std::string user_hex;     // from the manifest ("" if unknown)
    std::vector<RemoteSnapshot> snapshots;   // GAME: its dated backups, newest first
};
// SNAPSHOT: the folder holds save files (sdimg_* or netsave.txt). GAME: it holds dated backup folders.
bool inspect_backup_folder(Remote& r, const std::string& path, BackupInfo& out, std::string& err);
// Reads title_id / user_id from a snapshot's netsave.txt, if it has one.
void read_backup_manifest(Remote& r, const std::string& snapshot_path, BackupInfo& out);

// Copies one snapshot back into /user/home/<user>/savedata/<TITLEID>/. Existing files are first
// copied to <data_dir>/undo/... so a bad restore can be reversed.
void run_restore(const ServerConfig& cfg, const std::string& snapshot_path, const std::string& title_id,
                 const PsUser& target, JobProgress& prog);
