// socket() for the whole program on the PS4.
//
// The OpenOrbis C library takes SOCK_CLOEXEC and SOCK_NONBLOCK from musl, with the Linux values (0x80000 and 0x800). The PS4 kernel is
// FreeBSD and refuses a socket() call that carries them. The library's own host name lookup (getaddrinfo) opens its DNS socket as
// socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0), so every lookup failed with "System error" (Longwave 1.00 on a
// console, 2026-12-19; Emberly found the same with curl and works around it the same way).
//
// The executable is linked with --wrap=socket: every call, the library's own included, lands here. The flags are removed (there is no
// exec on the PS4) and non-blocking mode is set with fcntl, whose O_NONBLOCK is already the FreeBSD value.
#ifdef __PS4__
#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>

extern "C" int __real_socket(int domain, int type, int protocol);

extern "C" int __wrap_socket(int domain, int type, int protocol)
{
    const int kLinuxCloexec = 02000000, kLinuxNonblock = 04000;
    const bool nonblocking = (type & kLinuxNonblock) != 0;
    const int fd = __real_socket(domain, type & ~(kLinuxCloexec | kLinuxNonblock), protocol);
    if (fd >= 0 && nonblocking) {
        const int fl = fcntl(fd, F_GETFL);
        if (fl < 0 || fcntl(fd, F_SETFL, fl | O_NONBLOCK) != 0) { close(fd); return -1; }
    }
    return fd;
}
#endif
