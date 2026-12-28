#!/bin/bash
# Builds and runs the Receive-runner test (scripted fake provider, no network). Needs clang++ and mbedTLS for the host.
#   tests/run_download_test.sh [mbedtls-prefix]
set -euo pipefail
cd "$(dirname "$0")/.."
PFX="${1:-deps/host}"
W=/tmp/uplink-downloadtest; rm -rf "$W"; mkdir -p "$W"
clang -c -O2 -o "$W/cJSON.o" third_party/cJSON.c
clang++ -O1 -g -std=c++17 -Wall -Wno-unused-function -Isrc -I"$PFX/include" -o "$W/download_test" src/common.cpp src/dns.cpp src/net.cpp src/hashcash.cpp \
  src/mega.cpp src/cloud.cpp src/store.cpp src/platform.cpp src/upload.cpp src/download.cpp src/zipw.cpp src/savepack.cpp tests/download_test.cpp "$W/cJSON.o" \
  -L"$PFX/lib" -lmbedtls -lmbedx509 -lmbedcrypto -pthread
"$W/download_test" "$W"
