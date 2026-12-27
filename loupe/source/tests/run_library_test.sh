#!/bin/sh
# Builds a made-up console (with damage) and runs bin/library_test against it.
set -e
cd "$(dirname "$0")/.."
ROOT=$(mktemp -d /tmp/loupe-test-XXXXXX)
trap 'rm -rf "$ROOT"' EXIT
python3 tools/make_fake_console.py "$ROOT" > /dev/null
LOUPE_ROOT="$ROOT" LOUPE_NOW=1797600000 LOUPE_FW=0x09000000 bin/library_test
# an extended storage drive
python3 tools/make_fake_console.py "$ROOT" --ext > /dev/null
LOUPE_ROOT="$ROOT" LOUPE_NOW=1797600000 LOUPE_FW=0x09000000 bin/library_test ext
# the console's app.db keeps its game list in different ways: a table per user (the real one), one plain table, only tbl_appinfo, none
for LAYOUT in peruser plain appinfo empty; do
    python3 tools/make_fake_console.py "$ROOT" --db=$LAYOUT > /dev/null
    LOUPE_ROOT="$ROOT" LOUPE_NOW=1797600000 LOUPE_FW=0x09000000 bin/library_test layout $LAYOUT
done
