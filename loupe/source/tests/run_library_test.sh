#!/bin/sh
# Builds a made-up console (with damage), starts the stand-in Sony server and runs bin/library_test against both.
set -e
cd "$(dirname "$0")/.."
ROOT=$(mktemp -d /tmp/loupe-test-XXXXXX)
PORT=$((40000 + $$ % 20000))
python3 tools/make_fake_console.py "$ROOT" > /dev/null
python3 tests/mock_updates.py "$PORT" > "$ROOT/mock.log" 2>&1 &
MOCK=$!
trap 'kill $MOCK 2>/dev/null; rm -rf "$ROOT"' EXIT
sleep 1
LOUPE_ROOT="$ROOT" LOUPE_UPDATE_BASE="http://127.0.0.1:$PORT/plo/np" LOUPE_NOW=1797600000 LOUPE_FW=0x09000000 bin/library_test
