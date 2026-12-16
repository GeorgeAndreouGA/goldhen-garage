// Host tests for the parts of Tally that are plain logic: the ledger (sessions, days, streaks, the year in review),
// the plugins.ini editing, and the way the tracker's live file is picked up.
//   clang++ -std=c++17 -Isrc tests/logic_test.cpp src/{common,timeutil,ledger,library,appdb,platform,tracker}.cpp -o bin/logic_test
#include "ledger.h"
#include "platform.h"
#include "timeutil.h"
#include "tracker.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); g_fail++; } } while (0)

static int64_t T(int y, int m, int d, int hh = 0, int mm = 0) { return days_from_civil(y, m, d) * 86400 + hh * 3600 + mm * 60; }   // UTC

static void test_ini()
{
    bool ch = false;
    const std::string L = "/data/GoldHEN/plugins/tally_tracker.prx";
    std::string r = ini_with_plugin("", L, ch);
    CHECK(ch && r.find("[default]\n" + L + "\n") == 0);
    r = ini_with_plugin("[default]\n/data/GoldHEN/plugins/other.prx\n[shell_ui]\n/x.prx\n", L, ch);
    CHECK(ch && r == "[default]\n" + L + "\n/data/GoldHEN/plugins/other.prx\n[shell_ui]\n/x.prx\n");
    std::string twice = ini_with_plugin(r, L, ch);
    CHECK(!ch && twice == r);                                 // already there: untouched
    r = ini_with_plugin("[default]\r\n/a.prx\r\n", L, ch);
    CHECK(ch && r == "[default]\r\n" + L + "\r\n/a.prx\r\n");  // CRLF kept
    r = ini_with_plugin("; plugins\n[shell_ui]\n/x.prx\n", L, ch);
    CHECK(ch && r.find("[default]\n" + L) == 0);              // no [default] yet: made, first
    CHECK(ini_has_plugin(r, L));
    // a commented-out line does not count as installed
    CHECK(!ini_has_plugin("[default]\n; " + L + "\n", L));
    std::string back = ini_without_plugin(r, L, ch);
    CHECK(ch && !ini_has_plugin(back, L) && back.find("/x.prx") != std::string::npos);
    back = ini_without_plugin("[default]\n/a.prx\n", L, ch);
    CHECK(!ch && back == "[default]\n/a.prx\n");
}

static void write(const std::string& p, const std::string& s) { write_text_file(p, s); }

static void test_ledger()
{
    std::string dir = "/tmp/tally-logic-test/data";
    system("rm -rf /tmp/tally-logic-test");
    local_mkdirs(dir);
    time_set_utc_offset(2 * 3600);   // UTC+2: 23:30 UTC is already the next day
    // sessions (UTC): a normal one, one over local midnight, a duplicate record of the first, one too short, one absurdly long
    std::string s;
    s += "CUSA1\t" + std::to_string(T(2026, 3, 1, 10, 0)) + "\t3600\n";            // 12:00-13:00 local, 1 March
    s += "CUSA1\t" + std::to_string(T(2026, 3, 1, 10, 0)) + "\t5400\n";            // same session, later record: longer wins (5400)
    s += "CUSA2\t" + std::to_string(T(2026, 3, 1, 21, 30)) + "\t7200\n";           // 23:30 local on 1 March .. 01:30 on 2 March
    s += "CUSA2\t" + std::to_string(T(2026, 3, 3, 9, 0)) + "\t30\n";               // 30 s: not a session
    s += "CUSA3\t" + std::to_string(T(2026, 3, 4, 9, 0)) + "\t999999\n";           // 11 days: rubbish
    s += "CUSA1\t" + std::to_string(T(2026, 3, 2, 22, 0)) + "\t1800\n";            // 00:00 local, 3 March (22:00 UTC + 2h)
    s += "CUSA1\t" + std::to_string(T(2026, 3, 5, 12, 0)) + "\t600\n";             // 5 March
    s += "CUSA1\t" + std::to_string(T(2025, 12, 31, 23, 0)) + "\t3600\n";          // 1 Jan 2026 01:00 local: counts for 2026
    write(dir + "/sessions.tsv", s);
    write(dir + "/seen.tsv", "CUSA9\t" + std::to_string(T(2026, 3, 4, 12, 0)) + "\n");

    Ledger L;
    L.load(dir);
    L.rebuild();
    CHECK(L.sessions().size() == 5);                                   // duplicate merged, short and long dropped
    const GameStats* g1 = L.game("CUSA1");
    CHECK(g1 && g1->secs == 5400 + 1800 + 600 + 3600);
    CHECK(g1 && g1->sessions == 4 && g1->longest == 5400);
    int64_t d1 = days_from_civil(2026, 3, 1), d2 = d1 + 1, d3 = d1 + 2;
    const DayInfo* a = L.day(d1);
    CHECK(a && a->secs == 5400 + 1800);                                // CUSA1 5400 + the first 30 min of CUSA2 (23:30-24:00 local)
    CHECK(a && a->by_game.at("CUSA2") == 1800);
    const DayInfo* b = L.day(d2);
    CHECK(b && b->secs == 7200 - 1800 && b->by_game.at("CUSA2") == 5400);   // the rest spills into 2 March
    CHECK(b && b->sessions == 0);                                      // a session counts on the day it started
    const DayInfo* c = L.day(d3);
    CHECK(c && c->secs == 1800);
    const DayInfo* seen = L.day(d1 + 3);
    CHECK(seen && seen->seen && seen->secs == 0 && seen->played());
    // streak: 1, 2, 3, 4 (seen only), 5 March = five days in a row
    Streak st = L.current_streak(d1 + 4);
    CHECK(st.len == 5 && st.start == d1 && st.end == d1 + 4);
    CHECK(L.current_streak(d1 + 5).len == 5);                          // today (6 March) not played yet: alive until midnight
    CHECK(L.current_streak(d1 + 6).len == 0);                          // two days idle: over
    CHECK(L.best_streak().len == 5);
    // week totals
    CHECK(L.secs_in_days(d1, d1 + 4) == 5400 + 7200 + 1800 + 600);
    auto top = L.top_in_days(d1, d1 + 4, 2);
    CHECK(top.size() == 2 && top[0].first == "CUSA1" && top[0].second == 5400 + 1800 + 600 && top[1].first == "CUSA2" && top[1].second == 7200);   // CUSA1 7800 s, CUSA2 7200 s
    // the year in review
    Wrapped w = L.wrapped(2026);
    CHECK(w.any && w.games == 2 && w.top.size() == 2);
    CHECK(w.secs == 5400 + 7200 + 1800 + 600 + 3600);
    CHECK(w.month_secs[2] == 5400 + 7200 + 1800 + 600 && w.month_secs[0] == 3600);
    CHECK(w.longest_secs == 7200 && w.longest_game == "CUSA2");
    CHECK(w.late_nights == 1 || w.late_nights == 2);                   // 01:00 on 1 Jan and 00:00 on 3 March began after midnight
    CHECK(L.years().size() == 1 && L.years()[0] == 2026);
    CHECK(!L.wrapped(2024).any);
}

static void test_live()
{
    std::string dir = "/tmp/tally-logic-test/live";
    system("rm -rf /tmp/tally-logic-test/live");
    local_mkdirs(dir);
    // a live file left behind by a game that was killed: filed as a session when the app starts
    write(dir + "/live.txt", "CUSA7\t" + std::to_string(T(2026, 3, 1, 10, 0)) + "\t900\t" + std::to_string(T(2026, 3, 1, 10, 15)) + "\n");
    Ledger L;
    L.load(dir);
    L.ingest_live();
    L.rebuild();
    CHECK(!local_exists(dir + "/live.txt"));
    CHECK(L.sessions().size() == 1 && L.sessions()[0].secs == 900);
    std::string t;
    read_text_file(dir + "/sessions.tsv", t);
    CHECK(t == "CUSA7\t" + std::to_string(T(2026, 3, 1, 10, 0)) + "\t900\n");
    // a live file of nonsense is thrown away without a session
    write(dir + "/live.txt", "garbage\n");
    L.ingest_live();
    CHECK(!local_exists(dir + "/live.txt") && L.sessions().size() == 1);
    // forgetting everything
    L.clear_all();
    CHECK(L.sessions().empty() && !local_exists(dir + "/sessions.tsv"));
}

static void test_time()
{
    time_set_utc_offset(0);
    CHECK(days_from_civil(1970, 1, 1) == 0);
    CHECK(civil_from_days(days_from_civil(2026, 12, 31)).d == 31);
    CHECK(weekday_of_day(days_from_civil(2026, 12, 15)) == 1);          // a Tuesday
    CHECK(days_in_month(2028, 2) == 29 && days_in_month(2026, 2) == 28);
    time_set_utc_offset(-5 * 3600);
    CHECK(day_of(T(2026, 3, 1, 3, 0)) == days_from_civil(2026, 2, 28));  // 03:00 UTC is still the evening before in New York
    CHECK(hour_of(T(2026, 3, 1, 3, 0)) == 22);
    CHECK(parse_db_time("2026-03-01 10:00:00.123") == T(2026, 3, 1, 10, 0));
    CHECK(fmt_hours(5400, false) == "1.5" && fmt_hours(5400, true) == "1h 30m" && fmt_hours(1500, false) == "25m");
}

int main()
{
    setenv("TALLY_ROOT", "/tmp/tally-logic-test/root", 1);
    setenv("TALLY_NOW", "1772755200", 1);   // 2026-03-06 00:00 UTC
    test_ini();
    test_time();
    test_ledger();
    test_live();
    if (g_fail) { printf("%d check(s) failed\n", g_fail); return 1; }
    printf("logic tests: PASS\n");
    return 0;
}
