#!/usr/bin/env python3
"""Builds a pretend PS4 file tree for the desktop test build: titles with icons, captures, a package.
Usage: make_fake_root.py <root> <repo-root>      then run:  HANDSET_ROOT=<root> bin/handset-host"""
import os, struct, sys, random, math
from PIL import Image, ImageDraw

root, repo = sys.argv[1], sys.argv[2]

def sfo(entries):
    keys = b''; data = b''; idx = b''
    for k, v in entries:
        koff = len(keys); keys += k.encode() + b'\0'
        doff = len(data)
        if isinstance(v, str):
            b = v.encode() + b'\0'; maxlen = max(len(b), 16)
            idx += struct.pack('<HHIII', koff, 0x0204, len(b), maxlen, doff)
            data += b + b'\0' * (maxlen - len(b))
        else:
            idx += struct.pack('<HHIII', koff, 0x0404, 4, 4, doff)
            data += struct.pack('<I', v)
    pad = (-len(keys)) % 4; keys += b'\0' * pad
    ko = 20 + len(idx); do = ko + len(keys)
    return b'\0PSF' + struct.pack('<IIII', 0x101, ko, do, len(entries)) + idx + keys + data

def title(tid, name, icon, cat='gd', ver=None, fw=None, size=0):
    d = f'{root}/user/appmeta/{tid}'; os.makedirs(d, exist_ok=True)
    os.makedirs(f'{root}/user/app/{tid}', exist_ok=True)
    if size: open(f'{root}/user/app/{tid}/app.pkg', 'wb').write(b'\0' * size)
    ents = [('CATEGORY', cat), ('TITLE', name), ('TITLE_ID', tid)]
    if ver: ents += [('APP_VER', ver), ('VERSION', '01.00')]
    if fw: ents += [('SYSTEM_VER', fw)]
    open(f'{d}/param.sfo', 'wb').write(sfo(ents))
    icon.convert('RGB').resize((512, 512)).save(f'{d}/icon0.png')

def art(seed, bg1, bg2, kind):
    r = random.Random(seed)
    im = Image.new('RGB', (512, 512)); px = im.load()
    for y in range(512):
        for x in range(512):
            t = y / 511
            px[x, y] = tuple(int(bg1[i] * (1 - t) + bg2[i] * t) for i in range(3))
    d = ImageDraw.Draw(im)
    if kind == 'sun':
        d.ellipse((130, 110, 382, 362), fill=(255, 214, 90))
        d.polygon([(0, 400), (140, 300), (260, 390), (380, 290), (512, 410), (512, 512), (0, 512)], fill=(20, 24, 60))
    elif kind == 'tower':
        d.rectangle((210, 90, 300, 512), fill=(18, 18, 30)); d.polygon([(190, 90), (255, 20), (320, 90)], fill=(18, 18, 30))
        d.ellipse((330, 60, 430, 160), fill=(240, 240, 220))
    elif kind == 'wheels':
        for cx in (150, 360):
            d.ellipse((cx - 70, 300, cx + 70, 440), fill=(15, 15, 15)); d.ellipse((cx - 30, 340, cx + 30, 400), fill=(200, 200, 200))
        d.rectangle((90, 240, 420, 330), fill=(220, 40, 50))
    elif kind == 'face':
        d.ellipse((120, 90, 392, 400), fill=(240, 200, 160)); d.rectangle((150, 190, 360, 230), fill=(20, 20, 20))
        d.polygon([(110, 130), (256, 20), (402, 130)], fill=(30, 120, 60))
    elif kind == 'waves':
        for i in range(7):
            d.arc((-60 + i * 70, 200 + i * 20, 300 + i * 70, 520), 200, 340, fill=(240, 250, 255), width=14)
    elif kind == 'garden':
        for i in range(9):
            x = 40 + i * 52; h = r.randint(120, 300)
            d.rectangle((x, 512 - h, x + 24, 512), fill=(30, 130, 60)); d.ellipse((x - 16, 512 - h - 30, x + 40, 512 - h + 26), fill=(250, 90 + i * 10, 140))
    elif kind == 'stars':
        for i in range(60):
            x, y, s = r.randint(0, 511), r.randint(0, 400), r.randint(2, 7); d.ellipse((x, y, x + s, y + s), fill=(255, 255, 230))
        d.ellipse((150, 280, 362, 492), fill=(200, 90, 40))
    elif kind == 'bus':
        d.rectangle((60, 220, 452, 370), fill=(250, 200, 30))
        for i in range(5): d.rectangle((90 + i * 72, 245, 140 + i * 72, 300), fill=(40, 60, 90))
        for cx in (150, 360): d.ellipse((cx - 38, 340, cx + 38, 416), fill=(20, 20, 20))
    return im

games = [
    ('CUSA10001', 'Skyline Racer', art(1, (250, 120, 60), (60, 30, 110), 'wheels')),
    ('CUSA10002', 'Hollow Tides', art(2, (10, 60, 110), (5, 15, 40), 'waves')),
    ('CUSA10003', 'Captain Tinsel and the Lost Parade', art(3, (30, 140, 90), (10, 60, 50), 'face')),
    ('CUSA10004', 'Moonlit Heist', art(4, (20, 20, 70), (5, 5, 25), 'tower')),
    ('CUSA10005', 'Gravity Gardens', art(5, (250, 190, 210), (120, 60, 160), 'garden')),
    ('CUSA10006', 'Night Bus Simulator 2', art(6, (40, 40, 90), (10, 10, 30), 'bus')),
    ('CUSA10007', 'Ember Keep: Director’s Cut', art(7, (200, 70, 30), (60, 10, 10), 'sun')),
    ('CUSA10008', 'Pocket Kingdoms', art(8, (60, 160, 220), (20, 60, 120), 'sun')),
    ('CUSA10009', 'Café Cosmos', art(9, (50, 20, 90), (10, 5, 40), 'stars')),
    ('CUSA10010', 'ハンドセット物語', art(10, (230, 230, 120), (200, 120, 60), 'garden')),
]
VERS = {'CUSA10001': ('01.07', 0x05050000, 41_000_000), 'CUSA10002': ('01.00', 0x05000000, 8_500_000), 'CUSA10003': ('01.12', 0x06720000, 23_000_000),
        'CUSA10004': ('01.03', 0x07550000, 17_000_000), 'CUSA10006': ('02.01', 0x09000000, 5_000_000), 'CUSA10007': ('01.05', 0x10000000, 52_000_000)}
for tid, name, icon in games:
    v = VERS.get(tid)
    title(tid, name, icon, ver=v[0] if v else None, fw=v[1] if v else None, size=v[2] if v else 0)
for tid, name, path in [('PADT00001', 'Pad Tester', 'pad-tester/icon0.png'), ('UPLK00001', 'Uplink', 'uplink/icon0.png'),
                        ('AMBF00001', 'Ambient Frame', 'ambient-frame/source/sce_sys/icon0.png'),
                        ('EMBR00001', 'emby_ps4', 'emberly/source/resources/ps4/sce_sys/icon0.png'),
                        ('LUMN00001', 'Lumen', 'lumen/source/chat/sce_sys/icon0.png')]:
    title(tid, name, Image.open(f'{repo}/{path}'))
# a patch and add-ons, where george's notes say the console keeps them (unverified on a console; the app logs the real layout)
os.makedirs(f'{root}/user/patch/CUSA10001', exist_ok=True); open(f'{root}/user/patch/CUSA10001/patch.pkg', 'wb').write(b'\0' * 6_000_000)
os.makedirs(f'{root}/user/patch/CUSA10007', exist_ok=True); open(f'{root}/user/patch/CUSA10007/patch.pkg', 'wb').write(b'\0' * 2_000_000)
for tid, label, name, where in [('CUSA10001', 'DLC0001', 'Skyline Racer: Night Pack', 'appmeta'), ('CUSA10001', 'DLC0002', None, None),
                                ('CUSA10003', 'SEASONPASS1', 'Parade Season Pass', 'inside'), ('CUSA10007', 'EXTRA00000000', 'Ember Keep: Soundtrack', 'appmeta'),
                                ('CUSA10007', 'EXTRA00000001', 'Ember Keep: Costume Set', 'appmeta')]:
    d = f'{root}/user/addcont/{tid}/{label}'; os.makedirs(d, exist_ok=True); open(f'{d}/ac.pkg', 'wb').write(b'\0' * 900_000)
    if where == 'appmeta':
        m = f'{root}/user/appmeta/addcont/{tid}/{label}'; os.makedirs(m, exist_ok=True)
        open(f'{m}/param.sfo', 'wb').write(sfo([('CATEGORY', 'ac'), ('TITLE', name)]))
    elif where == 'inside':
        os.makedirs(f'{d}/sce_sys', exist_ok=True); open(f'{d}/sce_sys/param.sfo', 'wb').write(sfo([('CATEGORY', 'ac'), ('TITLE', name)]))
# something that must not show: a patch and a system app
title('CUSA10001', 'Skyline Racer', games[0][2])
os.makedirs(f'{root}/user/appmeta/CUSA10099', exist_ok=True)
open(f'{root}/user/appmeta/CUSA10099/param.sfo', 'wb').write(sfo([('CATEGORY', 'gp'), ('TITLE', 'Skyline Racer Patch')]))

# captures
import time
now = time.time()
for i in range(14):
    d = f'{root}/user/av_contents/photo/CUSA1000{1 + i % 5}'; os.makedirs(d, exist_ok=True)
    g = games[i % 5][2].resize((1280, 720)); p = f'{d}/screenshot_{20261210 + i}_{1900 + i * 7}.jpg'
    g.save(p, quality=82); os.utime(p, (now - i * 5000, now - i * 5000))
for i in range(3):
    d = f'{root}/user/av_contents/video/CUSA1000{1 + i}'; os.makedirs(d, exist_ok=True)
    p = f'{d}/clip_{20261211 + i}.mp4'; open(p, 'wb').write(b'\0\0\0\x18ftypmp42' + os.urandom(300000)); os.utime(p, (now - i * 9000, now - i * 9000))
# a package and a file already in the inbox
os.makedirs(f'{root}/data/pkg', exist_ok=True)
open(f'{root}/data/pkg/IV0000-TEST00001_00-SOMEHOMEBREW00000.pkg', 'wb').write(b'\x7fCNT' + os.urandom(40000000))
os.makedirs(f'{root}/data/handset/inbox', exist_ok=True)
open(f'{root}/data/handset/inbox/save-backup.zip', 'wb').write(os.urandom(2300000))
open(f'{root}/data/handset/inbox/GoldHEN_v2.4b18.bin', 'wb').write(os.urandom(4100000))
os.makedirs(f'{root}/mnt/usb0/Movies', exist_ok=True)
open(f'{root}/mnt/usb0/Movies/holiday.mp4', 'wb').write(b'\0\0\0\x18ftypmp42' + os.urandom(100000))
print('fake console ready in', root)
