#include "common.h"
#include "timeutil.h"

#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <time.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/stat.h>
#include <pthread.h>

// strerror() that understands the PS4's errno numbers (FreeBSD, see deps/ps4_errno.h).
// OpenOrbis's libc is musl, whose strerror table uses Linux numbers, so ask it only for 1-34 (identical in both).
const char* sys_err(int e)
{
#ifdef __PS4__
    switch (e) {
    case 11: return "Resource deadlock avoided";
    case EAGAIN: return "Resource temporarily unavailable";
    case EINPROGRESS: return "Operation now in progress";
    case EALREADY: return "Operation already in progress";
    case ENOTSOCK: return "Not a socket";
    case EMSGSIZE: return "Message too long";
    case EADDRINUSE: return "Address already in use";
    case EADDRNOTAVAIL: return "Address not available";
    case ENETDOWN: return "Network is down";
    case ENETUNREACH: return "Network unreachable";
    case ENETRESET: return "Connection reset by network";
    case ECONNABORTED: return "Connection aborted";
    case ECONNRESET: return "Connection reset by peer";
    case ENOBUFS: return "No buffer space available";
    case EISCONN: return "Already connected";
    case ENOTCONN: return "Not connected";
    case ETIMEDOUT: return "Connection timed out";
    case ECONNREFUSED: return "Connection refused (nothing is listening on that port)";
    case ELOOP: return "Too many symbolic links";
    case ENAMETOOLONG: return "File name too long";
    case EHOSTDOWN: return "Host is down";
    case EHOSTUNREACH: return "Host unreachable";
    case ENOTEMPTY: return "Directory not empty";
    case EDQUOT: return "Disk quota exceeded";
    case ENOSYS: return "Function not implemented";
    }
    if (e > 34) { static thread_local char b[32]; snprintf(b, sizeof(b), "error %d", e); return b; }
#endif
    return strerror(e);
}

static FILE* g_log = nullptr;
static pthread_mutex_t g_log_lock = PTHREAD_MUTEX_INITIALIZER;

void log_init(const std::string& path)
{
    local_mkdirs(path_dirname(path));
    // Keep the log from growing forever: start fresh if it is over 1 MB.
    struct stat st;
    const char* mode = (stat(path.c_str(), &st) == 0 && st.st_size > 1024 * 1024) ? "w" : "a";
    g_log = fopen(path.c_str(), mode);
    logf("==== %s %s started ====", APP_NAME, APP_VERSION);
}

void logf(const char* fmt, ...)
{
    char buf[2048];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    pthread_mutex_lock(&g_log_lock);
    printf("[trophybook] %s\n", buf);
    if (g_log) {
        fprintf(g_log, "%s %s\n", timestamp_now().c_str(), buf);
        fflush(g_log);
    }
    pthread_mutex_unlock(&g_log_lock);
}

std::string strf(const char* fmt, ...)
{
    char buf[4096];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    return buf;
}

std::string path_join(const std::string& a, const std::string& b)
{
    if (a.empty()) return b;
    if (b.empty()) return a;
    bool as = a.back() == '/', bs = b.front() == '/';
    if (as && bs) return a + b.substr(1);
    if (as || bs) return a + b;
    return a + "/" + b;
}

std::string path_basename(const std::string& p)
{
    size_t e = p.size();
    while (e > 1 && p[e - 1] == '/') e--;
    size_t s = p.rfind('/', e - 1);
    return s == std::string::npos ? p.substr(0, e) : p.substr(s + 1, e - s - 1);
}

std::string path_dirname(const std::string& p)
{
    size_t s = p.rfind('/');
    if (s == std::string::npos) return "";
    if (s == 0) return "/";
    return p.substr(0, s);
}

std::string sanitize_name(const std::string& s)
{
    std::string o;
    for (unsigned char c : s) {
        if (c < 0x20 || strchr("\\/:*?\"<>|", c)) o += '_';
        else o += (char)c;
    }
    o = trim(o);
    while (!o.empty() && (o.back() == '.' || o.back() == ' ')) o.pop_back();
    o = utf8_cut(o, 80);
    return o.empty() ? "_" : o;
}

std::string utf8_cut(const std::string& s, size_t max_bytes)
{
    if (s.size() <= max_bytes) return s;
    size_t n = max_bytes;
    while (n > 0 && ((unsigned char)s[n] & 0xC0) == 0x80) n--;   // do not split a character
    return s.substr(0, n);
}

std::string trim(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && (unsigned char)s[a] <= ' ') a++;
    while (b > a && (unsigned char)s[b - 1] <= ' ') b--;
    return s.substr(a, b - a);
}

std::string human_size(uint64_t b)
{
    const char* u[] = {"B", "KB", "MB", "GB", "TB"};
    double v = (double)b;
    int i = 0;
    while (v >= 1024.0 && i < 4) { v /= 1024.0; i++; }
    return i == 0 ? strf("%llu B", (unsigned long long)b) : strf("%.1f %s", v, u[i]);
}

std::string timestamp_now()
{
    // the PS4's own libc knows no time zone: add the offset from the console's settings ourselves
    time_t t = time(nullptr) + time_utc_offset();
    struct tm tmv;
    gmtime_r(&t, &tmv);
    char buf[32];
    strftime(buf, sizeof(buf), "%Y-%m-%d_%H%M%S", &tmv);
    return buf;
}

bool local_is_dir(const std::string& path)
{
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

bool local_exists(const std::string& path)
{
    struct stat st;
    return stat(path.c_str(), &st) == 0;
}

bool local_mkdirs(const std::string& path)
{
    if (path.empty() || local_is_dir(path)) return true;
    std::string parent = path_dirname(path);
    if (!parent.empty() && parent != path && !local_mkdirs(parent)) return false;
    return mkdir(path.c_str(), 0777) == 0 || errno == EEXIST;
}

bool local_list(const std::string& path, std::vector<LocalEntry>& out)
{
    out.clear();
    DIR* d = opendir(path.c_str());
    if (!d) return false;
    while (struct dirent* e = readdir(d)) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        LocalEntry le;
        le.name = e->d_name;
        struct stat st;
        std::string full = path_join(path, le.name);
        if (stat(full.c_str(), &st) != 0) continue;
        le.dir = S_ISDIR(st.st_mode);
        le.size = (uint64_t)st.st_size;
        out.push_back(le);
    }
    closedir(d);
    return true;
}

bool local_copy_file(const std::string& src, const std::string& dst, std::string& err)
{
    int in = open(src.c_str(), O_RDONLY);
    if (in < 0) { err = strf("open %s: %s", src.c_str(), sys_err(errno)); return false; }
    int out = open(dst.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (out < 0) { err = strf("create %s: %s", dst.c_str(), sys_err(errno)); close(in); return false; }
    std::vector<char> buf(1 << 20);
    bool ok = true;
    for (;;) {
        ssize_t n = read(in, buf.data(), buf.size());
        if (n < 0) { err = strf("read %s: %s", src.c_str(), sys_err(errno)); ok = false; break; }
        if (n == 0) break;
        if (write(out, buf.data(), (size_t)n) != n) { err = strf("write %s: %s", dst.c_str(), sys_err(errno)); ok = false; break; }
    }
    close(in);
    if (close(out) != 0 && ok) { err = strf("close %s: %s", dst.c_str(), sys_err(errno)); ok = false; }
    return ok;
}

bool read_text_file(const std::string& path, std::string& out)
{
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    out.clear();
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) out.append(buf, n);
    fclose(f);
    return true;
}

bool write_text_file(const std::string& path, const std::string& data)
{
    local_mkdirs(path_dirname(path));
    std::string tmp = path + ".tmp";
    FILE* f = fopen(tmp.c_str(), "wb");
    if (!f) return false;
    bool ok = fwrite(data.data(), 1, data.size(), f) == data.size();
    ok = (fclose(f) == 0) && ok;
    if (ok) ok = rename(tmp.c_str(), path.c_str()) == 0;
    return ok;
}

bool read_binary_file(const std::string& path, std::string& out) { return read_text_file(path, out); }

bool append_text_file(const std::string& path, const std::string& data)
{
    local_mkdirs(path_dirname(path));
    FILE* f = fopen(path.c_str(), "ab");
    if (!f) return false;
    bool ok = fwrite(data.data(), 1, data.size(), f) == data.size();
    return (fclose(f) == 0) && ok;
}

bool local_remove(const std::string& path) { return unlink(path.c_str()) == 0; }

// ---------------------------------------------------------------- settings and lines

#include <map>

void for_lines(const std::string& text, const std::function<void(const std::string&)>& fn)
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
    std::string o = "# Trophy Book settings\n";
    for (auto& kv : g_settings) o += kv.first + "=" + kv.second + "\n";
    write_text_file(g_settings_path, o);
}
