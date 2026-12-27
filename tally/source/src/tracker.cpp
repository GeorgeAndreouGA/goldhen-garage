#include "tracker.h"

#include <ctype.h>
#include "platform.h"

#include <string.h>
#include <strings.h>

// Case-insensitive "contains" (strcasestr is not in the console's libc).
static bool contains_ci(const std::string& hay, const std::string& needle)
{
    if (needle.empty()) return true;
    if (hay.size() < needle.size()) return false;
    for (size_t i = 0; i + needle.size() <= hay.size(); i++) {
        size_t k = 0;
        while (k < needle.size() && tolower((unsigned char)hay[i + k]) == tolower((unsigned char)needle[k])) k++;
        if (k == needle.size()) return true;
    }
    return false;
}

static const char* PLUGIN_NAME = "tally_tracker.prx";
static const char* PLUGIN_LINE = "/data/GoldHEN/plugins/tally_tracker.prx";

static std::string plugin_path() { return platform_path("/data/GoldHEN/plugins/") + PLUGIN_NAME; }
static std::string ini_path() { return platform_path("/data/GoldHEN/plugins.ini"); }

static std::vector<std::string> split_lines(const std::string& t, bool& crlf)
{
    crlf = t.find("\r\n") != std::string::npos;
    std::vector<std::string> v;
    size_t a = 0;
    while (a <= t.size()) {
        size_t b = t.find('\n', a);
        if (b == std::string::npos) { if (a < t.size()) v.push_back(t.substr(a)); break; }
        std::string l = t.substr(a, b - a);
        if (!l.empty() && l.back() == '\r') l.pop_back();
        v.push_back(l);
        a = b + 1;
    }
    return v;
}

static std::string join_lines(const std::vector<std::string>& v, bool crlf)
{
    std::string o;
    for (auto& l : v) { o += l; o += crlf ? "\r\n" : "\n"; }
    return o;
}

static bool is_comment(const std::string& l)
{
    std::string t = trim(l);
    return t.empty() || t[0] == ';' || t[0] == '#';
}

bool ini_has_plugin(const std::string& ini, const std::string& needle)
{
    bool crlf;
    for (auto& l : split_lines(ini, crlf))
        if (!is_comment(l) && contains_ci(l, needle)) return true;
    return false;
}

std::string ini_with_plugin(const std::string& ini, const std::string& line, bool& changed)
{
    bool crlf;
    std::vector<std::string> v = split_lines(ini, crlf);
    changed = false;
    for (auto& l : v)
        if (!is_comment(l) && contains_ci(l, PLUGIN_NAME)) return ini;   // already listed
    if (v.empty()) crlf = false;
    for (size_t i = 0; i < v.size(); i++) {
        if (strcasecmp(trim(v[i]).c_str(), "[default]") == 0) {
            v.insert(v.begin() + (long)i + 1, line);
            changed = true;
            return join_lines(v, crlf);
        }
    }
    // no [default] section yet: it has to come first, or the line would end up in some game's section
    std::vector<std::string> o = {"[default]", line, ""};
    o.insert(o.end(), v.begin(), v.end());
    changed = true;
    return join_lines(o, crlf);
}

std::string ini_without_plugin(const std::string& ini, const std::string& needle, bool& changed)
{
    bool crlf;
    std::vector<std::string> v = split_lines(ini, crlf), o;
    changed = false;
    for (auto& l : v) {
        if (contains_ci(l, needle)) { changed = true; continue; }
        o.push_back(l);
    }
    return changed ? join_lines(o, crlf) : ini;
}

TrackerStatus tracker_status(const std::string& bundled)
{
    TrackerStatus s;
    s.goldhen_dir = local_is_dir(platform_path("/data/GoldHEN"));
    s.prx_present = local_exists(plugin_path());
    std::string ini;
    if (read_text_file(ini_path(), ini)) s.ini_enabled = ini_has_plugin(ini, PLUGIN_NAME);
    std::string have;
    if (s.installed() && !bundled.empty() && read_binary_file(plugin_path(), have)) s.outdated = have != bundled;
    return s;
}

bool tracker_install(const std::string& prx, std::string& msg)
{
    if (prx.size() < 1024) { msg = "The tracker is missing from this package. Reinstall Tally."; return false; }
    if (!local_is_dir(platform_path("/data/GoldHEN"))) {
        msg = "GoldHEN's folder (/data/GoldHEN) was not found. Start GoldHEN once, then try again.";
        return false;
    }
    std::string dir = platform_path("/data/GoldHEN/plugins");
    if (!local_mkdirs(dir)) { msg = "Could not create " + dir; return false; }
    if (!write_text_file(plugin_path(), prx)) { msg = "Could not write " + plugin_path(); return false; }
    std::string ini;
    read_text_file(ini_path(), ini);
    bool changed = false;
    std::string out = ini_with_plugin(ini, PLUGIN_LINE, changed);
    if (changed && !write_text_file(ini_path(), out)) { msg = "Could not update " + ini_path(); return false; }
    msg = "tally_tracker.prx is in /data/GoldHEN/plugins and listed in plugins.ini.";
    return true;
}

bool tracker_remove(std::string& msg)
{
    std::string ini;
    if (read_text_file(ini_path(), ini)) {
        bool changed = false;
        std::string out = ini_without_plugin(ini, PLUGIN_NAME, changed);
        if (changed && !write_text_file(ini_path(), out)) { msg = "Could not update " + ini_path(); return false; }
    }
    local_remove(plugin_path());
    msg = "Removed. What it recorded is still in Tally.";
    return true;
}
