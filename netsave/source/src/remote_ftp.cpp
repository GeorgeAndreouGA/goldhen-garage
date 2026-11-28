// FTP backend (plain FTP, passive mode, binary). Written from scratch: no library needed.
#include "remote.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <unistd.h>
#include <sys/socket.h>

class FtpRemote : public Remote {
public:
    ~FtpRemote() override { disconnect(); }

    bool connect(const ServerConfig& cfg) override
    {
        cfg_ = cfg;
        ctl_ = tcp_connect(cfg.host, cfg.effective_port(), 5000, err_);
        if (ctl_ < 0) return false;
        int code = reply();
        if (code != 220) return fail("Server greeting");
        std::string user = cfg.user.empty() ? "anonymous" : cfg.user;
        code = cmd("USER " + user);
        if (code == 331 || code == 332) code = cmd("PASS " + (cfg.user.empty() ? std::string("ps4@netsave") : cfg.pass));
        if (code != 230 && code != 202) return fail("Login");
        if (cmd("TYPE I") != 200) return fail("TYPE I");
        epsv_ok_ = true;
        // Paths are absolute. Remember the login's start folder (often its home folder) so browsing starts there.
        prefix_.clear();
        home_ = "/";
        if (cmd("PWD") == 257) {
            size_t a = last_reply_.find('"'), b = last_reply_.rfind('"');
            if (a != std::string::npos && b > a) home_ = last_reply_.substr(a + 1, b - a - 1);
            if (home_.empty() || home_[0] != '/') home_ = "/";
        }
        return true;
    }

    void disconnect() override
    {
        if (data_ >= 0) { close(data_); data_ = -1; }
        if (ctl_ >= 0) {
            send_line("QUIT");
            close(ctl_);
            ctl_ = -1;
        }
    }

    bool mkdir(const std::string& path) override
    {
        std::string p = full(path);
        int code = cmd("MKD " + p);
        if (code == 257 || code == 250) return true;
        // Probably exists already: check by changing into it.
        if (cmd("CWD " + p) == 250) return true;
        return fail("MKD " + p);
    }

    bool list(const std::string& path, std::vector<RemoteEntry>& out) override
    {
        out.clear();
        std::string data;
        bool mlsd = true;
        std::string p = full(path);
        if (!transfer_text("MLSD " + p, data)) {
            mlsd = false;
            if (!transfer_text("LIST -a " + p, data) && !transfer_text("LIST " + p, data))
                return false;
        }
        size_t pos = 0;
        while (pos < data.size()) {
            size_t e = data.find('\n', pos);
            if (e == std::string::npos) e = data.size();
            std::string line = data.substr(pos, e - pos);
            pos = e + 1;
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty()) continue;
            RemoteEntry re;
            if (mlsd ? parse_mlsd(line, re) : parse_list(line, re)) {
                if (re.name != "." && re.name != "..") out.push_back(re);
            }
        }
        return true;
    }

    bool open_write(const std::string& path) override { return open_data("STOR " + full(path)); }
    bool open_read(const std::string& path) override { return open_data("RETR " + full(path)); }

    bool write(const void* buf, size_t len) override
    {
        const char* p = (const char*)buf;
        while (len > 0) {
            ssize_t n = send(data_, p, len, 0);
            if (n <= 0) { err_ = strf("FTP data send: %s", sys_err(errno)); return false; }
            p += n;
            len -= (size_t)n;
        }
        return true;
    }

    long read(void* buf, size_t len) override
    {
        ssize_t n = recv(data_, buf, len, 0);
        if (n < 0) { err_ = strf("FTP data recv: %s", sys_err(errno)); return -1; }
        return (long)n;
    }

    bool close_write() override { return finish_data(); }
    bool close_read() override { return finish_data(); }

private:
    ServerConfig cfg_;
    int ctl_ = -1, data_ = -1;
    bool epsv_ok_ = true;
    std::string last_reply_;
    std::string rbuf_;
    std::string prefix_;

    std::string full(const std::string& p) const { return prefix_ + (p.empty() ? "/" : p); }

    bool fail(const std::string& what)
    {
        err_ = "FTP " + what + " failed: " + (last_reply_.empty() ? "no reply" : last_reply_);
        return false;
    }

    bool send_line(const std::string& s)
    {
        std::string l = s + "\r\n";
        return send(ctl_, l.data(), l.size(), 0) == (ssize_t)l.size();
    }

    bool read_line(std::string& line)
    {
        for (;;) {
            size_t e = rbuf_.find('\n');
            if (e != std::string::npos) {
                line = rbuf_.substr(0, e);
                rbuf_.erase(0, e + 1);
                if (!line.empty() && line.back() == '\r') line.pop_back();
                return true;
            }
            char buf[1024];
            ssize_t n = recv(ctl_, buf, sizeof(buf), 0);
            if (n <= 0) return false;
            rbuf_.append(buf, (size_t)n);
        }
    }

    // Reads a (possibly multi-line) reply and returns the 3-digit code, or -1.
    int reply()
    {
        std::string line;
        if (!read_line(line) || line.size() < 3) { last_reply_ = "connection closed"; return -1; }
        last_reply_ = line;
        if (line.size() > 3 && line[3] == '-') {
            std::string code = line.substr(0, 3);
            while (read_line(line)) {
                if (line.size() >= 4 && line.compare(0, 3, code) == 0 && line[3] == ' ') break;
            }
        }
        return atoi(last_reply_.c_str());
    }

    int cmd(const std::string& c)
    {
        if (ctl_ < 0 || !send_line(c)) { last_reply_ = "not connected"; return -1; }
        return reply();
    }

    int open_passive()
    {
        if (epsv_ok_) {
            int code = cmd("EPSV");
            if (code == 229) {
                size_t a = last_reply_.find("|||");
                if (a != std::string::npos) {
                    int port = atoi(last_reply_.c_str() + a + 3);
                    return tcp_connect(cfg_.host, port, 5000, err_);
                }
            }
            epsv_ok_ = false;
        }
        int code = cmd("PASV");
        if (code != 227) { fail("PASV"); return -1; }
        size_t a = last_reply_.find('(');
        unsigned h1, h2, h3, h4, p1, p2;
        const char* s = a == std::string::npos ? last_reply_.c_str() + 4 : last_reply_.c_str() + a + 1;
        if (sscanf(s, "%u,%u,%u,%u,%u,%u", &h1, &h2, &h3, &h4, &p1, &p2) != 6) { fail("PASV parse"); return -1; }
        // Use the control connection's address, not the one in the reply (servers behind NAT get this wrong).
        return tcp_connect(cfg_.host, (int)(p1 * 256 + p2), 5000, err_);
    }

    bool open_data(const std::string& c)
    {
        data_ = open_passive();
        if (data_ < 0) return false;
        int code = cmd(c);
        if (code != 150 && code != 125) {
            close(data_);
            data_ = -1;
            return fail(c);
        }
        return true;
    }

    bool finish_data()
    {
        if (data_ >= 0) {
            shutdown(data_, SHUT_WR);
            close(data_);
            data_ = -1;
        }
        int code = reply();
        if (code != 226 && code != 250) return fail("transfer");
        return true;
    }

    bool transfer_text(const std::string& c, std::string& out)
    {
        out.clear();
        if (!open_data(c)) return false;
        char buf[4096];
        for (;;) {
            ssize_t n = recv(data_, buf, sizeof(buf), 0);
            if (n < 0) { close(data_); data_ = -1; reply(); err_ = "FTP list read failed"; return false; }
            if (n == 0) break;
            out.append(buf, (size_t)n);
        }
        return finish_data();
    }

    static bool parse_mlsd(const std::string& line, RemoteEntry& re)
    {
        size_t sp = line.find(' ');
        if (sp == std::string::npos) return false;
        re.name = line.substr(sp + 1);
        std::string facts = line.substr(0, sp);
        re.dir = false;
        re.size = 0;
        size_t i = 0;
        bool typed = false;
        while (i < facts.size()) {
            size_t e = facts.find(';', i);
            if (e == std::string::npos) e = facts.size();
            std::string f = facts.substr(i, e - i);
            i = e + 1;
            size_t eq = f.find('=');
            for (size_t k = 0; k < eq && k < f.size(); k++) f[k] = (char)tolower((unsigned char)f[k]);
            if (f.compare(0, 5, "type=") == 0) {
                std::string t = f.substr(5);
                for (auto& ch : t) ch = (char)tolower(ch);
                if (t == "cdir" || t == "pdir") return false;
                re.dir = (t == "dir");
                typed = true;
            } else if (f.compare(0, 5, "size=") == 0) {
                re.size = strtoull(f.c_str() + 5, nullptr, 10);
            }
        }
        return typed;
    }

    static bool parse_list(const std::string& line, RemoteEntry& re)
    {
        if (line.compare(0, 5, "total") == 0) return false;
        // Unix style: drwxr-xr-x 2 user group 4096 Nov 27 22:15 name with spaces
        if (strchr("dl-", line[0]) && line.size() > 10) {
            const char* p = line.c_str();
            int field = 0;
            const char* name = nullptr;
            unsigned long long size = 0;
            while (*p) {
                while (*p == ' ') p++;
                if (!*p) break;
                if (field == 4) size = strtoull(p, nullptr, 10);
                if (field == 8) { name = p; break; }
                while (*p && *p != ' ') p++;
                field++;
            }
            if (!name) return false;
            re.name = name;
            if (line[0] == 'l') {
                size_t arrow = re.name.find(" -> ");
                if (arrow != std::string::npos) re.name.resize(arrow);
            }
            re.dir = line[0] == 'd';
            re.size = size;
            return true;
        }
        // Windows/IIS style: 11-27-26  10:15PM       <DIR>          name
        if (isdigit((unsigned char)line[0])) {
            char date[16], tm[16], what[32];
            int consumed = 0;
            if (sscanf(line.c_str(), "%15s %15s %31s %n", date, tm, what, &consumed) == 3 && consumed > 0) {
                re.name = line.substr((size_t)consumed);
                re.dir = strcmp(what, "<DIR>") == 0;
                re.size = re.dir ? 0 : strtoull(what, nullptr, 10);
                return !re.name.empty();
            }
        }
        return false;
    }
};

Remote* remote_create_ftp() { return new FtpRemote(); }
