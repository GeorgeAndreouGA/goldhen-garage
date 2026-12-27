#!/usr/bin/env python3
"""End-to-end tests of the desktop build against the mock station and directory (tests/mock_radio.py).

  make test            (or, with bin/longwave and bin/stream_test built:  python3 tests/run_tests.py)

Stations: every odd shape a real one takes (mislabelled, joined mid-frame, playlists as plain text, redirecting HLS segments ...).
The app: scripted button presses, checked against its log, its settings file and the sound it would have played.
"""
import array, json, os, shutil, socket, subprocess, sys, tempfile, threading, time, wave

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WORK = tempfile.mkdtemp(prefix="longwave-test-")
SAMPLES = os.path.join(WORK, "samples")
FAILS = []

def check(label, ok, detail=""):
    print(("PASS " if ok else "FAIL ") + label + ("" if ok or not detail else "\n     " + detail), flush=True)
    if not ok: FAILS.append(label)

def samples():
    os.makedirs(SAMPLES)
    ff = ["ffmpeg", "-hide_banner", "-loglevel", "error", "-y", "-f", "lavfi", "-i"]
    def make(src, args, name): subprocess.run(ff + [src, "-ac", "2"] + args + [os.path.join(SAMPLES, name)], check=True)
    make("sine=frequency=440:sample_rate=44100:duration=30", ["-b:a", "128k", "-f", "mp3"], "mp3.bin")
    make("anoisesrc=r=44100:d=30:c=pink:a=0.3:seed=1", ["-c:a", "aac", "-b:a", "96k", "-f", "adts"], "aac.bin")
    shutil.copy(os.path.join(SAMPLES, "aac.bin"), os.path.join(SAMPLES, "aacp.bin"))
    for i in range(3):
        make("sine=frequency=%d:sample_rate=44100:duration=5.76" % (300 + 100 * i), ["-c:a", "aac", "-b:a", "64k", "-f", "mpegts"], "seg%d.ts" % i)

def free_port():
    s = socket.socket(); s.bind(("127.0.0.1", 0)); p = s.getsockname()[1]; s.close(); return p

PORT = free_port()
BASE = "http://127.0.0.1:%d" % PORT

def env(root, **more):
    e = dict(os.environ, LONGWAVE_ROOT=root, LONGWAVE_ASSETS=os.path.join(ROOT, "assets"),
             LONGWAVE_CA=os.path.join(ROOT, "assets", "cacert.pem"), LONGWAVE_API=BASE)
    e.update(more)
    return e

# ---------------------------------------------------------------- stations

def station(path, seconds=5, **more):
    root = os.path.join(WORK, "st")
    p = subprocess.run([os.path.join(ROOT, "bin", "stream_test"), BASE + path, str(seconds)], env=env(root, **more),
                       capture_output=True, text=True, errors="replace", timeout=seconds + 30, cwd=WORK)
    last = [l for l in p.stdout.splitlines() if l.startswith("t=")]
    return last[-1] if last else p.stdout[-300:]

def stations():
    for path, fmt, what in [
        ("/mp3", "MP3", "MP3 with song titles"), ("/mp3-octet", "MP3", "MP3 sent as plain bytes"), ("/aac", "AAC", "AAC"),
        ("/icy1", "MP3", "an old Shoutcast server"), ("/redir", "AAC", "two redirects"), ("/pls", "MP3", "a .pls playlist"),
        ("/m3u", "AAC", "a .m3u playlist"), ("/asx", "MP3", "an .asx playlist"), ("/hls/master.m3u8", "HLS AAC", "HLS"),
        ("/aac-mid", "AAC", "AAC joined mid-frame, a false MP3 header first"), ("/aac-mid2", "AAC", "AAC joined mid-frame, a false LATM header first"),
        ("/aac-as-mpeg", "AAC", "AAC labelled as MP3"), ("/mp3-as-aac", "MP3", "MP3 labelled as AAC"),
        ("/pls-plain", "MP3", "a short .pls sent as text"), ("/m3u-bare", "AAC", "a one-line .m3u sent as bytes"),
        ("/hls302/media.m3u8", "HLS AAC", "HLS whose segments redirect"), ("/mp3?name=my radio#x", "MP3", "a space and a # in the address"),
    ]:
        line = station(path)
        check("plays " + what, " playing " in line and ("fmt=%s " % fmt) in line, line)
    line = station("/mp3-greek", STATION_CC="GR")
    check("a Greek station's song titles in the old Windows encoding are readable", "ΠΟΛΛΑ" in line or "όλα" in line, line)
    line = station("/mp3", HLS="1")
    check("a plain station the directory calls HLS still plays", " playing " in line, line)
    for path, words, what in [("/404", "404", "a missing stream"), ("/html", "web page", "a web page"), ("/ogg", "Ogg", "an Ogg stream")]:
        line = station(path, 3)
        check("says so for " + what, " ERROR " in line and words in line, line)
    p = subprocess.run([os.path.join(ROOT, "bin", "stream_test"), "--switch", BASE + "/mp3", BASE + "/aac"], env=env(os.path.join(WORK, "st")),
                       capture_output=True, text=True, errors="replace", timeout=40, cwd=WORK)
    check("changing station tells the screen nothing about the old one", p.returncode == 0,
          " | ".join(l for l in p.stdout.splitlines() if l.startswith("FAIL")))

# ---------------------------------------------------------------- the app

def app(name, script, settings=None, fast=True, wav=False):
    root = os.path.join(WORK, name)
    os.makedirs(os.path.join(root, "data", "longwave"), exist_ok=True)
    if settings is not None:
        json.dump(settings, open(os.path.join(root, "data", "longwave", "settings.json"), "w"))
    more = {"LONGWAVE_SCRIPT": script}
    if fast: more["LONGWAVE_FAST"] = "1"
    if wav: more["LONGWAVE_WAV"] = os.path.join(root, "out.wav")
    p = subprocess.run([os.path.join(ROOT, "bin", "longwave")], env=env(root, **more), capture_output=True, text=True, errors="replace",
                       timeout=180, cwd=root)
    tuned = [l.split("tune: ")[1].split("  ")[0] for l in p.stdout.splitlines() if "tune: " in l]
    return root, p.stdout, tuned

def flag(name, value=None):
    path = os.path.join(SAMPLES, name)
    if value is None:
        if os.path.exists(path): os.remove(path)
    else: open(path, "w").write(value)

def pages(n): return "2 !wait-list W " * n
POPULAR = "!wait-dial W X W D D X !wait-list W "   # open the book, "Popular"

def app_tests():
    _, _, tuned = app("cap", POPULAR + pages(52) + "X W20")
    check("a station far down a long list is the one that plays", bool(tuned) and int(tuned[-1].split()[1]) > 580, str(tuned))

    flag("directory-fail-once-200", "")
    _, _, tuned = app("page", POPULAR + pages(19) + "X W20")
    check("a page that failed is asked for again, not skipped", bool(tuned) and 201 <= int(tuned[-1].split()[1]) <= 240, str(tuned))

    _, _, tuned = app("jump", "!wait-dial W 4 4 W60", fast=False)
    check("R2 twice moves twenty stations", tuned == ["Station 0021"], str(tuned))

    flag("directory-ogg-first-page", "")
    _, _, tuned = app("ogg", POPULAR + "X W20")
    check("a first page of nothing but Ogg is followed by the next one", tuned == ["Station 0201"], str(tuned))
    flag("directory-ogg-first-page")

    _, _, tuned = app("surprise", "!wait-dial W Q W90", fast=False)
    check("\"surprise me\" tunes a station", tuned == ["Station 0001"], str(tuned))

    flag("directory-slow", "1.5")
    _, _, tuned = app("off", "!wait-dial W Q W3 O W100", fast=False)
    check("\"surprise me\" answering after power-off does not switch the set on", tuned == [], str(tuned))
    _, _, tuned = app("late", "!wait-dial W Q W3 R W100", fast=False)
    check("turning the dial overrules a \"surprise me\" still on its way", tuned == ["Station 0002"], str(tuned))
    flag("directory-slow")

    flag("directory-down", "")
    threading.Timer(2.0, flag, ["directory-down"]).start()
    _, out, tuned = app("down", "!wait-dial W R W40", fast=False)
    check("a directory that was down at start-up is asked again", "startup list:" in out and tuned == ["Station 0002"], str(tuned))

    favs = [{"id": "old-%02d" % i, "name": "Kept %02d" % i, "url": BASE + "/mp3", "codec": "MP3"} for i in range(1, 49)]
    root, _, _ = app("shelf", "!wait-dial W R W30 S W90", settings={"favs": favs}, fast=False)
    kept = [f["name"] for f in json.load(open(os.path.join(root, "data", "longwave", "settings.json")))["favs"]]
    check("a 49th favourite does not push an old one off the shelf", len(kept) == 48 and kept[-1] == "Kept 48", str(kept[-2:]))

    quiet = {"volume": 1.0, "noise": 0, "last": {"id": "x", "name": "Silent", "url": BASE + "/silent", "codec": "MP3"}}
    for noise, label in [(0, "no static at all with the setting off"), (1, "static while connecting with the setting on")]:
        quiet["noise"] = noise
        root, _, _ = app("static%d" % noise, "W90", settings=quiet, fast=False, wav=True)
        w = wave.open(os.path.join(root, "out.wav"))
        a = array.array("h", w.readframes(w.getnframes()))
        peak = max(map(abs, a), default=0)
        check(label, (peak == 0) if noise == 0 else peak > 500, "peak %d" % peak)

def main():
    samples()
    server = subprocess.Popen([sys.executable, os.path.join(ROOT, "tests", "mock_radio.py"), SAMPLES, str(PORT)],
                              stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        for _ in range(50):
            try: socket.create_connection(("127.0.0.1", PORT), 0.2).close(); break
            except OSError: time.sleep(0.1)
        stations()
        app_tests()
    finally:
        server.kill()
        shutil.rmtree(WORK, ignore_errors=True)
    print("%d check(s) failed" % len(FAILS) if FAILS else "all passed")
    sys.exit(1 if FAILS else 0)

main()
