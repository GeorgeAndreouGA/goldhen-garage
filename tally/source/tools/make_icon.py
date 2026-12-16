#!/usr/bin/env python3
"""Draws sce_sys/icon0.png (512x512) in the app's own print look: paper, two inks that did not line up, felt-pen tally marks, tape."""
import math, random, sys
import numpy as np
from PIL import Image, ImageDraw, ImageFont, ImageFilter

S = 512
rnd = random.Random(7)
PINK, BLUE, YELLOW, BLACK = (255, 77, 166), (31, 111, 196), (255, 226, 59), (38, 33, 31)
PAPER = np.array([239, 232, 214], dtype=np.float32)

def paper():
    a = np.ones((S, S, 3), dtype=np.float32) * PAPER
    n = np.random.RandomState(3).normal(0, 3.2, (S, S, 1)).astype(np.float32)
    a += n
    yy, xx = np.mgrid[0:S, 0:S]
    v = ((xx - S / 2) ** 2 + (yy - S / 2) ** 2) / (S * S / 2)
    a *= (1 - 0.07 * v)[..., None]
    return a

def ink(mask, rgb, grain=0.16, seed=0):
    """multiply an ink through a coverage mask (0..1 array), with uneven coverage"""
    rs = np.random.RandomState(seed)
    g = 1 - grain * rs.rand(S, S)
    m = np.clip(mask * g, 0, 1)[..., None]
    c = np.array(rgb, dtype=np.float32) / 255.0
    return 1 - m + m * c

def text_mask(txt, font, xy):
    im = Image.new("L", (S, S), 0)
    ImageDraw.Draw(im).text(xy, txt, font=font, fill=255)
    return np.asarray(im, dtype=np.float32) / 255.0

def stroke_mask(pts, w):
    im = Image.new("L", (S * 2, S * 2), 0)
    d = ImageDraw.Draw(im)
    pts2 = [(x * 2, y * 2) for x, y in pts]
    d.line(pts2, fill=255, width=int(w * 2), joint="curve")
    for x, y in pts2:
        d.ellipse([x - w, y - w, x + w, y + w], fill=255)
    im = im.filter(ImageFilter.GaussianBlur(0.8)).resize((S, S), Image.LANCZOS)
    return np.asarray(im, dtype=np.float32) / 255.0

def wobble(x0, y0, x1, y1, n=9, j=2.2):
    pts = []
    for i in range(n + 1):
        t = i / n
        pts.append((x0 + (x1 - x0) * t + rnd.uniform(-j, j), y0 + (y1 - y0) * t + rnd.uniform(-j, j)))
    return pts

fonts = "assets/fonts/"
anton = ImageFont.truetype(fonts + "Anton-Regular.ttf", 190)
img = paper()

# the name, printed twice
txt = "TALLY"
bbox = anton.getbbox(txt)
tw, th = bbox[2] - bbox[0], bbox[3] - bbox[1]
x = (S - tw) // 2 - bbox[0]
y = 70 - bbox[1]
img *= ink(text_mask(txt, anton, (x + 7, y + 6)), BLUE, seed=1)
img *= ink(text_mask(txt, anton, (x, y)), PINK, seed=2)

# a gate of five: four uprights and the slash, in felt pen
gx0, gy0, gh = 118, 300, 150
mask = np.zeros((S, S), dtype=np.float32)
for i in range(4):
    x0 = gx0 + i * 52 + rnd.uniform(-2, 2)
    mask = np.maximum(mask, stroke_mask(wobble(x0, gy0 + rnd.uniform(-4, 4), x0 + rnd.uniform(-5, 5), gy0 + gh, 8), 8.5))
mask = np.maximum(mask, stroke_mask(wobble(gx0 - 26, gy0 + gh * 0.78, gx0 + 4 * 52 - 20, gy0 + gh * 0.18, 10, 2.5), 8.5))
img *= ink(mask, BLACK, grain=0.10, seed=4)

# a yellow highlighter swipe under the gate
hl = np.zeros((S, S), dtype=np.float32)
hl = np.maximum(hl, stroke_mask(wobble(96, 470, 420, 466, 8, 1.2), 15))
img *= ink(hl, YELLOW, grain=0.12, seed=5) ** 1.0

# tape across the top-right corner
tape = Image.new("L", (S * 2, S * 2), 0)
td = ImageDraw.Draw(tape)
cx, cy, w, h, ang = 450 * 2, 54 * 2, 190 * 2, 46 * 2, 40
pts = []
for dx, dy in [(-w / 2, -h / 2), (w / 2, -h / 2), (w / 2, h / 2), (-w / 2, h / 2)]:
    a = math.radians(ang)
    pts.append((cx + dx * math.cos(a) - dy * math.sin(a), cy + dx * math.sin(a) + dy * math.cos(a)))
td.polygon(pts, fill=205)
tape = np.asarray(tape.resize((S, S), Image.LANCZOS), dtype=np.float32) / 255.0
img *= ink(tape * 0.8, YELLOW, grain=0.05, seed=6)

# a registration mark, bottom-left
reg = Image.new("L", (S * 2, S * 2), 0)
rd = ImageDraw.Draw(reg)
rx, ry, rr = 44 * 2, 468 * 2, 13 * 2
rd.ellipse([rx - rr, ry - rr, rx + rr, ry + rr], outline=255, width=3)
rd.line([rx - rr * 1.6, ry, rx + rr * 1.6, ry], fill=255, width=3)
rd.line([rx, ry - rr * 1.6, rx, ry + rr * 1.6], fill=255, width=3)
reg = np.asarray(reg.resize((S, S), Image.LANCZOS), dtype=np.float32) / 255.0
img *= ink(reg, BLACK, grain=0.05, seed=8)

out = Image.fromarray(np.clip(img, 0, 255).astype(np.uint8), "RGB")
out.save(sys.argv[1] if len(sys.argv) > 1 else "sce_sys/icon0.png")
print("icon written")
