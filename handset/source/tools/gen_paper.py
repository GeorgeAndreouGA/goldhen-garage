#!/usr/bin/env python3
"""Makes assets/misc/paper.png: a 128 x 128 tile of faint grain and fibres (semi-transparent), laid over the page's newsprint colour.
Usage: gen_paper.py out.png"""
import random, sys
from PIL import Image
random.seed(1215)
N = 128
im = Image.new('RGBA', (N, N), (0, 0, 0, 0))
px = im.load()
for y in range(N):
    for x in range(N):
        r = random.random()
        if r < 0.30: px[x, y] = (30, 25, 15, random.choice([5, 8, 11]))        # faint dark grain
        elif r < 0.48: px[x, y] = (255, 252, 240, random.choice([10, 16]))     # faint light grain
for _ in range(26):                                                              # a few short fibres
    x, y, L = random.randrange(N), random.randrange(N), random.randrange(4, 12)
    dx, dy, a = random.choice([-1, 0, 1, 1]), random.choice([0, 1, 1, -1]), random.choice([9, 13])
    for i in range(L): px[(x + dx * i) % N, (y + dy * i) % N] = (60, 50, 30, a)
im.save(sys.argv[1], optimize=True)
