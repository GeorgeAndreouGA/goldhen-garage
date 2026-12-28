// Uplink - store-only (no compression) ZIP writer, with ZIP64 for big folders.
#pragma once
#include "common.h"
#include <functional>

// Recursively sums file sizes under dir.
uint64_t dir_size(const std::string& dir, uint64_t* file_count = nullptr);

// The files inside dir (recursively) for sending them one by one: `folder` is where each sits, starting with root_name.
// What never goes into a zip is left out here too. False, with the reason, when something cannot be read.
struct FolderFile { std::string path, folder, name; uint64_t size = 0; };
bool folder_files(const std::string& dir, const std::string& root_name, std::vector<FolderFile>& out, std::string& err);

// Writes dir (recursively) into zip_path. Entries are stored under root_name/.
// progress(bytes_done, bytes_total); cancel() true aborts (the partial zip is deleted).
bool zip_folder(const std::string& dir, const std::string& zip_path, const std::string& root_name,
                const std::function<void(uint64_t, uint64_t)>& progress, const std::function<bool()>& cancel, std::string& err);
