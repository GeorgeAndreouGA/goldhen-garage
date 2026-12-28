// Handset - common helpers
#pragma once

#include <stdint.h>
#include <stddef.h>
#include <string>
#include <vector>

#define APP_NAME    "Handset"
#define APP_VERSION "1.07"

// Logging: goes to stdout (GoldHEN klog on console) and to the log file.
void log_init(const std::string& path);
void logf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));

std::string strf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));

// Crash notes. A console gives no crash report, so the app keeps a short note of what each thread is doing ("crumbs") and,
// if the process dies from a signal or an uncaught C++ exception, writes the signal and those notes to the log first.
void crash_init();
void crumb_set(int slot, const std::string& what);   // slot 0 = screen thread, 1.. = web workers; "" = idle

// Path helpers (always '/' separated)
std::string path_join(const std::string& a, const std::string& b);
std::string path_basename(const std::string& p);
std::string path_dirname(const std::string& p);
// Replace characters that are unsafe on SMB/FTP/NFS servers.
std::string sanitize_name(const std::string& s);
std::string trim(const std::string& s);
const char* sys_err(int e);   // strerror() that is correct on PS4
std::string human_size(uint64_t bytes);
// A UTF-8 title in the shape it sorts by: lower case, accents dropped from Latin and Greek. Other alphabets follow Latin.
std::string fold_latin(const std::string& s);
// Cuts `s` to at most `chars` characters (not bytes), adding an ellipsis if it had to.
std::string ellipsize(const std::string& s, int chars);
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
