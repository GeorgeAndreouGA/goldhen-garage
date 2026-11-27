// PS4 NetSave - finding, backing up and restoring save data
//
// Layout on the console:  /user/home/<userhex>/savedata/<TITLEID>/
//     sdimg_<SAVEDIR>   encrypted save image (PFS)
//     <SAVEDIR>.bin     sealed key for that image (bound to this console)
// We copy these files exactly as they are. That means a backup can be restored on the SAME console.
//
// Layout on the share:    <base>/PS4Saves/<UserName>_<userhex>/<TITLEID> - <Game Name>/<YYYY-MM-DD_HHMMSS>/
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

// Root folder for backups on the share: <base>/PS4Saves
std::string backup_root(const ServerConfig& cfg);
std::string user_folder_name(const PsUser& u);

// Back up the given titles. Runs synchronously (call from a worker thread). Connects/disconnects itself.
void run_backup(const ServerConfig& cfg, const PsUser& user, const std::vector<SaveTitle>& titles, JobProgress& prog);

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

bool list_backup_users(Remote& r, const ServerConfig& cfg, std::vector<std::string>& folders, std::string& err);
bool list_backup_titles(Remote& r, const std::string& user_path, std::vector<RemoteTitle>& out, std::string& err);
bool list_snapshots(Remote& r, const std::string& title_path, std::vector<RemoteSnapshot>& out, std::string& err);

// Copies one snapshot back into /user/home/<user>/savedata/<TITLEID>/. Existing files are first
// copied to <data_dir>/undo/... so a bad restore can be reversed.
void run_restore(const ServerConfig& cfg, const std::string& snapshot_path, const std::string& title_id,
                 const PsUser& target, JobProgress& prog);
