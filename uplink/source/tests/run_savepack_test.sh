#!/bin/bash
# Builds and runs the save-backup test (real upload and download runners, fake cloud, no network). Needs clang++, unzip and
# mbedTLS for the host.
#   tests/run_savepack_test.sh [mbedtls-prefix]
set -euo pipefail
cd "$(dirname "$0")/.."
PFX="${1:-deps/host}"
W=/tmp/uplink-savepacktest; rm -rf "$W"; mkdir -p "$W"
clang -c -O2 -o "$W/cJSON.o" third_party/cJSON.c
clang++ -O1 -g -std=c++17 -Wall -Wno-unused-function -Isrc -I"$PFX/include" -o "$W/savepack_test" src/common.cpp src/dns.cpp src/net.cpp src/hashcash.cpp \
  src/mega.cpp src/cloud.cpp src/store.cpp src/platform.cpp src/upload.cpp src/download.cpp src/zipw.cpp src/savepack.cpp tests/savepack_test.cpp "$W/cJSON.o" \
  -L"$PFX/lib" -lmbedtls -lmbedx509 -lmbedcrypto -pthread
"$W/savepack_test" "$W"
