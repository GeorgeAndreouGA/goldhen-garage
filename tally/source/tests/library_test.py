#!/usr/bin/env python3
"""Checks that Tally finds the games in app.db files shaped like a real PS4's.

The real console keeps one browse table PER USER, named tbl_appbrowse_<10-digit user id> (columns as in Apollo's appdb_rebuild:
https://github.com/bucanero/apollo-ps4/blob/main/source/sqlite_db.c), and the titles' names and categories again in tbl_appinfo
(titleId, key, val). Tally 1.00 and 1.01 only looked for a table called plain tbl_appbrowse and so found no games on a real console.
  usage: library_test.py <bin/library_dump>
"""
import os, shutil, sqlite3, struct, subprocess, sys, tempfile

DUMP = sys.argv[1]
COLS = ("titleId TEXT, contentId TEXT, titleName TEXT, metaDataPath TEXT, lastAccessTime TEXT, contentStatus INTEGER, onDisc INTEGER, parentalLevel INTEGER, "
        "visible INTEGER, sortPriority INTEGER, pathInfo INTEGER, lastAccessIndex INTEGER, dispLocation INTEGER, canRemove INTEGER, category TEXT, contentType INTEGER, "
        "pathInfo2 INTEGER, presentBoxStatus INTEGER, entitlement INTEGER, thumbnailUrl TEXT, lastUpdateTime TEXT, playableDate TEXT, contentSize INTEGER, "
        "installDate TEXT, platform INTEGER, uiCategory TEXT, skuId TEXT, disableLiveDetail INTEGER, linkType INTEGER, linkUri TEXT, serviceIdAddCont1 TEXT, "
        "serviceIdAddCont2 TEXT, serviceIdAddCont3 TEXT, serviceIdAddCont4 TEXT, serviceIdAddCont5 TEXT, serviceIdAddCont6 TEXT, serviceIdAddCont7 TEXT, "
        "folderType INTEGER, folderInfo TEXT, parentFolderId TEXT, positionInFolder INTEGER, activeDate TEXT, entitlementTitleName TEXT, hddLocation INTEGER, "
        "externalHddAppStatus INTEGER, entitlementIdKamaji TEXT, mTime TEXT, PRIMARY KEY (titleId)")

fails = 0
def check(ok, what):
    global fails
    print(("PASS " if ok else "FAIL ") + what)
    if not ok: fails += 1

def browse_row(con, table, tid, name, cat="gd", last="2026-12-01 20:00:00.000", size=1_000_000, inst="2026-01-02 10:00:00.000", visible=1):
    con.execute(f"insert into {table} (titleId, contentId, titleName, metaDataPath, lastAccessTime, visible, category, contentSize, installDate) values (?,?,?,?,?,?,?,?,?)",
                (tid, f"IV0000-{tid}_00-X", name, f"/user/appmeta/{tid}", last, visible, cat, size, inst))

def appinfo(con, tid, **kv):
    for k, v in kv.items(): con.execute("insert into tbl_appinfo (titleId, key, val) values (?,?,?)", (tid, k, v))

def sfo(title, tid, cat="gd"):
    keys, vals = [b"CATEGORY", b"TITLE", b"TITLE_ID"], [cat.encode() + b"\0", title.encode() + b"\0", tid.encode() + b"\0"]
    ktab = b"".join(k + b"\0" for k in keys); koffs = [0, len(keys[0]) + 1, len(keys[0]) + len(keys[1]) + 2]
    while len(ktab) % 4: ktab += b"\0"
    ent, data = b"", b""
    for i, v in enumerate(vals):
        ent += struct.pack("<HHIII", koffs[i], 0x0204, len(v), 128, len(data)); data += v + b"\0" * (128 - len(v))
    kt_off = 20 + len(ent)
    return struct.pack("<4sIIII", b"\0PSF", 0x101, kt_off, kt_off + len(ktab), len(keys)) + ent + ktab + data

def make(root, kind):
    shutil.rmtree(root, ignore_errors=True)
    os.makedirs(f"{root}/system_data/priv/mms")
    con = sqlite3.connect(f"{root}/system_data/priv/mms/app.db")
    con.execute("create table tbl_appinfo (titleId TEXT, key TEXT, val TEXT, PRIMARY KEY (titleId, key))")
    con.execute("create table tbl_version (key TEXT PRIMARY KEY, value TEXT)")
    if kind in ("real", "real_wal_free"):
        # two users on the console; george's id 0x10aaf327 = 279637799. Games are shared, last played differs per user.
        for tbl in ("tbl_appbrowse_0279637799", "tbl_appbrowse_0123456789"):
            con.execute(f"create table {tbl} ({COLS})")
        a, b = "tbl_appbrowse_0279637799", "tbl_appbrowse_0123456789"
        browse_row(con, a, "CUSA00001", "Lanternfall", last="2026-12-10 21:00:00.000", size=41 * 2**30)
        browse_row(con, b, "CUSA00001", "Lanternfall", last="2026-12-18 09:30:00.000", size=41 * 2**30)
        browse_row(con, a, "CUSA00002", "Salt Road", last="2026-11-02 18:00:00.000")
        browse_row(con, b, "CUSA00003", "Gravel & Gold (only user two)")
        browse_row(con, a, "EMBR00001", "emby_ps4", last="2026-12-12 12:00:00.000")   # homebrew with a 4+5 id
        browse_row(con, a, "NPXS20001", "Internet Browser", cat="gda")                # system app: left out
        browse_row(con, a, "CUSA00004", "Hidden Thing", visible=0)                     # hidden from the home screen: left out
        browse_row(con, a, "CUSA00005", "Season Pass", cat="ac")                        # add-on: left out
        browse_row(con, a, "CUSA00006", "Patch Only", cat="gp")                         # patch: left out
        browse_row(con, a, "CUSA00007", "TubeView", cat="gde")                           # a video app, not a game
        browse_row(con, b, "CUSA00008", "Web Telly", cat="gdk")                          # a web video app
        for t, n in (("CUSA00001", "Lanternfall"), ("CUSA00002", "Salt Road"), ("CUSA00003", "Gravel & Gold (only user two)")):
            appinfo(con, t, TITLE=n, CATEGORY="gd")
        con.execute("create table tbl_iconinfo_0279637799 (id INTEGER PRIMARY KEY, titleId TEXT, lastPlayedDate TEXT)")   # no play time column, as on a real PS4
        want = {"CUSA00001": ("Lanternfall", "2026-12-18 09:30:00"), "CUSA00002": ("Salt Road", "2026-11-02 18:00:00"),
                "CUSA00003": ("Gravel & Gold (only user two)", None), "EMBR00001": ("emby_ps4", None), "CUSA00007": ("TubeView", None), "CUSA00008": ("Web Telly", None)}
    elif kind == "legacy":
        con.execute(f"create table tbl_appbrowse ({COLS})")
        browse_row(con, "tbl_appbrowse", "CUSA00001", "Lanternfall", last="2026-12-10 21:00:00.000")
        browse_row(con, "tbl_appbrowse", "CUSA00002", "Salt Road")
        want = {"CUSA00001": ("Lanternfall", None), "CUSA00002": ("Salt Road", None)}
    elif kind == "appinfo_only":
        # a firmware whose browse table is called something we have never seen: the title list in tbl_appinfo still tells the games
        con.execute("create table tbl_somethingelse (a TEXT, b TEXT)")
        for t, n, c in (("CUSA00001", "Lanternfall", "gd"), ("CUSA00002", "Salt Road", "gd"), ("CUSA00009", "Update", "gp"), ("CUSA00008", "DLC", "ac"), ("NPXS20001", "Browser", "gda"), ("CUSA00007", "TubeView", "gde")):
            appinfo(con, t, TITLE=n, CATEGORY=c)
        want = {"CUSA00001": ("Lanternfall", None), "CUSA00002": ("Salt Road", None), "CUSA00007": ("TubeView", None)}
    elif kind == "folders_only":
        # no game list in the database at all: the installed folders and their param.sfo name the games
        con.execute("create table tbl_somethingelse (a TEXT, b TEXT)")
        for t, n, c in (("CUSA00001", "Lanternfall", "gd"), ("CUSA00002", "Salt Road", "gd"), ("CUSA00007", "TubeView", "gde")):
            os.makedirs(f"{root}/user/app/{t}"); open(f"{root}/user/app/{t}/app.pkg", "wb").write(b"x" * 1000)
            os.makedirs(f"{root}/system_data/priv/appmeta/{t}"); open(f"{root}/system_data/priv/appmeta/{t}/param.sfo", "wb").write(sfo(n, t, c))
        os.makedirs(f"{root}/user/app/NPXS20001")
        want = {"CUSA00001": ("Lanternfall", None), "CUSA00002": ("Salt Road", None), "CUSA00007": ("TubeView", None)}
    con.commit(); con.close()
    return want

def parse_time(s):
    import calendar, time
    return calendar.timegm(time.strptime(s, "%Y-%m-%d %H:%M:%S"))

def run(kind):
    root = tempfile.mkdtemp(prefix="tally-lib-")
    try:
        want = make(root, kind)
        p = subprocess.run([DUMP, root], capture_output=True)
        if p.returncode: check(False, f"{kind}: dump failed: {p.stderr.decode()}"); return
        out = p.stdout.decode().splitlines()
        got = {}
        head = next((l for l in out if l.startswith("db_ok=")), "")
        for l in out:
            if l.startswith("game\t"):
                f = l.split("\t"); got[f[1]] = (f[2], int(f[3]), int(f[4]), int(f[5]), f[8])
        check(head.startswith("db_ok=1"), f"{kind}: database opened")
        check(set(got) == set(want), f"{kind}: games are exactly {sorted(want)} (found {sorted(got)})")
        apps = {t for t in got if got[t][4] == "1"}
        want_apps = {t for t in want if t in ("CUSA00007", "CUSA00008")}
        check(apps == want_apps, f"{kind}: video apps are marked as apps, games are not (marked {sorted(apps)})")
        for tid, (name, last) in want.items():
            if tid in got:
                check(got[tid][0] == name, f"{kind}: {tid} is called '{name}' (found '{got[tid][0]}')")
                if last: check(got[tid][1] == parse_time(last), f"{kind}: {tid} last played {last}")
        if kind == "real":
            check(got.get("CUSA00001", ("", 0, 0, 0))[3] == 41 * 2**30, f"{kind}: size of Lanternfall is read")
            check(any(l.startswith("table tbl_appbrowse_0279637799") for l in out), f"{kind}: the per-user table is listed for the Notes card")
            check("play=0" in head, f"{kind}: no console play time (the PS4 keeps none)")
    finally:
        shutil.rmtree(root, ignore_errors=True)

for k in ("real", "legacy", "appinfo_only", "folders_only"): run(k)
print("library tests:", "PASS" if not fails else f"{fails} FAILED")
sys.exit(1 if fails else 0)
