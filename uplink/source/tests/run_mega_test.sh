#!/bin/bash
# Builds and runs the MEGA provider tests against tests/mock_mega.py. Needs python3 with "cryptography", clang++ and
# mbedTLS for the host.
#   tests/run_mega_test.sh [mbedtls-prefix]
set -euo pipefail
cd "$(dirname "$0")/.."
PFX="${1:-deps/host}"
PORT=18775; TPORT=18776; W=/tmp/uplink-megatest; rm -rf "$W"; mkdir -p "$W"
python3 tests/make_test_certs.py "$W"
clang -c -O2 -o "$W/cJSON.o" third_party/cJSON.c
clang++ -O1 -g -std=c++17 -Wall -Wno-unused-function -Isrc -I"$PFX/include" -o "$W/mega_test" src/common.cpp src/dns.cpp src/net.cpp src/hashcash.cpp \
  src/mega.cpp src/cloud.cpp src/store.cpp src/platform.cpp tests/mega_test.cpp "$W/cJSON.o" -L"$PFX/lib" -lmbedtls -lmbedx509 -lmbedcrypto -pthread
python3 tests/mock_mega.py $PORT & MOCK=$!
python3 tests/mock_mega.py $TPORT --tls "$W/expired.pem" "$W/server.key" & MOCK2=$!
trap 'kill $MOCK $MOCK2 2>/dev/null || true' EXIT
sleep 1
"$W/mega_test" $PORT $TPORT "$W/ca.pem" "$W/work"
