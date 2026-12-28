// Uplink - runs a batch of uploads (files, and folders as ZIPs) on a worker thread, with progress for the UI.
#pragma once
#include "common.h"
#include "cloud.h"
#include <pthread.h>

struct SendItem {
    std::string path;        // file or folder on the console
    bool dir = false;
    std::string name;        // name to use in the cloud (for folders: without ".zip")
    uint64_t size = 0;       // bytes (for folders: sum of the files)
    std::string folder;      // files sent as part of a folder: the sub-folder they go into ("" = the destination itself)
    std::string save_root;   // a save folder: where its files sit inside the zip, "PS4/SAVEDATA/<folder>/<TITLEID>"
};

struct UploadStatus {
    pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    std::string stage;               // "uploading", "zipping", "signing in to mega"...
    std::string current;             // file being worked on
    std::string note;                // short extra line from the provider ("Solving MEGA's sign-in challenge...")
    int index = 0, total = 0;        // item number (1-based) and count
    uint64_t file_done = 0, file_size = 0;
    uint64_t done = 0, all = 0;      // bytes over the whole batch
    double speed = 0;                // bytes per second, smoothed
    int ok_count = 0;
    int skipped = 0;                 // not moved because the very same file was already at the other end
    int saves_ready = 0;             // Receive: saves unpacked on a USB stick, ready for Apollo Save Tool
    int save_zips_kept = 0;          // Receive: save backups that landed on the console, where nothing can use them
    std::vector<std::string> errors;
    bool finished = false;
    volatile bool cancel = false;
    std::string summary;
    bool ok = false;
    int64_t started_ms = 0;
};

// Watches for failures that are about the connection or the account rather than one file, so that a batch of hundreds
// does not fail one file at a time.
struct BatchGuard {
    int in_a_row = 0;
    void worked() { in_a_row = 0; }
    bool give_up(const std::string& error_text);   // call after each failed file; true = leave the rest
};
// The closing line of a batch: "12 files sent to MEGA. 3 more were already there."
std::string batch_summary(const UploadStatus& st, const char* verb, const char* preposition, const std::string& service, int not_tried);

// Starts the worker; returns immediately. Join with upload_wait().
void upload_start(Provider* p, const std::vector<SendItem>& items, UploadStatus* st);
void upload_wait();
// Deletes temporary zips that an earlier run left behind (call once at start-up, before anything is uploading).
void upload_clean_temp();
