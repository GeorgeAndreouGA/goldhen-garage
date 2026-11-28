/* PS4 errno numbers.
 * The OpenOrbis 0.5.2 headers come from musl, so <errno.h> has Linux numbers (EAGAIN 11, EINPROGRESS 115...).
 * The PS4 kernel is FreeBSD and sets FreeBSD numbers (EAGAIN 35, EINPROGRESS 36...). Without this file every
 * non-blocking connect() looked like a failure, and musl's strerror(36) printed "File name too long".
 * Force-included into the PS4 build of the app and of every network library. 1-34 already match. */
#pragma once
#include <errno.h>
#undef EDEADLK
#undef EAGAIN
#undef EWOULDBLOCK
#undef EINPROGRESS
#undef EALREADY
#undef ENOTSOCK
#undef EDESTADDRREQ
#undef EMSGSIZE
#undef EPROTOTYPE
#undef ENOPROTOOPT
#undef EPROTONOSUPPORT
#undef ESOCKTNOSUPPORT
#undef EOPNOTSUPP
#undef ENOTSUP
#undef EPFNOSUPPORT
#undef EAFNOSUPPORT
#undef EADDRINUSE
#undef EADDRNOTAVAIL
#undef ENETDOWN
#undef ENETUNREACH
#undef ENETRESET
#undef ECONNABORTED
#undef ECONNRESET
#undef ENOBUFS
#undef EISCONN
#undef ENOTCONN
#undef ESHUTDOWN
#undef ETOOMANYREFS
#undef ETIMEDOUT
#undef ECONNREFUSED
#undef ELOOP
#undef ENAMETOOLONG
#undef EHOSTDOWN
#undef EHOSTUNREACH
#undef ENOTEMPTY
#undef EUSERS
#undef EDQUOT
#undef ESTALE
#undef EREMOTE
#undef ENOLCK
#undef ENOSYS
#undef EIDRM
#undef ENOMSG
#undef EOVERFLOW
#undef ECANCELED
#undef EILSEQ
#undef EBADMSG
#undef EMULTIHOP
#undef ENOLINK
#undef EPROTO
#undef ENOTRECOVERABLE
#undef EOWNERDEAD
#define EDEADLK         11
#define EAGAIN          35
#define EWOULDBLOCK     EAGAIN
#define EINPROGRESS     36
#define EALREADY        37
#define ENOTSOCK        38
#define EDESTADDRREQ    39
#define EMSGSIZE        40
#define EPROTOTYPE      41
#define ENOPROTOOPT     42
#define EPROTONOSUPPORT 43
#define ESOCKTNOSUPPORT 44
#define EOPNOTSUPP      45
#define ENOTSUP         EOPNOTSUPP
#define EPFNOSUPPORT    46
#define EAFNOSUPPORT    47
#define EADDRINUSE      48
#define EADDRNOTAVAIL   49
#define ENETDOWN        50
#define ENETUNREACH     51
#define ENETRESET       52
#define ECONNABORTED    53
#define ECONNRESET      54
#define ENOBUFS         55
#define EISCONN         56
#define ENOTCONN        57
#define ESHUTDOWN       58
#define ETOOMANYREFS    59
#define ETIMEDOUT       60
#define ECONNREFUSED    61
#define ELOOP           62
#define ENAMETOOLONG    63
#define EHOSTDOWN       64
#define EHOSTUNREACH    65
#define ENOTEMPTY       66
#define EUSERS          68
#define EDQUOT          69
#define ESTALE          70
#define EREMOTE         71
#define ENOLCK          77
#define ENOSYS          78
#define EIDRM           82
#define ENOMSG          83
#define EOVERFLOW       84
#define ECANCELED       85
#define EILSEQ          86
#define EBADMSG         89
#define EMULTIHOP       90
#define ENOLINK         91
#define EPROTO          92
#define ENOTRECOVERABLE 95
#define EOWNERDEAD      96
