#!/usr/bin/env python3
"""A tiny radio station for the tests: serves captured MP3 / AAC / HLS samples the way real stations do
(Icecast + ICY metadata, Shoutcast 1 'ICY 200 OK', redirects, playlists, a live HLS window).

  python3 mock_radio.py SAMPLE_DIR [port]      SAMPLE_DIR holds mp3.bin aac.bin aacp.bin seg0.ts seg1.ts seg2.ts
"""
import os, sys, time, threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

DIR = sys.argv[1] if len(sys.argv) > 1 else "."
PORT = int(sys.argv[2]) if len(sys.argv) > 2 else 8099
def load(n):
    p = os.path.join(DIR, n)
    return open(p, "rb").read() if os.path.exists(p) else b""
MP3, AAC, AACP = load("mp3.bin"), load("aac.bin"), load("aacp.bin") or load("aacp2.bin")
SEGS = [load("seg%d.ts" % i) for i in range(3)]
TITLES = ["Daft Punk - Digital Love", "Caf\xe9 Tacvba - Ingrata", "Miles Davis - So What", "Bj\xf6rk - Hyperballad"]
T0 = time.time()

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
                t = TITLES[st["k"] % len(TITLES)] if st["k"] else ""
                body = ("StreamTitle='%s';" % t).encode("latin-1") if t else b""
                blocks = (len(body) + 15) // 16
                out += bytes([blocks]) + body.ljust(blocks * 16, b"\0")
                st["k"] += 1; st["left"] = metaint
        return out

    def do_GET(self):
        p = self.path.split("?")[0]
        host = "http://%s" % self.headers.get("Host")
        if p == "/mp3": return self.stream(MP3, "audio/mpeg", 8192)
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
        if p == "/404":
            self.send_response(404); self.end_headers(); return
        if p == "/html":
            return self.text(b"<html><body>Not a stream</body></html>", "text/html")
        if p == "/ogg":
            return self.text(b"OggS\0\2" + b"\0" * 200, "application/ogg")
        if p == "/hls/master.m3u8":
            return self.text(("#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=64000,CODECS=\"mp4a.40.29\"\n%s/hls/media.m3u8\n" % host).encode(), "application/vnd.apple.mpegurl")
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
