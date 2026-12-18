#!/usr/bin/env python3
"""Draws sce_sys/icon0.png (512x512): a perforated stamp with a gold cup, lying on oxblood bookcloth.

    python3 tools/make_icon.py            (needs Pillow; run from trophybook/source)
"""
import math
import os
import random
import sys

from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
FONTS = os.path.join(HERE, "..", "assets", "fonts")
OUT = os.path.join(HERE, "..", "sce_sys", "icon0.png")
S = 4                      # supersampling
N = 512 * S

COVER = (107, 30, 41)
COVER_DK = (74, 18, 25)
GOLD = (217, 179, 92)
GOLD_HI = (246, 227, 164)
GOLD_DK = (139, 106, 39)
PAPER = (240, 233, 214)
INK = (39, 50, 78)


def cloth():
    """Oxblood bookcloth: a fine weave, a vignette, a little mottling."""
    rnd = random.Random(7)
    img = Image.new("RGB", (N, N), COVER)
    px = img.load()
    for y in range(N):
        for x in range(N):
            wv = 0.5 + 0.5 * math.sin(x / S * 2.1) * math.sin(y / S * 2.1)
            d = math.hypot(x - N / 2, y - N / 2) / (N * 0.72)
            v = 1.0 - 0.34 * d * d + (wv - 0.5) * 0.06 + (rnd.random() - 0.5) * 0.035
            px[x, y] = tuple(max(0, min(255, int(c * v))) for c in COVER)
    return img


def gold_gradient(w, h, top=GOLD_HI, mid=GOLD, bot=GOLD_DK):
    g = Image.new("RGB", (w, h))
    d = ImageDraw.Draw(g)
    for y in range(h):
        t = y / max(1, h - 1)
        if t < 0.45:
            a, b, u = top, mid, t / 0.45
        else:
            a, b, u = mid, bot, (t - 0.45) / 0.55
        d.line([(0, y), (w, y)], fill=tuple(int(a[i] + (b[i] - a[i]) * u) for i in range(3)))
    return g


def stamp_mask(w, h, r_perf, pitch):
    m = Image.new("L", (w, h), 0)
    d = ImageDraw.Draw(m)
    d.rectangle([0, 0, w - 1, h - 1], fill=255)
    nx = max(1, round(w / pitch))
    ny = max(1, round(h / pitch))
    for i in range(nx + 1):
        cx = i * w / nx
        for cy in (0, h):
            d.ellipse([cx - r_perf, cy - r_perf, cx + r_perf, cy + r_perf], fill=0)
    for j in range(ny + 1):
        cy = j * h / ny
        for cx in (0, w):
            d.ellipse([cx - r_perf, cy - r_perf, cx + r_perf, cy + r_perf], fill=0)
    return m


def main():
    img = cloth()
    d = ImageDraw.Draw(img, "RGBA")
    # gilt border lines
    for inset, wd, a in ((26, 6, 235), (44, 3, 190)):
        d.rounded_rectangle([inset * S, inset * S, N - inset * S, N - inset * S], radius=10 * S, outline=GOLD + (a,), width=wd * S // 2)
    # stitched corners
    for cx, cy, sx, sy in ((0, 0, 1, 1), (N, 0, -1, 1), (0, N, 1, -1), (N, N, -1, -1)):
        pts = [(cx, cy + sy * 118 * S), (cx, cy), (cx + sx * 118 * S, cy)]
        d.polygon(pts, fill=COVER_DK + (235,))

    # the stamp, drawn flat then turned a few degrees
    sw, sh = 300 * S, 350 * S
    paper = Image.new("RGB", (sw, sh), PAPER)
    pd = ImageDraw.Draw(paper)
    ix, iy = 30 * S, 30 * S
    iw, ih = sw - 2 * ix, sh - 2 * iy - 22 * S
    pic = gold_gradient(iw, ih)
    # soft glints in the gold
    glint = Image.new("RGBA", (iw, ih), (0, 0, 0, 0))
    gd = ImageDraw.Draw(glint)
    for k, a in ((0.22, 70), (0.30, 40)):
        gd.polygon([(iw * k, 0), (iw * (k + 0.12), 0), (iw * (k - 0.16), ih), (iw * (k - 0.28), ih)], fill=(255, 255, 255, a))
    pic = Image.alpha_composite(pic.convert("RGBA"), glint).convert("RGB")
    pd2 = ImageDraw.Draw(pic)
    cx, cy = iw / 2, ih * 0.47
    u = iw / 240.0
    cup = [(-62, -62), (62, -62), (52, 0), (26, 36), (10, 44), (-10, 44), (-26, 36), (-52, 0)]
    pd2.polygon([(cx + x * u, cy + y * u) for x, y in cup], fill=COVER_DK)
    for sgn in (-1, 1):
        pd2.arc([cx + (sgn * 72 - 24) * u, cy + (-40 - 24) * u, cx + (sgn * 72 + 24) * u, cy + (-40 + 24) * u], 0, 360, fill=COVER_DK, width=int(9 * u))
    pd2.rectangle([cx - 9 * u, cy + 42 * u, cx + 9 * u, cy + 76 * u], fill=COVER_DK)
    pd2.rounded_rectangle([cx - 48 * u, cy + 74 * u, cx + 48 * u, cy + 92 * u], radius=int(5 * u), fill=COVER_DK)
    pd2.rounded_rectangle([cx - 62 * u, cy + 90 * u, cx + 62 * u, cy + 106 * u], radius=int(5 * u), fill=(60, 14, 20))
    star = []
    for i in range(10):
        a = -math.pi / 2 + i * math.pi / 5
        r = (13 if i % 2 else 31) * u
        star.append((cx + math.cos(a) * r, cy - 18 * u + math.sin(a) * r))
    pd2.polygon(star, fill=GOLD)
    pd2.line([(cx - 40 * u, cy - 46 * u), (cx - 30 * u, cy - 8 * u)], fill=GOLD_HI, width=int(6 * u))
    paper.paste(pic, (ix, iy))
    # a thin printed frame and the legend under the picture
    pd.rectangle([ix - 3 * S, iy - 3 * S, ix + iw + 3 * S - 1, iy + ih + 3 * S - 1], outline=COVER_DK, width=2 * S)
    try:
        f = ImageFont.truetype(os.path.join(FONTS, "OldStandard-Bold.ttf"), 22 * S)
        txt = "TROPHY BOOK"
        tw = pd.textlength(txt, font=f)
        pd.text(((sw - tw) / 2, iy + ih + 10 * S), txt, font=f, fill=COVER_DK)
    except OSError:
        pass
    mask = stamp_mask(sw, sh, 8.5 * S, 30 * S)
    stamp = paper.convert("RGBA")
    stamp.putalpha(mask)

    # a cancellation: ring with wavy lines, partly over the picture
    mark = Image.new("RGBA", (sw, sh), (0, 0, 0, 0))
    md = ImageDraw.Draw(mark)
    mx, my, mr = sw * 0.70, sh * 0.78, 62 * S
    md.ellipse([mx - mr, my - mr, mx + mr, my + mr], outline=INK + (205,), width=int(4.5 * S))
    md.ellipse([mx - mr + 9 * S, my - mr + 9 * S, mx + mr - 9 * S, my + mr - 9 * S], outline=INK + (170,), width=int(2.2 * S))
    try:
        f2 = ImageFont.truetype(os.path.join(FONTS, "CourierPrime-Bold.ttf"), 17 * S)
        for t, dy in (("18 DEC", -11), ("2026", 11)):
            tw = md.textlength(t, font=f2)
            md.text((mx - tw / 2, my + dy * S - 9 * S), t, font=f2, fill=INK + (215,))
    except OSError:
        pass
    for k in range(5):
        yy = my - 44 * S + k * 22 * S
        pts = [(mx + mr - 6 * S + i * 3 * S, yy + math.sin(i * 0.9) * 6 * S) for i in range(30)]
        md.line(pts, fill=INK + (190,), width=int(3.6 * S))
    stamp = Image.alpha_composite(stamp, mark)
    stamp.putalpha(ImageChops.multiply(stamp.getchannel("A"), mask))

    # shadow and placement
    stamp = stamp.rotate(-4.5, resample=Image.BICUBIC, expand=True)
    sh_img = Image.new("RGBA", img.size, (0, 0, 0, 0))
    sh_a = stamp.getchannel("A").point(lambda v: int(v * 0.55))
    sh_layer = Image.new("RGBA", stamp.size, (0, 0, 0, 255))
    sh_layer.putalpha(sh_a)
    px0 = (N - stamp.width) // 2
    py0 = (N - stamp.height) // 2 - 6 * S
    sh_img.paste(sh_layer, (px0 + 7 * S, py0 + 12 * S), sh_layer)
    sh_img = sh_img.filter(ImageFilter.GaussianBlur(9 * S))
    out = Image.alpha_composite(img.convert("RGBA"), sh_img)
    out.alpha_composite(stamp, (px0, py0))
    out = out.resize((512, 512), Image.LANCZOS).convert("RGB")
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    out.save(OUT, optimize=True)
    print("wrote", os.path.relpath(OUT))


if __name__ == "__main__":
    sys.exit(main())
