#!/usr/bin/env python3
"""Cuts the phone page's fonts down to Latin and writes the woff2 files into assets/misc.
Usage: subset_fonts.py LeagueGothic[wdth].ttf Newsreader[opsz,wght].ttf Newsreader-Italic[opsz,wght].ttf out-dir
(Both families are on github.com/google/fonts under ofl/, SIL Open Font License. Newsreader is pinned to its 16 pt optical size
and weights 400 to 700.) Needs fontTools and brotli."""
import os, sys
from fontTools.ttLib import TTFont
from fontTools.varLib import instancer
from fontTools import subset

U = (list(range(0x20, 0x7F)) + list(range(0xA0, 0x180)) +
     [0x2013, 0x2014, 0x2018, 0x2019, 0x201A, 0x201C, 0x201D, 0x201E, 0x2022, 0x2026, 0x2032, 0x2033, 0x20AC, 0x2116, 0x00D7, 0x2212, 0x2009, 0x200A, 0x2002, 0x2003])

def cut(src, dst, limits=None):
    if limits:   # saved and reloaded in between: subsetting straight after instancing trips over .notdef
        f = instancer.instantiateVariableFont(TTFont(src), limits)
        f.save(dst + '.tmp.ttf'); src = dst + '.tmp.ttf'
    f = TTFont(src)
    opt = subset.Options(); opt.flavor = 'woff2'; opt.layout_features = ['*']; opt.notdef_outline = True; opt.name_IDs = [1, 2, 3, 4, 6]
    s = subset.Subsetter(opt); s.populate(unicodes=U); s.subset(f)
    f.flavor = 'woff2'; f.save(dst)
    if limits: os.remove(dst + '.tmp.ttf')

gothic, serif, italic, out = sys.argv[1:5]
cut(gothic, os.path.join(out, 'gothic.woff2'))
cut(serif, os.path.join(out, 'serif.woff2'), {'opsz': 16, 'wght': (400, 700)})
cut(italic, os.path.join(out, 'serif-italic.woff2'), {'opsz': 16, 'wght': (400, 700)})
