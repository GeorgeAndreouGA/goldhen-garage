# Generates sce_sys/icon0.png (512x512) and sce_sys/pic1.png (1920x1080).
import math, random, sys
from PIL import Image, ImageDraw, ImageFont
root = sys.argv[1] if len(sys.argv) > 1 else '.'
BG=(14,14,13); INK=(237,232,222); INK2=(161,156,146); INK3=(103,99,91); ACC=(255,107,44); RED=(232,71,58); LINE=(43,42,39)
mono = lambda w, s: ImageFont.truetype(f'{root}/assets/fonts/IBMPlexMono-{w}.ttf', s)

def ss(size, f):
    S = 4
    im = Image.new('RGB', (size[0]*S, size[1]*S), BG)
    f(ImageDraw.Draw(im), S)
    return im.resize(size, Image.LANCZOS)

def mark(d, S, cx, cy, R, w):
    ring = lambda r, col, t: d.ellipse([(cx-r)*S, (cy-r)*S, (cx+r)*S, (cy+r)*S], outline=col, width=int(t*S))
    ring(R, INK, w); ring(R*0.62, INK3, w*0.5)
    for k in range(1, 4): ring(R*(0.62 + k*0.09), LINE, w*0.35)
    dot = lambda x, y, r, col: d.ellipse([(x-r)*S, (y-r)*S, (x+r)*S, (y+r)*S], fill=col)
    dot(cx, cy, R*0.15, INK)
    px, py = cx + R*1.28, cy - R*0.95
    a = math.radians(38); hx, hy = cx + R*0.78*math.cos(a), cy + R*0.78*math.sin(a)
    d.line([px*S, py*S, hx*S, hy*S], fill=INK2, width=int(w*1.2*S))
    dot(px, py, R*0.16, INK2); dot(hx, hy, R*0.15, ACC)

def icon(d, S):
    mark(d, S, 236, 226, 150, 9)
    f = mono('SemiBold', 58*S)
    t = 'PLATTER'; x = 256*S; y = 430*S
    # letter-spaced word
    widths = [d.textlength(ch, font=f) for ch in t]; tr = 10*S
    tot = sum(widths) + tr*(len(t)-1); x0 = x - tot/2
    for ch, wd in zip(t, widths): d.text((x0, y), ch, font=f, fill=INK, anchor='ls'); x0 += wd + tr
ss((512, 512), icon).save(f'{root}/sce_sys/icon0.png')

def pic(d, S):
    random.seed(7)
    cols, rows, cell, pitch = 40, 30, 18, 24
    x0, y0 = 1920 - 96 - cols*pitch + (pitch-cell), 180
    for r in range(rows):
        for c in range(cols):
            i = r*cols + c
            x, y = x0 + c*pitch, y0 + r*pitch
            if i > 838:
                d.ellipse([(x+cell/2-1.5)*S, (y+cell/2-1.5)*S, (x+cell/2+1.5)*S, (y+cell/2+1.5)*S], fill=INK3); continue
            t = 1 - i/1200 + random.uniform(-.12, .12)
            col = tuple(int(53 + (154-53)*max(0, min(1, t))) for _ in range(3))
            if i in (253, 254, 255, 541, 542, 690): col = ACC
            if i == 838: col = ACC
            d.rectangle([x*S, y*S, (x+cell)*S, (y+cell)*S], fill=col)
    mark(d, S, 210, 520, 92, 6)
    f = mono('SemiBold', 54*S)
    x = 96*S
    for ch in 'PLATTER':
        d.text((x, 760*S), ch, font=f, fill=INK, anchor='ls'); x += d.textlength(ch, font=f) + 12*S
    d.text((96*S, 812*S), 'drive health for PS4', font=mono('Regular', 26*S), fill=INK2, anchor='ls')
ss((1920, 1080), pic).save(f'{root}/sce_sys/pic1.png')
