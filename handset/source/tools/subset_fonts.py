#!/usr/bin/env python3
"""Cuts the guide's fonts down to Latin.
  phone page: woff2 files into out-dir (assets/misc)
  TV screens: static TrueType files (stb_truetype can't read variable or woff2 fonts) into ttf-dir (assets/fonts)
Usage: subset_fonts.py LeagueGothic[wdth].ttf Newsreader[opsz,wght].ttf Newsreader-Italic[opsz,wght].ttf out-dir ttf-dir
(Both families are on github.com/google/fonts under ofl/, SIL Open Font License. On the phone Newsreader is pinned to its 16 pt optical
size and weights 400 to 700; on the TV it is cut into regular, bold and italic at 24 pt.) Needs fontTools and brotli."""
import os, sys
from fontTools.ttLib import TTFont
from fontTools.varLib import instancer
from fontTools import subset

U = (list(range(0x20, 0x7F)) + list(range(0xA0, 0x180)) +
     [0x2013, 0x2014, 0x2018, 0x2019, 0x201A, 0x201C, 0x201D, 0x201E, 0x2022, 0x2026, 0x2032, 0x2033, 0x20AC, 0x2116, 0x00D7, 0x2212, 0x2009, 0x200A, 0x2002, 0x2003])

def cut(src, dst, limits=None, flavor='woff2'):
    if limits:   # saved and reloaded in between: subsetting straight after instancing trips over .notdef
        f = instancer.instantiateVariableFont(TTFont(src), limits)
        f.save(dst + '.tmp.ttf'); src = dst + '.tmp.ttf'
    f = TTFont(src)
    opt = subset.Options(); opt.flavor = flavor; opt.layout_features = ['*']; opt.notdef_outline = True; opt.name_IDs = [1, 2, 3, 4, 6]
    s = subset.Subsetter(opt); s.populate(unicodes=U); s.subset(f)
    f.flavor = flavor; f.save(dst)
    if limits: os.remove(dst + '.tmp.ttf')

gothic, serif, italic, out, ttf = sys.argv[1:6]
cut(gothic, os.path.join(out, 'gothic.woff2'))
cut(serif, os.path.join(out, 'serif.woff2'), {'opsz': 16, 'wght': (400, 700)})
cut(italic, os.path.join(out, 'serif-italic.woff2'), {'opsz': 16, 'wght': (400, 700)})

# the TV: static instances, plain TrueType
cut(gothic, os.path.join(ttf, 'LeagueGothic-Regular.ttf'), None, None)
cut(serif, os.path.join(ttf, 'Newsreader-Regular.ttf'), {'opsz': 24, 'wght': 400}, None)
cut(serif, os.path.join(ttf, 'Newsreader-Bold.ttf'), {'opsz': 24, 'wght': 700}, None)
cut(italic, os.path.join(ttf, 'Newsreader-Italic.ttf'), {'opsz': 24, 'wght': 400}, None)
