#!/usr/bin/env python3
"""Builds a pretend PS4 under a folder for the desktop build (LOUPE_ROOT=<folder>), the tests and the screenshots.

Games, icons and packages are all made up: real-format PS4 packages (header, entries, digests, a PFS image of random bytes) of a
few megabytes each, so a whole library can be proofed in seconds. Some are damaged on purpose; see the table in main().

  usage: make_fake_console.py <folder> [--clean] [--ext] [--db=LAYOUT]   (--clean: nothing damaged, nothing missing)

  --ext  adds an extended storage drive (/mnt/ext0) and hides CUSA90001 in the list: CUSA90015 installed on it with an add-on, and CUSA90016 that the console
         lists as being on the drive while nothing of it can be found there

  --db=peruser  (default) what a real console has: a browse table PER USER (tbl_appbrowse_<10 digits>, two users, the games split
                between them with some on both) plus tbl_appinfo
  --db=plain    one table called tbl_appbrowse (what Loupe 1.00 assumed; older notes and tools use it)
  --db=appinfo  no browse table at all, only tbl_appinfo (titleId, key, val)
  --db=empty    a database with no list of games in it
"""
import hashlib, io, os, random, shutil, sqlite3, struct, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from datetime import datetime, timedelta, timezone
import fake_art


def sfo(pairs):
    """pairs: [(key, str | int)]"""
    pairs = sorted(pairs)
    keys, data, ents = b'', b'', []
    for k, v in pairs:
        koff, doff = len(keys), len(data)
        keys += k.encode() + b'\0'
        if isinstance(v, int):
            ents.append((koff, 0x0404, 4, 4, doff)); data += struct.pack('<I', v)
        else:
            b = v.encode() + b'\0'; mx = (len(b) + 3) // 4 * 4 + 4
            ents.append((koff, 0x0204, len(b), mx, doff)); data += b.ljust(mx, b'\0')
    kt = 20 + 16 * len(ents)
    while len(keys) % 4: keys += b'\0'
    dt = kt + len(keys)
    out = struct.pack('<4sIIII', b'\0PSF', 0x101, kt, dt, len(ents))
    for e in ents: out += struct.pack('<HHIII', *e)
    return out + keys + data


def make_pkg(path, content_id, title, title_id, category, app_ver, sys_ver, icon, pfs_mb, seed, content_type=0x1A):
    rnd = random.Random(seed)
    sfo_bytes = sfo([('APP_VER', app_ver), ('CATEGORY', category), ('CONTENT_ID', content_id), ('SYSTEM_VER', sys_ver), ('TITLE', title), ('TITLE_ID', title_id), ('VERSION', '01.00')])
    metas = bytes(rnd.randrange(256) for _ in range(0x1c0))
    entries = [(0x1, None), (0x100, metas), (0x1000, sfo_bytes), (0x1200, icon)]
    n = len(entries)
    table_off = 0x2000
    pos = table_off + 32 * n
    pos = (pos + 15) // 16 * 16
    laid = []
    for eid, d in entries:
        if d is None: d = b'\0' * (32 * n)
        laid.append([eid, pos, d]); pos = (pos + len(d) + 15) // 16 * 16
    # digest table: first hash blank, then SHA-256 of each other entry as stored
    dig = b'\0' * 32 + b''.join(hashlib.sha256(e[2]).digest() for e in laid[1:])
    laid[0][2] = dig
    body_end = pos
    pfs_off = (body_end + 0xFFFF) // 0x10000 * 0x10000
    pfs_size = pfs_mb * 1024 * 1024
    pfs = bytearray(rnd.randbytes(65536)) + bytearray(pfs_size - 65536)
    for i in range(65536, pfs_size, 4096): pfs[i:i + 8] = struct.pack('<Q', rnd.getrandbits(64))   # not compressible, not all random: quick to make
    pkg_size = pfs_off + pfs_size
    h = bytearray(0x1000)
    struct.pack_into('>I', h, 0, 0x7F434E54); struct.pack_into('>I', h, 4, 1); struct.pack_into('>I', h, 0xC, n); struct.pack_into('>I', h, 0x10, n)
    struct.pack_into('>H', h, 0x16, n); struct.pack_into('>I', h, 0x18, table_off); struct.pack_into('>I', h, 0x1C, body_end - table_off)
    struct.pack_into('>Q', h, 0x20, 0x2000); struct.pack_into('>Q', h, 0x28, pfs_off - 0x2000)
    h[0x40:0x40 + len(content_id)] = content_id.encode()
    struct.pack_into('>I', h, 0x74, content_type)
    struct.pack_into('>Q', h, 0x410, pfs_off); struct.pack_into('>Q', h, 0x418, pfs_size); struct.pack_into('>Q', h, 0x430, pkg_size)
    h[0x140:0x160] = hashlib.sha256(dig).digest()
    body = bytearray(pfs_off - 0x2000)
    for eid, off, d in laid:
        if eid == 0x1: pass
        body[off - 0x2000:off - 0x2000 + len(d)] = d
    for i, (eid, off, d) in enumerate(laid):
        struct.pack_into('>IIIIII', body, i * 32, eid, 0, 0, 0, off, len(d))
    h[0x160:0x180] = hashlib.sha256(body).digest()
    h[0x440:0x460] = hashlib.sha256(pfs).digest()
    h[0x460:0x480] = hashlib.sha256(pfs[:0x10000]).digest()
    h[0xFE0:0x1000] = hashlib.sha256(bytes(h[:0xFE0])).digest()
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'wb') as f:
        f.write(h); f.write(b'\0' * (0x2000 - 0x1000)); f.write(body); f.write(pfs)
    return pkg_size


def png_bytes(im, size=256):
    b = io.BytesIO(); im.resize((size, size)).save(b, 'PNG'); return b.getvalue()


# Each game: (installed version, base MB, has update (MB or 0), add-ons)
# damage: what is wrong with it on this console
DAMAGE = {
    'CUSA90003': 'rot',            # one flipped bit deep in the game data
    'CUSA90006': 'cut',            # app.pkg copied only 62% of the way
    'CUSA90010': 'gone',           # listed by the console, folder deleted
    'CUSA90011': 'nometa',         # param.sfo gone from the metadata folder
    'CUSA90013': 'stray',          # files on disk, not in the console's database
    'CUSA90008': 'patchbody',      # the update package's own table changed
    'CUSA90014': 'empty',          # folder exists but nothing in it
}
INSTALLED = {  # id: (installed app version, MB of game data, MB of update or 0, number of add-ons)
    'CUSA90001': ('01.05', 6, 2, 2), 'CUSA90002': ('01.00', 8, 0, 0), 'CUSA90003': ('01.02', 5, 1, 0), 'CUSA90004': ('01.10', 3, 0, 1),
    'CUSA90005': ('01.03', 6, 2, 0), 'CUSA90006': ('01.00', 5, 0, 0), 'CUSA90007': ('01.07', 9, 3, 0), 'CUSA90008': ('01.04', 4, 2, 0),
    'CUSA90009': ('01.00', 2, 0, 0), 'CUSA90010': ('01.01', 6, 0, 0), 'CUSA90011': ('01.00', 3, 0, 0), 'CUSA90012': ('01.00', 2, 0, 0),
    'CUSA90013': ('01.00', 4, 0, 0), 'CUSA90014': ('01.00', 3, 0, 0),
}


def main():
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    if not args: sys.exit(__doc__)
    root = args[0]
    clean = '--clean' in sys.argv
    layout = next((a.split('=')[1] for a in sys.argv if a.startswith('--db=')), 'peruser')
    if layout not in ('peruser', 'plain', 'appinfo', 'empty'): sys.exit(__doc__)
    if os.path.exists(root): shutil.rmtree(root)
    for d in ('system_data/priv/mms', 'user/app', 'user/patch', 'user/addcont', 'user/appmeta', 'data/loupe', 'mnt/usb0', 'data/pkg'):
        os.makedirs(f'{root}/{d}', exist_ok=True)
    many = next((int(a.split('=')[1]) for a in sys.argv if a.startswith('--many=')), 0)
    if many:   # a fuller shelf for screenshots: extra healthy games with made-up names
        import random
        rnd = random.Random(5)
        first = ['Amber', 'Quiet', 'Paper', 'Copper', 'Velvet', 'Hidden', 'Tin', 'Mossy', 'Northern', 'Last', 'Little', 'Salt', 'Glass', 'Hollow', 'Wild']
        second = ['Orchard', 'Signal', 'Harbor', 'Garden', 'Express', 'Kingdom', 'Circuit', 'Parade', 'Lantern', 'Meadow', 'Engine', 'Archive', 'Canyon', 'Station', 'Quartet']
        motifs = ['lanterns', 'dunes', 'road', 'boxes', 'moth', 'waves', 'stripes', 'lighthouse', 'orchard', 'gear', 'harbor', 'kites', 'station', 'quartet']
        base = list(fake_art.GAMES)
        for k in range(many):
            src = base[k % len(base)]
            gid = f'CUSA91{k:03d}'
            name = f'{rnd.choice(first)} {rnd.choice(second)}'
            fake_art.GAMES.append((gid, name, src[2], src[3], 10.0 + k, 1.0, k % 90))
            INSTALLED[gid] = (f'01.{rnd.randint(0, 9):02d}', 1, 0, 0)
    now = datetime(2026, 12, 18, 20, 30, tzinfo=timezone.utc)
    db = sqlite3.connect(f'{root}/system_data/priv/mms/app.db')
    columns = """(titleId TEXT, contentId TEXT, titleName TEXT, metaDataPath TEXT, lastAccessTime TEXT, contentStatus INTEGER,
        onDisc INTEGER, parentalLevel INTEGER, visible INTEGER, sortPriority INTEGER, pathInfo INTEGER, lastAccessIndex INTEGER, dispLocation INTEGER,
        canRemove INTEGER, category TEXT, contentType INTEGER, contentSize INTEGER, installDate TEXT, uiCategory TEXT, hddLocation INTEGER,
        PRIMARY KEY (titleId))"""
    # the tables a game goes into: user ids as the console writes them (ten decimal digits)
    browse = {'peruser': ['tbl_appbrowse_0279637799', 'tbl_appbrowse_0123456789'], 'plain': ['tbl_appbrowse']}.get(layout, [])
    for tname in browse: db.execute(f'create table {tname} {columns}')
    db.execute('create table tbl_appinfo (titleId TEXT, key TEXT, val TEXT)')
    if layout == 'empty': db.execute('create table tbl_misc (a TEXT)')

    def list_game(k, gid, cid, name, cat, last, order, size, installed, hdd=0):
        """Puts one game into the database the way `layout` keeps it. `k` picks which user's table(s) get it."""
        if layout == 'empty': return
        if len(browse) == 1: targets = browse
        elif browse:
            # user 1 has the even games, user 2 the odd ones, every third one is on both (the same title once per user)
            targets = [browse[k % 2]] + ([browse[1 - k % 2]] if k % 3 == 0 else [])
        else: targets = []
        meta_path = f'/user/appmeta/external/{gid}' if hdd else f'/user/appmeta/{gid}'
        for tn in targets:
            db.execute(f"insert into {tn} values (?,?,?,?,?,0,0,5,1,100,0,?,5,1,?,0,?,?,'game',?)", (gid, cid, name, meta_path, last, order, cat, size, installed, hdd))
        if layout in ('peruser', 'appinfo'):
            for key, val in (('TITLE', name), ('CATEGORY', cat), ('APP_VER', '01.00')):
                db.execute('insert into tbl_appinfo values (?,?,?)', (gid, key, val))

    for i, (gid, name, pal, motif, gb, w, idle) in enumerate(fake_art.GAMES):
        ver, base_mb, upd_mb, addons = INSTALLED[gid]
        dmg = None if clean else DAMAGE.get(gid)
        icon = fake_art.icon(motif, pal, i * 31 + 7)
        icon_png = png_bytes(icon)
        cid = f'IV0000-{gid}_00-FAKEGAME{i:08d}'
        in_db = dmg != 'stray'
        if in_db:
            list_game(i, gid, cid, name, 'gd', (now - timedelta(days=idle % 60)).strftime('%Y-%m-%d %H:%M:%S.000'), 200 - i, (base_mb + upd_mb) * 1024 * 1024, '2026-01-05')
        meta = f'{root}/user/appmeta/{gid}'
        os.makedirs(meta, exist_ok=True)
        if dmg != 'nometa':
            open(f'{meta}/param.sfo', 'wb').write(sfo([('APP_VER', ver), ('CATEGORY', 'gd'), ('CONTENT_ID', cid), ('SYSTEM_VER', 0x07000000), ('TITLE', name), ('TITLE_ID', gid), ('VERSION', '01.00')]))
        icon.save(f'{meta}/icon0.png')
        if dmg == 'gone': continue
        os.makedirs(f'{root}/user/app/{gid}', exist_ok=True)
        if dmg == 'empty': continue
        make_pkg(f'{root}/user/app/{gid}/app.pkg', cid, name, gid, 'gd', '01.00', 0x07000000, icon_png, base_mb, i * 7 + 1)
        # (the folder also holds a couple of loose files, as the console does)
        open(f'{root}/user/app/{gid}/pkg.info', 'wb').write(b'x' * 300)
        if dmg == 'rot':
            with open(f'{root}/user/app/{gid}/app.pkg', 'r+b') as f:
                f.seek(0x10000 + base_mb * 1024 * 1024 // 2); b = f.read(1); f.seek(-1, 1); f.write(bytes([b[0] ^ 0x08]))
        if dmg == 'cut':
            sz = os.path.getsize(f'{root}/user/app/{gid}/app.pkg')
            with open(f'{root}/user/app/{gid}/app.pkg', 'r+b') as f: f.truncate(int(sz * 0.62))
        if upd_mb:
            make_pkg(f'{root}/user/patch/{gid}/patch.pkg', cid, name, gid, 'gp', ver, 0x08000000, icon_png, upd_mb, i * 7 + 2, content_type=0x1C)
            if dmg == 'patchbody':
                with open(f'{root}/user/patch/{gid}/patch.pkg', 'r+b') as f:
                    f.seek(0x2000 + 40); b = f.read(1); f.seek(-1, 1); f.write(bytes([b[0] ^ 0x40]))
        for a in range(addons):
            label = f'ADDON{a + 1:02d}'
            make_pkg(f'{root}/user/addcont/{gid}/{label}/ac.pkg', cid, f'{name}: Extra {a + 1}', gid, 'ac', '01.00', 0x07000000, icon_png, 1, i * 7 + 3 + a, content_type=0x1D)
            os.makedirs(f'{root}/user/appmeta/addcont/{gid}/{label}', exist_ok=True)
            open(f'{root}/user/appmeta/addcont/{gid}/{label}/param.sfo', 'wb').write(sfo([('CATEGORY', 'ac'), ('TITLE', f'{name}: Extra {a + 1}')]))
    # homebrew and a system app the console lists
    list_game(0, 'NPXS20001', 'IV0000-NPXS20001_00-X', 'Internet Browser', 'gda', '2026-12-01 10:00:00.000', 1, 0, '2025-01-01')
    list_game(1, 'EMBR00001', 'IV0001-EMBR00001_00-X', 'emby_ps4', 'gd', '2026-12-10 10:00:00.000', 1, 0, '2025-01-01')
    os.makedirs(f'{root}/user/appmeta/EMBR00001', exist_ok=True)
    open(f'{root}/user/appmeta/EMBR00001/param.sfo', 'wb').write(sfo([('APP_VER', '02.04'), ('CATEGORY', 'gd'), ('TITLE', 'emby_ps4'), ('TITLE_ID', 'EMBR00001')]))
    make_pkg(f'{root}/user/app/EMBR00001/app.pkg', 'IV0001-EMBR00001_00-X', 'emby_ps4', 'EMBR00001', 'gd', '02.04', 0, png_bytes(fake_art.icon('road', fake_art.GAMES[2][2], 3)), 2, 99)
    if '--ext' in sys.argv:
        gid, name = 'CUSA90015', 'Ember Ferry'
        cid = f'IV0000-{gid}_00-FAKEGAME00000015'
        art = fake_art.icon('kites', fake_art.GAMES[11][2], 61)
        list_game(2, gid, cid, name, 'gd', '2026-12-11 10:00:00.000', 1, 3 * 1024 * 1024, '2026-03-01', hdd=1)
        os.makedirs(f'{root}/system_data/priv/appmeta/external/{gid}', exist_ok=True)
        os.makedirs(f'{root}/user/appmeta/external/{gid}', exist_ok=True)
        open(f'{root}/system_data/priv/appmeta/external/{gid}/param.sfo', 'wb').write(sfo([('APP_VER', '01.02'), ('CATEGORY', 'gd'), ('CONTENT_ID', cid), ('SYSTEM_VER', 0x07000000), ('TITLE', name), ('TITLE_ID', gid), ('VERSION', '01.00')]))
        art.save(f'{root}/user/appmeta/external/{gid}/icon0.png')
        make_pkg(f'{root}/mnt/ext0/user/app/{gid}/app.pkg', cid, name, gid, 'gd', '01.00', 0x07000000, png_bytes(art), 2, 501)
        make_pkg(f'{root}/mnt/ext0/user/addcont/{gid}/ADDON01/ac.pkg', cid, f'{name}: Night Line', gid, 'ac', '01.00', 0x07000000, png_bytes(art), 1, 502, content_type=0x1D)
        list_game(3, 'CUSA90016', 'IV0000-CUSA90016_00-FAKEGAME00000016', 'Far Shelf', 'gd', '2026-11-11 10:00:00.000', 1, 5 * 1024 * 1024, '2026-03-02', hdd=1)
        # one game the console lists but hides from the home screen
        for tn in browse: db.execute(f"update {tn} set visible=0 where titleId='CUSA90001'")
    db.commit(); db.close()

    # loose packages on a USB drive and in /data/pkg
    icon = png_bytes(fake_art.icon('lanterns', fake_art.GAMES[0][2], 11))
    make_pkg(f'{root}/mnt/usb0/Lanternfall-update-1.09.pkg', 'IV0000-CUSA90001_00-FAKEGAME00000000', 'Lanternfall', 'CUSA90001', 'gp', '01.09', 0x09000000, icon, 3, 301, content_type=0x1C)
    make_pkg(f'{root}/mnt/usb0/Moth Kingdom.pkg', 'IV0000-CUSA90005_00-FAKEGAME00000004', 'Moth Kingdom', 'CUSA90005', 'gd', '01.00', 0x11000000, png_bytes(fake_art.icon('moth', fake_art.GAMES[4][2], 12)), 5, 302)
    make_pkg(f'{root}/data/pkg/Salt Road.pkg', 'IV0000-CUSA90002_00-FAKEGAME00000001', 'Salt Road', 'CUSA90002', 'gd', '01.00', 0x07000000, png_bytes(fake_art.icon('dunes', fake_art.GAMES[1][2], 13)), 7, 303)
    if not clean:
        p = f'{root}/mnt/usb0/Parcel Panic (download).pkg'
        make_pkg(p, 'IV0000-CUSA90004_00-FAKEGAME00000003', 'Parcel Panic', 'CUSA90004', 'gd', '01.10', 0x07000000, png_bytes(fake_art.icon('boxes', fake_art.GAMES[3][2], 14)), 4, 304)
        sz = os.path.getsize(p)
        with open(p, 'r+b') as f: f.truncate(sz - 1000000)
        open(f'{root}/mnt/usb0/notes.txt', 'w').write('not a package')
        open(f'{root}/mnt/usb0/Half Done.pkg', 'wb').write(b'\0' * 200000)
    print('fake console in', root)


if __name__ == '__main__':
    main()
