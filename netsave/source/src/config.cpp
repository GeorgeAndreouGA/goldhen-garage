#include "config.h"
#include "platform.h"

#include <stdlib.h>

static std::string config_path() { return path_join(platform_data_dir(), "servers.ini"); }

// Values are written on one line; escape newlines and backslashes.
static std::string esc(const std::string& s)
{
    std::string o;
    for (char c : s) {
        if (c == '\\') o += "\\\\";
        else if (c == '\n') o += "\\n";
        else if (c == '\r') o += "\\r";
        else o += c;
    }
    return o;
}

static std::string unesc(const std::string& s)
{
    std::string o;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            char n = s[++i];
            o += n == 'n' ? '\n' : n == 'r' ? '\r' : n;
        } else o += s[i];
    }
    return o;
}

bool config_load(AppConfig& cfg)
{
    cfg = AppConfig();
    std::string data;
    if (!read_text_file(config_path(), data)) return false;
    ServerConfig* cur = nullptr;
    size_t pos = 0;
    while (pos < data.size()) {
        size_t e = data.find('\n', pos);
        if (e == std::string::npos) e = data.size();
        std::string line = data.substr(pos, e - pos);
        pos = e + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        if (line == "[server]") {
            cfg.servers.push_back(ServerConfig());
            cur = &cfg.servers.back();
            continue;
        }
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = line.substr(0, eq), v = unesc(line.substr(eq + 1));
        if (!cur) {
            if (k == "active") cfg.active = atoi(v.c_str());
            continue;
        }
        if (k == "label") cur->label = v;
        else if (k == "proto") proto_from_name(v, cur->proto);
        else if (k == "host") cur->host = v;
        else if (k == "port") cur->port = atoi(v.c_str());
        else if (k == "share") cur->share = v;
        else if (k == "base") cur->base = v;
        else if (k == "user") cur->user = v;
        else if (k == "pass") cur->pass = v;
    }
    if (cfg.active >= (int)cfg.servers.size()) cfg.active = cfg.servers.empty() ? -1 : 0;
    return true;
}

bool config_save(const AppConfig& cfg)
{
    std::string o = "# PS4 NetSave servers. Passwords are stored in plain text.\n";
    o += strf("active=%d\n", cfg.active);
    for (auto& s : cfg.servers) {
        o += "\n[server]\n";
        o += "label=" + esc(s.label) + "\n";
        o += std::string("proto=") + proto_name(s.proto) + "\n";
        o += "host=" + esc(s.host) + "\n";
        o += strf("port=%d\n", s.port);
        o += "share=" + esc(s.share) + "\n";
        o += "base=" + esc(s.base) + "\n";
        o += "user=" + esc(s.user) + "\n";
        o += "pass=" + esc(s.pass) + "\n";
    }
    return write_text_file(config_path(), o);
}
