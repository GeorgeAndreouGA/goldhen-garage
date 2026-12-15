#!/bin/bash
# Builds and runs the provider tests against the local mock server. Needs python3, clang++ and mbedTLS for the host.
#   tests/run_cloud_test.sh <cacert.pem> [mbedtls-prefix]
set -euo pipefail
cd "$(dirname "$0")/.."
CA="${1:?cacert.pem}"; PFX="${2:-deps/host}"
PORT=18765; W=/tmp/uplink-cloudtest; rm -rf "$W" /tmp/uplink-mock-out; mkdir -p "$W"
clang -c -O2 -o "$W/cJSON.o" third_party/cJSON.c
clang++ -O2 -std=c++17 -Wall -Wno-unused-function -Isrc -I"$PFX/include" -o "$W/cloud_test" src/common.cpp src/net.cpp src/hashcash.cpp \
  src/mega.cpp src/cloud.cpp src/store.cpp tests/cloud_test.cpp "$W/cJSON.o" -L"$PFX/lib" -lmbedtls -lmbedx509 -lmbedcrypto -pthread
python3 tests/mock_cloud.py $PORT /tmp/uplink-mock-out & MOCK=$!
trap 'kill $MOCK 2>/dev/null || true' EXIT
sleep 1
"$W/cloud_test" "$CA" $PORT "$W"
"$W/cloud_test" "$CA" $PORT "$W" resume
echo "--- comparing what the server received with the source files"
bad=0
check() { # provider dir, remote name, source file
  local got="/tmp/uplink-mock-out/$1/$2"
  if [ ! -f "$got" ]; then echo "MISSING $1/$2"; bad=1; return; fi
  if [ "$(sha256sum < "$got")" != "$(sha256sum < "$W/$3")" ]; then echo "DIFFERENT $1/$2"; bad=1; else echo "same     $1/$2"; fi
}
for pr in drive onedrive dropbox; do
  for n in empty.bin "small ünï.bin" mid.bin big.bin; do
    rn="$n"; [ $pr != drive ] && rn=$(echo "$n")
    check $pr "$rn" "$n"
  done
  check $pr "again-small ünï.bin" "small ünï.bin"
done
[ $bad = 0 ] && echo "ALL FILES MATCH" || { echo "MISMATCH"; exit 1; }
