// Pictures of the book: saved as JPEG on the console (and on a USB stick if one is plugged in), and handed to a phone
// through a tiny web page that only exists while its QR code is on the screen.
#include "app.h"
#include "platform.h"

#include <algorithm>
#include <atomic>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/types.h>

#ifdef __PS4__
// OpenOrbis' headers carry Linux's numbers for these; the console's kernel is FreeBSD.
static const int K_SOL_SOCKET = 0xffff, K_SO_REUSEADDR = 4, K_SO_NOSIGPIPE = 0x800, K_MSG_DONTWAIT = 0x80;
#else
static const int K_SOL_SOCKET = SOL_SOCKET, K_SO_REUSEADDR = SO_REUSEADDR, K_SO_NOSIGPIPE = 0, K_MSG_DONTWAIT = MSG_DONTWAIT;
#endif

static const int SHARE_PORT = 7430;
static const size_t SHARE_KEEP = 40;

static std::string share_dir() { return path_join(platform_data_dir(), "share"); }

// "trophybook-<page>-2026-12-27_221500.jpg": the page comes before the time, so the time is read off the end.
static std::string stamp_of(const std::string& path)
{
    const size_t STAMP = 17;
    return path.size() >= STAMP + 4 ? path.substr(path.size() - 4 - STAMP, STAMP) : std::string();
}

// Newest first.
std::vector<std::string> share_files()
{
    std::vector<LocalEntry> ents;
    std::vector<std::string> out;
    if (!local_list(share_dir(), ents)) return out;
    for (auto& e : ents) {
        if (e.dir || e.name.size() < 5) continue;
        if (e.name.compare(e.name.size() - 4, 4, ".jpg") != 0) continue;
        out.push_back(path_join(share_dir(), e.name));
    }
    std::sort(out.begin(), out.end(), [](const std::string& a, const std::string& b) {
        std::string x = stamp_of(a), y = stamp_of(b);
        return x != y ? x > y : a > b;
    });
    return out;
}

std::string share_save(const std::string& name, const std::function<void()>& draw_poster, bool& ok)
{
    ok = false;
    std::string dir = share_dir();
    if (!local_mkdirs(dir)) return "Could not make the folder " + dir + ".";
    draw_poster();
    std::string clean = sanitize_name(name);
    for (auto& ch : clean)
        if (ch == ' ') ch = '-';
    std::string file = "trophybook-" + clean + "-" + timestamp_now() + ".jpg";
    std::string path = path_join(dir, file);
    if (!ui_save_jpg(path, 90)) return "The picture could not be written to " + dir + ".";
    ok = true;
    std::string msg = "Saved " + file;
    // a stick in the console gets a copy too, so the picture can be carried to a computer
    int copies = 0;
    for (auto& root : platform_usb_roots()) {
        std::string d = path_join(root, "Trophy Book");
        std::string err;
        if (local_mkdirs(d) && local_copy_file(path, path_join(d, file), err)) copies++;
    }
    if (copies) msg += " (and on the USB stick)";
    // keep the folder tidy: the newest few only
    std::vector<std::string> all = share_files();
    for (size_t i = SHARE_KEEP; i < all.size(); i++)
        if (all[i] != path) local_remove(all[i]);      // never the one just saved, whatever the console's clock says
    logf("saved picture %s", path.c_str());
    return msg;
}

// ---------------------------------------------------------------- the little web page

namespace {

struct Server {
    int lfd = -1;
    int port = 0;
    std::string token;
    std::atomic<bool> stop{false};
    pthread_t th;
    bool running = false;
    std::atomic<int> served{0};
};

bool send_all(const Server& sv, int fd, const char* p, size_t n)
{
    size_t off = 0;
    int idle = 0;
    while (off < n) {
        if (sv.stop) return false;      // the card was closed: do not keep the console waiting
        struct pollfd pf = {fd, POLLOUT, 0};
        int r = poll(&pf, 1, 500);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) { if (++idle >= 12) return false; continue; }   // a phone that stalls for 6 s is dropped
        if (pf.revents & (POLLERR | POLLHUP)) return false;
        idle = 0;
        size_t chunk = std::min<size_t>(n - off, 16384);
        ssize_t w = send(fd, p + off, chunk, K_MSG_DONTWAIT);
        if (w < 0) {
            if (errno == EAGAIN || errno == EINTR) continue;
            return false;
        }
        off += (size_t)w;
    }
    return true;
}

void respond(const Server& sv, int fd, int code, const char* status, const char* mime, const std::string& body, const char* extra = "")
{
    std::string h = strf("HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\nCache-Control: no-store\r\nConnection: close\r\n%s\r\n", code, status, mime, body.size(), extra);
    if (send_all(sv, fd, h.data(), h.size())) send_all(sv, fd, body.data(), body.size());
}

std::string html_escape(const std::string& s)
{
    std::string o;
    for (char c : s) {
        if (c == '<') o += "&lt;";
        else if (c == '>') o += "&gt;";
        else if (c == '&') o += "&amp;";
        else if (c == '\'') o += "&#39;";       // the page's attributes are in single quotes: "Assassin's ..." ended one early
        else if (c == '"') o += "&quot;";
        else o += c;
    }
    return o;
}

std::string page_html(const Server& sv)
{
    std::vector<std::string> files = share_files();
    std::string h =
        "<!doctype html><html lang=en><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'>"
        "<title>Trophy Book</title><style>"
        "body{margin:0;background:#252b31;color:#ede6d2;font:18px/1.45 Georgia,'Times New Roman',serif}"
        "header{background:#6b1e29;border-bottom:3px double #d9b35c;padding:22px 18px;text-align:center}"
        "h1{margin:0;font:400 26px/1.1 Georgia,serif;letter-spacing:.18em;text-transform:uppercase;color:#f6e3a4}"
        "header p{margin:8px 0 0;color:#e6d9b3;font-style:italic}"
        "main{max-width:760px;margin:0 auto;padding:18px}"
        "figure{margin:0 0 26px;background:#17181b;padding:10px;border:1px solid #6e6a60;box-shadow:0 6px 18px #0008}"
        "img{display:block;width:100%;height:auto}"
        "figcaption{padding:8px 2px 0;display:flex;justify-content:space-between;color:#a9a18d;font-size:15px}"
        "a{color:#f6e3a4}</style>"
        "<header><h1>Trophy Book</h1><p>Press and hold a picture to keep it, or use the link under it.</p></header><main>";
    if (files.empty()) h += "<p>No pictures yet. On the console, press OPTIONS and choose \"Save this page as a picture\".</p>";
    for (size_t i = 0; i < files.size() && i < SHARE_KEEP; i++) {
        std::string nm = path_basename(files[i]);
        h += strf("<figure><img loading=lazy src='/%s/p/%zu.jpg' alt=''><figcaption><span>%s</span><a download='%s' href='/%s/p/%zu.jpg'>save</a></figcaption></figure>",
                  sv.token.c_str(), i, html_escape(nm).c_str(), html_escape(nm).c_str(), sv.token.c_str(), i);
    }
    h += "</main></html>";
    return h;
}

void handle(Server& sv, int fd)
{
    char buf[4096];
    size_t have = 0;
    for (int tries = 0; tries < 8 && have < sizeof(buf) - 1 && !sv.stop; tries++) {
        struct pollfd pf = {fd, POLLIN, 0};
        int r = poll(&pf, 1, 500);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) continue;
        ssize_t n = recv(fd, buf + have, sizeof(buf) - 1 - have, 0);
        if (n <= 0) return;
        have += (size_t)n;
        buf[have] = 0;
        if (strstr(buf, "\r\n\r\n")) break;
    }
    buf[have] = 0;
    if (!strstr(buf, "\r\n")) return;
    char method[8] = {0}, path[512] = {0};
    if (sscanf(buf, "%7s %511s", method, path) != 2) return;
    if (strcmp(method, "GET") != 0) { respond(sv, fd, 405, "Method Not Allowed", "text/plain", "GET only\n"); return; }
    std::string p = path;
    size_t q = p.find('?');
    if (q != std::string::npos) p.resize(q);
    std::string root = "/" + sv.token + "/";
    if (p.compare(0, root.size(), root) != 0) { respond(sv, fd, 404, "Not Found", "text/plain", "Scan the code on the console again.\n"); return; }
    std::string rest = p.substr(root.size());
    if (rest.empty()) {
        respond(sv, fd, 200, "OK", "text/html; charset=utf-8", page_html(sv));
        sv.served++;
        return;
    }
    size_t idx = 0;
    if (sscanf(rest.c_str(), "p/%zu.jpg", &idx) == 1) {
        std::vector<std::string> files = share_files();
        std::string data;
        if (idx < files.size() && read_binary_file(files[idx], data)) {
            respond(sv, fd, 200, "OK", "image/jpeg", data);
            sv.served++;
            return;
        }
    }
    respond(sv, fd, 404, "Not Found", "text/plain", "No such picture.\n");
}

void* serve_thread(void* arg)
{
    Server* sv = (Server*)arg;
    while (!sv->stop) {
        struct pollfd pf = {sv->lfd, POLLIN, 0};
        int r = poll(&pf, 1, 200);
        if (r <= 0) continue;
        int fd = accept(sv->lfd, nullptr, nullptr);
        if (fd < 0) continue;
        if (K_SO_NOSIGPIPE) {
            int one = 1;
            setsockopt(fd, K_SOL_SOCKET, K_SO_NOSIGPIPE, &one, sizeof(one));
        }
        handle(*sv, fd);
        shutdown(fd, SHUT_RDWR);
        close(fd);
    }
    return nullptr;
}

bool server_start(Server& sv, std::string& err)
{
    signal(SIGPIPE, SIG_IGN);
    sv.lfd = socket(AF_INET, SOCK_STREAM, 0);
    if (sv.lfd < 0) { err = std::string("socket: ") + sys_err(errno); return false; }
    int one = 1;
    setsockopt(sv.lfd, K_SOL_SOCKET, K_SO_REUSEADDR, &one, sizeof(one));
    for (int p = SHARE_PORT; p < SHARE_PORT + 10; p++) {
        struct sockaddr_in sa;
        memset(&sa, 0, sizeof(sa));
#ifdef __PS4__
        sa.sin_len = sizeof(sa);
#endif
        sa.sin_family = AF_INET;
        sa.sin_addr.s_addr = htonl(INADDR_ANY);
        sa.sin_port = htons((uint16_t)p);
        if (bind(sv.lfd, (struct sockaddr*)&sa, sizeof(sa)) == 0) { sv.port = p; break; }
    }
    if (!sv.port) { err = std::string("no free port: ") + sys_err(errno); close(sv.lfd); sv.lfd = -1; return false; }
    if (listen(sv.lfd, 8) != 0) { err = std::string("listen: ") + sys_err(errno); close(sv.lfd); sv.lfd = -1; return false; }
    sv.token = strf("%06u", (unsigned)((ui_hash((uint32_t)platform_now(), (uint32_t)(ui_time() * 1000.0f), (uint32_t)getpid())) % 1000000u));
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 256 * 1024);
    if (pthread_create(&sv.th, &at, serve_thread, &sv) != 0) { err = "could not start the web page"; close(sv.lfd); sv.lfd = -1; pthread_attr_destroy(&at); return false; }
    pthread_attr_destroy(&at);
    sv.running = true;
    logf("picture page on port %d", sv.port);
    return true;
}

void server_stop(Server& sv)
{
    if (!sv.running) return;
    sv.stop = true;
    pthread_join(sv.th, nullptr);
    close(sv.lfd);
    sv.lfd = -1;
    sv.running = false;
    logf("picture page closed after %d requests", sv.served.load());
}

}  // namespace

void share_to_phone(const std::function<void()>& behind)
{
    if (share_files().empty()) {
        message_dialog("No pictures yet", "Press OPTIONS on any page and choose \"Save this page as a picture\". Then they can be sent to a phone from here.", behind);
        return;
    }
    NetInfo ni;
    if (!platform_net_info(ni) || !ni.ok) {
        message_dialog("No network", "The console is not on a network, so there is no way to reach a phone. Connect it to the same Wi-Fi or cable as the phone and try again.", behind);
        return;
    }
    static Server sv;   // static: the thread keeps a pointer to it
    sv.stop = false;
    sv.port = 0;
    sv.served = 0;
    std::string err;
    if (!server_start(sv, err)) {
        message_dialog("Could not open the page", err, behind);
        return;
    }
    std::string url = strf("http://%s:%d/%s/", ni.ip_str.c_str(), sv.port, sv.token.c_str());
    logf("picture page: %s", url.c_str());
    qr_dialog("Pictures, to your phone", "Phone and console on the same network. Point the camera at the code, then press and hold a picture to keep it. The page shuts when you close this card.", url, behind);
    server_stop(sv);
}
