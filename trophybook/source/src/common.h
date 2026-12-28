// Trophy Book - common helpers
#pragma once

#include <stdint.h>
#include <stddef.h>
#include <string>
#include <functional>
#include <vector>

#define APP_NAME    "Trophy Book"
#define APP_VERSION "1.02"

// Logging: goes to stdout (GoldHEN klog on console) and to the log file.
void log_init(const std::string& path);
void logf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));

std::string strf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));

// Path helpers (always '/' separated)
std::string path_join(const std::string& a, const std::string& b);
std::string path_basename(const std::string& p);
std::string path_dirname(const std::string& p);
// Replace characters that are unsafe on SMB/FTP/NFS servers.
std::string sanitize_name(const std::string& s);
std::string trim(const std::string& s);
// At most max_bytes bytes of s, never ending in the middle of a UTF-8 character.
std::string utf8_cut(const std::string& s, size_t max_bytes);
const char* sys_err(int e);   // strerror() that is correct on PS4
std::string human_size(uint64_t bytes);
std::string timestamp_now();   // 2026-11-27_221500, the console's local time

// Local filesystem helpers
bool local_mkdirs(const std::string& path);
bool local_is_dir(const std::string& path);
bool local_exists(const std::string& path);
struct LocalEntry { std::string name; bool dir; uint64_t size; };
bool local_list(const std::string& path, std::vector<LocalEntry>& out);
bool local_copy_file(const std::string& src, const std::string& dst, std::string& err);
bool read_text_file(const std::string& path, std::string& out);
bool write_text_file(const std::string& path, const std::string& data);

// Binary files
bool read_binary_file(const std::string& path, std::string& out);   // same as read_text_file, named for what it holds
bool append_text_file(const std::string& path, const std::string& data);
bool local_remove(const std::string& path);

// Settings kept in /data/trophybook/settings.ini ("key=value" lines).
void settings_open(const std::string& path);
std::string setting_get(const std::string& key, const std::string& def);
void setting_set(const std::string& key, const std::string& value);
// Calls fn for each line of a text (without the line break).
void for_lines(const std::string& text, const std::function<void(const std::string&)>& fn);
