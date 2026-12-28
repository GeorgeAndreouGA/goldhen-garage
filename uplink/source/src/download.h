// Uplink - Receive: copies files from the cloud to the console on a worker thread, with progress for the UI.
#pragma once
#include "common.h"
#include "cloud.h"
#include "upload.h"   // UploadStatus is shared: the progress screen reads the same fields for both directions

struct RecvItem {
    CloudEntry e;          // a file (not a folder)
    std::string rel;       // where it goes under the destination, '/' separated, every part already safe for the console
};

// Turns what the user ticked into a flat list of files: folders are listed, all the way down. Gives up quietly at
// kMaxDepth levels / kMaxFiles files and says so in `note`. Runs on the calling thread (the UI calls it inside run_task).
bool download_expand(Provider* p, const std::vector<CloudEntry>& picked, std::vector<RecvItem>& out, std::string& note, UploadControl& uc,
                     std::string& err);

// Starts the worker; returns immediately. Files land in dest_dir (created if missing), never replacing a file that is
// already there ("name (2).ext" is used instead). Join with download_wait().
// usb_root: dest_dir is on a USB stick with this root, so save backups are also unpacked into its PS4/SAVEDATA.
void download_start(Provider* p, const std::vector<RecvItem>& items, const std::string& dest_dir, UploadStatus* st,
                    const std::string& usb_root = "");
void download_wait();
// Deletes half-finished downloads (*.uplink-part) left under dest_dir by a crash. Nothing else is touched.
void download_clean_partials(const std::string& dest_dir);
