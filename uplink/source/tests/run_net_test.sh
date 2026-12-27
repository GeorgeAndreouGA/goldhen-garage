#!/bin/bash
# Builds and runs the HTTPS client test against tests/mock_stall.py. Needs python3 with "cryptography", clang++ and
# mbedTLS for the host.
#   tests/run_net_test.sh [mbedtls-prefix]
set -euo pipefail
cd "$(dirname "$0")/.."
PFX="${1:-deps/host}"
PORT=18777; W=/tmp/uplink-nettest; rm -rf "$W"; mkdir -p "$W"
python3 tests/make_test_certs.py "$W"
clang++ -O1 -g -std=c++17 -Wall -Wno-unused-function -Isrc -I"$PFX/include" -o "$W/net_test" src/common.cpp src/dns.cpp src/net.cpp \
  src/platform.cpp tests/net_test.cpp -L"$PFX/lib" -lmbedtls -lmbedx509 -lmbedcrypto -pthread
python3 tests/mock_stall.py $PORT "$W/good.pem" "$W/server.key" & MOCK=$!
trap 'kill $MOCK 2>/dev/null || true' EXIT
sleep 1
"$W/net_test" "$W/ca.pem" $PORT
