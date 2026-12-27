#include "ledger.h"
#include "platform.h"
#include "timeutil.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <algorithm>

static const int64_t MIN_SESSION = 60;   // anything shorter is a game that was started and quit again

static std::vector<std::string> split_tab(const std::string& line)
{
    std::vector<std::string> r;
    size_t a = 0;
    for (;;) {
        size_t b = line.find('\t', a);
        if (b == std::string::npos) { r.push_back(line.substr(a)); break; }
        r.push_back(line.substr(a, b - a));
        a = b + 1;
    }
    return r;
}

static void for_lines(const std::string& text, const std::function<void(const std::string&)>& fn)
{
    size_t a = 0;
    while (a < text.size()) {
        size_t b = text.find('\n', a);
        if (b == std::string::npos) b = text.size();
        std::string l = text.substr(a, b - a);
        while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.pop_back();
        if (!l.empty() && l[0] != '#') fn(l);
        a = b + 1;
    }
}

bool Ledger::load(const std::string& dir)
{
    dir_ = dir;
    sessions_.clear();
    seen_.clear();
    names_.clear();
    apps_.clear();
    std::string t;
    if (read_text_file(path_join(dir, "sessions.tsv"), t)) {
        std::map<std::string, size_t> at;   // id\tstart -> index, the longest record of a session wins
        for_lines(t, [&](const std::string& l) {
            auto f = split_tab(l);
            if (f.size() < 3 || f[0].size() < 4) return;
            Session s;
            s.id = f[0];
            s.start = atoll(f[1].c_str());
            s.secs = atoll(f[2].c_str());
            if (s.start < 946684800 || s.secs < MIN_SESSION || s.secs > 3 * 86400) return;
            std::string key = s.id + "\t" + f[1];
            auto it = at.find(key);
            if (it == at.end()) { at[key] = sessions_.size(); sessions_.push_back(s); }
            else sessions_[it->second].secs = std::max(sessions_[it->second].secs, s.secs);
        });
    }
    if (read_text_file(path_join(dir, "seen.tsv"), t)) {
        for_lines(t, [&](const std::string& l) {
            auto f = split_tab(l);
            if (f.size() < 2) return;
            seen_.emplace_back(f[0], atoll(f[1].c_str()));
        });
    }
    if (read_text_file(path_join(dir, "names.tsv"), t)) {
        for_lines(t, [&](const std::string& l) {
            auto f = split_tab(l);
            if (f.size() >= 2) names_[f[0]] = f[1];
            if (f.size() >= 3 && f[2] == "app") apps_.insert(f[0]);
        });
    }
    std::sort(sessions_.begin(), sessions_.end(), [](const Session& a, const Session& b) { return a.start < b.start; });
    return true;
}

void Ledger::ingest_live()
{
    std::string path = path_join(dir_, "live.txt"), t;
    live_seen_ = 0;
    if (!read_text_file(path, t)) return;
    auto lines = std::vector<std::string>();
    for_lines(t, [&](const std::string& l) { lines.push_back(l); });
    bool ok = false;
    if (!lines.empty()) {
        auto f = split_tab(lines[0]);
        if (f.size() >= 3) {
            int64_t start = atoll(f[1].c_str()), secs = atoll(f[2].c_str());
            if (start > 946684800 && secs >= MIN_SESSION && secs < 3 * 86400) {
                append_text_file(path_join(dir_, "sessions.tsv"), strf("%s\t%lld\t%lld\n", f[0].c_str(), (long long)start, (long long)secs));
                logf("ingested session %s %lld s from live.txt", f[0].c_str(), (long long)secs);
                ok = true;
            }
        }
    }
    (void)ok;
    local_remove(path);
    // a ledger that just grew
    std::string keep = dir_;
    load(keep);
}

void Ledger::write_names()
{
    std::string o;
    for (auto& kv : names_) o += kv.first + "\t" + kv.second + (apps_.count(kv.first) ? "\tapp" : "") + "\n";
    write_text_file(path_join(dir_, "names.tsv"), o);
}

void Ledger::observe(const std::vector<Game>& games)
{
    std::map<std::string, int64_t> last;
    for (auto& s : seen_) last[s.first] = std::max(last[s.first], s.second);
    std::string add;
    bool names_changed = false;
    for (const Game& g : games) {
        auto n = names_.find(g.id);
        if (n == names_.end() || n->second != g.name) { names_[g.id] = g.name; names_changed = true; }
        if ((g.app || !g.retail) && apps_.insert(g.id).second) names_changed = true;
        if (g.last_access <= 0) continue;
        auto it = last.find(g.id);
        if (it == last.end() || g.last_access > it->second) {
            seen_.emplace_back(g.id, g.last_access);
            add += strf("%s\t%lld\n", g.id.c_str(), (long long)g.last_access);
        }
    }
    if (!add.empty()) append_text_file(path_join(dir_, "seen.tsv"), add);
    if (names_changed) write_names();
}

void Ledger::clear_all()
{
    sessions_.clear();
    seen_.clear();
    local_remove(path_join(dir_, "sessions.tsv"));
    local_remove(path_join(dir_, "seen.tsv"));
    local_remove(path_join(dir_, "live.txt"));
    rebuild();
}

void Ledger::rebuild()
{
    days_.clear();
    stats_.clear();
    // tracked sessions, split at local midnights
    for (const Session& s : sessions_) {
        if (!show_hidden_ && hidden(s.id)) continue;
        GameStats& g = stats_[s.id];
        g.secs += s.secs;
        g.sessions++;
        g.longest = std::max(g.longest, s.secs);
        if (!g.first || s.start < g.first) g.first = s.start;
        if (s.start > g.last) g.last = s.start;
        int64_t cur = s.start, left = s.secs;
        bool first_piece = true;
        while (left > 0) {
            int64_t d = day_of(cur);
            int64_t room = epoch_of_day(d + 1) - cur;
            int64_t take = std::min(left, room);
            DayInfo& di = days_[d];
            di.secs += take;
            di.by_game[s.id] += take;
            if (first_piece) di.sessions++;
            first_piece = false;
            cur += take;
            left -= take;
        }
    }
    for (auto& kv : seen_) {
        if (kv.second <= 0 || (!show_hidden_ && hidden(kv.first))) continue;
        DayInfo& di = days_[day_of(kv.second)];
        di.seen = true;
        di.seen_games.insert(kv.first);
        stats_[kv.first];   // exists even without time
    }
    // per-game days and streaks
    for (auto& kv : stats_) {
        std::set<int64_t> ds;
        for (auto& d : days_) {
            if (d.second.by_game.count(kv.first) || d.second.seen_games.count(kv.first)) ds.insert(d.first);
        }
        GameStats& g = kv.second;
        g.days = (int)ds.size();
        if (!ds.empty()) g.last_day = *ds.rbegin();
        int run = 0, best = 0;
        int64_t prev = -999999;
        for (int64_t d : ds) {
            run = (d == prev + 1) ? run + 1 : 1;
            best = std::max(best, run);
            prev = d;
        }
        g.streak_best = best;
        g.streak_cur = 0;
        if (!ds.empty()) {
            int64_t today = day_of(platform_now());
            int64_t d = *ds.rbegin();
            if (d >= today - 1) {
                int n = 0;
                while (ds.count(d - n)) n++;
                g.streak_cur = n;
            }
        }
    }
}

bool Ledger::hidden(const std::string& id) const
{
    // a nine-character id that is no retail one is homebrew, also when it was uninstalled before Tally ever saw it listed
    return apps_.count(id) > 0 || (id.size() == 9 && !is_retail_id(id));
}

const DayInfo* Ledger::day(int64_t d) const
{
    auto it = days_.find(d);
    return it == days_.end() ? nullptr : &it->second;
}

const GameStats* Ledger::game(const std::string& id) const
{
    auto it = stats_.find(id);
    return it == stats_.end() ? nullptr : &it->second;
}

std::string Ledger::name_of(const std::string& id) const
{
    auto it = names_.find(id);
    return it == names_.end() ? id : it->second;
}

std::set<std::string> Ledger::known_ids() const
{
    std::set<std::string> r;
    for (auto& kv : stats_) r.insert(kv.first);
    return r;
}

int64_t Ledger::tracked_since() const { return sessions_.empty() ? 0 : sessions_.front().start; }

int64_t Ledger::secs_in_days(int64_t a, int64_t b) const
{
    int64_t t = 0;
    for (auto it = days_.lower_bound(a); it != days_.end() && it->first <= b; ++it) t += it->second.secs;
    return t;
}

std::vector<std::pair<std::string, int64_t>> Ledger::top_in_days(int64_t a, int64_t b, size_t n) const
{
    std::map<std::string, int64_t> m;
    for (auto it = days_.lower_bound(a); it != days_.end() && it->first <= b; ++it)
        for (auto& g : it->second.by_game) m[g.first] += g.second;
    std::vector<std::pair<std::string, int64_t>> v(m.begin(), m.end());
    std::sort(v.begin(), v.end(), [](auto& x, auto& y) { return x.second != y.second ? x.second > y.second : x.first < y.first; });
    if (v.size() > n) v.resize(n);
    return v;
}

Streak Ledger::current_streak(int64_t today) const
{
    Streak s;
    int64_t d = today;
    auto played = [&](int64_t x) { auto it = days_.find(x); return it != days_.end() && it->second.played(); };
    if (!played(d)) d = today - 1;   // today is not over yet: the streak is alive until midnight
    if (!played(d)) return s;
    s.end = d;
    while (played(d)) { s.len++; s.start = d; d--; }
    return s;
}

Streak Ledger::best_streak(int64_t from_day, int64_t to_day) const
{
    Streak best, cur;
    int64_t prev = -999999;
    for (auto& kv : days_) {
        if (!kv.second.played()) continue;
        if (from_day && kv.first < from_day) continue;
        if (to_day && kv.first > to_day) break;
        if (kv.first == prev + 1) { cur.len++; cur.end = kv.first; }
        else { cur.len = 1; cur.start = cur.end = kv.first; }
        prev = kv.first;
        if (cur.len > best.len) best = cur;
    }
    return best;
}

std::vector<int> Ledger::years() const
{
    std::set<int> y;
    for (auto& kv : days_)
        if (kv.second.played()) y.insert(civil_from_days(kv.first).y);
    return std::vector<int>(y.begin(), y.end());
}

Wrapped Ledger::wrapped(int year) const
{
    Wrapped w;
    w.year = year;
    int64_t a = days_from_civil(year, 1, 1), b = days_from_civil(year, 12, 31);
    std::map<std::string, int64_t> per;
    for (auto it = days_.lower_bound(a); it != days_.end() && it->first <= b; ++it) {
        const DayInfo& di = it->second;
        if (!di.played()) continue;
        w.days_played++;
        if (!w.first_day) w.first_day = it->first;
        w.last_day = it->first;
        if (di.secs > 0) {
            w.any = true;
            w.secs += di.secs;
            w.month_secs[civil_from_days(it->first).m - 1] += di.secs;
            w.weekday_secs[weekday_of_day(it->first)] += di.secs;
            if (di.secs > w.best_day_secs) { w.best_day_secs = di.secs; w.best_day = it->first; }
            for (auto& g : di.by_game) per[g.first] += g.second;
        }
    }
    w.games = (int)per.size();
    w.top.assign(per.begin(), per.end());
    std::sort(w.top.begin(), w.top.end(), [](auto& x, auto& y) { return x.second != y.second ? x.second > y.second : x.first < y.first; });
    for (const Session& s : sessions_) {
        int64_t d = day_of(s.start);
        if (d < a || d > b || (!show_hidden_ && hidden(s.id))) continue;
        if (s.secs > w.longest_secs) { w.longest_secs = s.secs; w.longest_start = s.start; w.longest_game = s.id; }
        if (hour_of(s.start) < 5) w.late_nights++;
    }
    w.streak = best_streak(a, b);
    return w;
}

// ---------------------------------------------------------------- settings

static std::map<std::string, std::string> g_settings;
static std::string g_settings_path;

void settings_open(const std::string& path)
{
    g_settings_path = path;
    g_settings.clear();
    std::string t;
    if (!read_text_file(path, t)) return;
    for_lines(t, [&](const std::string& l) {
        size_t e = l.find('=');
        if (e != std::string::npos) g_settings[trim(l.substr(0, e))] = trim(l.substr(e + 1));
    });
}

std::string setting_get(const std::string& key, const std::string& def)
{
    auto it = g_settings.find(key);
    return it == g_settings.end() ? def : it->second;
}

void setting_set(const std::string& key, const std::string& value)
{
    g_settings[key] = value;
    std::string o = "# Tally settings\n";
    for (auto& kv : g_settings) o += kv.first + "=" + kv.second + "\n";
    write_text_file(g_settings_path, o);
}
