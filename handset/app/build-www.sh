#!/usr/bin/env bash
# Collects the pages the phone apps carry inside them into app/build/assets/www:
# the shelf (app/www) plus the files it shares with the live phone page (source/assets/misc).
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
out="${1:-$here/build/assets/www}"
mkdir -p "$out"
cp "$here"/www/* "$out"/
for f in style.css gothic.woff2 serif.woff2 serif-italic.woff2 paper.png halftone.js titles.js native.js; do
  cp "$here/../source/assets/misc/$f" "$out/$f"
done
echo "pages ready in $out"
