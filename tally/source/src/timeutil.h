// Tally - calendar maths. All days are "local days": whole days since 1970-01-01 in the console's own time zone.
#pragma once

#include "common.h"

struct Civil { int y, m, d; };

int64_t days_from_civil(int y, int m, int d);          // 1970-01-01 = 0
Civil civil_from_days(int64_t z);
int weekday_of_day(int64_t day);                        // 0 = Monday ... 6 = Sunday
int days_in_month(int y, int m);

// Local time handling. set_utc_offset() is called once at start with platform_utc_offset().
void time_set_utc_offset(int seconds);
int time_utc_offset();
int64_t day_of(int64_t utc_epoch);                      // local day of a moment
int64_t epoch_of_day(int64_t day);                      // UTC moment when that local day begins
int hour_of(int64_t utc_epoch);                         // local hour 0-23

// "2026-11-03 21:15:05[.123]" (what app.db keeps, in UTC) to epoch seconds. 0 if it does not parse.
int64_t parse_db_time(const std::string& s);

const char* month_name(int m);                          // 1-12 -> "January"
const char* month_short(int m);                         // "Jan"
const char* weekday_short(int wd);                      // 0 = Monday -> "Mon"

std::string fmt_date_short(int64_t day);                // "12 Dec"
std::string fmt_date_long(int64_t day);                 // "Saturday 12 December 2026"
std::string fmt_hours(int64_t secs, bool hm);           // "14.5" or "14h 30m"; under an hour "42m"
std::string fmt_ago(int64_t from_day, int64_t today);   // "today", "yesterday", "5 days ago", "3 weeks ago", "8 months ago"
std::string fmt_amount(int64_t secs);                   // "42m" or "1.5 hours", for use inside a sentence
// How a month compares with the one before it. `partial`: the month is not over yet.
std::string month_compare(int64_t secs, int64_t before, bool partial);
