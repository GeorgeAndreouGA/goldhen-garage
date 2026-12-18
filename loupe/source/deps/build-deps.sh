#!/bin/bash
# Builds mbedTLS 3.6.4 for the PS4 (and for the host, used by the tests).
#   ./deps/build-deps.sh          -> deps/ps4/  and deps/host/
# Needs: git, cmake, python3, clang, ld.lld, and OO_PS4_TOOLCHAIN pointing at OpenOrbis v0.5.2.
# SKIP_HOST=1 builds the PS4 libraries only.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$HERE/src"
mkdir -p "$SRC"
: "${OO_PS4_TOOLCHAIN:?Set OO_PS4_TOOLCHAIN to the OpenOrbis toolchain folder}"

if [ ! -d "$SRC/mbedtls" ]; then
  git clone -q https://github.com/Mbed-TLS/mbedtls "$SRC/mbedtls"
  git -C "$SRC/mbedtls" -c advice.detachedHead=false checkout -q v3.6.4
  git -C "$SRC/mbedtls" submodule -q update --init --depth 1 || true
fi

# No sockets, timing or filesystem in the library: entropy comes from sceRandom via mbedtls_hardware_poll() in src/platform.cpp,
# and src/net.cpp does its own sockets.
( cd "$SRC/mbedtls"
  for o in "unset MBEDTLS_NET_C" "unset MBEDTLS_TIMING_C" "set MBEDTLS_NO_PLATFORM_ENTROPY" "set MBEDTLS_ENTROPY_HARDWARE_ALT" \
           "unset MBEDTLS_PSA_ITS_FILE_C" "unset MBEDTLS_PSA_CRYPTO_STORAGE_C"; do python3 scripts/config.py $o; done )

build_all() { # target prefix [toolchain args...]
  local T=$1 P=$2; shift 2
  local B="$HERE/build-$T"
  cmake -S "$SRC/mbedtls" -B "$B/mbed" "$@" -DCMAKE_INSTALL_PREFIX="$P" -DENABLE_PROGRAMS=OFF -DENABLE_TESTING=OFF \
        -DUSE_SHARED_MBEDTLS_LIBRARY=OFF -DMBEDTLS_FATAL_WARNINGS=OFF >/dev/null
  cmake --build "$B/mbed" -j"$(nproc)" >/dev/null && cmake --install "$B/mbed" >/dev/null
  echo "Built $T libraries into $P"
}
build_all ps4 "$HERE/ps4" -DCMAKE_TOOLCHAIN_FILE="$HERE/oo-toolchain.cmake"
[ "${SKIP_HOST:-0}" = 1 ] || build_all host "$HERE/host" -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
