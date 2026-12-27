#include "trophy.h"
#include "platform.h"
#include "timeutil.h"

#include <algorithm>
#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <list>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#include "../third_party/stb_image.h"

// ---------------------------------------------------------------- small helpers

int grade_points(int grade)
{
    switch (grade) {
    case G_PLATINUM: return 300;
    case G_GOLD: return 90;
    case G_SILVER: return 30;
    default: return 15;
    }
}

std::string trophy_grade_name(int grade)
{
    switch (grade) {
    case G_PLATINUM: return "Platinum";
    case G_GOLD: return "Gold";
    case G_SILVER: return "Silver";
    default: return "Bronze";
    }
}

// Sony's five rarity bands (the same cut-offs the console and the PlayStation App use).
int rarity_tier(double rate)
{
    if (rate < 0) return -1;
    if (rate < 5.0) return 4;
    if (rate < 15.0) return 3;
    if (rate < 30.0) return 2;
    if (rate < 50.0) return 1;
    return 0;
}

const char* rarity_label(double rate)
{
    static const char* n[] = {"Common", "Uncommon", "Rare", "Very rare", "Ultra rare"};
    int t = rarity_tier(rate);
    return t < 0 ? "" : n[t];
}

std::string percent_text(double rate)
{
    if (rate < 0) return "";
    if (rate < 10) return strf("%.1f%%", rate);
    return strf("%.0f%%", rate);
}

static std::string url_encode(const std::string& s)
{
    std::string o;
    for (unsigned char c : s) {
        if (isalnum(c) || c == '-' || c == '_' || c == '.') o += (char)c;
        else if (c == ' ') o += '+';
        else o += strf("%%%02X", c);
    }
    return o;
}

// The words of s, encoded for an address: at most max_chars characters and max_bytes bytes of address, cut on a letter
// boundary and, when that does not lose more than half, between words. The trade mark signs only get in a search's way.
static std::string search_words(const std::string& s, size_t max_chars, size_t max_bytes)
{
    std::string o;
    size_t chars = 0, word_end = 0;
    bool cut = false;
    for (size_t i = 0; i < s.size();) {
        unsigned char c = (unsigned char)s[i];
        size_t len = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
        std::string ch = s.substr(i, len);
        i += len;
        if (ch == "\xE2\x84\xA2" || ch == "\xC2\xAE" || ch == "\xC2\xA9") continue;
        std::string e = url_encode(ch);
        if (chars + 1 > max_chars || o.size() + e.size() > max_bytes) { cut = ch != " "; break; }
        if (ch == " ") word_end = o.size();
        o += e;
        chars++;
    }
    if (cut && word_end > o.size() / 2) o.resize(word_end);
    while (!o.empty() && o.back() == '+') o.pop_back();
    return o;
}

std::string guide_url(const std::string& game, const std::string& trophy)
{
    // The small code on a game's page stays readable up to 180 bytes. 32 of them are the search itself and 14 the two joins
    // and "trophy guide", which leaves 130 for the names. A Greek letter takes six.
    const size_t ROOM = 130;
    size_t trophy_wants = search_words(trophy, 34, ROOM).size();
    std::string g = search_words(game, 26, std::max<size_t>(48, ROOM - std::min(ROOM, trophy_wants)));
    std::string t = search_words(trophy, 34, ROOM - g.size());
    return "https://www.google.com/search?q=" + g + "+" + t + "+trophy+guide";
}

const std::string& TrophySet::group_name(int group_id) const
{
    static const std::string base = "The game", extra = "Extra pack";
    for (auto& g : groups)
        if (g.id == group_id) return g.name;
    return group_id <= 0 ? base : extra;
}

// ---------------------------------------------------------------- users

static bool is_hex8(const std::string& s)
{
    if (s.size() != 8) return false;
    for (char c : s)
        if (!isxdigit((unsigned char)c)) return false;
    return true;
}

std::vector<UserBook> trophy_list_users()
{
    std::vector<UserBook> out;
    std::vector<LocalEntry> ents;
    if (!local_list(platform_path("/user/home"), ents)) return out;
    int initial = platform_initial_user();
    for (auto& e : ents) {
        if (!e.dir || !is_hex8(e.name)) continue;
        std::string db = platform_path("/user/home/" + e.name + "/trophy/db/trophy_local.db");
        if (!local_exists(db)) continue;
        UserBook b;
        b.user_id = (int)strtoul(e.name.c_str(), nullptr, 16);
        b.dir = platform_path("/user/home/" + e.name);
        b.name = platform_user_name(b.user_id);
        if (b.name.empty()) b.name = "Profile " + std::to_string(out.size() + 1);
        out.push_back(std::move(b));
    }
    std::stable_sort(out.begin(), out.end(), [&](const UserBook& a, const UserBook& b) {
        return (a.user_id == initial) > (b.user_id == initial);
    });
    return out;
}

// ---------------------------------------------------------------- the database

static std::string lower(std::string s)
{
    for (auto& c : s) c = (char)tolower((unsigned char)c);
    return s;
}

static void add_totals(SetTotals& t, const SetTotals& s)
{
    for (int i = 0; i < 5; i++) { t.n[i] += s.n[i]; t.got[i] += s.got[i]; }
    t.points += s.points;
    t.points_got += s.points_got;
}

static void load_rarity(UserBook& b, const std::map<std::string, std::pair<TrophySet*, std::map<int, Trophy*>>>& index);

bool trophy_load(UserBook& book, std::string& err)
{
    book.sets.clear();
    book.tot = SetTotals();
    book.last_when = 0;
    book.local_report.clear();
    SqliteFile db;
    std::string path = book.dir + "/trophy/db/trophy_local.db";
    if (!db.open(path, err)) return false;
    const DbTable* tt = db.table("tbl_trophy_title");
    const DbTable* tf = db.table("tbl_trophy_flag");
    const DbTable* tg = db.table("tbl_trophy_group");
    if (!tt || !tf) { err = "this is not a trophy database (no tbl_trophy_title / tbl_trophy_flag)"; return false; }

    int c_id = tt->col("id"), c_npwr = tt->col("trophy_title_id"), c_status = tt->col("status"), c_title = tt->col("title");
    if (c_id < 0 || c_npwr < 0 || c_title < 0) { err = "trophy_local.db has an unexpected layout (tbl_trophy_title)"; return false; }

    std::map<int, size_t> by_dbid;
    std::map<int, int> status_count;
    db.scan(*tt, [&](const std::vector<DbValue>& r) {
        int st = c_status >= 0 ? (int)r[c_status].integer() : 0;
        status_count[st]++;
        if (st != 0) return true;   // Apollo and the console list only status 0; others are removed or unfinished sets
        TrophySet s;
        s.dbid = (int)r[c_id].integer();
        s.npwr = r[c_npwr].text();
        s.name = r[c_title].text();
        if (s.name.empty()) s.name = s.npwr;
        by_dbid[s.dbid] = book.sets.size();
        book.sets.push_back(std::move(s));
        return true;
    });

    if (tg) {
        int g_title = tg->col("title_id"), g_gid = tg->col("groupid"), g_name = tg->col("title");
        if (g_title >= 0 && g_gid >= 0 && g_name >= 0)
            db.scan(*tg, [&](const std::vector<DbValue>& r) {
                auto it = by_dbid.find((int)r[g_title].integer());
                if (it == by_dbid.end()) return true;
                TrophyGroup g;
                g.id = (int)r[g_gid].integer();
                g.name = r[g_name].text();
                if (g.name.empty()) g.name = g.id <= 0 ? "The game" : strf("Extra pack %d", g.id);
                book.sets[it->second].groups.push_back(std::move(g));
                return true;
            });
    }

    int f_title = tf->col("title_id"), f_tid = tf->col("trophyid"), f_gid = tf->col("groupid"), f_unl = tf->col("unlocked"),
        f_time = tf->col("time_unlocked"), f_grade = tf->col("grade"), f_hidden = tf->col("hidden"), f_name = tf->col("title"),
        f_desc = tf->col("description");
    if (f_title < 0 || f_tid < 0 || f_unl < 0 || f_grade < 0 || f_name < 0) { err = "trophy_local.db has an unexpected layout (tbl_trophy_flag)"; return false; }
    size_t rows = 0;
    db.scan(*tf, [&](const std::vector<DbValue>& r) {
        rows++;
        auto it = by_dbid.find((int)r[f_title].integer());
        if (it == by_dbid.end()) return true;
        Trophy t;
        t.id = (int)r[f_tid].integer();
        t.group = f_gid >= 0 ? (int)r[f_gid].integer() : -1;
        t.grade = (int)r[f_grade].integer();
        if (t.grade < 1 || t.grade > 4) t.grade = G_BRONZE;
        t.earned = r[f_unl].integer() != 0;
        t.hidden = f_hidden >= 0 && r[f_hidden].integer() != 0;
        t.when = t.earned && f_time >= 0 ? parse_db_time(r[f_time].text()) : 0;
        t.name = r[f_name].text();
        t.desc = f_desc >= 0 ? r[f_desc].text() : "";
        book.sets[it->second].t.push_back(std::move(t));
        return true;
    });

    // finish every set: order, groups, totals, pack path
    std::vector<TrophySet> keep;
    for (TrophySet& s : book.sets) {
        if (s.t.empty()) continue;
        std::stable_sort(s.t.begin(), s.t.end(), [](const Trophy& a, const Trophy& b) { return a.id < b.id; });
        std::vector<int> seen;
        for (auto& t : s.t)
            if (std::find(seen.begin(), seen.end(), t.group) == seen.end()) seen.push_back(t.group);
        std::sort(seen.begin(), seen.end());
        std::vector<TrophyGroup> gs;
        for (int g : seen) {
            TrophyGroup tg2;
            tg2.id = g;
            tg2.name = g <= 0 ? "The game" : strf("Extra pack %d", g);
            for (auto& og : s.groups)
                if (og.id == g) tg2.name = og.name;
            gs.push_back(tg2);
        }
        s.groups = gs;
        for (auto& t : s.t) {
            s.tot.n[0]++;
            s.tot.n[t.grade]++;
            s.tot.points += grade_points(t.grade);
            if (t.earned) {
                s.tot.got[0]++;
                s.tot.got[t.grade]++;
                s.tot.points_got += grade_points(t.grade);
                if (t.when > 0) {
                    s.last_when = std::max(s.last_when, t.when);
                    if (!s.first_when || t.when < s.first_when) s.first_when = t.when;
                }
            }
        }
        std::string trp = platform_path("/user/trophy/conf/" + s.npwr + "/TROPHY.TRP");
        if (local_exists(trp)) s.trp = trp;
        keep.push_back(std::move(s));
    }
    book.sets = std::move(keep);
    std::stable_sort(book.sets.begin(), book.sets.end(), [](const TrophySet& a, const TrophySet& b) {
        if (a.last_when != b.last_when) return a.last_when > b.last_when;
        return a.name < b.name;
    });
    for (auto& s : book.sets) {
        add_totals(book.tot, s.tot);
        book.last_when = std::max(book.last_when, s.last_when);
    }

    std::string sc;
    for (auto& kv : status_count) sc += strf(" status %d: %d;", kv.first, kv.second);
    book.local_report = strf("trophy_local.db: %zu games listed, %zu trophy rows read,%s %d games shown, %s",
                             (size_t)status_count[0], rows, sc.c_str(), (int)book.sets.size(), db.used_wal() ? "with its write-ahead log" : "no write-ahead log");

    std::map<std::string, std::pair<TrophySet*, std::map<int, Trophy*>>> index;
    for (auto& s : book.sets) {
        auto& e = index[s.npwr];
        e.first = &s;
        for (auto& t : s.t) e.second[t.id] = &t;
    }
    load_rarity(book, index);
    return true;
}

// ---------------------------------------------------------------- rarity from trophy_net.db (best effort)
//
// The console caches Sony's "how many players have this" numbers somewhere in trophy_net.db, but the layout has never been
// documented. Rather than guess one table name, this looks through every table for the three things it needs: a column
// that holds a percentage, one that holds a trophy number, and one that says which game. If it finds them, the percentages
// show up; if not, the book simply shows no rarity. What it saw is kept in net_report so a console that does not match can be fixed.

static void load_rarity(UserBook& b, const std::map<std::string, std::pair<TrophySet*, std::map<int, Trophy*>>>& index)
{
    b.rarity_found = 0;
    b.net_report.clear();
    std::string path = b.dir + "/trophy/db/trophy_net.db";
    if (!local_exists(path)) { b.net_report = "trophy_net.db: not on this console"; return; }
    b.net_db = true;
    SqliteFile db;
    std::string err;
    if (!db.open(path, err)) { b.net_report = "trophy_net.db: " + err; return; }

    auto find_col = [](const DbTable& t, std::initializer_list<const char*> names) -> int {
        for (const char* n : names) {
            int c = t.col(n);
            if (c >= 0) return c;
        }
        return -1;
    };
    auto find_rate_col = [](const DbTable& t) -> int {
        int best = -1, best_score = 0;
        for (size_t i = 0; i < t.cols.size(); i++) {
            std::string c = lower(t.cols[i]);
            int score = 0;
            if (c.find("earned_rate") != std::string::npos || c.find("earnedrate") != std::string::npos) score = 5;
            else if (c.find("rarity_percent") != std::string::npos || c.find("rare_percent") != std::string::npos) score = 5;
            else if (c.find("percent") != std::string::npos) score = 4;
            else if (c.find("rate") != std::string::npos && c.find("update") == std::string::npos && c.find("migrat") == std::string::npos) score = 3;
            else if (c.find("rarity") != std::string::npos || c.find("rare") != std::string::npos) score = 2;
            if (score > best_score) { best_score = score; best = (int)i; }
        }
        return best;
    };

    // which tables tell us a game's NPWR from its numeric id: the ones called "...title..." are asked first and are believed
    std::map<int64_t, std::string> npwr_of_id;
    for (int round = 0; round < 2; round++)
        for (const DbTable& t : db.tables()) {
            if ((lower(t.name).find("title") != std::string::npos) != (round == 0)) continue;
            int cid = t.col("id"), ck = find_col(t, {"trophy_title_id", "np_com_id", "npcommid", "np_communication_id", "communication_id"});
            if (cid < 0 || ck < 0) continue;
            db.scan(t, [&](const std::vector<DbValue>& r) {
                std::string key = r[ck].text();
                if (key.compare(0, 4, "NPWR") == 0) npwr_of_id.emplace(r[cid].integer(), key);
                return true;
            });
        }

    // a number, also one written as text ("12.3" is how Sony's own web service gives it)
    auto number = [](const DbValue& v, double& out) {
        if (v.kind == DbValue::Int) { out = (double)v.i; return true; }
        if (v.kind == DbValue::Real) { out = v.r; return true; }
        if (v.kind != DbValue::Text || v.s.empty()) return false;
        char* end = nullptr;
        out = strtod(v.s.c_str(), &end);
        if (end == v.s.c_str()) return false;
        while (*end == ' ' || *end == '%') end++;
        return *end == '\0';
    };

    struct Hit { std::string npwr; int id; double v; };
    std::vector<Hit> hits;
    std::string rep = "trophy_net.db tables:";
    for (const DbTable& t : db.tables()) {
        size_t n = 0;
        db.scan(t, [&](const std::vector<DbValue>&) { return ++n < 100000; });
        std::string cols;
        for (size_t i = 0; i < t.cols.size() && i < 14; i++) cols += (i ? "," : "") + t.cols[i];
        rep += strf("\n  %s (%s%s) %zu rows", t.name.c_str(), cols.c_str(), t.cols.size() > 14 ? ",..." : "", n);
        int cr = find_rate_col(t), ct = find_col(t, {"trophyid", "trophy_id", "trophy_no", "trophy_num"});
        int ck = find_col(t, {"trophy_title_id", "np_com_id", "npcommid", "np_communication_id", "communication_id"});
        int cfk = find_col(t, {"title_id", "title_entry_id", "trophy_title_entry_id"});
        if (cr < 0 || ct < 0 || (ck < 0 && cfk < 0)) continue;
        size_t before = hits.size();
        bool tiers = true;      // only the whole numbers 0 to 4: a grade of rarity, not a share of players
        db.scan(t, [&](const std::vector<DbValue>& r) {
            double v = 0;
            if (!number(r[cr], v)) return true;
            std::string key;
            if (ck >= 0) key = r[ck].text();
            else {
                auto it = npwr_of_id.find(r[cfk].integer());
                if (it != npwr_of_id.end()) key = it->second;
            }
            if (key.compare(0, 4, "NPWR") != 0) return true;
            if (!(v == floor(v) && v >= 0 && v <= 4)) tiers = false;
            hits.push_back({key, (int)r[ct].integer(), v});
            return true;
        });
        if (hits.size() > before && tiers) {
            hits.resize(before);
            rep += strf("  (%s holds grades, not percentages: left out)", t.cols[cr].c_str());
        } else if (hits.size() > before) rep += strf("  <- looks like rarity (%s)", t.cols[cr].c_str());
    }
    double mx = 0;
    for (auto& h : hits) mx = std::max(mx, h.v);
    double scale = 1.0;
    if (mx > 100.0 && mx <= 10000.0) scale = 0.01;   // stored in hundredths of a percent
    else if (mx > 0 && mx <= 1.0 && hits.size() > 20) scale = 100.0;   // stored as a fraction
    for (auto& h : hits) {
        double v = h.v * scale;
        if (v < 0 || v > 100.0) continue;
        auto it = index.find(h.npwr);
        if (it == index.end()) continue;
        auto tr = it->second.second.find(h.id);
        if (tr == it->second.second.end()) continue;
        if (tr->second->rate < 0) b.rarity_found++;
        tr->second->rate = v;
    }
    rep += strf("\n  rarity attached to %d trophies", b.rarity_found);
    b.net_report = rep;
}

// ---------------------------------------------------------------- the trophy pack (TROPHY.TRP)

static inline uint32_t rd32(const unsigned char* p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }
static inline uint64_t rd64(const unsigned char* p) { return ((uint64_t)rd32(p) << 32) | rd32(p + 4); }

bool trp_parse(const std::string& h, std::vector<TrpEntry>& out)
{
    out.clear();
    if (h.size() < 0x60) return false;
    const unsigned char* p = (const unsigned char*)h.data();
    if (rd32(p) != 0xDCA24D00u) return false;
    uint32_t count = rd32(p + 16), esize = rd32(p + 20);
    if (esize < 0x30 || esize > 0x200 || count > 4096) return false;
    for (uint32_t i = 0; i < count; i++) {
        size_t o = 0x60 + (size_t)i * esize;
        if (o + 0x34 > h.size()) break;
        TrpEntry e;
        e.name.assign((const char*)p + o, strnlen((const char*)p + o, 32));
        e.off = rd64(p + o + 32);
        e.size = rd64(p + o + 40);
        e.flags = rd32(p + o + 48);
        out.push_back(std::move(e));
    }
    return !out.empty();
}

static std::map<std::string, std::vector<TrpEntry>> g_trp_index;

static const std::vector<TrpEntry>* trp_index(const std::string& path)
{
    auto it = g_trp_index.find(path);
    if (it != g_trp_index.end()) return &it->second;
    std::vector<TrpEntry> ents;
    FILE* f = fopen(path.c_str(), "rb");
    if (f) {
        std::string head(0x60, '\0');
        if (fread(&head[0], 1, 0x60, f) == 0x60 && rd32((const unsigned char*)head.data()) == 0xDCA24D00u) {
            uint32_t count = rd32((const unsigned char*)head.data() + 16), esize = rd32((const unsigned char*)head.data() + 20);
            if (esize >= 0x30 && esize <= 0x200 && count <= 4096) {
                size_t more = (size_t)count * esize;
                head.resize(0x60 + more);
                size_t got = fread(&head[0x60], 1, more, f);
                head.resize(0x60 + got);
                trp_parse(head, ents);
            }
        }
        fclose(f);
    }
    return &(g_trp_index[path] = std::move(ents));
}

static bool read_range(const std::string& path, uint64_t off, uint64_t size, std::string& out)
{
    if (size == 0 || size > 16u * 1024 * 1024) return false;
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    bool ok = fseek(f, (long)off, SEEK_SET) == 0;
    if (ok) {
        out.resize((size_t)size);
        ok = fread(&out[0], 1, (size_t)size, f) == (size_t)size;
    }
    fclose(f);
    return ok;
}

// Fits w x h straight-alpha pixels into a size x size square without stretching them (a game's cover is often wider than it
// is tall; the rest of the square stays clear): box average when shrinking, bilinear when growing.
static Img scale_square(const unsigned char* rgba, int w, int h, int size)
{
    Img o;
    o.w = o.h = size;
    o.px.assign((size_t)size * size, 0);
    const int longest = std::max(w, h);
    const int dw = std::max(1, (w * size + longest / 2) / longest), dh = std::max(1, (h * size + longest / 2) / longest);
    const int ox = (size - dw) / 2, oy = (size - dh) / 2;
    auto at = [&](int x, int y, float& r, float& g, float& b, float& a) {
        x = std::max(0, std::min(w - 1, x));
        y = std::max(0, std::min(h - 1, y));
        const unsigned char* p = rgba + ((size_t)y * w + x) * 4;
        float al = p[3] / 255.0f;
        r = p[0] * al; g = p[1] * al; b = p[2] * al; a = al;
    };
    float sx = (float)w / dw, sy = (float)h / dh;
    for (int y = 0; y < dh; y++)
        for (int x = 0; x < dw; x++) {
            float R = 0, G = 0, B = 0, A = 0;
            if (sx > 1.0f || sy > 1.0f) {
                int x0 = (int)floorf(x * sx), x1 = std::max(x0 + 1, (int)ceilf((x + 1) * sx));
                int y0 = (int)floorf(y * sy), y1 = std::max(y0 + 1, (int)ceilf((y + 1) * sy));
                int n = 0;
                for (int yy = y0; yy < y1; yy++)
                    for (int xx = x0; xx < x1; xx++) {
                        float r, g, b, a;
                        at(xx, yy, r, g, b, a);
                        R += r; G += g; B += b; A += a; n++;
                    }
                R /= n; G /= n; B /= n; A /= n;
            } else {
                float fx = (x + 0.5f) * sx - 0.5f, fy = (y + 0.5f) * sy - 0.5f;
                int ix = (int)floorf(fx), iy = (int)floorf(fy);
                float tx = fx - ix, ty = fy - iy;
                float r[4], g[4], b[4], a[4];
                at(ix, iy, r[0], g[0], b[0], a[0]); at(ix + 1, iy, r[1], g[1], b[1], a[1]);
                at(ix, iy + 1, r[2], g[2], b[2], a[2]); at(ix + 1, iy + 1, r[3], g[3], b[3], a[3]);
                float w0 = (1 - tx) * (1 - ty), w1 = tx * (1 - ty), w2 = (1 - tx) * ty, w3 = tx * ty;
                R = r[0] * w0 + r[1] * w1 + r[2] * w2 + r[3] * w3;
                G = g[0] * w0 + g[1] * w1 + g[2] * w2 + g[3] * w3;
                B = b[0] * w0 + b[1] * w1 + b[2] * w2 + b[3] * w3;
                A = a[0] * w0 + a[1] * w1 + a[2] * w2 + a[3] * w3;
            }
            if (A <= 0.001f) continue;
            auto ch = [&](float v) { int c = (int)(v / A + 0.5f); return (uint32_t)(c < 0 ? 0 : c > 255 ? 255 : c); };
            uint32_t al = (uint32_t)(A * 255 + 0.5f);
            o.px[(size_t)(oy + y) * size + ox + x] = (al << 24) | (ch(R) << 16) | (ch(G) << 8) | ch(B);
        }
    return o;
}

struct CacheItem { std::string key; Img img; bool missing; };
static std::list<CacheItem> g_pics;

void trophy_pictures_clear() { g_pics.clear(); }

const Img* trophy_picture(const TrophySet& s, int id, int size)
{
    if (s.trp.empty()) return nullptr;
    std::string key = strf("%s#%d@%d", s.npwr.c_str(), id, size);
    for (auto it = g_pics.begin(); it != g_pics.end(); ++it)
        if (it->key == key) {
            g_pics.splice(g_pics.begin(), g_pics, it);
            return it->missing ? nullptr : &g_pics.front().img;
        }
    CacheItem ci;
    ci.key = key;
    ci.missing = true;
    const std::vector<TrpEntry>* idx = trp_index(s.trp);
    std::string want = id < 0 ? "ICON0.PNG" : strf("TROP%03d.PNG", id);
    if (idx)
        for (const TrpEntry& e : *idx) {
            if (strcasecmp(e.name.c_str(), want.c_str()) != 0) continue;
            std::string png;
            if (!read_range(s.trp, e.off, e.size, png)) break;
            int w = 0, h = 0, n = 0;
            unsigned char* px = stbi_load_from_memory((const unsigned char*)png.data(), (int)png.size(), &w, &h, &n, 4);
            if (!px) { logf("picture %s in %s did not decode: %s", want.c_str(), s.npwr.c_str(), stbi_failure_reason()); break; }
            if (w > 0 && h > 0 && w <= 2048 && h <= 2048) {
                ci.img = scale_square(px, w, h, size);
                ci.missing = false;
            }
            stbi_image_free(px);
            break;
        }
    g_pics.push_front(std::move(ci));
    while (g_pics.size() > 260) g_pics.pop_back();
    return g_pics.front().missing ? nullptr : &g_pics.front().img;
}

// ---------------------------------------------------------------- the hunt list

static std::map<std::string, HuntMark> g_hunt;
static std::string g_hunt_path;

std::string hunt_key(const std::string& npwr, int id) { return npwr + "#" + std::to_string(id); }

static std::string one_line(const std::string& s)
{
    std::string o;
    for (char c : s) o += (c == '\t' || c == '\n' || c == '\r') ? ' ' : c;
    return trim(o);
}

static void hunt_save()
{
    std::string o = "# Trophy Book: your wants and notes. npwr, trophy number, want (0/1), note. One line each.\n";
    for (auto& kv : g_hunt) {
        if (!kv.second.want && kv.second.note.empty()) continue;
        size_t h = kv.first.find('#');
        o += kv.first.substr(0, h) + "\t" + kv.first.substr(h + 1) + "\t" + (kv.second.want ? "1" : "0") + "\t" + one_line(kv.second.note) + "\n";
    }
    write_text_file(g_hunt_path, o);
}

void hunt_load(const std::string& path)
{
    g_hunt_path = path;
    g_hunt.clear();
    std::string t;
    if (!read_text_file(path, t)) return;
    for_lines(t, [&](const std::string& l) {
        std::vector<std::string> f;
        size_t a = 0;
        for (;;) {
            size_t b = l.find('\t', a);
            if (b == std::string::npos) { f.push_back(l.substr(a)); break; }
            f.push_back(l.substr(a, b - a));
            a = b + 1;
        }
        if (f.size() < 3 || f[0].size() < 4) return;
        HuntMark m;
        m.want = f[2] == "1";
        if (f.size() >= 4) m.note = f[3];
        g_hunt[hunt_key(f[0], atoi(f[1].c_str()))] = m;
    });
}

HuntMark hunt_get(const std::string& npwr, int id)
{
    auto it = g_hunt.find(hunt_key(npwr, id));
    return it == g_hunt.end() ? HuntMark() : it->second;
}

void hunt_set(const std::string& npwr, int id, const HuntMark& m)
{
    HuntMark c = m;
    c.note = one_line(c.note);
    if (!c.want && c.note.empty()) g_hunt.erase(hunt_key(npwr, id));
    else g_hunt[hunt_key(npwr, id)] = c;
    hunt_save();
}

std::vector<std::pair<std::string, int>> hunt_all()
{
    std::vector<std::pair<std::string, int>> v;
    for (auto& kv : g_hunt) {
        size_t h = kv.first.find('#');
        v.emplace_back(kv.first.substr(0, h), atoi(kv.first.c_str() + h + 1));
    }
    return v;
}
