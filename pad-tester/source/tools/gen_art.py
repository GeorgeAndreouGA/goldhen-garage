#!/usr/bin/env python3
"""Draws the launch background (sce_sys/pic0.png, pic1.png). Original artwork."""
import math, random
from PIL import Image, ImageDraw, ImageFilter, ImageFont
W, H = 1920, 1080
random.seed(7)
bg = Image.new("RGB", (W, H))
px = bg.load()
for y in range(H):
    for x in range(0, W):
        t = y / H; r = math.hypot(x - W * 0.62, y - H * 0.45) / W
        g = max(0.0, 1 - r * 1.6)
        px[x, y] = (int(10 + 14 * g + 6 * t), int(12 + 30 * g + 4 * t), int(22 + 60 * g))
d = ImageDraw.Draw(bg)
# perspective floor grid
hor = 700
for i in range(-14, 15):
    d.line([(W * 0.62 + i * 40, hor), (W * 0.62 + i * 260, H)], fill=(30, 60, 100), width=1)
for k in range(2, 14):
    y = hor + (H - hor) * (k / 13) ** 2
    d.line([(0, y), (W, y)], fill=(30, 60, 100), width=1)
# stars
for _ in range(260):
    x, y = random.randrange(W), random.randrange(hor)
    b = random.randint(60, 180)
    d.point((x, y), fill=(b, b, min(255, b + 40)))

def controller(draw, cx, cy, s, col, w):
    # stylised pad outline: body + grips
    draw.rounded_rectangle((cx - 330 * s, cy - 120 * s, cx + 330 * s, cy + 90 * s), radius=int(90 * s), outline=col, width=w)
    for sx in (-1, 1):
        draw.ellipse((cx + sx * 110 * s - 52 * s, cy + 20 * s, cx + sx * 110 * s + 52 * s, cy + 124 * s), outline=col, width=w)
    draw.rounded_rectangle((cx - 130 * s, cy - 105 * s, cx + 130 * s, cy - 15 * s), radius=int(16 * s), outline=col, width=w)
    # d-pad
    for dx, dy in ((0, -1), (0, 1), (-1, 0), (1, 0)):
        x0, y0 = cx - 250 * s + dx * 34 * s, cy - 45 * s + dy * 34 * s
        draw.rectangle((x0 - 16 * s, y0 - 16 * s, x0 + 16 * s, y0 + 16 * s), outline=col, width=w)
    # face buttons
    for dx, dy in ((0, -1), (0, 1), (-1, 0), (1, 0)):
        x0, y0 = cx + 250 * s + dx * 40 * s, cy - 45 * s + dy * 40 * s
        draw.ellipse((x0 - 20 * s, y0 - 20 * s, x0 + 20 * s, y0 + 20 * s), outline=col, width=w)

glow = Image.new("RGB", (W, H)); gd = ImageDraw.Draw(glow)
cx, cy = int(W * 0.62), 400
controller(gd, cx, cy, 1.25, (40, 140, 255), 10)
glow = glow.filter(ImageFilter.GaussianBlur(18))
bg = Image.composite(bg, bg, Image.new("L", (W, H), 255))
from PIL import ImageChops
bg = ImageChops.add(bg, glow)
d = ImageDraw.Draw(bg)
controller(d, cx, cy, 1.25, (150, 210, 255), 4)
# live stick readouts as accents
for sx, col in ((-1, (80, 210, 120)), (1, (80, 210, 120))):
    x0, y0 = cx + sx * 137, cy + 90
    d.ellipse((x0 - 14, y0 - 14, x0 + 14, y0 + 14), fill=col)
# measurement arcs around the left stick
d.arc((cx - 137 - 110, cy + 90 - 110, cx - 137 + 110, cy + 90 + 110), 200, 340, fill=(80, 210, 120), width=3)
d.arc((cx + 137 - 110, cy + 90 - 110, cx + 137 + 110, cy + 90 + 110), 200, 340, fill=(250, 190, 60), width=3)
# title
fb = ImageFont.truetype("/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf", 120)
fm = ImageFont.truetype("/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf", 34)
tg = Image.new("RGB", (W, H)); td = ImageDraw.Draw(tg)
td.text((110, 780), "PAD TESTER", font=fb, fill=(40, 140, 255))
bg = ImageChops.add(bg, tg.filter(ImageFilter.GaussianBlur(14)))
d = ImageDraw.Draw(bg)
d.text((110, 780), "PAD TESTER", font=fb, fill=(235, 242, 255))
d.text((116, 925), "sticks · triggers · buttons · touchpad · motion · rumble", font=fm, fill=(140, 170, 210))
bg.save("sce_sys/pic1.png", optimize=True)
bg.save("sce_sys/pic0.png", optimize=True)
print("ok")
