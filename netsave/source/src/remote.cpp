#include "remote.h"

#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <poll.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>

Remote* remote_create_smb();
Remote* remote_create_ftp();
Remote* remote_create_sftp();
Remote* remote_create_nfs();

const char* proto_name(Proto p)
{
    switch (p) {
    case Proto::SMB: return "SMB";
    case Proto::FTP: return "FTP";
    case Proto::SFTP: return "SFTP";
    case Proto::NFS: return "NFS";
    }
    return "?";
}

int proto_default_port(Proto p)
{
    switch (p) {
    case Proto::SMB: return 445;
    case Proto::FTP: return 21;
    case Proto::SFTP: return 22;
    case Proto::NFS: return 2049;
    }
    return 0;
}

bool proto_from_name(const std::string& s, Proto& out)
{
    for (int i = 0; i < 4; i++)
        if (s == proto_name((Proto)i)) { out = (Proto)i; return true; }
    return false;
}

Remote* remote_create(Proto p)
{
    switch (p) {
    case Proto::SMB: return remote_create_smb();
    case Proto::FTP: return remote_create_ftp();
    case Proto::SFTP: return remote_create_sftp();
    case Proto::NFS: return remote_create_nfs();
    }
    return nullptr;
}

bool remote_mkdirs(Remote& r, const std::string& path)
{
    std::string cur;
    size_t i = 0;
    while (i < path.size()) {
        size_t j = path.find('/', i);
        if (j == std::string::npos) j = path.size();
        std::string part = path.substr(i, j - i);
        i = j + 1;
        if (part.empty()) continue;
        cur += "/" + part;
        if (!r.mkdir(cur)) return false;
    }
    return true;
}

int tcp_connect(const std::string& host, int port, int timeout_ms, std::string& err)
{
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, host.c_str(), &sa.sin_addr) != 1) {
        err = "Not an IPv4 address: " + host;
        return -1;
    }
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) { err = strf("socket: %s", strerror(errno)); return -1; }
    int fl = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    int rc = ::connect(fd, (struct sockaddr*)&sa, sizeof(sa));
    if (rc != 0 && errno != EINPROGRESS) {
        err = strf("connect %s:%d: %s", host.c_str(), port, strerror(errno));
        close(fd);
        return -1;
    }
    if (rc != 0) {
        struct pollfd p = {fd, POLLOUT, 0};
        rc = poll(&p, 1, timeout_ms);
        if (rc <= 0) {
            err = strf("connect %s:%d: timed out", host.c_str(), port);
            close(fd);
            return -1;
        }
        int soerr = 0;
        socklen_t l = sizeof(soerr);
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &soerr, &l);
        if (soerr) {
            err = strf("connect %s:%d: %s", host.c_str(), port, strerror(soerr));
            close(fd);
            return -1;
        }
    }
    fcntl(fd, F_SETFL, fl & ~O_NONBLOCK);
    int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    struct timeval tv = {30, 0};  // never hang forever on a dead server
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    return fd;
}
