#!/usr/bin/env python3
"""A tiny radio station for the tests: serves captured MP3 / AAC / HLS samples the way real stations do
(Icecast + ICY metadata, Shoutcast 1 'ICY 200 OK', redirects, playlists, a live HLS window).

  python3 mock_radio.py SAMPLE_DIR [port]      SAMPLE_DIR holds mp3.bin aac.bin aacp.bin seg0.ts seg1.ts seg2.ts
"""
import json, os, sys, time, threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlsplit

DIR = sys.argv[1] if len(sys.argv) > 1 else "."
PORT = int(sys.argv[2]) if len(sys.argv) > 2 else 8099
def load(n):
    p = os.path.join(DIR, n)
    return open(p, "rb").read() if os.path.exists(p) else b""
MP3, AAC, AACP = load("mp3.bin"), load("aac.bin"), load("aacp.bin") or load("aacp2.bin")
SEGS = [load("seg%d.ts" % i) for i in range(3)]
TITLES = ["Daft Punk - Digital Love", "Caf\xe9 Tacvba - Ingrata", "Miles Davis - So What", "Bj\xf6rk - Hyperballad"]
# as broadcasting software on a Greek PC writes them: Windows-1253, one byte a letter
GREEK = [t.encode("cp1253") for t in ["ΔΕΝ ΕΧΩ ΠΟΛΛΑ - ΓΛΥΚΕΡΙΑ", "Άστα όλα - Μαρίζα Ρίζου"]]
T0 = time.time()
STATIONS = 900

def join_before(data, fake):
    """Where to cut into an ADTS stream so that the first thing that looks like a frame header is a false one inside a frame's payload."""
    off = 0
    while off + 7 < len(data):
        n = ((data[off + 3] & 3) << 11) | (data[off + 4] << 3) | (data[off + 5] >> 5)
        for i in range(off + 7, off + n - 3):
            if fake(data[i], data[i + 1], data[i + 2]): return i
        off += n
    return 0
# looks like an MPEG audio (MP3) header / a LOAS (LATM) header
JOIN_MP3 = join_before(AAC, lambda a, b, c: a == 0xFF and (b & 0xE0) == 0xE0 and (b & 6) != 0 and (b & 0xF6) != 0xF0 and (c & 0xF0) != 0xF0)
JOIN_LOAS = join_before(AAC, lambda a, b, c: a == 0x56 and (b & 0xE0) == 0xE0)

class H(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.0"
    def log_message(self, *a): pass

    def stream(self, data, ctype, metaint=0, icy1=False, chunk=4096, rate_bps=0):
        want_meta = metaint and self.headers.get("Icy-MetaData") == "1"
        if icy1:
            self.wfile.write(b"ICY 200 OK\r\nicy-name:Mock Shoutcast\r\nicy-metaint:%d\r\n\r\n" % metaint)
        else:
            self.send_response(200)
            self.send_header("Content-Type", ctype)
            self.send_header("icy-name", "Mock Radio \xe9")
            if want_meta: self.send_header("icy-metaint", str(metaint))
            self.end_headers()
        pos = 0; sent = 0; n = 0
        try:
            while True:
                end = min(pos + chunk, len(data))
                piece = data[pos:end]
                pos = end % len(data)
                self.wfile.write(piece if not (want_meta or icy1) else self.with_meta(piece, metaint))
                n += 1
                if rate_bps: time.sleep(len(piece) * 8 / rate_bps)
                elif n % 8 == 0: time.sleep(0.002)
        except (BrokenPipeError, ConnectionResetError):
            pass

    meta_count = 0
    def with_meta(self, piece, metaint):
        # inserts a metadata block every metaint audio bytes (state kept per connection)
        st = self.__dict__.setdefault("_mi", {"left": metaint, "k": 0})
        out = b""; i = 0
        while i < len(piece):
            take = min(st["left"], len(piece) - i)
            out += piece[i:i + take]; i += take; st["left"] -= take
            if st["left"] == 0:
                titles = GREEK if self.path == "/mp3-greek" else [t.encode("latin-1") for t in TITLES]
                t = titles[st["k"] % len(titles)] if st["k"] else b""
                body = b"StreamTitle='" + t + b"';" if t else b""
                blocks = (len(body) + 15) // 16
                out += bytes([blocks]) + body.ljust(blocks * 16, b"\0")
                st["k"] += 1; st["left"] = metaint
        return out

    def directory(self, p, q, host):
        """A stand-in for radio-browser.info: STATIONS stations named "Station 0001" ... (LONGWAVE_API=http://127.0.0.1:PORT)."""
        if os.path.exists(os.path.join(DIR, "directory-down")): self.send_response(503); self.end_headers(); return
        slow = os.path.join(DIR, "directory-slow")
        if os.path.exists(slow): time.sleep(float(open(slow).read() or 2))
        if p == "/json/stations/search":
            off, lim = int(q.get("offset", ["0"])[0]), int(q.get("limit", ["100"])[0])
            fail = os.path.join(DIR, "directory-fail-once-%d" % off)
            if os.path.exists(fail): os.remove(fail); self.send_response(503); self.end_headers(); return
            out = [{"stationuuid": "uuid-%04d" % n, "name": "Station %04d" % n, "url_resolved": host + "/mp3", "country": "France",
                    "countrycode": "FR", "codec": "MP3", "bitrate": 128, "votes": STATIONS - n, "tags": "jazz,test"}
                   for n in range(off + 1, min(off + lim, STATIONS) + 1)]
            if off == 0 and lim == 200 and os.path.exists(os.path.join(DIR, "directory-ogg-first-page")):
                for s in out: s["codec"] = "OGG"   # a whole page the radio cannot play
            return self.text(json.dumps(out).encode(), "application/json")
        if p == "/json/countries": return self.text(json.dumps([{"name": "France", "iso_3166_1": "FR", "stationcount": STATIONS}]).encode(), "application/json")
        if p == "/json/tags": return self.text(json.dumps([{"name": "jazz", "stationcount": STATIONS}]).encode(), "application/json")
        return self.text(b"{}", "application/json")

    def do_GET(self):
        p = self.path.split("?")[0]
        host = "http://%s" % self.headers.get("Host")
        if p.startswith("/json/"): return self.directory(p, parse_qs(urlsplit(self.path).query), host)
        if p == "/silent":   # connects, says it is MP3 and then sends nothing
            self.send_response(200); self.send_header("Content-Type", "audio/mpeg"); self.end_headers()
            time.sleep(60); return
        if p == "/mp3": return self.stream(MP3, "audio/mpeg", 8192)
        if p == "/mp3-greek": return self.stream(MP3, "audio/mpeg", 8192)
        if p == "/mp3-octet": return self.stream(MP3, "application/octet-stream", 8192)
        if p == "/mp3-nometa": return self.stream(MP3, "audio/mpeg")
        if p == "/aac": return self.stream(AAC, "audio/aac")
        if p == "/aacp": return self.stream(AACP, "audio/aacp", 16000)
        if p == "/icy1": return self.stream(MP3, "audio/mpeg", 4096, icy1=True)
        if p == "/redir":
            self.send_response(302); self.send_header("Location", "/redir2"); self.end_headers(); return
        if p == "/redir2":
            self.send_response(301); self.send_header("Location", host + "/aac"); self.end_headers(); return
        if p == "/pls":
            body = ("[playlist]\nNumberOfEntries=1\nFile1=%s/mp3\nTitle1=Mock\nLength1=-1\nVersion=2\n" % host).encode()
            return self.text(body, "audio/x-scpls")
        if p == "/m3u":
            return self.text(("#EXTM3U\n#EXTINF:-1,Mock\n%s/aac\n" % host).encode(), "audio/x-mpegurl")
        if p == "/asx":
            return self.text(('<asx version="3.0"><entry><ref href="%s/mp3"/></entry></asx>' % host).encode(), "video/x-ms-asf")
        # a listener joins in the middle of a frame, with something in it that looks like another format's header
        if p == "/aac-mid": return self.stream(AAC[JOIN_MP3:], "audio/aac")
        if p == "/aac-mid2": return self.stream(AAC[JOIN_LOAS:], "audio/aacp")
        # servers that label their stream with the wrong type
        if p == "/aac-as-mpeg": return self.stream(AAC, "audio/mpeg")
        if p == "/mp3-as-aac": return self.stream(MP3, "audio/aac")
        # playlists served as plain text or "some bytes", as many servers do
        if p == "/pls-plain":
            return self.text(("[playlist]\nFile1=%s/mp3\n" % host).encode(), "text/plain")
        if p == "/m3u-bare":
            return self.text(("%s/aac\n" % host).encode(), "application/octet-stream")
        if p == "/404":
            self.send_response(404); self.end_headers(); return
        if p == "/html":
            return self.text(b"<html><body>Not a stream</body></html>", "text/html")
        if p == "/ogg":
            return self.text(b"OggS\0\2" + b"\0" * 200, "application/ogg")
        if p == "/hls/master.m3u8":
            return self.text(("#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=64000,CODECS=\"mp4a.40.29\"\n%s/hls/media.m3u8\n" % host).encode(), "application/vnd.apple.mpegurl")
        if p == "/hls302/media.m3u8":   # every segment is a redirect, as on some CDNs
            lines = ["#EXTM3U", "#EXT-X-TARGETDURATION:6", "#EXT-X-MEDIA-SEQUENCE:0", "seg0.ts", "seg1.ts", "seg2.ts"]
            return self.text(("\n".join(lines) + "\n").encode(), "application/vnd.apple.mpegurl")
        if p.startswith("/hls302/seg"):
            self.send_response(302); self.send_header("Location", "/hls/" + p[8:]); self.end_headers(); return
        if p == "/hls/media.m3u8":
            # live window of 4 segments, a new one every 5.76 s
            seq = 1000 + int((time.time() - T0) / 5.76)
            lines = ["#EXTM3U", "#EXT-X-VERSION:3", "#EXT-X-TARGETDURATION:6", "#EXT-X-MEDIA-SEQUENCE:%d" % (seq - 3)]
            for s in range(seq - 3, seq + 1):
                lines += ["#EXTINF:5.760,", "seg%d.ts" % s]
            return self.text(("\n".join(lines) + "\n").encode(), "application/vnd.apple.mpegurl")
        if p.startswith("/hls/seg") and p.endswith(".ts"):
            n = int(p[8:-3])
            data = SEGS[n % 3]
            self.send_response(200); self.send_header("Content-Type", "video/mp2t"); self.send_header("Content-Length", str(len(data))); self.end_headers()
            try: self.wfile.write(data)
            except Exception: pass
            return
        if p == "/flaky":   # sends a little, then hangs up: the player must reconnect
            self.send_response(200); self.send_header("Content-Type", "audio/mpeg"); self.end_headers()
            try: self.wfile.write(MP3[: 40000])
            except Exception: pass
            return
        self.send_response(404); self.end_headers()

    def text(self, body, ctype):
        self.send_response(200); self.send_header("Content-Type", ctype); self.send_header("Content-Length", str(len(body))); self.end_headers()
        self.wfile.write(body)

ThreadingHTTPServer(("127.0.0.1", PORT), H).serve_forever()
