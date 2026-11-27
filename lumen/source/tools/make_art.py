import math, sys
import numpy as np
from PIL import Image, ImageDraw, ImageFont, ImageFilter
FONT = sys.argv[1]; OUT = sys.argv[2]
def lerp(a, b, t): return a + (b - a) * t
def hexc(h): return np.array([(h >> 16) & 255, (h >> 8) & 255, h & 255], np.float32)
VIOLET, CYAN, DEEP = hexc(0x8B5CF6), hexc(0x22D3EE), hexc(0x5B21B6)
def background(w, h):
    y, x = np.mgrid[0:h, 0:w].astype(np.float32)
    t = y / (h - 1)
    base = lerp(hexc(0x0E0A1F), hexc(0x05040C), t[..., None])
    ax, ay = (x - w * .16) / (w * .62), (y + h * .18) / (h * .95)
    g1 = np.clip(1 - (ax * ax + ay * ay), 0, None) ** 2
    bx, by = (x - w * .98) / (w * .55), (y - h * 1.08) / (h * .85)
    g2 = np.clip(1 - (bx * bx + by * by), 0, None) ** 2
    img = base + g1[..., None] * np.array([52, 18, 96]) + g2[..., None] * np.array([2, 46, 58])
    return img
def orb(img, cx, cy, r, spin=0.6):
    h, w, _ = img.shape
    y, x = np.mgrid[0:h, 0:w].astype(np.float32)
    dx, dy = (x + .5 - cx) / r, (y + .5 - cy) / r
    d = np.sqrt(dx * dx + dy * dy)
    for rr, col, a in ((1.75, VIOLET, .06), (1.38, CYAN, .07), (1.16, VIOLET, .13)):
        glow = np.clip(1 - np.abs(d / rr) ** 2, 0, 1)
        img = img + (col - img) * (glow[..., None] * a)
    u = .5 + .5 * (dx * math.cos(spin) + dy * math.sin(spin))
    c = np.where(u[..., None] < .5, lerp(DEEP, VIOLET, np.clip(u * 2, 0, 1)[..., None]), lerp(VIOLET, CYAN, np.clip((u - .5) * 2, 0, 1)[..., None]))
    hl = np.clip(1 - ((dx + .38) ** 2 + (dy + .42) ** 2) * 3.2, 0, 1)
    c = c + (255 - c) * (hl * .55)[..., None]
    rim = np.clip((d * d - .72) * 2.2, 0, 1)
    c = c + (hexc(0xC4B5FD) - c) * (rim * .6)[..., None]
    cov = np.clip(.5 - (d - 1) * r, 0, 1)[..., None]
    return img + (c - img) * cov
def save(img, path):
    Image.fromarray(np.clip(img, 0, 255).astype(np.uint8)).save(path)
# icon0: 512 x 512
icon = background(512, 512)
icon = orb(icon, 256, 214, 118)
im = Image.fromarray(np.clip(icon, 0, 255).astype(np.uint8))
dr = ImageDraw.Draw(im)
f = ImageFont.truetype(FONT, 92)
tw = dr.textlength("Lumen", font=f)
dr.text((256 - tw / 2 - 8, 368), "Lumen", font=f, fill=(255, 255, 255))
dr.ellipse((256 + tw / 2 - 2, 438, 256 + tw / 2 + 14, 454), fill=(34, 211, 238))
im.save(OUT + "/icon0.png")
# pic1: 1920 x 1080 (shown while the app starts)
pic = background(1920, 1080)
pic = orb(pic, 960, 420, 150)
im = Image.fromarray(np.clip(pic, 0, 255).astype(np.uint8))
dr = ImageDraw.Draw(im)
f = ImageFont.truetype(FONT, 120)
tw = dr.textlength("Lumen", font=f)
dr.text((960 - tw / 2, 640), "Lumen", font=f, fill=(255, 255, 255))
dr.ellipse((960 + tw / 2 + 10, 740, 960 + tw / 2 + 32, 762), fill=(34, 211, 238))
f2 = ImageFont.truetype(FONT, 40)
t = "Offline AI on your PS4"
dr.text((960 - dr.textlength(t, font=f2) / 2, 820), t, font=f2, fill=(171, 166, 201))
im.save(OUT + "/pic1.png")
print("ok")
