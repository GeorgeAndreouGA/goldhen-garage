// Uplink - where things worth sending live on a PS4 (captures, saves, USB drives).
#pragma once
#include "common.h"
#include "platform.h"

struct Source {
    std::string label;       // "Screenshots"
    std::string hint;        // "captures from your games"
    std::string path;        // real path (already mapped for host tests)
    bool newest_first = false;
};

// Folders that exist right now, in menu order: screenshots, video clips, USB drives, shared data.
std::vector<Source> sources_list();

struct SaveEntry {
    std::string title_id, name, dir;
    uint64_t bytes = 0;
    int files = 0;
};
std::vector<SaveEntry> saves_for_user(const PsUser& u);
std::string game_name(const std::string& title_id);
bool parse_sfo_string(const std::string& sfo_path, const char* key, std::string& out);
