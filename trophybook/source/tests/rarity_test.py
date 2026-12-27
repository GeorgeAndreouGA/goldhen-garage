#!/usr/bin/env python3
"""Trophy Book's rarity reader against the shapes trophy_net.db could have (nobody has documented the real one):
bin/trophy_dump <fake console>.  Each case builds its own trophy_net.db beside a copy of the made-up trophy_local.db."""
import os, shutil, sqlite3, subprocess, sys, tempfile

dump, fake = sys.argv[1], sys.argv[2]
local = os.path.join(fake, "user/home/10000000/trophy/db/trophy_local.db")
c = sqlite3.connect(local)
titles = c.execute("SELECT id, trophy_title_id FROM tbl_trophy_title ORDER BY id").fetchall()
flags = c.execute("SELECT title_id, trophyid FROM tbl_trophy_flag ORDER BY id").fetchall()
npwr_of = dict(titles)
c.close()

def rate_of(k):                     # a share of players, one decimal, mostly not whole
    return round(0.3 + (k * 7.31) % 96, 1)

fails = 0

def run(what, build, expect):
    """build(cursor) fills trophy_net.db; expect(k) is the number trophy k must show (-1 = none)."""
    global fails
    with tempfile.TemporaryDirectory() as root:
        d = os.path.join(root, "user/home/10000000/trophy/db")
        os.makedirs(d)
        shutil.copy(local, d)
        net = sqlite3.connect(os.path.join(d, "trophy_net.db"))
        build(net.cursor())
        net.commit()
        net.close()
        out = subprocess.run([dump], env=dict(os.environ, TROPHYBOOK_ROOT=root), capture_output=True, text=True, check=True).stdout
    got = {}
    for l in out.splitlines():
        if l.startswith("T "):
            f = l[2:].split("|")
            got[(f[0], int(f[1]))] = float(f[-1])
    bad = [(k, got.get((npwr_of[t], i)), expect(k)) for k, (t, i) in enumerate(flags)
           if abs(got.get((npwr_of[t], i), -9) - expect(k)) > 0.06]
    if bad:
        fails += 1
        print(f"  FAIL  {what}: {len(bad)}/{len(flags)} wrong, e.g. trophy {bad[0][0]} shows {bad[0][1]}, not {bad[0][2]}")
    else:
        print(f"  ok    {what}")

def title_table(cur):
    cur.execute("CREATE TABLE tbl_trophy_net_title (id INTEGER PRIMARY KEY, trophy_title_id TEXT NOT NULL)")
    cur.executemany("INSERT INTO tbl_trophy_net_title VALUES(?,?)", titles)

def flag_table(cur, cols, values):
    cur.execute(f"CREATE TABLE tbl_trophy_net_flag (id INTEGER PRIMARY KEY, title_id INTEGER, trophyid INTEGER, {cols})")
    n = 2 + len(values(0))
    cur.executemany(f"INSERT INTO tbl_trophy_net_flag VALUES(NULL,{','.join('?' * n)})",
                    [(t, i, *values(k)) for k, (t, i) in enumerate(flags)])

def plain(cur):
    title_table(cur)
    flag_table(cur, "earned_rate REAL", lambda k: (rate_of(k),))

def as_text(cur):
    title_table(cur)
    flag_table(cur, "trophy_rare INTEGER, trophy_earned_rate TEXT", lambda k: (k % 4, "%.1f" % rate_of(k)))

def tiers_only(cur):
    title_table(cur)
    flag_table(cur, "trophy_rare INTEGER", lambda k: (k % 4,))

def whole_numbers(cur):
    title_table(cur)
    flag_table(cur, "earned_percent INTEGER", lambda k: (1 + k % 97,))

def decoy(cur):
    # a second table with its own id + trophy_title_id (made later, so a careless reader believes it last)
    title_table(cur)
    flag_table(cur, "earned_rate REAL", lambda k: (rate_of(k),))
    cur.execute("CREATE TABLE tbl_trophy_net_icon (id INTEGER PRIMARY KEY, trophy_title_id TEXT)")
    cur.executemany("INSERT INTO tbl_trophy_net_icon VALUES(?,?)",
                    [(tid, titles[(j + 1) % len(titles)][1]) for j, (tid, _) in enumerate(titles)])

run("rates as numbers", plain, rate_of)
run("rates kept as text, next to a grade column", as_text, rate_of)
run("only grades (0 to 3): no percentages are invented", tiers_only, lambda k: -1)
run("whole-number percentages", whole_numbers, lambda k: 1 + k % 97)
run("another table's ids do not override the title table", decoy, rate_of)
sys.exit(1 if fails else 0)
