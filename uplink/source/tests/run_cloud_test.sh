#!/bin/bash
# Builds and runs the provider tests against the local mock server. Needs python3, clang++ and mbedTLS for the host.
#   tests/run_cloud_test.sh <cacert.pem> [mbedtls-prefix]
set -euo pipefail
cd "$(dirname "$0")/.."
CA="${1:?cacert.pem}"; PFX="${2:-deps/host}"
PORT=18765; W=/tmp/uplink-cloudtest; rm -rf "$W" /tmp/uplink-mock-out; mkdir -p "$W"
clang -c -O2 -o "$W/cJSON.o" third_party/cJSON.c
clang++ -O2 -std=c++17 -Wall -Wno-unused-function -Isrc -I"$PFX/include" -o "$W/cloud_test" src/common.cpp src/dns.cpp src/net.cpp src/hashcash.cpp \
  src/mega.cpp src/cloud.cpp src/store.cpp src/platform.cpp tests/cloud_test.cpp "$W/cJSON.o" -L"$PFX/lib" -lmbedtls -lmbedx509 -lmbedcrypto -pthread
# what the mock serves for Receive: the same tree for every service
LIB="$W/lib"
for pr in gdrive onedrive dropbox; do
  mkdir -p "$LIB/$pr/Photos 2024/Trip" "$LIB/$pr/Saves" "$LIB/$pr/Empty folder"
  echo "hello from $pr" > "$LIB/$pr/readme.txt"
  : > "$LIB/$pr/empty.bin"
  head -c 123456 /dev/urandom > "$LIB/$pr/Photos 2024/ünï cödé.bin"
  head -c 13000001 /dev/urandom > "$LIB/$pr/Photos 2024/Trip/big.bin"
  head -c 2000 /dev/urandom > "$LIB/$pr/Saves/CUSA00001.zip"
  head -c 777 /dev/urandom > "$LIB/$pr/Saves/CUSA00002.zip"
  head -c 100 /dev/urandom > "$LIB/$pr/badhash.bin"
  echo doc > "$LIB/$pr/notes.gdoc"
done
MOCK_LIB="$LIB" MOCK_PAGE=3 python3 tests/mock_cloud.py $PORT /tmp/uplink-mock-out & MOCK=$!
trap 'kill $MOCK 2>/dev/null || true' EXIT
sleep 1
"$W/cloud_test" "$CA" $PORT "$W"
"$W/cloud_test" "$CA" $PORT "$W" resume
echo "--- Receive: browse and download everything"
"$W/cloud_test" "$CA" $PORT "$W" recv
touch "$LIB/dropbox/.noscope"
"$W/cloud_test" "$CA" $PORT "$W" noscope
rm -f "$LIB/dropbox/.noscope"
rbad=0
for pr in gdrive onedrive dropbox; do
  # Google Docs are skipped, the file with the wrong checksum must not arrive
  if diff -r -x '*.gdoc' -x badhash.bin "$LIB/$pr" "$W/recv/$pr" >/dev/null; then echo "received $pr tree is identical"; else echo "DIFFERENT received tree for $pr"; diff -r -x '*.gdoc' -x badhash.bin "$LIB/$pr" "$W/recv/$pr" | head; rbad=1; fi
done
[ $rbad = 0 ] || exit 1
echo "--- Dropbox without the write permission"
touch "$LIB/dropbox/.nowrite"
timeout 60 "$W/cloud_test" "$CA" $PORT "$W" nowrite > "$W/nowrite.log" || { grep -E "FAIL|dropbox:" "$W/nowrite.log" || true; echo "nowrite failed or hung"; exit 1; }
grep -E "dropbox:|NOWRITE" "$W/nowrite.log"
rm -f "$LIB/dropbox/.nowrite"
echo "--- the Drive folder is in the trash"
touch "$LIB/gdrive/.trashed"
"$W/cloud_test" "$CA" $PORT "$W" trashed
[ -f /tmp/uplink-mock-out/drive/after-trash.bin ] && echo "the upload landed outside the trash" || { echo "the upload went into the Drive trash"; exit 1; }
rm -f "$LIB/gdrive/.trashed"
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
