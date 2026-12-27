// Tally - the time capsule: trophies and pictures of a month, tied to the games Tally knows. See capsule.h.
#include "capsule.h"
#include "appdb.h"
#include "platform.h"
#include "timeutil.h"

#include <algorithm>
#include <map>
#include <set>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

namespace {

std::vector<Trophy> g_trophies;
std::vector<Capture> g_captures;
CapsuleFacts g_facts;

bool is_hex8(const std::string& s)
{
    if (s.size() != 8) return false;
    for (char c : s) if (!isxdigit((unsigned char)c)) return false;
    return true;
}

std::string lower(std::string s) { for (char& c : s) c = (char)tolower((unsigned char)c); return s; }

// ---------------------------------------------------------------- tying things to games

struct Named { std::string norm, id; };

std::vector<Named> game_names(const std::vector<Game>& games, const Ledger& ledger)
{
    std::vector<Named> v;
    std::set<std::string> seen;
    auto add = [&](const std::string& name, const std::string& id) {
        std::string n = capsule_norm(name);
        if (n.empty() || !seen.insert(n + "|" + id).second) return;
        v.push_back({n, id});
    };
    for (const Game& g : games) {
        if (!g.retail) continue;
        add(g.name, g.id);
        add(ledger.name_of(g.id), g.id);
    }
    return v;
}

// The game whose name best matches `norm` (already normalised), or "".
std::string match_name(const std::vector<Named>& names, const std::string& norm)
{
    int best = 0;
    std::string id;
    for (const Named& n : names) {
        int s = capsule_name_score(n.norm, norm);
        if (s > best) { best = s; id = n.id; }
    }
    return id;
}

struct SessionIndex {
    std::vector<Session> v;   // by start
    explicit SessionIndex(const Ledger& l) : v(l.sessions())
    {
        std::sort(v.begin(), v.end(), [](const Session& a, const Session& b) { return a.start < b.start; });
    }
    // The game being played at that moment (a little slack at both ends: a picture is taken while playing, a trophy pops a moment after).
    std::string at(int64_t t, int64_t slack = 90) const
    {
        auto it = std::upper_bound(v.begin(), v.end(), t + slack, [](int64_t x, const Session& s) { return x < s.start; });
        // look back a few sessions: they can overlap by a little
        for (int k = 0; k < 4 && it != v.begin(); k++) {
            --it;
            if (t >= it->start - slack && t <= it->start + it->secs + slack) return it->id;
        }
        return "";
    }
};

// ---------------------------------------------------------------- trophies

void read_trophies(const std::vector<Named>& names, const SessionIndex& sess)
{
    std::string home = platform_path("/user/home");
    std::vector<LocalEntry> users;
    if (!local_list(home, users)) { g_facts.trophy_note = "the folder /user/home could not be read"; return; }
    std::string notes;
    std::vector<Trophy> all;
    for (const LocalEntry& u : users) {
        if (!u.dir || !is_hex8(u.name)) continue;
        std::string db = path_join(path_join(path_join(home, u.name), "trophy/db"), "trophy_local.db");
        if (!local_exists(db)) continue;
        SqliteFile file;
        std::string err;
        if (!file.open(db, err)) { notes += "a trophy database would not open (" + err + "). "; continue; }
        g_facts.trophy_dbs++;
        const DbTable* tt = file.table("tbl_trophy_title");
        const DbTable* tf = file.table("tbl_trophy_flag");
        if (!tt || !tf) { notes += "the trophy database has no tbl_trophy_flag / tbl_trophy_title. "; continue; }
        int cId = tt->col("id"), cNp = tt->col("trophy_title_id"), cName = tt->col("title");
        int fSet = tf->col("title_id"), fGrade = tf->col("grade"), fUnl = tf->col("unlocked"), fTime = tf->col("time_unlocked"), fTitle = tf->col("title"), fDesc = tf->col("description");
        if (cId < 0 || fSet < 0 || fUnl < 0 || fTime < 0) { notes += "the trophy tables lack the columns Tally expects. "; continue; }
        std::map<int64_t, std::pair<std::string, std::string>> sets;
        file.scan(*tt, [&](const std::vector<DbValue>& r) {
            sets[r[cId].integer()] = {cNp >= 0 ? r[cNp].text() : "", cName >= 0 ? r[cName].text() : ""};
            return true;
        });
        file.scan(*tf, [&](const std::vector<DbValue>& r) {
            if (r[fUnl].integer() != 1) return true;
            int64_t when = capsule_parse_iso(r[fTime].text());
            if (when <= 0) return true;
            Trophy t;
            auto it = sets.find(r[fSet].integer());
            if (it != sets.end()) { t.set_id = it->second.first; t.set_title = it->second.second; }
            else t.set_id = strf("set%lld", (long long)r[fSet].integer());
            t.grade = fGrade >= 0 ? (int)r[fGrade].integer() : 4;
            if (t.grade < 1 || t.grade > 4) t.grade = 4;
            t.title = fTitle >= 0 ? r[fTitle].text() : "";
            t.desc = fDesc >= 0 ? r[fDesc].text() : "";
            t.when = when;
            all.push_back(t);
            return true;
        });
    }
    // tie each set to a game: by name first; failing that, by which game was running when its trophies were unlocked
    std::map<std::string, std::vector<size_t>> by_set;
    for (size_t i = 0; i < all.size(); i++) by_set[all[i].set_id].push_back(i);
    for (auto& kv : by_set) {
        std::string title = all[kv.second[0]].set_title;
        std::string id = match_name(names, capsule_norm(title));
        if (id.empty()) {
            std::map<std::string, int> votes;
            for (size_t i : kv.second) { std::string g = sess.at(all[i].when, 300); if (!g.empty()) votes[g]++; }
            int best = 0;
            for (auto& v : votes) if (v.second > best) { best = v.second; id = v.first; }
            if (best * 2 < (int)kv.second.size()) id.clear();   // most of the set's unlocks must fall inside one game's sessions
        }
        for (size_t i : kv.second) all[i].game = id;
        g_facts.trophy_sets++;
        if (!id.empty()) g_facts.trophy_matched += (int)kv.second.size();
    }
    g_facts.trophy_unlocked = (int)all.size();
    g_trophies = std::move(all);
    if (g_facts.trophy_dbs == 0 && notes.empty()) notes = "no trophy database found under /user/home. ";
    else if (g_facts.trophy_dbs > 0 && g_trophies.empty() && notes.empty()) notes = "the trophy database holds no unlocked trophies with a date. ";
    g_facts.trophy_note = trim(notes);
}

// ---------------------------------------------------------------- pictures

void walk_captures(const std::string& real, const std::string& rel, int depth, std::vector<Capture>& out, size_t& budget)
{
    std::vector<LocalEntry> ents;
    if (!local_list(real, ents)) return;
    for (const LocalEntry& e : ents) {
        if (e.name.empty() || e.name[0] == '.') continue;
        std::string rp = path_join(real, e.name), cp = rel.empty() ? e.name : rel + "/" + e.name;
        if (e.dir) { if (depth < 6) walk_captures(rp, cp, depth + 1, out, budget); continue; }
        if (budget == 0) return;
        size_t d = e.name.rfind('.');
        if (d == std::string::npos) continue;
        std::string ext = lower(e.name.substr(d + 1));
        bool video = false;
        if (ext == "jpg" || ext == "jpeg" || ext == "png") video = false;
        else if (ext == "mp4" || ext == "webm" || ext == "m4v" || ext == "mov") video = true;
        else continue;
        budget--;
        Capture c;
        c.path = rp;
        c.name = cp;   // the path under the capture root: it carries the game's id or name when the console filed it that way
        c.video = video;
        int64_t t = 0;
        if (!capsule_parse_stamp(e.name, t)) {
            struct stat st;
            if (stat(rp.c_str(), &st) == 0) t = (int64_t)st.st_mtime;
        }
        c.when = t;
        if (c.when > 0) out.push_back(c);
    }
}

void read_captures(const std::vector<Named>& names, const SessionIndex& sess, const Ledger& ledger)
{
    std::vector<Capture> all;
    size_t budget = 60000;
    int roots = 0;
    for (const char* sub : {"/user/av_contents/photo", "/user/av_contents/video"}) {
        std::string real = platform_path(sub);
        if (!local_is_dir(real)) continue;
        roots++;
        walk_captures(real, "", 0, all, budget);
    }
    if (roots == 0) g_facts.capture_note = "no /user/av_contents/photo or /video folder";
    for (Capture& c : all) {
        // 1: the console's own filing (a folder named after the title id), or a title id in the name
        std::string id = capsule_title_id_in(c.name);
        // 2: a folder or file named after the game
        if (id.empty()) {
            std::string rel = c.name;
            size_t start = 0;
            while (start <= rel.size() && id.empty()) {
                size_t slash = rel.find('/', start);
                std::string part = rel.substr(start, slash == std::string::npos ? std::string::npos : slash - start);
                if (slash == std::string::npos) { size_t d = part.rfind('.'); if (d != std::string::npos) part.resize(d); }
                id = match_name(names, capsule_norm(part));
                if (slash == std::string::npos) break;
                start = slash + 1;
            }
        }
        // 3: the game that was running at that moment
        if (id.empty()) id = sess.at(c.when);
        // 4: the only game the console showed as opened that day
        if (id.empty()) {
            const DayInfo* di = ledger.day(day_of(c.when));
            if (di && di->by_game.empty() && di->seen_games.size() == 1) id = *di->seen_games.begin();
            else if (di && di->by_game.size() == 1) id = di->by_game.begin()->first;
        }
        c.game = id;
        if (c.video) g_facts.clips++; else g_facts.photos++;
        if (!c.video && !c.game.empty()) g_facts.photos_matched++;
    }
    std::sort(all.begin(), all.end(), [](const Capture& a, const Capture& b) { return a.when < b.when; });
    if (roots > 0 && all.empty()) g_facts.capture_note = "the capture folders hold no pictures or clips";
    g_captures = std::move(all);
}

}  // namespace

// ---------------------------------------------------------------- the parts the tests look at

std::string capsule_norm(const std::string& s)
{
    // letters and digits of any alphabet; spaces, punctuation and signs (the trademark ones too) fall away
    const std::string f = text_fold(s);
    std::string o;
    for (size_t i = 0; i < f.size();) {
        const uint32_t c = utf8_next(f, i);
        const bool sign = c < 0xC0 || c == 0xD7 || c == 0xF7 || c == 0x37E || c == 0x387 || (c >= 0x2000 && c <= 0x2BFF) || (c >= 0x3000 && c <= 0x303F) || c >= 0x1F000;
        if (c < 0x80 ? isalnum((int)c) != 0 : !sign) utf8_append(o, c);
    }
    return o;
}

int capsule_name_score(const std::string& a, const std::string& b)
{
    if (a.empty() || b.empty()) return 0;
    if (a == b) return 1000 + (int)a.size();
    const std::string& s = a.size() < b.size() ? a : b;
    const std::string& l = a.size() < b.size() ? b : a;
    if (utf8_length(s) >= 6 && l.find(s) != std::string::npos) return (int)s.size();
    return 0;
}

static bool valid_stamp(int y, int mo, int d, int h, int mi, int s)
{
    return y >= 2013 && y <= 2099 && mo >= 1 && mo <= 12 && d >= 1 && d <= 31 && h >= 0 && h < 24 && mi >= 0 && mi < 60 && s >= 0 && s < 60;
}

bool capsule_parse_stamp(const std::string& name, int64_t& utc_epoch)
{
    auto digits = [&](size_t i, int n) { if (i + n > name.size()) return false; for (int k = 0; k < n; k++) if (!isdigit((unsigned char)name[i + k])) return false; return true; };
    auto num = [&](size_t i, int n) { int v = 0; for (int k = 0; k < n; k++) v = v * 10 + (name[i + k] - '0'); return v; };
    auto done = [&](int y, int mo, int d, int h, int mi, int s) {
        if (!valid_stamp(y, mo, d, h, mi, s)) return false;
        utc_epoch = days_from_civil(y, mo, d) * 86400 + h * 3600 + mi * 60 + s - time_utc_offset();
        return true;
    };
    for (size_t i = 0; i + 8 <= name.size(); i++) {
        if (i > 0 && isdigit((unsigned char)name[i - 1])) continue;
        // 20261203_211505 (any one separator, or none, between date and time)
        if (digits(i, 8)) {
            size_t j = i + 8;
            if (j < name.size() && !isdigit((unsigned char)name[j])) j++;
            if (digits(j, 6) && !(j + 6 < name.size() && isdigit((unsigned char)name[j + 6])))
                if (done(num(i, 4), num(i + 4, 2), num(i + 6, 2), num(j, 2), num(j + 2, 2), num(j + 4, 2))) return true;
        }
        // 2026-12-03_21-15-05
        if (digits(i, 4) && i + 19 <= name.size() && name[i + 4] == '-' && digits(i + 5, 2) && name[i + 7] == '-' && digits(i + 8, 2) && !isdigit((unsigned char)name[i + 10]) &&
            digits(i + 11, 2) && !isdigit((unsigned char)name[i + 13]) && digits(i + 14, 2) && !isdigit((unsigned char)name[i + 16]) && digits(i + 17, 2))
            if (done(num(i, 4), num(i + 5, 2), num(i + 8, 2), num(i + 11, 2), num(i + 14, 2), num(i + 17, 2))) return true;
    }
    return false;
}

int64_t capsule_parse_iso(const std::string& s)
{
    int y, mo, d, h = 0, mi = 0, sec = 0;
    if (sscanf(s.c_str(), "%d-%d-%d%*[T ]%d:%d:%d", &y, &mo, &d, &h, &mi, &sec) < 3) return 0;
    if (!valid_stamp(y, mo, d, h, mi, sec)) return 0;   // also drops 0001-01-01, the date of a trophy that is not unlocked
    return days_from_civil(y, mo, d) * 86400 + h * 3600 + mi * 60 + sec;
}

std::string capsule_title_id_in(const std::string& rel)
{
    for (size_t i = 0; i + 9 <= rel.size(); i++) {
        if (i > 0 && isalnum((unsigned char)rel[i - 1])) continue;
        bool ok = true;
        for (int k = 0; k < 4 && ok; k++) ok = rel[i + k] >= 'A' && rel[i + k] <= 'Z';
        for (int k = 4; k < 9 && ok; k++) ok = isdigit((unsigned char)rel[i + k]) != 0;
        if (!ok || (i + 9 < rel.size() && isalnum((unsigned char)rel[i + 9]))) continue;
        std::string id = rel.substr(i, 9);
        if (is_retail_id(id)) return id;
    }
    return "";
}

// ---------------------------------------------------------------- loading

void capsule_load(const std::vector<Game>& games, const Ledger& ledger)
{
    g_trophies.clear();
    g_captures.clear();
    g_facts = CapsuleFacts();
    std::vector<Named> names = game_names(games, ledger);
    SessionIndex sess(ledger);
    read_trophies(names, sess);
    read_captures(names, sess, ledger);
    g_facts.loaded = true;
    logf("capsule: %d trophies in %d sets (%d databases), %d pictures, %d clips%s%s", g_facts.trophy_unlocked, g_facts.trophy_sets, g_facts.trophy_dbs, g_facts.photos, g_facts.clips,
         g_facts.trophy_note.empty() ? "" : "; trophies: ", g_facts.trophy_note.c_str());
}

const std::vector<Trophy>& capsule_trophies() { return g_trophies; }
const std::vector<Capture>& capsule_captures() { return g_captures; }
const CapsuleFacts& capsule_facts() { return g_facts; }

// ---------------------------------------------------------------- months

std::vector<MonthKey> capsule_months(const Ledger& ledger)
{
    std::set<std::pair<int, int>> s;
    auto add = [&](int64_t day) { Civil c = civil_from_days(day); s.insert({c.y, c.m}); };
    for (const auto& kv : ledger.days()) if (kv.second.played()) add(kv.first);
    for (const Trophy& t : g_trophies) add(day_of(t.when));
    for (const Capture& c : g_captures) add(day_of(c.when));
    std::vector<MonthKey> v;
    for (auto& p : s) v.push_back({p.first, p.second});
    return v;
}

int MonthStory::pages() const
{
    if (!any) return 1;
    return 1 + (top.empty() ? 0 : 1) + (trophies.empty() ? 0 : 1) + (picks.empty() ? 0 : 1) + 1;
}

MonthStory capsule_month(const Ledger& ledger, int year, int month, bool with_pictures)
{
    MonthStory m;
    m.year = year; m.month = month;
    m.first_day = days_from_civil(year, month, 1);
    m.last_day = m.first_day + days_in_month(year, month) - 1;
    m.prev = month == 1 ? MonthKey{year - 1, 12} : MonthKey{year, month - 1};
    m.secs = ledger.secs_in_days(m.first_day, m.last_day);
    m.top = ledger.top_in_days(m.first_day, m.last_day, 5);
    int64_t pf = days_from_civil(m.prev.y, m.prev.m, 1);
    m.prev_secs = ledger.secs_in_days(pf, pf + days_in_month(m.prev.y, m.prev.m) - 1);
    m.streak = ledger.best_streak(m.first_day, m.last_day);

    std::set<std::string> played;
    for (int64_t d = m.first_day; d <= m.last_day; d++) {
        const DayInfo* di = ledger.day(d);
        int n = (int)(d - m.first_day) + 1;
        if (!di) continue;
        m.dsecs[n] = di->secs;
        m.dseen[n] = di->seen && di->secs == 0;
        if (di->played()) m.days_played++;
        if (di->secs > m.best_day_secs) { m.best_day_secs = di->secs; m.best_day = d; }
        for (auto& kv : di->by_game) if (kv.second > 0) played.insert(kv.first);
    }
    m.games = (int)played.size();
    // games that appear for the first time (only meaningful once the counter has been running for a while before this month)
    int64_t since = ledger.tracked_since();
    if (since > 0 && day_of(since) < m.first_day) {
        // every game played, not only the five in the chart; the most played new one is named
        std::vector<std::pair<int64_t, std::string>> fresh;
        for (const std::string& id : played) {
            const GameStats* gs = ledger.game(id);
            if (!gs || gs->first <= 0 || day_of(gs->first) < m.first_day || day_of(gs->first) > m.last_day) continue;
            int64_t secs = 0;
            for (int n = 1; n <= 31; n++) {
                const DayInfo* di = ledger.day(m.first_day + n - 1);
                if (!di || m.first_day + n - 1 > m.last_day) continue;
                auto it = di->by_game.find(id);
                if (it != di->by_game.end()) secs += it->second;
            }
            fresh.push_back({secs, id});
        }
        std::sort(fresh.begin(), fresh.end(), [](auto& a, auto& b) { return a.first != b.first ? a.first > b.first : a.second < b.second; });
        for (auto& f : fresh) m.newcomers.push_back(f.second);
    }
    // trophies
    std::set<std::string> sets;
    for (const Trophy& t : g_trophies) {
        int64_t d = day_of(t.when);
        if (d < m.first_day || d > m.last_day) continue;
        m.trophies.push_back(t);
        m.tcount[t.grade]++;
        m.dtrophies[(int)(d - m.first_day) + 1]++;
        sets.insert(t.set_id);
    }
    m.trophy_games = (int)sets.size();
    std::stable_sort(m.trophies.begin(), m.trophies.end(), [](const Trophy& a, const Trophy& b) { return a.grade != b.grade ? a.grade < b.grade : a.when > b.when; });
    // pictures
    std::vector<const Capture*> photos;
    for (const Capture& c : g_captures) {
        int64_t d = day_of(c.when);
        if (d < m.first_day || d > m.last_day) continue;
        if (c.video) m.clips++;
        else { m.photos++; m.dphotos[(int)(d - m.first_day) + 1]++; photos.push_back(&c); }
    }
    if (with_pictures) {
        size_t n = photos.size(), k = std::min<size_t>(6, n);
        // evenly spread over the month, so the story runs from the first week to the last
        for (size_t i = 0; i < k; i++) m.picks.push_back(*photos[k == 1 ? n / 2 : i * (n - 1) / (k - 1)]);
    } else if (!photos.empty()) {
        m.pictures_hidden = true;
    }
    m.any = m.secs > 0 || m.days_played > 0 || !m.trophies.empty() || m.photos > 0 || m.clips > 0;
    return m;
}
