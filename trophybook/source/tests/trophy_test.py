#!/usr/bin/env python3
"""Checks the app's trophy reader against sqlite3 on a made-up console: bin/trophy_dump <root>."""
import os, sqlite3, subprocess, sys, time

dump, root = sys.argv[1], sys.argv[2]
env = dict(os.environ, TROPHYBOOK_ROOT=root)
out = subprocess.run([dump], env=env, capture_output=True, text=True, check=True).stdout
lines = out.splitlines()
mine = {}
for l in lines:
    if l.startswith("T "):
        f = l[2:].split("|")
        mine[(f[0], int(f[1]))] = f
fails = 0
total = 0
def iso(s):
    if s.startswith("0001"): return 0
    import calendar
    return calendar.timegm(time.strptime(s[:19], "%Y-%m-%dT%H:%M:%S"))
for user in sorted(os.listdir(os.path.join(root, "user/home"))):
    db = os.path.join(root, "user/home", user, "trophy/db/trophy_local.db")
    c = sqlite3.connect(db)
    for npwr, tid, grp, unl, tu, grade, hidden, name, desc in c.execute("SELECT trophy_title_id, trophyid, groupid, unlocked, time_unlocked, grade, hidden, title, description FROM tbl_trophy_flag"):
        total += 1
        f = mine.get((npwr, tid))
        want = [npwr, str(tid), str(grp), str(grade), str(hidden), str(unl), str(iso(tu) if unl else 0), name, desc]
        # groupid -1 stays -1; the reader keeps it as is
        if f is None or f[:9] != want:
            fails += 1
            if fails < 6: print("MISMATCH", npwr, tid, f and f[:9], want)
print(f"{total - fails}/{total} trophies match sqlite3")
# rarity: the made-up net db has earned_rate per (title_id, trophyid)
net = os.path.join(root, "user/home/10000000/trophy/db/trophy_net.db")
if os.path.exists(net):
    c = sqlite3.connect(net)
    bad = 0; n = 0
    for npwr, tid, rate in c.execute("SELECT t.trophy_title_id, f.trophyid, f.earned_rate FROM tbl_trophy_net_flag f JOIN tbl_trophy_net_title t ON t.id=f.title_id"):
        n += 1
        f = mine.get((npwr, tid))
        if f is None or abs(float(f[9]) - rate) > 0.06: bad += 1
    print(f"{n - bad}/{n} rarity numbers found through trophy_net.db")
    fails += bad
pics = [l for l in lines if l.startswith("PIC ")]
missing = [l for l in pics if "cover=0" in l]
print(f"{len(pics) - len(missing)}/{len(pics)} sets have pictures ({len(missing)} without a pack, expected 1)")
# a 320 x 176 cover in a 120 square fills 66 rows: it is not stretched to the full square
wide = [l for l in pics if "cover=0" not in l]
shaped = [l for l in wide if l.endswith("rows=66")]
print(f"{len(shaped)}/{len(wide)} covers keep their wide shape")
sys.exit(1 if fails or len(missing) != 1 or len(shaped) != len(wide) else 0)
