#include "timeutil.h"

#include <stdlib.h>
#include <string.h>
#include <stdio.h>

static int g_off = 0;
void time_set_utc_offset(int s) { g_off = s; }
int time_utc_offset() { return g_off; }

// Howard Hinnant's civil-date algorithms.
int64_t days_from_civil(int y, int m, int d)
{
    y -= m <= 2;
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = (unsigned)(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (int64_t)doe - 719468;
}

Civil civil_from_days(int64_t z)
{
    z += 719468;
    const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const unsigned doe = (unsigned)(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const int64_t y = (int64_t)yoe + era * 400;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    const unsigned d = doy - (153 * mp + 2) / 5 + 1;
    const unsigned m = mp + (mp < 10 ? 3 : -9);
    return Civil{(int)(y + (m <= 2)), (int)m, (int)d};
}

int weekday_of_day(int64_t day)
{
    // 1970-01-01 was a Thursday (index 3 with Monday = 0)
    int64_t w = (day + 3) % 7;
    return (int)(w < 0 ? w + 7 : w);
}

int days_in_month(int y, int m)
{
    static const int dm[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) return 29;
    return dm[(m - 1) % 12];
}

static int64_t floordiv(int64_t a, int64_t b) { int64_t q = a / b; return (a % b != 0 && ((a < 0) != (b < 0))) ? q - 1 : q; }

int64_t day_of(int64_t e) { return floordiv(e + g_off, 86400); }
int64_t epoch_of_day(int64_t day) { return day * 86400 - g_off; }
int hour_of(int64_t e)
{
    int64_t s = e + g_off - floordiv(e + g_off, 86400) * 86400;
    return (int)(s / 3600);
}

int64_t parse_db_time(const std::string& s)
{
    int y, mo, d, h = 0, mi = 0, se = 0;
    if (sscanf(s.c_str(), "%d-%d-%d %d:%d:%d", &y, &mo, &d, &h, &mi, &se) < 3 && sscanf(s.c_str(), "%d-%d-%dT%d:%d:%d", &y, &mo, &d, &h, &mi, &se) < 3)
        return 0;
    if (y < 1990 || y > 2200 || mo < 1 || mo > 12 || d < 1 || d > 31) return 0;
    return days_from_civil(y, mo, d) * 86400 + h * 3600 + mi * 60 + se;
}

const char* month_name(int m)
{
    static const char* n[] = {"January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"};
    return n[(m - 1 + 12) % 12];
}
const char* month_short(int m)
{
    static const char* n[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    return n[(m - 1 + 12) % 12];
}
const char* weekday_short(int wd)
{
    static const char* n[] = {"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};
    return n[(wd % 7 + 7) % 7];
}

std::string fmt_date_short(int64_t day)
{
    Civil c = civil_from_days(day);
    return strf("%d %s", c.d, month_short(c.m));
}

std::string fmt_date_long(int64_t day)
{
    static const char* wn[] = {"Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday"};
    Civil c = civil_from_days(day);
    return strf("%s %d %s %d", wn[weekday_of_day(day)], c.d, month_name(c.m), c.y);
}

std::string fmt_hours(int64_t secs, bool hm)
{
    if (secs < 0) secs = 0;
    if (hm) {
        int64_t m = (secs + 30) / 60;
        if (m < 60) return strf("%lldm", (long long)m);
        return strf("%lldh %02lldm", (long long)(m / 60), (long long)(m % 60));
    }
    if (secs < 3600) return strf("%lldm", (long long)((secs + 30) / 60));
    double h = secs / 3600.0;
    if (h >= 100) return strf("%.0f", h);
    return strf("%.1f", h);
}

std::string fmt_ago(int64_t from_day, int64_t today)
{
    int64_t n = today - from_day;
    if (n <= 0) return "today";
    if (n == 1) return "yesterday";
    if (n < 14) return strf("%lld days ago", (long long)n);
    if (n < 60) return strf("%lld weeks ago", (long long)(n / 7));
    if (n < 700) return strf("%lld months ago", (long long)((n + 1) * 12 / 365));
    return strf("%.1f years ago", n / 365.25);
}

std::string fmt_amount(int64_t secs) { return secs < 3600 ? fmt_hours(secs, false) : fmt_hours(secs, false) + " hours"; }

std::string month_compare(int64_t secs, int64_t before, bool partial)
{
    const int64_t d = secs - before, a = d < 0 ? -d : d;
    if (a < 60) return "About the same as the month before.";
    std::string s = fmt_amount(a) + (d > 0 ? " more" : " fewer");
    return partial ? "So far " + s + " than the whole month before." : s + " than the month before.";
}
