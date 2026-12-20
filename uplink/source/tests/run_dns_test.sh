#!/bin/bash
# Builds and runs the resolver tests (dns.cpp) against tests/mock_dns.py, with ASan/UBSan when available. Needs python3 and clang++.
#   tests/run_dns_test.sh
set -euo pipefail
cd "$(dirname "$0")/.."
PORT=15353; W=/tmp/uplink-dnstest; rm -rf "$W"; mkdir -p "$W"
SRCS="src/common.cpp src/dns.cpp tests/dns_test.cpp"
# the sanitizers when this compiler ships their runtimes, plain otherwise
clang++ -O1 -g -fsanitize=address,undefined -std=c++17 -Wall -Wno-unused-function -Isrc -o "$W/dns_test" $SRCS -pthread 2>/dev/null ||
clang++ -O1 -g -fsanitize=undefined -std=c++17 -Wall -Wno-unused-function -Isrc -o "$W/dns_test" $SRCS -pthread 2>/dev/null ||
clang++ -O1 -g -std=c++17 -Wall -Wno-unused-function -Isrc -o "$W/dns_test" $SRCS -pthread
python3 tests/mock_dns.py $PORT > "$W/mock.log" 2>&1 & MOCK=$!
trap 'kill $MOCK 2>/dev/null || true' EXIT
sleep 1
"$W/dns_test" $PORT
