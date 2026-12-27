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
#include <signal.h>
#include <exception>
#include <typeinfo>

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
    printf("[handset] %s\n", buf);
    static size_t written = 0;   // a long session must not fill the console's disk: stop at 3 MB
    if (g_log && written < 3u * 1024 * 1024) {
        std::string line = timestamp_now() + " " + buf + "\n";
        fwrite(line.data(), 1, line.size(), g_log);
        fflush(g_log);
        written += line.size();
        if (written >= 3u * 1024 * 1024) { fputs("(the log is full, nothing more is written until Handset starts again)\n", g_log); fflush(g_log); }
    }
    pthread_mutex_unlock(&g_log_lock);
}

// ---------------------------------------------------------------- crash notes

static const int NCRUMB = 16;
static char g_crumb[NCRUMB][176];
static volatile int g_crumb_on[NCRUMB];

void crumb_set(int slot, const std::string& what)
{
    if (slot < 0 || slot >= NCRUMB) return;
    g_crumb_on[slot] = 0;
    size_t n = what.size() < sizeof(g_crumb[0]) - 1 ? what.size() : sizeof(g_crumb[0]) - 1;
    memcpy(g_crumb[slot], what.data(), n);
    g_crumb[slot][n] = 0;
    g_crumb_on[slot] = n > 0;
}

// What follows runs while the process is dying: plain write() calls and hand-made number text, nothing that takes a lock.
static void raw_out(const char* s)
{
    if (!g_log) return;
    int fd = fileno(g_log);
    if (fd < 0) return;
    size_t n = strlen(s);
    while (n > 0) {
        ssize_t w = write(fd, s, n);
        if (w <= 0) return;
        s += w; n -= (size_t)w;
    }
}

static void raw_num(unsigned long long v, int base)
{
    char b[24];
    int i = 23;
    b[i] = 0;
    do { b[--i] = "0123456789abcdef"[v % (unsigned)base]; v /= (unsigned)base; } while (v && i > 0);
    raw_out(b + i);
}

static void crash_report(const char* what, int sig, const char* extra)
{
    static volatile int once = 0;
    if (once) return;
    once = 1;
    raw_out("!!!! Handset is dying: ");
    raw_out(what);
    if (sig) { raw_out(" "); raw_num((unsigned)sig, 10); }
    if (extra && extra[0]) { raw_out(" ("); raw_out(extra); raw_out(")"); }
    raw_out("\n");
    for (int i = 0; i < NCRUMB; i++) {
        if (!g_crumb_on[i]) continue;
        raw_out("!!!!   thread "); raw_num((unsigned)i, 10); raw_out(" was in: "); raw_out(g_crumb[i]); raw_out("\n");
    }
}

static void on_terminate()
{
    char msg[256] = "unknown exception";
    try {
        std::exception_ptr e = std::current_exception();
        if (e) std::rethrow_exception(e);
    } catch (const std::exception& ex) {
        snprintf(msg, sizeof(msg), "%s: %s", typeid(ex).name(), ex.what());
    } catch (...) {
    }
    crash_report("uncaught C++ exception", 0, msg);
    abort();
}

#ifdef __PS4__
extern "C" {
typedef void (*KernelExceptionHandler)(int sig, void* ctx);
int sceKernelInstallExceptionHandler(int signum, KernelExceptionHandler handler);
int sceKernelRemoveExceptionHandler(int signum);
}

static void on_exception(int sig, void* ctx)
{
    crash_report("signal", sig, "");
    // The context starts with the signal mask (16 bytes) and 48 bytes of padding; FreeBSD's mcontext starts at +64, so the
    // fault address is at +200, rip at +224 and rsp at +248 (the layout shadPS4 gives the console's handlers).
    if (ctx) {
        const unsigned long long* c = (const unsigned long long*)ctx;
        raw_out("!!!!   fault address 0x"); raw_num(c[25], 16);
        raw_out(", rip 0x"); raw_num(c[28], 16);
        raw_out(", rsp 0x"); raw_num(c[31], 16);
        raw_out(", crash_init is at 0x"); raw_num((unsigned long long)(uintptr_t)&crash_init, 16);
        raw_out("\n");
    }
    sceKernelRemoveExceptionHandler(sig);   // returning repeats the fault, and the system then ends the app as it always did
}
#else
static void on_signal(int sig)
{
    crash_report("signal", sig, "");
    signal(sig, SIG_DFL);
    raise(sig);
}
#endif

void crash_init()
{
    std::set_terminate(on_terminate);
#ifdef __PS4__
    const int sigs[] = {SIGSEGV, 10 /* a bus error here is 10; the headers' SIGBUS is Linux's 7 */, SIGILL, SIGFPE, SIGABRT};
    for (int s : sigs) {
        int rc = sceKernelInstallExceptionHandler(s, on_exception);
        if (rc != 0) logf("crash notes: could not watch signal %d (0x%08x)", s, (unsigned)rc);
    }
#else
    signal(SIGSEGV, on_signal);
    signal(SIGBUS, on_signal);
    signal(SIGILL, on_signal);
    signal(SIGFPE, on_signal);
    signal(SIGABRT, on_signal);
#endif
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

// ---------------------------------------------------------------- text

static uint32_t utf8_next(const std::string& s, size_t& i)
{
    unsigned char c = (unsigned char)s[i++];
    if (c < 0x80) return c;
    int extra = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
    uint32_t cp = c & (0x3F >> extra);
    for (int k = 0; k < extra && i < s.size(); k++) cp = (cp << 6) | ((unsigned char)s[i++] & 0x3F);
    return cp;
}

// A Greek letter as its small form without accents, so capitals and accents don't split the alphabet. Other characters come back as they are.
static uint32_t fold_greek(uint32_t c)
{
    switch (c) {
    case 0x386: case 0x3AC: return 0x3B1;                                         // alpha
    case 0x388: case 0x3AD: return 0x3B5;                                         // epsilon
    case 0x389: case 0x3AE: return 0x3B7;                                         // eta
    case 0x38A: case 0x390: case 0x3AA: case 0x3AF: case 0x3CA: return 0x3B9;     // iota
    case 0x38C: case 0x3CC: return 0x3BF;                                         // omicron
    case 0x38E: case 0x3AB: case 0x3B0: case 0x3CB: case 0x3CD: return 0x3C5;     // upsilon
    case 0x38F: case 0x3CE: return 0x3C9;                                         // omega
    case 0x3C2: return 0x3C3;                                                     // final sigma
    }
    return c >= 0x391 && c <= 0x3A9 ? c + 32 : c;
}

std::string fold_latin(const std::string& s)
{
    static const char l1[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";   // U+00C0..U+00FF
    static const char ea[] = "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIiJjJjKkkLlLlLlLlLlNnNnNnnNnOoOoOoOoRrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs";   // U+0100..U+017F
    std::string o;
    for (size_t i = 0; i < s.size();) {
        uint32_t cp = utf8_next(s, i);
        if (cp >= 0xC0 && cp <= 0xFF) cp = (unsigned char)l1[cp - 0xC0];
        else if (cp >= 0x100 && cp <= 0x17F) cp = (unsigned char)ea[cp - 0x100];
        if (cp < 0x80) { o += (char)tolower((int)cp); continue; }
        cp = fold_greek(cp);      // anything else keeps its own place, after every Latin letter
        if (cp < 0x800) { o += (char)(0xC0 | (cp >> 6)); o += (char)(0x80 | (cp & 0x3F)); }
        else if (cp < 0x10000) { o += (char)(0xE0 | (cp >> 12)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
        else { o += (char)(0xF0 | (cp >> 18)); o += (char)(0x80 | ((cp >> 12) & 0x3F)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
    }
    return o;
}

std::string ellipsize(const std::string& s, int chars)
{
    int n = 0;
    size_t i = 0;
    while (i < s.size()) { utf8_next(s, i); n++; }
    if (n <= chars) return s;
    std::string o;
    i = 0;
    for (int k = 0; k < chars - 1 && i < s.size(); k++) { size_t st = i; utf8_next(s, i); o.append(s, st, i - st); }
    return o + "\xE2\x80\xA6";
}
