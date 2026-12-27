#!/bin/sh
# Builds a made-up console and runs bin/app_test (queueing, results, the pages' input) against it.
set -e
cd "$(dirname "$0")/.."
ROOT=$(mktemp -d /tmp/loupe-app-XXXXXX)
trap 'rm -rf "$ROOT"' EXIT
python3 tools/make_fake_console.py "$ROOT" > /dev/null
LOUPE_ROOT="$ROOT" LOUPE_ASSETS="$PWD/assets" LOUPE_NOW=1797600000 LOUPE_FW=0x09000000 bin/app_test
