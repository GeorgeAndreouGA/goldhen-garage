#!/bin/bash
# Paints the cabinet fronts and the package icon: assets/tuner.jpg, assets/book.jpg, sce_sys/icon0.png.
# Needs clang++ and Python with Pillow. Run from the source/ folder:  tools/gen_art.sh
set -e
cd "$(dirname "$0")/.."
mkdir -p bin /tmp/longwave-art
clang++ -std=c++17 -O2 -Wno-unused-function -Wno-parentheses -Isrc -o bin/gen_art tools/gen_art.cpp src/art.cpp src/ui.cpp src/common.cpp src/platform.cpp -lpthread
./bin/gen_art assets/fonts /tmp/longwave-art
python3 - <<'PY'
from PIL import Image
d = '/tmp/longwave-art/'
for n in ('tuner', 'book'):
    Image.open(d + n + '.ppm').save('assets/' + n + '.jpg', quality=90, subsampling=0, optimize=True)
Image.open(d + 'icon.ppm').crop((0, 0, 512, 512)).save('sce_sys/icon0.png', optimize=True)
PY
ls -la assets/*.jpg sce_sys/icon0.png
