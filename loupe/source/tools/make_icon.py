#!/usr/bin/env python3
"""Paints Loupe's icon (512x512): a strip of film on a light table with a brass magnifier over one frame.
usage: make_icon.py out.png"""
import math
import sys
from PIL import Image, ImageDraw, ImageFilter

S = 4                      # supersampling
N = 512 * S


def px(v):
    return int(v * S)


def lerp(a, b, t):
    return tuple(int(a[i] + (b[i] - a[i]) * t) for i in range(3))


img = Image.new("RGB", (N, N), (11, 13, 15))
d = ImageDraw.Draw(img)

# the glass of the light table, brightest in the middle
glass = Image.new("RGB", (N, N), (11, 13, 15))
gd = ImageDraw.Draw(glass)
for i in range(60):
    t = i / 59
    r = px(300 - 250 * t)
    c = lerp((120, 140, 148), (226, 236, 238), t)
    gd.rounded_rectangle([px(256) - r, px(256) - r, px(256) + r, px(256) + r], radius=px(70 - 40 * t), fill=c)
mask = Image.new("L", (N, N), 0)
ImageDraw.Draw(mask).rounded_rectangle([px(18), px(18), px(494), px(494)], radius=px(64), fill=255)
img.paste(glass, (0, 0), mask)
d = ImageDraw.Draw(img)
d.rounded_rectangle([px(18), px(18), px(494), px(494)], radius=px(64), outline=(52, 58, 62), width=px(6))

# a strip of film running across, a little askew
strip = Image.new("RGBA", (N, N), (0, 0, 0, 0))
sd = ImageDraw.Draw(strip)
sd.rectangle([px(-40), px(150), px(552), px(362)], fill=(12, 9, 8, 255))
frames = [((226, 150, 66), (120, 60, 30)), ((92, 152, 190), (230, 190, 80)), ((196, 82, 110), (250, 214, 120)), ((86, 170, 120), (240, 230, 150))]
for i, (a, b) in enumerate(frames):
    x0 = -24 + i * 160
    for yy in range(px(168), px(344)):
        t = (yy - px(168)) / (px(344) - px(168) - 1)
        sd.line([(px(x0), yy), (px(x0 + 144), yy)], fill=lerp(a, b, t) + (255,))
    sd.ellipse([px(x0 + 70), px(190), px(x0 + 112), px(232)], fill=(250, 235, 190, 255))
# amber edge print
for i in range(14):
    sd.rectangle([px(8 + i * 42), px(156), px(8 + i * 42 + 22), px(162)], fill=(232, 161, 51, 255))
    sd.rectangle([px(8 + i * 42), px(350), px(8 + i * 42 + 22), px(356)], fill=(232, 161, 51, 255))
strip = strip.rotate(-9, resample=Image.BICUBIC, center=(N // 2, N // 2))
shadow = strip.filter(ImageFilter.GaussianBlur(px(10)))
sh = Image.new("RGBA", (N, N), (0, 0, 0, 0))
sh.paste((0, 0, 0, 120), (px(6), px(10)), shadow.split()[3])
img.paste(sh, (0, 0), sh)
img.paste(strip, (0, 0), strip)

# the magnifier
cx, cy, r = 292, 262, 118
lens = Image.new("RGB", (N, N), (0, 0, 0))
# the same strip seen larger through the glass
big = strip.resize((int(N * 1.45), int(N * 1.45)), Image.BICUBIC)
off = (int((N - big.width) / 2 + (cx - 256) * S * -0.45), int((N - big.height) / 2 + (cy - 256) * S * -0.45))
under = Image.new("RGB", (N, N), (226, 236, 238))
under.paste(big, off, big)
lm = Image.new("L", (N, N), 0)
ImageDraw.Draw(lm).ellipse([px(cx - r), px(cy - r), px(cx + r), px(cy + r)], fill=255)
# handle
hd = ImageDraw.Draw(img)
ang = math.radians(48)
hx0, hy0 = cx + math.cos(ang) * (r + 18), cy + math.sin(ang) * (r + 18)
hx1, hy1 = cx + math.cos(ang) * (r + 150), cy + math.sin(ang) * (r + 150)
hd.line([px(hx0 + 8), px(hy0 + 10), px(hx1 + 8), px(hy1 + 10)], fill=(0, 0, 0), width=px(46))
hd.line([px(hx0), px(hy0), px(hx1), px(hy1)], fill=(58, 35, 21), width=px(42))
hd.line([px(hx0 - 6), px(hy0 - 6), px(hx1 - 6), px(hy1 - 6)], fill=(116, 76, 44), width=px(8))
hd.line([px(hx0), px(hy0), px(hx0 + math.cos(ang) * 34), px(hy0 + math.sin(ang) * 34)], fill=(176, 138, 60), width=px(50))
# rim
for k, (rad, col) in enumerate([(r + 24, (43, 33, 20)), (r + 14, (179, 140, 62)), (r + 4, (124, 94, 36))]):
    hd.ellipse([px(cx - rad), px(cy - rad), px(cx + rad), px(cy + rad)], fill=col)
hd.ellipse([px(cx - r - 1), px(cy - r - 1), px(cx + r + 1), px(cy + r + 1)], fill=(16, 13, 9))
img.paste(under, (0, 0), lm)
d = ImageDraw.Draw(img)
# a chalk tick on the glass, the sign that it is sound
tick = [(cx - 56, cy + 6), (cx - 22, cy + 44), (cx + 62, cy - 52)]
d.line([(px(x + 3), px(y + 4)) for x, y in tick], fill=(0, 0, 0), width=px(20), joint="curve")
d.line([(px(x), px(y)) for x, y in tick], fill=(245, 242, 233), width=px(13), joint="curve")
# glare
d.arc([px(cx - r + 26), px(cy - r + 26), px(cx + r - 26), px(cy + r - 26)], 200, 250, fill=(255, 255, 255), width=px(10))

img = img.resize((512, 512), Image.LANCZOS)
img.save(sys.argv[1] if len(sys.argv) > 1 else "icon0.png")
