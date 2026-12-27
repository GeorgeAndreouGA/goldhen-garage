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
    if (e > 34) { static char b[32]; snprintf(b, sizeof(b), "error %d", e); return b; }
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
    printf("[longwave] %s\n", buf);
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

bool valid_utf8(const std::string& s)
{
    for (size_t i = 0; i < s.size();) {
        unsigned char c = (unsigned char)s[i];
        int n = c < 0x80 ? 0 : (c >> 5) == 6 ? 1 : (c >> 4) == 14 ? 2 : (c >> 3) == 30 ? 3 : -1;
        if (n < 0 || i + (size_t)n >= s.size() + (n == 0 ? 1 : 0)) return false;
        for (int k = 1; k <= n; k++) if (((unsigned char)s[i + k] >> 6) != 2) return false;
        i += (size_t)n + 1;
    }
    return true;
}

namespace {
// What one byte of the old Windows encodings stands for. page: 1253 (Greek), 1251 (Cyrillic) or 1252 (Latin).
uint32_t one_byte_letter(unsigned char c, int page)
{
    if (c < 0x80) return c;
    static const struct { unsigned char byte; uint16_t cp; } PUNCTUATION[] = {
        {0x80, 0x20AC}, {0x82, 0x201A}, {0x84, 0x201E}, {0x85, 0x2026}, {0x91, 0x2018}, {0x92, 0x2019},
        {0x93, 0x201C}, {0x94, 0x201D}, {0x95, 0x2022}, {0x96, 0x2013}, {0x97, 0x2014}};
    for (const auto& p : PUNCTUATION) if (p.byte == c) return p.cp;
    if (page == 1253) {
        if (c == 0xA2 || c == 0xB6) return 0x386;   // alpha with tonos: its Windows place and its ISO 8859-7 place
        if (c == 0xB4 || (c >= 0xB8 && c != 0xBB && c != 0xBD)) return c + 0x2D0u;
    }
    if (page == 1251) {
        if (c >= 0xC0) return 0x410u + (c - 0xC0);
        static const struct { unsigned char byte; uint16_t cp; } MORE[] = {
            {0xA5, 0x490}, {0xA8, 0x401}, {0xAA, 0x404}, {0xAF, 0x407}, {0xB2, 0x406}, {0xB3, 0x456},
            {0xB4, 0x491}, {0xB8, 0x451}, {0xB9, 0x2116}, {0xBA, 0x454}, {0xBF, 0x457}};
        for (const auto& m : MORE) if (m.byte == c) return m.cp;
    }
    return c;
}

// Which of them a title that is not UTF-8 was written in. Nothing says, so it takes both a country with its own alphabet and
// text that looks like that alphabet: Latin names all but never have three accented letters in a row, or more accented letters
// than plain ones, and Greek and Cyrillic words are little else.
int code_page(const std::string& s, const std::string& cc)
{
    int run = 0, longest = 0, high = 0, plain = 0;
    for (unsigned char c : s) {
        run = c >= 0xC0 ? run + 1 : 0;
        if (run > longest) longest = run;
        if (c >= 0xC0) high++;
        else if ((c | 32) >= 'a' && (c | 32) <= 'z') plain++;
    }
    if (longest < 3 && high <= plain) return 1252;
    if (cc == "GR" || cc == "CY") return 1253;
    for (const char* k : {"RU", "BY", "UA", "BG", "RS", "MK", "KZ", "KG"}) if (cc == k) return 1251;
    return 1252;
}
} // namespace

std::string to_utf8(const std::string& s, const std::string& cc)
{
    if (valid_utf8(s)) return s;
    // UTF-8 that was cut off inside its last letter (long titles get cut by the byte): drop that letter, keep the rest
    size_t k = s.size();
    while (k > 0 && s.size() - k < 3 && ((unsigned char)s[k - 1] & 0xC0) == 0x80) k--;
    if (k > 0 && (unsigned char)s[k - 1] >= 0xC0) {
        const std::string head = s.substr(0, k - 1);
        for (unsigned char c : head)
            if (c >= 0x80) { if (valid_utf8(head)) return head; break; }
    }
    const int page = code_page(s, cc);
    std::string o;
    for (unsigned char c : s) {
        const uint32_t cp = one_byte_letter(c, page);
        if (cp < 0x80) o += (char)cp;
        else if (cp < 0x800) { o += (char)(0xC0 | (cp >> 6)); o += (char)(0x80 | (cp & 0x3F)); }
        else { o += (char)(0xE0 | (cp >> 12)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
    }
    return o;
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
