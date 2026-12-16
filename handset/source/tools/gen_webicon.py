#!/usr/bin/env python3
"""Draws the app's icons: the masthead on newsprint. Writes the phone page's home-screen icon (192 x 192) and the PS4 tile (512 x 512).
Usage: gen_webicon.py LeagueGothic.ttf paper.png out-192.png out-icon0-512.png"""
import sys
from PIL import Image, ImageDraw, ImageFont
font_path, paper_path, out_web, out_tile = sys.argv[1:5]
paper = Image.open(paper_path).convert('RGBA')
ink, red, news = (27, 26, 23), (197, 54, 30), (238, 234, 221)

def draw(size, grain):
    S = 4                      # draw at 4x, then shrink
    N = size * S
    img = Image.new('RGB', (N, N), news)
    d = ImageDraw.Draw(img)
    k = size / 192.0
    sz = 10                    # fit the word to the width
    while d.textlength('HANDSET', font=ImageFont.truetype(font_path, sz)) < N * 0.80: sz += 2
    f = ImageFont.truetype(font_path, sz)
    bb = d.textbbox((0, 0), 'HANDSET', font=f)
    tw, th = bb[2] - bb[0], bb[3] - bb[1]
    x, y = (N - tw) // 2 - bb[0], (N - th) // 2 - bb[1] - int(4 * S * k)
    d.text((x, y), 'HANDSET', font=f, fill=ink)
    u = S * k                  # one point of the 192 px design
    top, bot, m = y + bb[1] - int(15 * u), y + bb[3] + int(12 * u), (N - tw) // 2
    for yy, thick in ((top, 4), (top + int(8 * u), 1), (bot, 1), (bot + int(4 * u), 4)):
        d.rectangle([m, yy, N - m, yy + int(thick * u)], fill=ink)
    q = int(12 * S * k)
    d.rectangle([N - m - q, bot + int(18 * S * k), N - m, bot + int(18 * S * k) + q], fill=red)
    img = img.resize((size, size), Image.LANCZOS)
    if grain:                  # the paper's grain over the whole tile
        big = Image.new('RGBA', (size, size))
        for ty in range(0, size, paper.height):
            for tx in range(0, size, paper.width): big.paste(paper, (tx, ty))
        img = Image.alpha_composite(img.convert('RGBA'), big).convert('RGB')
    return img

draw(192, False).save(out_web, optimize=True)
draw(512, True).save(out_tile, optimize=True)
