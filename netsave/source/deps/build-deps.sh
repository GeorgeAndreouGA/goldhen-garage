#!/bin/bash
# Fetches and builds the network libraries for PS4 (and for the host, used by the tests).
#   ./deps/build-deps.sh          -> deps/ps4/  and deps/host/
# Needs: git, cmake, clang, ld.lld, and OO_PS4_TOOLCHAIN pointing at OpenOrbis v0.5.2.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$HERE/src"
mkdir -p "$SRC"
: "${OO_PS4_TOOLCHAIN:?Set OO_PS4_TOOLCHAIN to the OpenOrbis toolchain folder}"

fetch() { # name url ref
  if [ ! -d "$SRC/$1" ]; then
    git clone -q "$2" "$SRC/$1"
    git -C "$SRC/$1" -c advice.detachedHead=false checkout -q "$3"
    git -C "$SRC/$1" submodule -q update --init --depth 1 || true
  fi
}
fetch libsmb2 https://github.com/sahlberg/libsmb2   5fdd128012b384ed2a79293611d7f7dbaaa84cc7
fetch libnfs  https://github.com/sahlberg/libnfs    3fb4f2a299cef533115d1658fe8261144b2f3e18
fetch libssh2 https://github.com/libssh2/libssh2    dd1546700d0ed8ff7138bc1ccc288286fb3ab2b4
fetch mbedtls https://github.com/Mbed-TLS/mbedtls   v3.6.4

# libsmb2: don't sign guest/anonymous sessions (Samba and many NAS boxes reject the tree connect otherwise)
git -C "$SRC/libsmb2" apply --check "$HERE/libsmb2-guest.patch" 2>/dev/null && git -C "$SRC/libsmb2" apply "$HERE/libsmb2-guest.patch"
# libnfs: sockaddr_in6 has no sin6_len in the OpenOrbis headers
git -C "$SRC/libnfs" apply --check "$HERE/libnfs-ps4.patch" 2>/dev/null && git -C "$SRC/libnfs" apply "$HERE/libnfs-ps4.patch"

# mbedTLS: no sockets/timing/filesystem; entropy comes from sceRandom via mbedtls_hardware_poll() in src/platform.cpp
( cd "$SRC/mbedtls"
  for o in "unset MBEDTLS_NET_C" "unset MBEDTLS_TIMING_C" "set MBEDTLS_NO_PLATFORM_ENTROPY" "set MBEDTLS_ENTROPY_HARDWARE_ALT" \
           "unset MBEDTLS_PSA_ITS_FILE_C" "unset MBEDTLS_PSA_CRYPTO_STORAGE_C"; do python3 scripts/config.py $o; done )

build_all() { # target prefix [toolchain args...]
  local T=$1 P=$2; shift 2
  local B="$HERE/build-$T"
  cmake -S "$SRC/libsmb2" -B "$B/smb2" "$@" -DCMAKE_INSTALL_PREFIX="$P" -DBUILD_SHARED_LIBS=OFF \
        -DENABLE_LIBKRB5=OFF -DENABLE_GSSAPI=OFF -DENABLE_EXAMPLES=OFF -DENABLE_UTILS=OFF -DENABLE_LIBDCERPC=OFF >/dev/null
  cmake --build "$B/smb2" -j"$(nproc)" >/dev/null && cmake --install "$B/smb2" >/dev/null
  cmake -S "$SRC/libnfs" -B "$B/nfs" "$@" -DCMAKE_INSTALL_PREFIX="$P" -DBUILD_SHARED_LIBS=OFF \
        -DENABLE_TESTS=OFF -DENABLE_DOCUMENTATION=OFF -DENABLE_UTILS=OFF -DENABLE_EXAMPLES=OFF >/dev/null
  cmake --build "$B/nfs" -j"$(nproc)" >/dev/null && cmake --install "$B/nfs" >/dev/null
  cmake -S "$SRC/mbedtls" -B "$B/mbed" "$@" -DCMAKE_INSTALL_PREFIX="$P" -DENABLE_PROGRAMS=OFF -DENABLE_TESTING=OFF \
        -DUSE_SHARED_MBEDTLS_LIBRARY=OFF -DMBEDTLS_FATAL_WARNINGS=OFF >/dev/null
  cmake --build "$B/mbed" -j"$(nproc)" >/dev/null && cmake --install "$B/mbed" >/dev/null
  cmake -S "$SRC/libssh2" -B "$B/ssh2" "$@" -DCMAKE_INSTALL_PREFIX="$P" -DCRYPTO_BACKEND=mbedTLS \
        -DMBEDCRYPTO_LIBRARY="$P/lib/libmbedcrypto.a" -DMBEDTLS_INCLUDE_DIR="$P/include" -DBUILD_EXAMPLES=OFF \
        -DBUILD_TESTING=OFF -DBUILD_SHARED_LIBS=OFF -DENABLE_ZLIB_COMPRESSION=OFF -DPICKY_COMPILER=OFF >/dev/null
  cmake --build "$B/ssh2" -j"$(nproc)" >/dev/null && cmake --install "$B/ssh2" >/dev/null
  echo "Built $T libraries into $P"
}
build_all ps4 "$HERE/ps4" -DCMAKE_TOOLCHAIN_FILE="$HERE/oo-toolchain.cmake"
[ "${SKIP_HOST:-0}" = 1 ] || build_all host "$HERE/host" -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
