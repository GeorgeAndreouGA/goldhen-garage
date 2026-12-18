#!/usr/bin/env python3
"""A stand-in for Sony's update server, for the tests and screenshots: python3 tests/mock_updates.py PORT
Answers /plo/np/<TITLEID>/<hmac>/<TITLEID>-ver.xml like the real one (404 for a title without updates). The address must carry the
right HMAC, so the test also proves Loupe builds it correctly."""
import hmac, hashlib, binascii, sys
from http.server import BaseHTTPRequestHandler, HTTPServer

KEY = binascii.unhexlify('AD62E37F905E06BC19593142281C112CEC0E7EC3E97EFDCAEFCDBAAFA6378D84')
# id: (list of (version, system_ver, size, type), how)
LATEST = {
    'CUSA90001': ([('01.09', 0, 400000000, 'patch'), ('01.12', 0x09000000, 1200000000, 'cumulative')], 'plain'),
    'CUSA90002': ([('01.30', 0x11020000, 4800000000, 'cumulative')], 'plain'),
    'CUSA90003': ([('01.02', 0x07000000, 90000000, 'cumulative')], 'plain'),
    'CUSA90004': ([('01.10', 0x07000000, 50000000, 'patch')], 'plain'),
    'CUSA90005': ([('01.08', 0x08500000, 700000000, 'cumulative')], 'chunked'),
    'CUSA90007': ([('01.07', 0x07000000, 800000000, 'cumulative')], 'plain'),
    'CUSA90008': ([('01.06', 0x09000000, 2100000000, 'cumulative')], 'plain'),
    'CUSA90012': (None, 'error'),
}

def xml_for(tid, pk):
    s = "<?xml version='1.0' encoding='UTF-8'?>\n<titlepatch titleid=\"%s\"><tag name=\"1\" mandatory=\"true\">" % tid
    for v, sysver, size, kind in pk:
        s += '<package version="%s" size="%d" digest="00" manifest_url="http://example.invalid/x.json" content_id="X" system_ver="%d" type="%s" remaster="false" patchgo="false"><paramsfo><title>t</title></paramsfo></package>' % (v, size, sysver, kind)
    return (s + '</tag></titlepatch>').encode()

class H(BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'
    def log_message(self, *a): pass
    def do_GET(self):
        parts = self.path.strip('/').split('/')
        if len(parts) != 5 or parts[0] != 'plo' or parts[1] != 'np':
            return self.reply(404, b'')
        tid, mac, fn = parts[2], parts[3], parts[4]
        want = hmac.new(KEY, ('np_' + tid).encode(), hashlib.sha256).hexdigest()
        if mac != want or fn != tid + '-ver.xml':
            return self.reply(403, b'')
        entry = LATEST.get(tid)
        if not entry: return self.reply(404, b'')
        pk, how = entry
        if how == 'error': return self.reply(500, b'oops')
        body = xml_for(tid, pk)
        if how == 'chunked':
            self.send_response(200); self.send_header('Content-Type', 'application/xml'); self.send_header('Transfer-Encoding', 'chunked'); self.end_headers()
            for i in range(0, len(body), 100):
                c = body[i:i + 100]; self.wfile.write(b'%x\r\n' % len(c) + c + b'\r\n')
            self.wfile.write(b'0\r\n\r\n'); return
        self.reply(200, body)
    def reply(self, code, body):
        self.send_response(code); self.send_header('Content-Type', 'application/xml'); self.send_header('Content-Length', str(len(body))); self.end_headers(); self.wfile.write(body)

if __name__ == '__main__':
    HTTPServer(('127.0.0.1', int(sys.argv[1])), H).serve_forever()
