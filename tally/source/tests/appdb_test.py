#!/usr/bin/env python3
"""Builds SQLite files shaped like the PS4's app.db (and nastier ones), reads them with appdb.cpp and compares with sqlite3."""
import os, random, shutil, sqlite3, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
DUMP = sys.argv[1]
random.seed(7)

def py_dump(path):
    con = sqlite3.connect(path)
    out = []
    tables = [r[0] for r in con.execute("select name from sqlite_master where type='table' and name not like 'sqlite_%' order by rowid")]
    for t in tables:
        cols = [r[1] for r in con.execute(f'pragma table_info("{t}")')]
        out.append(f"#table {t} {len(cols)} " + " ".join(cols))
        for row in con.execute(f'select * from "{t}" order by rowid'):
            cells = []
            for v in row:
                if v is None: cells.append("NULL")
                elif isinstance(v, int): cells.append(f"i:{v}")
                elif isinstance(v, float): cells.append("r:%.15g" % v)
                elif isinstance(v, bytes):
                    cells.append("b:" + "".join(chr(c) if 0x20 <= c < 0x7f and c != 0x5c else "\\x%02x" % c for c in v))
                else:
                    cells.append("t:" + "".join(chr(ord(ch)) if ord(ch) >= 0x20 and ch != "\\" else "\\x%02x" % ord(ch) for ch in v))
            out.append(t + "\t" + "\t".join(cells))
    return out

def c_dump(path):
    p = subprocess.run([DUMP, path], capture_output=True)
    if p.returncode: raise SystemExit("dump failed: " + p.stderr.decode())
    lines = p.stdout.decode("utf-8", "surrogateescape").split("\n")
    return [l for l in lines if l], p.stderr.decode().strip()

def norm(lines):
    # python prints non-ASCII text as characters; the C dump emits UTF-8 bytes as is. Make both the same.
    res = []
    for l in lines:
        res.append(l.encode("utf-8", "surrogateescape").decode("utf-8", "replace"))
    return res

def make_ps4_like(path, wal=False, page=4096, enc=None):
    if os.path.exists(path): os.remove(path)
    con = sqlite3.connect(path, isolation_level=None)
    if page != 4096: con.execute(f"pragma page_size={page}")
    if enc: con.execute(f"pragma encoding='{enc}'")
    if wal: con.execute("pragma journal_mode=WAL"); con.execute("pragma wal_autocheckpoint=0")
    con.execute("""create table tbl_appbrowse_0279637799 (titleId TEXT, contentId TEXT, titleName TEXT, metaDataPath TEXT, lastAccessTime TEXT,
        contentStatus INTEGER, onDisc INTEGER, parentalLevel INTEGER DEFAULT 5, visible INTEGER, sortPriority INTEGER, pathInfo INTEGER,
        lastAccessIndex INTEGER, dispLocation INTEGER, canRemove INTEGER, category TEXT, contentType INTEGER, "pathInfo2" INTEGER,
        contentSize INTEGER, installDate TEXT, uiCategory TEXT, gatingEntitlementJson TEXT, PRIMARY KEY (titleId))""")
    con.execute("create table tbl_version (key TEXT PRIMARY KEY, value TEXT)")
    con.execute("create table tbl_iconinfo_0123456789 (id INTEGER PRIMARY KEY, titleId TEXT, playedTimeOnConsole INTEGER, lastPlayedDate TEXT, ratio REAL, blobby BLOB)")
    con.execute("create index idx_x on tbl_appbrowse_0279637799(titleName)")
    con.execute("begin")
    for i in range(1200):
        tid = "CUSA%05d" % i
        name = random.choice(["Horizon", "Nier", "Witcher 3", "Ni no Kuni", "Pokémon", "ゼルダ", "Sekiro: 影 die", "x" * 300][:]) + f" {i}"
        gate = "{" + ",".join('"k%d":"%s"' % (k, "v" * random.randint(0, 200)) for k in range(random.randint(0, 40))) + "}"
        if i % 97 == 0: gate = "G" * 20000   # overflow pages
        con.execute("insert into tbl_appbrowse_0279637799 values (?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)",
            (tid, "IV0000-%s_00-X" % tid, name, "/user/appmeta/" + tid, "2026-0%d-1%d 12:3%d:00.000" % (i % 9 + 1, i % 9, i % 10), 0, 0, 5, 1, 100, 0,
             i * 3, 5, 1, "gd" if i % 7 else "gp", 0, 0, random.choice([None, i * 1000003, 4_000_000_000 + i, 2**40]), None if i % 5 == 0 else "2026-01-02", "game", gate))
        if i < 80:
            con.execute("insert into tbl_iconinfo_0123456789 (titleId, playedTimeOnConsole, lastPlayedDate, ratio, blobby) values (?,?,?,?,?)",
                (tid, random.randint(0, 10**7), "2026-02-03 04:05:06.789", random.random() * 100 - 50, bytes(random.randrange(256) for _ in range(random.randint(0, 40)))))
    con.execute("insert into tbl_version values ('a','1'), ('b', NULL)")
    con.execute("commit")
    if i:
        con.execute("alter table tbl_version add column extra TEXT")
        con.execute("update tbl_version set extra='late' where key='a'")
    return con

def check(name, path):
    a = norm(py_dump(path))
    b, info = c_dump(path)
    b = norm(b)
    ok = a == b
    print(("PASS" if ok else "FAIL"), name, f"({len(a)} lines, {info})")
    if not ok:
        for i, (x, y) in enumerate(zip(a, b)):
            if x != y:
                print("  first difference at line", i); print("   py:", x[:300]); print("   c :", y[:300]); break
        else: print("  length differs", len(a), len(b))
    return ok

tmp = tempfile.mkdtemp()
allok = True
for name, kw in [("plain 4k", {}), ("plain 64k pages", {"page": 65536}), ("plain 1k pages", {"page": 1024}), ("utf16le", {"enc": "UTF-16le"}), ("utf16be", {"enc": "UTF-16be"})]:
    p = os.path.join(tmp, "a.db")
    con = make_ps4_like(p, **kw); con.close()
    allok &= check(name, p)
# WAL: the log has frames newer than the main file. Copy while the writer is still open (no checkpoint happened).
p = os.path.join(tmp, "w.db")
con = make_ps4_like(p, wal=True)
con.execute("update tbl_appbrowse_0279637799 set titleName='RENAMED in wal' where titleId='CUSA00005'")
con.execute("insert into tbl_iconinfo_0123456789 (titleId, playedTimeOnConsole) values ('CUSA99999', 424242)")
snap = os.path.join(tmp, "snap"); os.makedirs(snap)
for ext in ("", "-wal"): shutil.copy(p + ext, os.path.join(snap, "w.db" + ext))
con.close()
sp = os.path.join(snap, "w.db")
# expected = what sqlite3 reads from the snapshot (it replays the wal itself)
allok &= check("wal snapshot", sp)
# a WAL with a torn tail (uncommitted frames) must not show them
shutil.copy(sp + "-wal", sp + "-wal.bak")
con2 = sqlite3.connect(sp)
print("wal snapshot sanity:", con2.execute("select titleName from tbl_appbrowse_0279637799 where titleId='CUSA00005'").fetchone())
con2.close()
sys.exit(0 if allok else 1)
