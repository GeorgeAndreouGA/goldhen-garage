#!/usr/bin/env python3
"""Draws the phone page's home-screen icon (assets/misc/icon.png): the masthead on newsprint.
Usage: gen_webicon.py LeagueGothic.ttf out.png"""
import sys
from PIL import Image, ImageDraw, ImageFont
font_path, out = sys.argv[1], sys.argv[2]
S = 4                      # draw at 4x, then shrink
N = 192 * S
img = Image.new('RGB', (N, N), (238, 234, 221))
d = ImageDraw.Draw(img)
ink, red = (27, 26, 23), (197, 54, 30)
# fit the word to the width
size = 10
while True:
    f = ImageFont.truetype(font_path, size)
    w = d.textlength('HANDSET', font=f)
    if w > N * 0.80: break
    size += 2
f = ImageFont.truetype(font_path, size)
bb = d.textbbox((0, 0), 'HANDSET', font=f)
tw, th = bb[2] - bb[0], bb[3] - bb[1]
x, y = (N - tw) // 2 - bb[0], (N - th) // 2 - bb[1] - 4 * S
d.text((x, y), 'HANDSET', font=f, fill=ink)
top = y + bb[1] - 15 * S
bot = y + bb[3] + 12 * S
m = (N - tw) // 2
for yy, thick in ((top, 4 * S), (top + 8 * S, 1 * S), (bot, 1 * S), (bot + 4 * S, 4 * S)):
    d.rectangle([m, yy, N - m, yy + thick], fill=ink)
# a red square, the way the contents list marks a section
q = 12 * S
d.rectangle([N - m - q, bot + 18 * S, N - m, bot + 18 * S + q], fill=red)
img.resize((192, 192), Image.LANCZOS).save(out, optimize=True)
