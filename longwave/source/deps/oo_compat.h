/* Force-included compatibility shims for building portable libs with OpenOrbis 0.5.2 */
#pragma once
#define __bswap_16(x) __builtin_bswap16(x)
#define __bswap_32(x) __builtin_bswap32(x)
#define __bswap_64(x) __builtin_bswap64(x)
#include "ps4_errno.h"
