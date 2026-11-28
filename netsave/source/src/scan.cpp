#include "scan.h"
#include "platform.h"

#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <poll.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <algorithm>
#include <map>

static const int BATCH = 64;            // sockets in flight at once
static const int CONNECT_TIMEOUT = 700; // ms per batch

static std::string ip_to_str(uint32_t ip)
{
    struct in_addr a;
    a.s_addr = htonl(ip);
    char buf[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &a, buf, sizeof(buf));
    return buf;
}

struct Probe { uint32_t ip; int proto; int port; int fd; };

static int start_connect(uint32_t ip, int port)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    sa.sin_addr.s_addr = htonl(ip);
    int rc = connect(fd, (struct sockaddr*)&sa, sizeof(sa));
    if (rc != 0 && errno != EINPROGRESS) { close(fd); return -1; }
    return fd;
}

// NetBIOS node status query ("who are you?") to UDP 137. Fills names for hosts that answer.
static void netbios_names(std::vector<FoundHost>& hosts)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return;
    unsigned char q[50];
    memset(q, 0, sizeof(q));
    q[0] = 0x4e; q[1] = 0x53;    // transaction id
    q[5] = 1;                    // 1 question
    q[12] = 0x20;                // encoded name length
    q[13] = 'C'; q[14] = 'K';    // '*' encoded
    for (int i = 15; i < 45; i++) q[i] = 'A';
    q[45] = 0;
    q[47] = 0x21;                // NBSTAT
    q[49] = 0x01;                // IN
    std::map<uint32_t, FoundHost*> by_ip;
    for (auto& h : hosts) {
        if (!h.svc[(int)Proto::SMB]) continue;
        by_ip[h.ip] = &h;
        struct sockaddr_in sa;
        memset(&sa, 0, sizeof(sa));
        sa.sin_family = AF_INET;
        sa.sin_port = htons(137);
        sa.sin_addr.s_addr = htonl(h.ip);
        sendto(fd, q, sizeof(q), 0, (struct sockaddr*)&sa, sizeof(sa));
    }
    if (by_ip.empty()) { close(fd); return; }
    for (int waited = 0; waited < 1500;) {
        struct pollfd p = {fd, POLLIN, 0};
        if (poll(&p, 1, 250) <= 0) { waited += 250; continue; }
        unsigned char r[1024];
        struct sockaddr_in from;
        socklen_t fl = sizeof(from);
        ssize_t n = recvfrom(fd, r, sizeof(r), 0, (struct sockaddr*)&from, &fl);
        if (n < 57) continue;
        auto it = by_ip.find(ntohl(from.sin_addr.s_addr));
        if (it == by_ip.end()) continue;
        int count = r[56];
        for (int i = 0; i < count && 57 + i * 18 + 18 <= n; i++) {
            const unsigned char* e = r + 57 + i * 18;
            uint16_t flags = (uint16_t)((e[16] << 8) | e[17]);
            if (e[15] != 0x00 || (flags & 0x8000)) continue;   // want the unique workstation name
            std::string name((const char*)e, 15);
            it->second->name = trim(name);
            break;
        }
    }
    close(fd);
}

void run_scan(ScanState& st)
{
    // Standard ports plus the usual alternates for FTP and SFTP servers that don't run as root.
    struct Svc { int proto; int port; };
    static const Svc svcs[] = {{0, 445}, {1, 21}, {1, 2121}, {2, 22}, {2, 2222}, {3, 2049}};  // proto = Proto order
    const int NSVC = (int)(sizeof(svcs) / sizeof(svcs[0]));
    NetInfo ni;
    if (!platform_net_info(ni) || !ni.ok) {
        st.error = "The PS4 is not connected to a network.";
        st.finished = true;
        return;
    }
    uint32_t mask = ni.mask;
    // Large networks: only scan the PS4's own /24 (254 addresses), otherwise this takes minutes.
    if (mask < 0xFFFFFC00u) mask = 0xFFFFFF00u;
    uint32_t net = ni.ip & mask, bcast = net | ~mask;
    std::vector<uint32_t> ips;
    for (uint32_t ip = net + 1; ip < bcast; ip++)
        if (ip != ni.ip) ips.push_back(ip);

    pthread_mutex_lock(&st.lock);
    st.range = ip_to_str(net + 1) + " - " + ip_to_str(bcast - 1);
    st.total = (int)ips.size() * NSVC;
    pthread_mutex_unlock(&st.lock);
    logf("Scanning %s (PS4 is %s/%s)", st.range.c_str(), ni.ip_str.c_str(), ni.mask_str.c_str());

    std::vector<Probe> all;
    for (uint32_t ip : ips)
        for (int p = 0; p < NSVC; p++) all.push_back({ip, svcs[p].proto, svcs[p].port, -1});

    std::map<uint32_t, FoundHost> found;
    for (size_t i = 0; i < all.size() && !st.cancel; i += BATCH) {
        size_t n = std::min((size_t)BATCH, all.size() - i);
        std::vector<struct pollfd> pfds;
        std::vector<Probe*> owners;
        for (size_t k = 0; k < n; k++) {
            Probe& pr = all[i + k];
            pr.fd = start_connect(pr.ip, pr.port);
            if (pr.fd < 0) continue;
            struct pollfd p = {pr.fd, POLLOUT, 0};
            pfds.push_back(p);
            owners.push_back(&pr);
        }
        int left = CONNECT_TIMEOUT;
        size_t pending = pfds.size();
        while (pending > 0 && left > 0) {
            int rc = poll(pfds.data(), (unsigned)pfds.size(), 100);
            left -= 100;
            if (rc <= 0) continue;
            for (size_t k = 0; k < pfds.size(); k++) {
                if (pfds[k].fd < 0 || !pfds[k].revents) continue;
                int soerr = 1;
                socklen_t l = sizeof(soerr);
                getsockopt(pfds[k].fd, SOL_SOCKET, SO_ERROR, &soerr, &l);
                if (soerr == 0 && (pfds[k].revents & POLLOUT)) {
                    Probe* pr = owners[k];
                    FoundHost& h = found[pr->ip];
                    h.ip = pr->ip;
                    h.ip_str = ip_to_str(pr->ip);
                    // Keep the standard port if both answer.
                    if (!h.svc[pr->proto] || pr->port < h.port[pr->proto]) h.port[pr->proto] = pr->port;
                    h.svc[pr->proto] = true;
                }
                close(pfds[k].fd);
                pfds[k].fd = -1;   // poll ignores negative fds
                pending--;
            }
        }
        for (auto& p : pfds) if (p.fd >= 0) close(p.fd);
        pthread_mutex_lock(&st.lock);
        st.probed += (int)n;
        st.hosts.clear();
        for (auto& kv : found) st.hosts.push_back(kv.second);
        pthread_mutex_unlock(&st.lock);
    }

    std::vector<FoundHost> hosts;
    for (auto& kv : found) hosts.push_back(kv.second);
    netbios_names(hosts);
    pthread_mutex_lock(&st.lock);
    st.hosts = hosts;
    st.probed = st.total;
    pthread_mutex_unlock(&st.lock);
    logf("Scan done: %d hosts with file services", (int)hosts.size());
    st.finished = true;
}
