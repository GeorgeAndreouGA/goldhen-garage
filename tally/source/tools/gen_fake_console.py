#!/usr/bin/env python3
"""Builds a pretend PS4 under a folder, for the desktop build of Tally (TALLY_ROOT=<folder>) and for the screenshots.

Everything in it is made up: fictional games, procedurally drawn icons, invented play sessions. No game art is used.
  usage: gen_fake_console.py <folder> [--empty] [--no-tracker] [--year 2026]
"""
import math, os, random, sqlite3, sys
from datetime import datetime, timedelta, timezone
from PIL import Image, ImageDraw, ImageFilter

GAMES = [
    # id, name, palette (bg top, bg bottom, accent, accent2), motif, size GB, weight (how much it is played), last-played bias
    ("CUSA90001", "Lanternfall", ((18, 30, 70), (240, 140, 90), (255, 220, 120), (30, 60, 90)), "lanterns", 41.2, 9.0, 0),
    ("CUSA90002", "Salt Road", ((250, 214, 150), (200, 90, 60), (60, 30, 40), (255, 244, 220)), "dunes", 63.8, 6.5, 1),
    ("CUSA90003", "Gravel & Gold", ((40, 40, 48), (210, 160, 40), (250, 240, 200), (120, 120, 130)), "road", 28.4, 3.0, 5),
    ("CUSA90004", "Parcel Panic", ((255, 230, 90), (250, 120, 150), (40, 40, 60), (250, 250, 250)), "boxes", 9.7, 2.2, 9),
    ("CUSA90005", "Moth Kingdom", ((14, 20, 54), (60, 40, 120), (250, 230, 170), (200, 160, 255)), "moth", 22.1, 4.0, 3),
    ("CUSA90006", "Tidepool Tactics", ((120, 210, 200), (30, 90, 150), (255, 140, 120), (255, 255, 240)), "waves", 15.3, 1.1, 40),
    ("CUSA90007", "Neon Paddock", ((20, 10, 40), (200, 30, 120), (60, 240, 240), (250, 220, 60)), "stripes", 54.6, 5.0, 2),
    ("CUSA90008", "The Long Lighthouse", ((200, 220, 235), (40, 70, 110), (250, 250, 240), (230, 60, 60)), "lighthouse", 33.0, 1.6, 18),
    ("CUSA90009", "Pocket Orchard", ((190, 235, 170), (80, 170, 110), (250, 90, 80), (255, 245, 200)), "orchard", 6.4, 2.6, 6),
    ("CUSA90010", "Brass & Bramble", ((90, 60, 40), (200, 140, 70), (250, 230, 190), (40, 90, 60)), "gear", 71.5, 0.9, 120),
    ("CUSA90011", "Hollow Harbor", ((60, 80, 100), (220, 190, 150), (20, 30, 50), (240, 120, 90)), "harbor", 19.8, 0.7, 200),
    ("CUSA90012", "Kite Season", ((140, 200, 250), (250, 235, 200), (240, 70, 110), (250, 200, 50)), "kites", 4.9, 1.3, 30),
    ("CUSA90013", "Foxglove Station", ((70, 30, 90), (230, 120, 170), (255, 235, 150), (40, 20, 60)), "station", 47.3, 0.5, 260),
    ("CUSA90014", "Dune Quartet", ((250, 190, 110), (150, 60, 90), (40, 20, 60), (250, 230, 200)), "quartet", 37.5, 0.4, 150),
]
HOMEBREW = [("EMBR00001", "emby_ps4", 0.06), ("UPLK00001", "Uplink", 0.02)]


def lerp(a, b, t): return tuple(int(a[i] + (b[i] - a[i]) * t) for i in range(3))


def icon(motif, pal, seed, size=512):
    rnd = random.Random(seed)
    top, bot, acc, acc2 = pal
    im = Image.new("RGB", (size, size))
    px = im.load()
    for y in range(size):
        c = lerp(top, bot, y / size)
        for x in range(size): px[x, y] = c
    d = ImageDraw.Draw(im, "RGBA")
    S = size
    if motif == "lanterns":
        for i in range(9):
            cx, cy = rnd.randint(40, S - 40), rnd.randint(60, S - 140); r = rnd.randint(22, 44)
            d.line([cx, 0, cx, cy - r], fill=acc2 + (255,), width=3)
            d.ellipse([cx - r, cy - r * 1.2, cx + r, cy + r * 1.2], fill=acc + (255,))
            d.ellipse([cx - r * 0.5, cy - r * 0.6, cx + r * 0.5, cy + r * 0.6], fill=(255, 250, 220, 200))
        d.polygon([(0, S), (0, S - 90), (120, S - 130), (260, S - 70), (380, S - 140), (S, S - 80), (S, S)], fill=acc2 + (255,))
    elif motif == "dunes":
        d.ellipse([S * 0.55, S * 0.12, S * 0.85, S * 0.42], fill=acc2 + (255,))
        for k in range(4):
            y0 = S * (0.5 + k * 0.12)
            pts = [(0, S)] + [(x, y0 + math.sin(x / 70 + k * 1.7) * 28) for x in range(0, S + 20, 20)] + [(S, S)]
            d.polygon(pts, fill=lerp(bot, acc, k / 4) + (255,))
        for i in range(5):
            x = 60 + i * 80; d.rectangle([x, S * 0.62, x + 16, S * 0.62 + 36], fill=acc + (255,))
    elif motif == "road":
        d.polygon([(S * 0.42, S * 0.35), (S * 0.58, S * 0.35), (S * 0.95, S), (S * 0.05, S)], fill=(50, 50, 56, 255))
        for i in range(8):
            t = i / 8; y = S * 0.35 + t * S * 0.65
            d.rectangle([S / 2 - 3 - t * 8, y, S / 2 + 3 + t * 8, y + 12 + t * 26], fill=acc2 + (255,))
        d.ellipse([S * 0.62, S * 0.06, S * 0.82, S * 0.26], fill=acc + (255,))
    elif motif == "boxes":
        for i in range(10):
            x, y, w = rnd.randint(0, S - 120), rnd.randint(60, S - 120), rnd.randint(70, 140)
            d.rectangle([x, y, x + w, y + w * 0.8], fill=lerp(acc2, (200, 150, 90), rnd.random()) + (255,), outline=acc + (255,), width=6)
            d.line([x + w / 2, y, x + w / 2, y + w * 0.8], fill=acc + (255,), width=6)
    elif motif == "moth":
        d.ellipse([S * 0.62, S * 0.1, S * 0.9, S * 0.38], fill=acc + (255,))
        cx, cy = S / 2, S / 2 + 20
        for sx in (-1, 1):
            d.polygon([(cx, cy), (cx + sx * 190, cy - 130), (cx + sx * 215, cy + 20), (cx + sx * 120, cy + 120)], fill=acc2 + (230,))
            d.polygon([(cx, cy), (cx + sx * 150, cy + 40), (cx + sx * 100, cy + 190)], fill=lerp(acc2, top, 0.4) + (230,))
        d.ellipse([cx - 16, cy - 70, cx + 16, cy + 110], fill=(250, 245, 230, 255))
    elif motif == "waves":
        for k in range(8):
            y0 = S * (0.2 + k * 0.1)
            pts = [(0, S)] + [(x, y0 + math.sin(x / 38 + k) * 18) for x in range(0, S + 10, 10)] + [(S, S)]
            d.polygon(pts, fill=lerp(top, bot, k / 8) + (255,))
        d.ellipse([S * 0.18, S * 0.12, S * 0.34, S * 0.28], fill=acc + (255,))
    elif motif == "stripes":
        for k in range(14):
            x = -S + k * 70
            d.polygon([(x, S), (x + 40, S), (x + S + 40, 0), (x + S, 0)], fill=(acc if k % 3 == 0 else acc2 if k % 3 == 1 else bot) + (255,))
        d.rectangle([0, S * 0.7, S, S], fill=top + (255,))
    elif motif == "lighthouse":
        d.polygon([(S * 0.4, S * 0.85), (S * 0.6, S * 0.85), (S * 0.56, S * 0.25), (S * 0.44, S * 0.25)], fill=acc + (255,))
        for k in range(4):
            y = S * (0.3 + k * 0.14); d.rectangle([S * 0.43 + k * 2, y, S * 0.57 - k * 2, y + 28], fill=acc2 + (255,))
        d.polygon([(S * 0.46, S * 0.25), (S * 0.5, S * 0.14), (S * 0.54, S * 0.25)], fill=acc2 + (255,))
        d.polygon([(S * 0.5, S * 0.2), (S, S * 0.1), (S, S * 0.3)], fill=(255, 250, 200, 120))
        d.rectangle([0, S * 0.85, S, S], fill=bot + (255,))
    elif motif == "orchard":
        for i in range(5):
            cx, cy = 60 + i * 95, S * 0.62 + (i % 2) * 40
            d.rectangle([cx - 8, cy, cx + 8, cy + 90], fill=(110, 70, 40, 255))
            d.ellipse([cx - 52, cy - 80, cx + 52, cy + 20], fill=bot + (255,))
            for j in range(5): d.ellipse([cx - 40 + j * 18, cy - 50 + (j * 23) % 50, cx - 28 + j * 18, cy - 38 + (j * 23) % 50], fill=acc + (255,))
        d.ellipse([S * 0.1, S * 0.08, S * 0.3, S * 0.28], fill=acc2 + (255,))
    elif motif == "gear":
        cx, cy, R = S / 2, S / 2, S * 0.3
        for k in range(12):
            a = k * math.pi / 6; d.polygon([(cx + math.cos(a - 0.12) * R, cy + math.sin(a - 0.12) * R), (cx + math.cos(a - 0.1) * (R + 36), cy + math.sin(a - 0.1) * (R + 36)),
                                           (cx + math.cos(a + 0.1) * (R + 36), cy + math.sin(a + 0.1) * (R + 36)), (cx + math.cos(a + 0.12) * R, cy + math.sin(a + 0.12) * R)], fill=acc + (255,))
        d.ellipse([cx - R, cy - R, cx + R, cy + R], fill=acc + (255,)); d.ellipse([cx - R * 0.5, cy - R * 0.5, cx + R * 0.5, cy + R * 0.5], fill=top + (255,))
        for i in range(6): d.line([rnd.randint(0, S), S, rnd.randint(0, S), S * 0.7], fill=acc2 + (255,), width=8)
    elif motif == "harbor":
        d.rectangle([0, S * 0.6, S, S], fill=top + (255,))
        for i in range(6):
            x = 30 + i * 80; h = rnd.randint(70, 170); d.rectangle([x, S * 0.6 - h, x + 60, S * 0.6], fill=acc + (255,)); d.polygon([(x - 6, S * 0.6 - h), (x + 30, S * 0.6 - h - 40), (x + 66, S * 0.6 - h)], fill=acc2 + (255,))
        d.ellipse([S * 0.7, S * 0.08, S * 0.9, S * 0.28], fill=(250, 245, 220, 255))
    elif motif == "kites":
        for i in range(6):
            cx, cy = rnd.randint(70, S - 70), rnd.randint(60, int(S * 0.6)); r = rnd.randint(36, 62)
            d.polygon([(cx, cy - r), (cx + r * 0.7, cy), (cx, cy + r * 1.1), (cx - r * 0.7, cy)], fill=(acc if i % 2 else acc2) + (255,))
            d.line([cx, cy + r * 1.1, S / 2 + rnd.randint(-60, 60), S], fill=(60, 60, 80, 255), width=3)
    elif motif == "station":
        d.rectangle([0, S * 0.7, S, S], fill=acc2 + (255,))
        for i in range(3): d.line([0, S * (0.78 + i * 0.08), S, S * (0.78 + i * 0.08)], fill=acc + (255,), width=5)
        d.rectangle([S * 0.2, S * 0.3, S * 0.8, S * 0.7], fill=bot + (255,)); d.polygon([(S * 0.15, S * 0.3), (S * 0.5, S * 0.12), (S * 0.85, S * 0.3)], fill=acc + (255,))
        for i in range(4): d.rectangle([S * 0.26 + i * 100, S * 0.42, S * 0.26 + i * 100 + 56, S * 0.62], fill=acc + (255,))
    else:  # quartet
        for i in range(4):
            cx = S * (0.2 + i * 0.2); d.ellipse([cx - 40, S * 0.2 + i * 14, cx + 40, S * 0.2 + 80 + i * 14], fill=(acc2 if i % 2 else acc) + (255,)); d.rectangle([cx - 24, S * 0.2 + 80 + i * 14, cx + 24, S * 0.75], fill=(acc2 if i % 2 else acc) + (255,))
        d.ellipse([S * 0.35, S * 0.78, S * 0.65, S * 1.05], fill=top + (255,))
    # a printed-poster vignette and grain so the art is not flat vector
    im = im.filter(ImageFilter.GaussianBlur(0.6))
    return im


def build(root, empty=False, no_tracker=False, year=2026, now=None):
    now = now or datetime(2026, 12, 15, 20, 30, tzinfo=timezone.utc)
    os.makedirs(f"{root}/system_data/priv/mms", exist_ok=True)
    os.makedirs(f"{root}/data/tally", exist_ok=True)
    os.makedirs(f"{root}/user/appmeta", exist_ok=True)
    # GoldHEN's data folder (a console that runs homebrew has one); plugins.ini is left out on purpose so the installer has to create it
    os.makedirs(f"{root}/data/GoldHEN/plugins", exist_ok=True)
    rnd = random.Random(2026)
    dbp = f"{root}/system_data/priv/mms/app.db"
    if os.path.exists(dbp): os.remove(dbp)
    con = sqlite3.connect(dbp)
    con.execute("""create table tbl_appbrowse (titleId TEXT, contentId TEXT, titleName TEXT, metaDataPath TEXT, lastAccessTime TEXT, contentStatus INTEGER,
        onDisc INTEGER, parentalLevel INTEGER, visible INTEGER, sortPriority INTEGER, pathInfo INTEGER, lastAccessIndex INTEGER, dispLocation INTEGER,
        canRemove INTEGER, category TEXT, contentType INTEGER, contentSize INTEGER, installDate TEXT, uiCategory TEXT, PRIMARY KEY (titleId))""")
    sessions = []
    # play history: weekday evenings, long weekend afternoons, streaks, a quiet patch in spring
    start = datetime(year, 1, 1, tzinfo=timezone.utc)
    last_played = {}
    if not empty and not no_tracker:
        day = start
        tracker_from = datetime(year, 2, 9, tzinfo=timezone.utc)
        weights = [g[5] for g in GAMES]
        # "seasons": which games are in rotation at which time of year
        def pick(d):
            w = []
            for g, base in zip(GAMES, weights):
                m = d.month
                boost = {"CUSA90005": 3 if m in (2, 3, 4) else 1, "CUSA90006": 2 if m in (5, 6) else 0.2, "CUSA90010": 2.5 if m in (7,) else 0.1, "CUSA90011": 2 if m == 8 else 0.1,
                         "CUSA90013": 2 if m == 9 else 0.1, "CUSA90014": 2 if m == 10 else 0.1, "CUSA90001": 2 if m in (11, 12) else 1, "CUSA90002": 3 if m in (6, 7, 8) else 0.8,
                         "CUSA90007": 3 if m in (3, 4) else 1.0, "CUSA90012": 2 if m in (4, 5) else 0.3, "CUSA90008": 2 if m in (9, 10) else 0.2}.get(g[0], 1)
                w.append(base * boost)
            return rnd.choices(GAMES, weights=w)[0]
        while day < now:
            if day < tracker_from: day += timedelta(days=1); continue
            wd = day.weekday()
            p = 0.62 if wd < 5 else 0.85
            if datetime(year, 4, 6, tzinfo=timezone.utc) <= day < datetime(year, 4, 26, tzinfo=timezone.utc): p = 0.12     # a quiet patch
            if datetime(year, 11, 3, tzinfo=timezone.utc) <= day < datetime(year, 11, 27, tzinfo=timezone.utc): p = 0.97    # a long streak
            if datetime(year, 12, 1, tzinfo=timezone.utc) <= day: p = 0.9
            if rnd.random() < p:
                n = 1 if rnd.random() < 0.7 else 2
                for k in range(n):
                    g = pick(day)
                    if wd >= 5: hour = rnd.choice([13, 15, 16, 20, 21]); mins = rnd.randint(70, 260)
                    else: hour = rnd.choice([19, 20, 21, 22, 23]); mins = rnd.randint(25, 150)
                    if rnd.random() < 0.05: hour, mins = rnd.choice([0, 1, 2]), rnd.randint(40, 120)
                    st = day.replace(hour=hour, minute=rnd.randint(0, 59))
                    if st > now: continue
                    secs = mins * 60 + rnd.randint(0, 59)
                    sessions.append((g[0], int(st.timestamp()), secs))
                    last_played[g[0]] = max(last_played.get(g[0], 0), int(st.timestamp()) + secs)
            day += timedelta(days=1)
    for i, (gid, name, pal, motif, gb, w, idle) in enumerate(GAMES):
        lp = last_played.get(gid)
        if lp: when = datetime.fromtimestamp(lp, timezone.utc)
        else: when = now - timedelta(days=idle if idle else 3 + i)
        if idle > 100: when = now - timedelta(days=idle)
        inst = datetime(year - 1, 1 + (i * 5) % 12, 1 + (i * 7) % 27, 12, 0, tzinfo=timezone.utc)
        con.execute("insert into tbl_appbrowse values (?,?,?,?,?,0,0,5,1,100,0,?,5,1,'gd',0,?,?,'game')", (gid, f"IV0000-{gid}_00-FAKE", name, f"/user/appmeta/{gid}",
                    when.strftime("%Y-%m-%d %H:%M:%S.000"), 200 - i, int(gb * 1024 ** 3), inst.strftime("%Y-%m-%d")))
        os.makedirs(f"{root}/user/appmeta/{gid}", exist_ok=True)
        icon(motif, pal, i * 31 + 7).save(f"{root}/user/appmeta/{gid}/icon0.png")
    for j, (hid, hname, _) in enumerate(HOMEBREW):
        con.execute("insert into tbl_appbrowse values (?,?,?,?,?,0,0,5,1,100,0,?,5,1,'gd',0,?,?,'game')", (hid, f"IV0001-{hid}_00-FAKE", hname, f"/user/appmeta/{hid}",
                    (now - timedelta(days=2 + j)).strftime("%Y-%m-%d %H:%M:%S.000"), 100 + j, 60 * 1024 ** 2, "2026-01-05"))
    con.execute("insert into tbl_appbrowse values ('NPXS20001','IV0000-NPXS20001_00-X','Internet Browser','/x','2026-12-01 10:00:00.000',0,0,5,1,100,0,1,5,1,'gda',0,0,'2025-01-01','game')")
    con.commit(); con.close()
    sessions.sort(key=lambda s: s[1])
    with open(f"{root}/data/tally/sessions.tsv", "w") as f:
        for s in sessions: f.write("%s\t%d\t%d\n" % s)
    return len(sessions)


if __name__ == "__main__":
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    if not args: sys.exit(__doc__)
    n = build(args[0], "--empty" in sys.argv, "--no-tracker" in sys.argv)
    print("fake console in", args[0], "-", n, "sessions")
