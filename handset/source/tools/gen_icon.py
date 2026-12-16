#!/usr/bin/env python3
"""Draws the app icon: block letters and a Fastext bar, like a teletext index page. Usage: gen_icon.py <out icon0.png> <out web icon.png>"""
import sys
from PIL import Image, ImageDraw
LOGO = {'H': ['101', '101', '111', '101', '101'], 'A': ['010', '101', '111', '101', '101'], 'N': ['101', '111', '111', '111', '101'],
        'D': ['110', '101', '101', '101', '110'], 'S': ['011', '100', '010', '001', '110'], 'E': ['111', '100', '110', '100', '111'],
        'T': ['111', '010', '010', '010', '010']}
COL = {'R': (238, 28, 36), 'G': (22, 214, 61), 'Y': (255, 232, 18), 'B': (31, 60, 240), 'M': (232, 28, 212), 'C': (18, 228, 228), 'W': (244, 244, 244)}
S = 512
im = Image.new('RGB', (S, S), (0, 0, 0)); d = ImageDraw.Draw(im)
def word(w, cols, x0, y0, px):
    x = x0
    for ch, c in zip(w, cols):
        for y, line in enumerate(LOGO[ch]):
            for xx, v in enumerate(line):
                if v == '1': d.rectangle((x + xx * px, y0 + y * px, x + (xx + 1) * px - 1, y0 + (y + 1) * px - 1), fill=COL[c])
        x += 4 * px
px = 30
word('HAND', 'RGYC', (S - (4 * 4 - 1) * px) // 2, 70, px)
word('SET', 'MGW', (S - (3 * 4 - 1) * px) // 2, 70 + 6 * px, px)
# page strip and Fastext bar
d.rectangle((0, 392, S, 432), fill=COL['B'])
for i, c in enumerate('RGYC'): d.rectangle((i * S // 4 + 4, 448, (i + 1) * S // 4 - 5, 504), fill=COL[c])
im.save(sys.argv[1]); im.resize((192, 192), Image.NEAREST).save(sys.argv[2])
