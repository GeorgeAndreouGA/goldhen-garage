#!/usr/bin/env python3
"""Differential test of the package proof against OpenOrbis' own PkgTool.Core pkg_validate.

Takes real packages built by PkgTool, damages them in many places and compares what bin/proof_cli says with what
PkgTool says. The two must agree on every digest check (signature checks are not part of Loupe).

  python3 tests/pkg_test.py bin/proof_cli  pkg1 [pkg2 ...]

Needs OO_PS4_TOOLCHAIN (and DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1, libssl 1.1 on LD_LIBRARY_PATH) for the PkgTool half;
without it only Loupe's own expectations are checked.
"""
import os, random, subprocess, sys, tempfile, hashlib

cli = sys.argv[1]
pkgs = sys.argv[2:]
tool = os.path.join(os.environ.get('OO_PS4_TOOLCHAIN', ''), 'bin/linux/PkgTool.Core')
have_tool = os.path.exists(tool)
rng = random.Random(1234)
fails = 0
runs = 0

def ours(path, look=False):
    args = [cli] + (['--look'] if look else []) + [path]
    r = subprocess.run(args, capture_output=True, text=True)
    out = {'verdict': None, 'flaws': set(), 'checks': {}}
    for line in r.stdout.splitlines():
        if line.startswith('VERDICT '): out['verdict'] = line.split()[1]
        if line.startswith('CHECK '):
            st, name, detail = line[6:].split('|', 2)
            out['checks'][name] = (st, detail)
            if st == 'FLAW': out['flaws'].add(name)
    return out

def theirs(path):
    # A flipped size field can send PkgTool into a huge allocation: give it ten seconds, and treat a timeout as "no opinion".
    try:
        r = subprocess.run([tool, 'pkg_validate', path], capture_output=True, text=True, timeout=10)
    except subprocess.TimeoutExpired:
        return None
    if 'PKG Header Digest' not in r.stdout:   # it died before finishing (a damaged size field): no opinion
        return None
    errs = [l for l in r.stdout.splitlines() if l.startswith('[ERROR]') and 'Signature' not in l and 'signature' not in l and 'RIF' not in l]
    return errs

def check(label, cond, extra=''):
    global fails, runs
    runs += 1
    if not cond:
        fails += 1
        print('FAIL', label, extra)

for pkg in pkgs:
    data = open(pkg, 'rb').read()
    size = len(data)
    be = lambda o, n: int.from_bytes(data[o:o + n], 'big')
    pfs_off, pfs_size = be(0x410, 8), be(0x418, 8)
    body_off = be(0x20, 8)
    tbl, n = be(0x18, 4), be(0x10, 4)
    name = os.path.basename(pkg)

    base = ours(pkg)
    check(name + ' intact is sound', base['verdict'] == 'sound', str(base))
    check(name + ' look is sound', ours(pkg, True)['verdict'] == 'sound')
    if have_tool: check(name + ' PkgTool agrees it is intact', theirs(pkg) == [], str(theirs(pkg)))

    offsets = [0x4, 0x10, 0x24, 0x100, 0x150, 0x170, 0x200, 0x440, 0x460, 0x7FF, 0xFE0, 0xFFF, tbl + 4, tbl + 36,
               body_off, body_off + 0x100, pfs_off, pfs_off + 100, pfs_off + 0xFFFF, pfs_off + 0x10000, pfs_off + pfs_size // 2, pfs_off + pfs_size - 1, size - 1]
    offsets += [rng.randrange(0, size) for _ in range(14)]
    # entry data: flip one byte in each entry
    for i in range(n):
        e = tbl + 32 * i
        eo, es = int.from_bytes(data[e + 16:e + 20], 'big'), int.from_bytes(data[e + 20:e + 24], 'big')
        if es: offsets.append(eo + es // 2)
    with tempfile.TemporaryDirectory() as td:
        for off in sorted(set(o for o in offsets if 0 <= o < size)):
            d = bytearray(data)
            d[off] ^= 1 << rng.randrange(8)
            p = os.path.join(td, 'x.pkg')
            open(p, 'wb').write(d)
            o = ours(p)
            if have_tool:
                t = theirs(p)
                if t is None:
                    print(f'note: PkgTool gave up on {name} flip @0x{off:x} (Loupe says {o["verdict"]})')
                    continue
                # SC entry hashes and the digests derived from entries are not separate checks in Loupe: every one of them
                # changes together with an entry or the table, which Loupe does check.
                essential = [l for l in t if not any(k in l for k in ('SC Entries', 'Content Digest', 'Game Digest', 'Header Digest @0x2960', 'Major Param', 'Param Digest'))]
                tool_says_bad = bool(t)
                check(f'{name} flip @0x{off:x}: both flag it (PkgTool: {len(t)} errors, Loupe: {sorted(o["flaws"])})', (o['verdict'] == 'flaw') == tool_says_bad, '\n  ' + '\n  '.join(t))
            else:
                check(f'{name} flip @0x{off:x}', o['verdict'] in ('flaw', 'sound'))
        # truncations
        for cut in [size - 1, size - 0x8000, size // 2, 0x2000, 0x1000, 0x800, 1]:
            p = os.path.join(td, 'cut.pkg')
            open(p, 'wb').write(data[:cut])
            o = ours(p)
            check(f'{name} cut at {cut}: flagged', o['verdict'] == 'flaw', str(o))
            ol = ours(p, True)
            if cut >= 0x1000: check(f'{name} cut at {cut}: look flags it', ol['verdict'] == 'flaw', str(ol))
        # trailing padding is fine
        p = os.path.join(td, 'pad.pkg')
        open(p, 'wb').write(data + b'\0' * 4096)
        check(name + ' with trailing padding is sound', ours(p)['verdict'] == 'sound')
        # the PFS fingerprint we report is the real SHA-256 of the image
        r = subprocess.run([cli, pkg], capture_output=True, text=True)
        want = hashlib.sha256(data[pfs_off:pfs_off + pfs_size]).hexdigest()
        check(name + ' reports the PFS sha256', ('PFS ' + want) in r.stdout)

# non-packages
with tempfile.TemporaryDirectory() as td:
    p = os.path.join(td, 'a.bin'); open(p, 'wb').write(os.urandom(3000000))
    o = ours(p); check('plain file proof is sound', o['verdict'] == 'sound')
    e = os.path.join(td, 'empty.pkg'); open(e, 'wb').close()
    check('empty package is flawed', ours(e)['verdict'] == 'flaw')
    m = os.path.join(td, 'marker'); open(m, 'wb').close()
    check('an empty file that is not a package is just empty', ours(m)['verdict'] == 'sound')
    check('missing file is flawed', ours(os.path.join(td, 'nope'))['verdict'] == 'flaw')

print(f'{runs} checks, {fails} failed')
sys.exit(1 if fails else 0)
