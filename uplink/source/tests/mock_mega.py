#!/usr/bin/env python3
"""A small stand-in for MEGA's API and storage servers, enough to drive Uplink's MEGA client offline.

  mock_mega.py PORT [--tls CERT KEY]      (needs the "cryptography" package)

POST /cs            the API: ug, f, u, p
POST /ul/<id>/<off> storage: takes chunks, answers with a 36 byte token once the whole file is there
POST /_ctl          {"reset": true} | {"nodes": [...]} | {"fail": {"u": [-1], "p": [-17], "ul": [1]}} |
                    {"ug_error": -15}
GET  /_state        what was asked for and what arrived

nodes: {"h": handle, "p": parent, "t": 0 file / 1 folder / 2 cloud drive / 4 rubbish bin, "name": ..., "share": true}
"share" gives the node the two-part key MEGA sends for something you have shared with others.
"""
import base64, json, ssl, sys, urllib.parse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes

ME = "MYHANDLE_00"
MASTER = bytes(range(16))
state = {}


def b64(b): return base64.urlsafe_b64encode(b).decode().rstrip("=")


def aes(key, data, mode):
    e = Cipher(algorithms.AES(key), mode).encryptor()
    return e.update(data) + e.finalize()


def node_json(n):
    """The node as the API sends it: key encrypted with the master key, name inside encrypted attributes."""
    j = {"h": n["h"], "p": n.get("p", ""), "u": ME, "t": n["t"], "ts": 1}
    if n["t"] > 1:
        j["a"] = ""; j["k"] = ""
        return j
    key = bytes((ord(c) * 7) & 255 for c in (n["h"] + "0123456789abcdef")[:16])
    if n["t"] == 0:
        second = bytes(16)
        node_key = key + second
        j["s"] = n.get("s", 1)
    else:
        node_key = key
    attr = ("MEGA" + json.dumps({"n": n["name"]})).encode()
    attr += bytes(-len(attr) % 16)
    j["a"] = b64(aes(key, attr, modes.CBC(bytes(16))))
    own = ME + ":" + b64(aes(MASTER, node_key, modes.ECB()))
    j["k"] = own
    if n.get("share"):   # "/" separates the keys; the share's own key comes first here on purpose
        j["k"] = n["h"] + ":" + b64(bytes(len(node_key))) + "/" + own
    return j


def reset():
    state.clear()
    state.update({"nodes": [{"h": "ROOT0000", "t": 2}, {"h": "BIN00000", "t": 4}], "fail": {}, "ug_error": 0,
                  "log": [], "slots": {}, "made": [], "n": 0})


class H(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    def log_message(self, *a): pass

    def reply(self, code, data=b"", headers=None):
        self.send_response(code)
        self.send_header("Content-Length", str(len(data)))
        for k, v in (headers or {}).items(): self.send_header(k, v)
        self.end_headers()
        self.wfile.write(data)

    def scripted(self, what):
        q = state["fail"].get(what) or []
        return q.pop(0) if q else None

    def do_GET(self):
        if self.path == "/_state":
            return self.reply(200, json.dumps({k: state[k] for k in ("log", "slots", "made", "nodes")}).encode())
        self.reply(404)

    def do_POST(self):
        n = int(self.headers.get("Content-Length") or 0)
        body = self.rfile.read(n) if n else b""
        u = urllib.parse.urlparse(self.path)
        if u.path == "/_ctl":
            c = json.loads(body)
            if c.get("reset"): reset()
            if "nodes" in c: state["nodes"] = c["nodes"]
            if "fail" in c: state["fail"] = c["fail"]
            if "ug_error" in c: state["ug_error"] = c["ug_error"]
            return self.reply(200, b"ok")
        if u.path.startswith("/ul/"):
            _, _, sid, off = u.path.split("/")
            slot = state["slots"][sid]
            err = self.scripted("ul")
            if err is not None:   # MEGA's storage servers answer an error number as plain text
                return self.reply(200, str(err).encode())
            state["log"].append(f"ul {sid} {off} {len(body)}")
            slot["got"] = max(slot["got"], int(off) + len(body))
            return self.reply(200, bytes([65]) * 36 if slot["got"] >= slot["size"] else b"")
        if u.path != "/cs":
            return self.reply(404)
        cmd = json.loads(body)[0]   # (replies are compact, as MEGA's are)
        a = cmd["a"]
        state["log"].append(a)
        def out(x): return self.reply(200, json.dumps([x], separators=(",", ":")).encode())
        err = self.scripted(a)
        if err is not None:
            return out(err)
        if a == "ug":
            return out(state["ug_error"] or {"u": ME})
        if a == "f":
            return self.reply(200, json.dumps([{"f": [node_json(x) for x in state["nodes"]]}], separators=(",", ":")).encode())
        if a == "u":
            state["n"] += 1
            sid = f"s{state['n']}"
            state["slots"][sid] = {"size": cmd["s"], "got": 0}
            host = self.headers["Host"]
            return out({"p": f"http://{host}/ul/{sid}"})
        if a == "p":
            node = cmd["n"][0]
            state["n"] += 1
            h = f"NEW{state['n']:05d}"
            state["made"].append({"h": h, "parent": cmd["t"], "t": node["t"]})
            if node["t"] == 1:
                state["nodes"].append({"h": h, "p": cmd["t"], "t": 1, "name": "PS4 Uplink"})
            return out({"f": [{"h": h}]})
        return out(-2)


class S(ThreadingHTTPServer):
    daemon_threads = True


if __name__ == "__main__":
    reset()
    srv = S(("127.0.0.1", int(sys.argv[1])), H)
    if "--tls" in sys.argv:
        i = sys.argv.index("--tls")
        ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        ctx.load_cert_chain(sys.argv[i + 1], sys.argv[i + 2])
        srv.socket = ctx.wrap_socket(srv.socket, server_side=True)
    srv.serve_forever()
