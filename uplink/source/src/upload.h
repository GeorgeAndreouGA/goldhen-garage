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
    std::vector<std::string> errors;
    bool finished = false;
    volatile bool cancel = false;
    std::string summary;
    bool ok = false;
    int64_t started_ms = 0;
};

// Starts the worker; returns immediately. Join with upload_wait().
void upload_start(Provider* p, const std::vector<SendItem>& items, UploadStatus* st);
void upload_wait();
// Deletes temporary zips that an earlier run left behind (call once at start-up, before anything is uploading).
void upload_clean_temp();
