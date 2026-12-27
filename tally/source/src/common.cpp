#include "common.h"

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
    printf("[tally] %s\n", buf);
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
    if (o.size() > 80) o.resize(80);
    return o.empty() ? "_" : o;
}

void utf8_pop_back(std::string& s)
{
    // continuation bytes (10xxxxxx) first, then the byte that began the character
    while (!s.empty() && ((unsigned char)s.back() & 0xC0) == 0x80) s.pop_back();
    if (!s.empty()) s.pop_back();
}

uint32_t utf8_next(const std::string& s, size_t& i)
{
    unsigned char c = (unsigned char)s[i++];
    if (c < 0x80) return c;
    int extra = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
    uint32_t cp = c & (0x3F >> extra);
    for (int k = 0; k < extra && i < s.size(); k++) cp = (cp << 6) | ((unsigned char)s[i++] & 0x3F);
    return cp;
}

void utf8_append(std::string& s, uint32_t cp)
{
    if (cp < 0x80) { s += (char)cp; return; }
    int extra = cp >= 0x10000 ? 3 : cp >= 0x800 ? 2 : 1;
    s += (char)(((0xF00 >> (extra + 1)) & 0xFF) | (cp >> (6 * extra)));
    while (extra-- > 0) s += (char)(0x80 | ((cp >> (6 * extra)) & 0x3F));
}

size_t utf8_length(const std::string& s)
{
    size_t n = 0;
    for (unsigned char c : s) if ((c & 0xC0) != 0x80) n++;
    return n;
}

// Greek letters to their lower case, accents and the final form of sigma removed.
static uint32_t fold_greek(uint32_t c)
{
    if (c >= 0x391 && c <= 0x3A9) return c + 0x20;
    switch (c) {
    case 0x386: case 0x3AC: return 0x3B1;                             // alpha
    case 0x388: case 0x3AD: return 0x3B5;                             // epsilon
    case 0x389: case 0x3AE: return 0x3B7;                             // eta
    case 0x38A: case 0x3AF: case 0x3AA: case 0x3CA: case 0x390: return 0x3B9;   // iota
    case 0x38C: case 0x3CC: return 0x3BF;                             // omicron
    case 0x38E: case 0x3CD: case 0x3AB: case 0x3CB: case 0x3B0: return 0x3C5;   // upsilon
    case 0x38F: case 0x3CE: return 0x3C9;                             // omega
    case 0x3C2: return 0x3C3;                                         // final sigma
    default: return c;
    }
}

std::string text_fold(const std::string& s)
{
    std::string o;
    for (size_t i = 0; i < s.size();) {
        uint32_t c = utf8_next(s, i);
        if (c >= 0x300 && c <= 0x36F) continue;   // an accent written as a mark of its own
        utf8_append(o, c < 0x80 ? (uint32_t)tolower((int)c) : fold_greek(c));
    }
    return o;
}

std::string plural(int64_t n, const char* one, const char* many) { return strf("%lld %s", (long long)n, n == 1 ? one : many); }

std::string ordinal(int n)
{
    const char* end = "th";
    if (n % 100 < 11 || n % 100 > 13) end = n % 10 == 1 ? "st" : n % 10 == 2 ? "nd" : n % 10 == 3 ? "rd" : "th";
    return strf("%d%s", n, end);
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
    time_t t = time(nullptr);
    struct tm tmv;
    localtime_r(&t, &tmv);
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
