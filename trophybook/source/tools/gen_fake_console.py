#!/usr/bin/env python3
"""Builds a made-up PS4 file tree for testing Trophy Book on a computer (nothing here is from a real console):

  <root>/user/home/10000000/trophy/db/trophy_local.db   the real table layout, invented games and trophies
  <root>/user/home/10000000/trophy/db/trophy_net.db      a guessed layout with invented earn rates (tests the rarity search)
  <root>/user/home/10000001/trophy/db/trophy_local.db   a second profile with two games
  <root>/user/trophy/conf/<NPWR>/TROPHY.TRP              packs with drawn pictures, in the real container layout

usage: gen_fake_console.py <root> [--empty]
"""
import io, math, os, random, sqlite3, struct, sys

from PIL import Image, ImageDraw, ImageFilter

NOW = 1797606000  # 2026-12-18 15:00 UTC, what TROPHYBOOK_NOW is set to in the screenshots

LOCAL_SCHEMA = """
CREATE TABLE tbl_schema_migrations (version INTEGER UNIQUE NOT NULL,type INTEGER NOT NULL);
CREATE TABLE tbl_schema_info (key STRING UNIQUE NOT NULL, value STRING NOT NULL);
CREATE TABLE tbl_trophy_user (id INTEGER PRIMARY KEY, revision TEXT NOT NULL, status INTEGER NOT NULL, data_file_revision INTEGER NOT NULL,title_num INTEGER, icon_title_num INTEGER, sync_req_title_num INTEGER, sync_pending_title_num INTEGER, time_last_synced_all TEXT,time_last_synced_installed TEXT);
CREATE TABLE tbl_trophy_title (id INTEGER PRIMARY KEY, user_id INTEGER NOT NULL REFERENCES tbl_trophy_user(id) ON DELETE CASCADE, revision TEXT NOT NULL, trophy_title_id TEXT NOT NULL, status INTEGER NOT NULL, conf_file_revision INTEGER NOT NULL, data_file_revision INTEGER NOT NULL, trop_info_revision INTEGER NOT NULL, net_trans_file_revision INTEGER NOT NULL,trophies_conf_file_revision INTEGER, trophies_data_file_revision INTEGER, trophies_trop_info_revision INTEGER, trophies_net_trans_file_revision INTEGER, progress INTEGER, unlocked_trophy_num INTEGER, unlocked_platinum_num INTEGER, unlocked_gold_num INTEGER, unlocked_silver_num INTEGER, unlocked_bronze_num INTEGER, sync_req_num INTEGER, sync_pending_num INTEGER, time_last_synced TEXT,time_last_unlocked TEXT, time_last_update TEXT, time_last_update_uc TEXT,instsrc_type INTEGER, instsrc_attr INTEGER, instsrc_digest TEXT, icon_location INTEGER, platform INTEGER, trophy_set_version INTEGER, trophy_num INTEGER, platinum_num INTEGER, gold_num INTEGER, silver_num INTEGER, bronze_num INTEGER, platinum_set TEXT, gold_set TEXT, silver_set TEXT, bronze_set TEXT, group_num INTEGER, group_set TEXT, title TEXT, description TEXT);
CREATE TABLE tbl_trophy_group (id INTEGER PRIMARY KEY, title_id INTEGER NOT NULL REFERENCES tbl_trophy_title(id) ON DELETE CASCADE, trophy_title_id TEXT NOT NULL, progress INTEGER, unlocked_trophy_num INTEGER, unlocked_platinum_num INTEGER, unlocked_gold_num INTEGER, unlocked_silver_num INTEGER, unlocked_bronze_num INTEGER, time_last_unlocked TEXT, time_last_update TEXT, time_last_update_uc TEXT, groupid INTEGER NOT NULL, trophy_num INTEGER, platinum_num INTEGER, gold_num INTEGER, silver_num INTEGER, bronze_num INTEGER, platinum_set TEXT, gold_set TEXT, silver_set TEXT, bronze_set TEXT, title TEXT, description TEXT);
CREATE TABLE tbl_trophy_flag (id INTEGER PRIMARY KEY, title_id INTEGER NOT NULL REFERENCES tbl_trophy_title(id) ON DELETE CASCADE, revision TEXT NOT NULL, trophy_title_id TEXT NOT NULL, trophyid INTEGER NOT NULL, groupid INTEGER, visible INTEGER, unlocked INTEGER, unlock_attribute INTEGER, time_unlocked TEXT, time_unlocked_uc TEXT, grade INTEGER, hidden INTEGER, title TEXT, description TEXT);
CREATE INDEX idx_trophy_flag_title_id on tbl_trophy_flag(title_id);
"""

NET_SCHEMA = """
CREATE TABLE tbl_trophy_net_title (id INTEGER PRIMARY KEY, trophy_title_id TEXT NOT NULL, time_fetched TEXT);
CREATE TABLE tbl_trophy_net_flag (id INTEGER PRIMARY KEY, title_id INTEGER NOT NULL, trophyid INTEGER NOT NULL, earned_rate REAL, earned_count INTEGER);
CREATE TABLE tbl_trophy_net_viewed (id INTEGER PRIMARY KEY, np_account_id TEXT, time_viewed TEXT);
"""

def iso(t):
    return "0001-01-01T00:00:00.00Z" if not t else __import__("time").strftime("%Y-%m-%dT%H:%M:%S.00Z", __import__("time").gmtime(t))

# ---------------------------------------------------------------- invented games
# (npwr, title, palette, trophy specs...). A trophy spec is (name, description, grade, hidden, group)
def gen_trophies(rng, n, nouns, verbs, platinum=True, groups=((0, 1.0),)):
    out = []
    used = set()
    for i in range(n):
        for _ in range(50):
            nm = f"{rng.choice(verbs)} {rng.choice(nouns)}"
            if nm not in used:
                used.add(nm); break
        desc = rng.choice([
            "Finish the {x} without taking a hit.", "Find every hidden {x} in the old quarter.", "Beat {x} on the hardest setting.",
            "Collect {k} {x}.", "Complete the {x} chapter.", "Win {k} matches in a row.", "Craft a {x} from scrap.",
            "Reach the end of the {x} before the bell.", "Trade {k} {x} with travelling merchants.", "Be kind to the {x}."]).format(x=rng.choice(nouns).lower(), k=rng.choice([3, 5, 10, 25, 50, 100]))
        r = rng.random()
        grade = 4 if r < 0.62 else 3 if r < 0.88 else 2
        out.append([nm, desc, grade, rng.random() < 0.13, 0])
    if platinum:
        out[0][2] = 1
        out[0][0] = "Every Last One"
        out[0][1] = "Earn all other trophies."
        out[0][3] = False
    return out

GAMES = []

def add(npwr, title, pal, n, nouns, verbs, plat=True, earned=0.5, extra=(), name_fix=None, seed=0, last_days=3, span=300, shape=0):
    GAMES.append(dict(npwr=npwr, title=title, pal=pal, n=n, nouns=nouns, verbs=verbs, plat=plat, earned=earned, extra=extra, name_fix=name_fix, seed=seed, last_days=last_days, span=span, shape=shape))

N1 = ["Lantern", "Moth", "Hollow", "Ember", "Bell", "Well", "Ferryman", "Candle", "Keeper", "Marsh", "Vigil", "Crow", "Hearth", "Thorn"]
V1 = ["Light the", "Wake the", "Follow the", "Silence the", "Name the", "Carry the", "Return the"]
N2 = ["Comet", "Reactor", "Airlock", "Captain", "Relay", "Orbit", "Cargo", "Beacon", "Nebula", "Engineer", "Hull", "Signal"]
V2 = ["Repair the", "Dock at the", "Survive the", "Chart the", "Scan the", "Outrun the"]
N3 = ["Crown", "Kettle", "Duchess", "Pastry", "Tournament", "Cellar", "Herald", "Banquet", "Gauntlet", "Spoon", "Feast"]
V3 = ["Win the", "Bake a", "Host the", "Steal the", "Bow to the", "Serve the"]
N4 = ["Velvet", "Highway", "Neon", "Chicane", "Finish line", "Rival", "Tunnel", "Podium", "Drift", "Overtake"]
V4 = ["Master the", "Nail every", "Lap the", "Beat the", "Perfect the"]
N5 = ["Mortar", "Citadel", "Moon", "Sapper", "Rampart", "Trench", "Watchtower", "Fuse", "Garrison"]
V5 = ["Breach the", "Hold the", "Mine the", "Flood the", "Raise the"]
N6 = ["Tavern", "Pixel", "Barrel", "Minstrel", "Dice", "Quest", "Tankard", "Goblin", "Bard"]
V6 = ["Order a", "Roll the", "Sing the", "Recruit the", "Settle the"]
N7 = ["Ash", "Rally", "Gravel", "Hairpin", "Co-driver", "Checkpoint", "Mud", "Pace note"]
V7 = ["Tame the", "Finish the", "Brake for the", "Read the"]

add("NPWR20001_00", "Lantern Hollow", (232, 160, 60), 36, N1, V1, plat=True, earned=0.8, extra=[("The Drowned Quarter", 7, "dlc1"), ("Winter at the Well", 6, "dlc2")], seed=1, last_days=0, span=260)
add("NPWR20002_00", "Starship Mercy", (70, 150, 230), 24, N2, V2, plat=True, earned=0.7, seed=2, last_days=1, span=120, shape=1)
add("NPWR20003_00", "Kettle & Crown", (190, 70, 110), 45, N3, V3, plat=True, earned=0.68, seed=3, last_days=2, span=400, shape=2)
add("NPWR20004_00", "Velvet Drift", (150, 80, 220), 18, N4, V4, plat=True, earned=1.0, seed=4, last_days=9, span=60, shape=3)
add("NPWR20005_00", "Mortar Moon", (110, 190, 130), 54, N5, V5, plat=True, earned=0.12, seed=5, last_days=20, span=40, shape=4)
add("NPWR20006_00", "Pixel Tavern 2", (230, 120, 70), 30, N6, V6, plat=False, earned=0.0, seed=6, last_days=0, span=1, shape=5)
add("NPWR20007_00", "Ashfall Rally", (200, 80, 60), 33, N7, V7, plat=True, earned=0.86, seed=7, last_days=40, span=500, shape=6)
add("NPWR20008_00", "Μυστικά του Αιγαίου", (60, 170, 190), 14, ["Αρχιπέλαγος", "Φάρος", "Ναυτικός", "Σφουγγάρι", "Αμφορέας"], ["Βρες τον", "Σώσε τον", "Κέρδισε τον"], plat=False, earned=0.4, seed=8, last_days=15, span=70, shape=0)
add("NPWR20009_00", "ひかりの旅 (Journey of Light)", (240, 200, 90), 12, ["Lamp", "Shrine", "Fox", "Bridge"], ["Cross the", "Light the", "Greet the"], plat=True, earned=0.3, seed=9, last_days=60, span=90, shape=2)
add("NPWR20010_00", "A Very Long Name Indeed: The Chronicles of the Sunken Observatory and Other Misadventures", (130, 130, 150), 10, ["Orrery", "Lens", "Tide"], ["Align the", "Polish the"], plat=False, earned=0.5, seed=10, last_days=100, span=20, shape=1)

def symbol(d, kind, cx, cy, r, col):
    """draw a simple emblem (supersampled by the caller)"""
    if kind == 0:   # star
        pts = []
        for i in range(10):
            a = -math.pi / 2 + i * math.pi / 5
            rr = r if i % 2 == 0 else r * 0.42
            pts.append((cx + rr * math.cos(a), cy + rr * math.sin(a)))
        d.polygon(pts, fill=col)
    elif kind == 1:  # shield
        d.polygon([(cx - r * .8, cy - r * .7), (cx + r * .8, cy - r * .7), (cx + r * .8, cy + r * .1), (cx, cy + r), (cx - r * .8, cy + r * .1)], fill=col)
    elif kind == 2:  # diamond
        d.polygon([(cx, cy - r), (cx + r * .8, cy), (cx, cy + r), (cx - r * .8, cy)], fill=col)
    elif kind == 3:  # crown
        d.polygon([(cx - r, cy + r * .6), (cx - r, cy - r * .5), (cx - r * .5, cy), (cx, cy - r * .8), (cx + r * .5, cy), (cx + r, cy - r * .5), (cx + r, cy + r * .6)], fill=col)
    elif kind == 4:  # flame
        d.polygon([(cx, cy - r), (cx + r * .6, cy - r * .1), (cx + r * .5, cy + r * .7), (cx, cy + r), (cx - r * .5, cy + r * .7), (cx - r * .6, cy - r * .1), (cx - r * .15, cy + r * .1)], fill=col)
    elif kind == 5:  # key
        d.ellipse([cx - r, cy - r, cx - r * .1, cy + r * .0], fill=col)
        d.rectangle([cx - r * .3, cy - r * .22, cx + r, cy - r * .02], fill=col)
        d.rectangle([cx + r * .55, cy - r * .02, cx + r * .75, cy + r * .45], fill=col)
    elif kind == 6:  # heart
        d.pieslice([cx - r, cy - r * .9, cx, cy + r * .1], 180, 360, fill=col)
        d.pieslice([cx, cy - r * .9, cx + r, cy + r * .1], 180, 360, fill=col)
        d.polygon([(cx - r, cy - r * .3), (cx + r, cy - r * .3), (cx, cy + r)], fill=col)
    elif kind == 7:  # bolt
        d.polygon([(cx + r * .2, cy - r), (cx - r * .6, cy + r * .1), (cx - r * .05, cy + r * .1), (cx - r * .25, cy + r), (cx + r * .6, cy - r * .15), (cx + r * .05, cy - r * .15)], fill=col)
    else:           # ring
        d.ellipse([cx - r, cy - r, cx + r, cy + r], outline=col, width=int(r * .35))

def badge(pal, seed, size, grade, cover=False):
    S = 3
    n = size * S
    rng = random.Random(seed * 7919 + 13)
    img = Image.new("RGB", (n, n))
    px = img.load()
    c1 = tuple(int(v * rng.uniform(.45, .8)) for v in pal)
    c2 = tuple(min(255, int(v * rng.uniform(.9, 1.25))) for v in pal)
    ang = rng.uniform(0, math.pi * 2)
    for y in range(n):
        for x in range(n):
            t = ((x / n - .5) * math.cos(ang) + (y / n - .5) * math.sin(ang)) + .5
            t = max(0, min(1, t))
            px[x, y] = tuple(int(a + (b - a) * t) for a, b in zip(c1, c2))
    d = ImageDraw.Draw(img, "RGBA")
    # a few shapes in the background
    for _ in range(4 if not cover else 9):
        cx, cy, rr = rng.uniform(0, n), rng.uniform(0, n), rng.uniform(.1, .45) * n
        col = tuple(int(v * rng.uniform(.5, 1.3)) % 256 for v in pal) + (rng.randint(30, 80),)
        d.ellipse([cx - rr, cy - rr, cx + rr, cy + rr], fill=col)
    if not cover:
        medal = {1: (200, 215, 235), 2: (230, 190, 70), 3: (190, 195, 205), 4: (180, 120, 70)}[grade]
        d.ellipse([n * .18, n * .18, n * .82, n * .82], fill=(0, 0, 0, 90))
        d.ellipse([n * .16, n * .14, n * .80, n * .78], fill=medal + (255,), outline=(255, 255, 255, 180), width=3)
        d.ellipse([n * .24, n * .22, n * .72, n * .70], outline=(0, 0, 0, 70), width=3 * 2)
        symbol(d, rng.randint(0, 8), n * .48, n * .46, n * .17, (40, 30, 30, 235))
    else:
        for i in range(3):
            symbol(d, rng.randint(0, 8), n * rng.uniform(.25, .75), n * rng.uniform(.3, .7), n * rng.uniform(.12, .2), (255, 255, 255, 120))
    img = img.resize((size, size), Image.LANCZOS)
    return img

def build_trp(path, g, trophies):
    ents = []
    # a PS4 set's own cover is wider than it is tall (320 x 176); the trophies' pictures are square
    cover = badge(g["pal"], g["seed"], 320, 4, cover=True).crop((0, 72, 320, 248))
    def png(im):
        b = io.BytesIO(); im.save(b, "PNG"); return b.getvalue()
    ents.append(("ICON0.PNG", png(cover), 0))
    ents.append(("TROPCONF.SFM", b"<trophyconf/>", 3))
    for i, t in enumerate(trophies):
        ents.append((f"TROP{i:03d}.PNG", png(badge(g["pal"], g["seed"] * 100 + i, 240, t[2])), 0))
    head = bytearray(0x60 + 0x40 * len(ents))
    off = len(head)
    body = b""
    struct.pack_into(">IIQII", head, 0, 0xDCA24D00, 3, 0, len(ents), 0x40)
    for i, (nm, data, fl) in enumerate(ents):
        o = 0x60 + 0x40 * i
        head[o:o + len(nm)] = nm.encode()
        struct.pack_into(">QQI", head, o + 32, off + len(body), len(data), fl)
        body += data
    struct.pack_into(">Q", head, 8, len(head) + len(body))
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(bytes(head) + body)

def make_db(path, games, rng, with_net=False, net_path=None):
    for p in (path, net_path):
        if p and os.path.exists(p):
            os.remove(p)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    con = sqlite3.connect(path)
    con.executescript(LOCAL_SCHEMA)
    con.execute("INSERT INTO tbl_trophy_user(id,revision,status,data_file_revision) VALUES(1,'x',0,1)")
    net = None
    if with_net:
        net = sqlite3.connect(net_path)
        net.executescript(NET_SCHEMA)
    fid = 1000
    for gi, g in enumerate(games):
        rng2 = random.Random(g["seed"])
        tl = gen_trophies(rng2, g["n"], g["nouns"], g["verbs"], g["plat"])
        groups = [(0, None)]
        for gname, cnt, _k in g["extra"]:
            gid = len(groups)
            groups.append((gid, gname))
            for j in range(cnt):
                nm = f"{rng2.choice(g['verbs'])} {rng2.choice(g['nouns'])}"
                tl.append([nm, f"Extra pack task {j + 1}.", rng2.choice([4, 4, 3, 2]), False, gid])
        if g["n"] > 0 and tl and not g["plat"]:
            pass
        title_id = gi + 1
        # who is earned: a prefix-ish pattern with gaps, platinum last
        e = g["earned"]
        flags = []
        order = list(range(len(tl)))
        rng2.shuffle(order)
        k_earn = int(round(len(tl) * e))
        earned_idx = set(order[:k_earn])
        if g["plat"] and e >= 1.0:
            earned_idx = set(range(len(tl)))
        elif g["plat"]:
            earned_idx.discard(0)
        if e <= 0:
            earned_idx = set()
        t_last = NOW - g["last_days"] * 86400 - rng2.randint(0, 40000)
        t_first = t_last - g["span"] * 86400
        times = sorted(rng2.randint(int(t_first), int(t_last)) for _ in earned_idx)
        idx_sorted = sorted(earned_idx, key=lambda i: (i == 0, rng2.random()))
        when = {}
        for i, tm in zip(idx_sorted, times):
            when[i] = tm
        if 0 in earned_idx and g["plat"]:
            when[0] = t_last
        nplat = sum(1 for t in tl if t[2] == 1)
        counts = {1: 0, 2: 0, 3: 0, 4: 0}
        for i, t in enumerate(tl):
            if i in earned_idx:
                counts[t[2]] += 1
        con.execute("INSERT INTO tbl_trophy_title(id,user_id,revision,trophy_title_id,status,conf_file_revision,data_file_revision,trop_info_revision,net_trans_file_revision,progress,unlocked_trophy_num,trophy_num,title,description) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?)",
                    (title_id, 1, "r", g["npwr"], 0, 1, 1, 1, 1, int(len(earned_idx) * 100 / len(tl)), len(earned_idx), len(tl), g["title"], "Trophies"))
        for gid, gname in groups:
            if gname:
                con.execute("INSERT INTO tbl_trophy_group(id,title_id,trophy_title_id,groupid,title,description) VALUES(?,?,?,?,?,?)", (gi * 10 + gid, title_id, g["npwr"], gid, gname, ""))
        for i, t in enumerate(tl):
            fid += 1
            ge = i in earned_idx
            con.execute("INSERT INTO tbl_trophy_flag(id,title_id,revision,trophy_title_id,trophyid,groupid,visible,unlocked,unlock_attribute,time_unlocked,time_unlocked_uc,grade,hidden,title,description) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)",
                        (fid, title_id, "r", g["npwr"], i, t[4] if t[4] else -1, 1 if (ge or not t[3]) else 0, 1 if ge else 0, 0, iso(when.get(i)) if ge else iso(0), iso(when.get(i)) if ge else iso(0), t[2], 1 if t[3] else 0, t[0], t[1]))
            if net is not None:
                u = rng2.random()
                rate = round(max(0.1, (u ** 2.6) * 97), 1) if t[2] != 1 else round(rng2.uniform(1.0, 9.0), 1)
                net.execute("INSERT INTO tbl_trophy_net_flag(title_id,trophyid,earned_rate,earned_count) VALUES(?,?,?,?)", (title_id, i, rate, int(rate * 5000)))
        if net is not None:
            net.execute("INSERT INTO tbl_trophy_net_title(id,trophy_title_id) VALUES(?,?)", (title_id, g["npwr"]))
        yield g, tl
    con.commit(); con.close()
    if net is not None:
        net.commit(); net.close()

def main():
    root = sys.argv[1]
    rng = random.Random(5)
    base = os.path.join(root, "user/home/10000000/trophy/db")
    packs = {}
    for g, tl in make_db(os.path.join(base, "trophy_local.db"), GAMES, rng, with_net=True, net_path=os.path.join(base, "trophy_net.db")):
        packs[g["npwr"]] = (g, tl)
    # second profile
    base2 = os.path.join(root, "user/home/10000001/trophy/db")
    second = [dict(GAMES[1], seed=21), dict(GAMES[3], seed=22)]
    for gg, n in zip(second, ("NPWR30001_00", "NPWR30002_00")):
        gg["npwr"] = n
    for g, tl in make_db(os.path.join(base2, "trophy_local.db"), second, rng):
        packs[g["npwr"]] = (g, tl)
    for npwr, (g, tl) in packs.items():
        build_trp(os.path.join(root, "user/trophy/conf", npwr, "TROPHY.TRP"), g, tl)
    # a set whose pack is missing, to see the stand-in art
    os.remove(os.path.join(root, "user/trophy/conf/NPWR20007_00/TROPHY.TRP"))
    os.makedirs(os.path.join(root, "data/trophybook"), exist_ok=True)
    os.makedirs(os.path.join(root, "mnt/usb0"), exist_ok=True)
    print("fake console ready in", root)

main()
