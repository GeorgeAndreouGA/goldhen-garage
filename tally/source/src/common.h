// Tally - common helpers
#pragma once

#include <stdint.h>
#include <stddef.h>
#include <string>
#include <vector>

#define APP_NAME    "Tally"
#define APP_VERSION "1.05"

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
void utf8_pop_back(std::string& s);   // drops the last character, all of its bytes
uint32_t utf8_next(const std::string& s, size_t& i);   // the code point at i, and i moved past it
void utf8_append(std::string& s, uint32_t cp);
size_t utf8_length(const std::string& s);              // characters, not bytes
// For sorting and matching names: lower case, and Greek without its accents (capitals are often written without them).
std::string text_fold(const std::string& s);
std::string plural(int64_t n, const char* one, const char* many);   // "1 day", "3 days"
std::string ordinal(int n);                                        // "1st", "2nd", "23rd"
const char* sys_err(int e);   // strerror() that is correct on PS4
std::string human_size(uint64_t bytes);
std::string timestamp_now();   // 2026-11-27_221500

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
