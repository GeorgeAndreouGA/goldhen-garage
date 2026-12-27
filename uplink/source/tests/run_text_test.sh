#!/bin/bash
# Builds and runs the lettering test against the fonts in the package. Needs clang++.
#   tests/run_text_test.sh
set -euo pipefail
cd "$(dirname "$0")/.."
W=/tmp/uplink-texttest; rm -rf "$W"; mkdir -p "$W"
clang++ -O1 -g -std=c++17 -Wall -Wno-unused-function -Isrc -o "$W/text_test" src/common.cpp src/ui.cpp tests/text_test.cpp
"$W/text_test" assets/fonts "$W"
