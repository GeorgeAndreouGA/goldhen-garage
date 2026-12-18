// Loupe - param.sfo reader (the little key/value file every title and package carries).
#pragma once

#include "common.h"

bool sfo_string(const std::string& d, const char* key, std::string& out);
bool sfo_uint(const std::string& d, const char* key, uint32_t& out);
// 0x09000000 -> "9.00" (the console keeps firmware numbers as binary-coded decimal in the top bytes)
std::string fw_text(uint32_t sys_ver);
// "01.05" -> 105, "1.5" -> 105; -1 when it does not look like a version. Two parts, major*100 + minor.
int version_num(const std::string& v);
