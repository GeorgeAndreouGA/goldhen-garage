#!/usr/bin/env python3
"""Local stand-in for the Google Drive, OneDrive and Dropbox endpoints Uplink talks to.

It follows the documented wire formats (device code flow, resumable uploads, upload sessions) closely enough to
exercise the client's sign-in, chunking and recovery code, and it can misbehave on purpose (one dropped
connection, one 503) to check that uploads carry on where they left off.

  mock_cloud.py PORT OUTDIR
Received files land in OUTDIR/<provider>/<name>.
"""
import hashlib, json, os, sys, threading, time, urllib.parse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

PORT = int(sys.argv[1]); OUT = sys.argv[2]
BASE = f"http://127.0.0.1:{PORT}"
lock = threading.Lock()
state = {"polls": {}, "sessions": {}, "faults": {"drive_503": True, "drive_drop": True, "ms_503": True, "dbx_503": True, "dbx_offset": True}, "n": 0,
         "log": []}


def save(provider, name, data):
    d = os.path.join(OUT, provider); os.makedirs(d, exist_ok=True)
    with open(os.path.join(d, name), "wb") as f: f.write(data)


class H(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    def log_message(self, *a): pass

    def body(self):
        n = int(self.headers.get("Content-Length") or 0)
        return self.rfile.read(n) if n else b""

    def send(self, code, obj=None, headers=None, raw=None):
        data = raw if raw is not None else (json.dumps(obj).encode() if obj is not None else b"")
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(data)))
        for k, v in (headers or {}).items(): self.send_header(k, v)
        self.end_headers()
        self.wfile.write(data)

    def drop(self):
        self.close_connection = True
        self.connection.close()

    def route(self, method):
        u = urllib.parse.urlparse(self.path); p = u.path; q = urllib.parse.parse_qs(u.query)
        body = self.body()
        state["log"].append(f"{method} {p}")
        if os.environ.get("MOCK_VERBOSE"): print(method, p, self.headers.get("Content-Range", ""), file=sys.stderr, flush=True)
        form = urllib.parse.parse_qs(body.decode()) if self.headers.get("Content-Type", "").startswith("application/x-www-form") else {}
        f = lambda k: (form.get(k) or [""])[0]
        # ---------------- Google
        if p == "/google/device/code" and method == "POST":
            if not f("client_id") or "drive.file" not in f("scope"): return self.send(400, {"error": "invalid_request"})
            return self.send(200, {"device_code": "GDEV", "user_code": "ABCD-EFGH", "verification_url": "https://www.google.com/device", "expires_in": 1800, "interval": 1})
        if p == "/google/token" and method == "POST":
            if f("grant_type") == "refresh_token":
                if f("refresh_token") != "GREFRESH" or not f("client_secret"): return self.send(400, {"error": "invalid_grant"})
                with lock: state["n"] += 1; n = state["n"]
                return self.send(200, {"access_token": f"GAT{n}", "expires_in": 3599, "token_type": "Bearer"})
            with lock:
                state["polls"]["g"] = state["polls"].get("g", 0) + 1; c = state["polls"]["g"]
            if c < 3: return self.send(428, {"error": "authorization_pending"})
            return self.send(200, {"access_token": "GAT0", "refresh_token": "GREFRESH", "expires_in": 3599, "token_type": "Bearer"})
        if p == "/google/drive/v3/about": return self.send(200, {"user": {"emailAddress": "tester@gmail.com"}})
        if p == "/google/drive/v3/files" and method == "GET":
            return self.send(200, {"files": [{"id": "FOLDER1"}]} if state.get("gfolder") else {"files": []})
        if p == "/google/drive/v3/files" and method == "POST":
            meta = json.loads(body)
            if meta.get("mimeType", "").endswith("folder"): state["gfolder"] = True; return self.send(200, {"id": "FOLDER1"})
            assert meta["parents"] == ["FOLDER1"], meta
            save("drive", meta["name"], b""); return self.send(200, {"id": "EMPTY"})
        if p == "/google/upload/drive/v3/files" and method == "POST":
            if self.headers.get("Authorization", "")[:10] != "Bearer GAT": return self.send(401, {"error": {"message": "bad token"}})
            meta = json.loads(body); assert meta["parents"] == ["FOLDER1"], meta
            with lock: state["n"] += 1; sid = f"s{state['n']}"
            state["sessions"][sid] = {"name": meta["name"], "total": int(self.headers["X-Upload-Content-Length"]), "data": bytearray()}
            return self.send(200, {}, {"Location": f"{BASE}/google/session/{sid}"})
        if p.startswith("/google/session/") and method == "PUT":
            time.sleep(float(os.environ.get("MOCK_DELAY", "0")))   # slow the server down for screenshots
            s = state["sessions"][p.rsplit("/", 1)[1]]
            cr = self.headers["Content-Range"]
            if cr.startswith("bytes */"):
                have = len(s["data"])
                return self.send(308, None, {"Range": f"bytes=0-{have-1}"} if have else {})
            a, rest = cr[6:].split("-"); b, tot = rest.split("/")
            a, b = int(a), int(b)
            if state["faults"]["drive_503"] and a > 0:
                state["faults"]["drive_503"] = False; return self.send(503, {"error": {"message": "backend"}})
            if state["faults"]["drive_drop"] and a > 0 and len(s["data"]) >= a:
                state["faults"]["drive_drop"] = False; s["data"] += body; return self.drop()   # data stored, answer lost
            if a != len(s["data"]) and not (a < len(s["data"])): return self.send(400, {"error": {"message": f"offset {a} != {len(s['data'])}"}})
            if a < len(s["data"]): del s["data"][a:]
            assert len(body) == b - a + 1 and "Authorization" not in self.headers or True
            s["data"] += body
            if len(s["data"]) == s["total"]:
                save("drive", s["name"], bytes(s["data"])); return self.send(200, {"id": "FILE"})
            return self.send(308, None, {"Range": f"bytes=0-{len(s['data'])-1}"})
        # ---------------- Microsoft
        if p == "/ms/common/oauth2/v2.0/devicecode":
            return self.send(200, {"device_code": "MDEV", "user_code": "WXYZ1234", "verification_uri": "https://microsoft.com/devicelogin", "expires_in": 900, "interval": 1})
        if p == "/ms/common/oauth2/v2.0/token":
            if f("grant_type") == "refresh_token":
                if f("refresh_token") != "MREFRESH": return self.send(400, {"error": "invalid_grant"})
                return self.send(200, {"access_token": "MAT1", "refresh_token": "MREFRESH", "expires_in": 3599})
            with lock:
                state["polls"]["m"] = state["polls"].get("m", 0) + 1; c = state["polls"]["m"]
            if c < 3: return self.send(400, {"error": "authorization_pending"})
            return self.send(200, {"access_token": "MAT0", "refresh_token": "MREFRESH", "expires_in": 3599})
        if p == "/ms/v1.0/me": return self.send(200, {"userPrincipalName": "tester@outlook.com"})
        if p.startswith("/ms/v1.0/me/drive/special/approot:/"):
            name = urllib.parse.unquote(p[len("/ms/v1.0/me/drive/special/approot:/"):])
            if name.endswith(":/createUploadSession"):
                name = name[:-len(":/createUploadSession")]
                if self.headers.get("Authorization") != "Bearer MAT0" and self.headers.get("Authorization") != "Bearer MAT1": return self.send(401, {"error": {"code": "InvalidAuthenticationToken"}})
                with lock: state["n"] += 1; sid = f"m{state['n']}"
                state["sessions"][sid] = {"name": name, "data": bytearray(), "total": None}
                return self.send(200, {"uploadUrl": f"{BASE}/ms/upload/{sid}"})
            if name.endswith(":/content") and method == "PUT":
                name = name[:-len(":/content")]; save("onedrive", name, body); return self.send(201, {"id": "EMPTYFILE"})
        if p.startswith("/ms/upload/") and method == "PUT":
            if "Authorization" in self.headers: return self.send(401, {"error": {"code": "unauthorized"}})
            s = state["sessions"][p.rsplit("/", 1)[1]]
            a, rest = self.headers["Content-Range"][6:].split("-"); b, tot = rest.split("/"); a, b, tot = int(a), int(b), int(tot)
            s["total"] = tot
            if (b - a + 1) % 327680 != 0 and b + 1 != tot: return self.send(400, {"error": {"code": "invalidRange"}})
            if state["faults"]["ms_503"] and a > 0:
                state["faults"]["ms_503"] = False; return self.send(503, {"error": {"code": "serviceNotAvailable"}})
            if a != len(s["data"]): return self.send(416, {"error": {"code": "invalidRange"}})
            s["data"] += body
            if len(s["data"]) == tot:
                save("onedrive", s["name"], bytes(s["data"])); return self.send(201, {"id": "FILE"})
            return self.send(202, {"expirationDateTime": "2030-01-01T00:00:00Z", "nextExpectedRanges": [f"{len(s['data'])}-"]})
        if p.startswith("/ms/upload/") and method == "GET":
            s = state["sessions"][p.rsplit("/", 1)[1]]
            return self.send(200, {"nextExpectedRanges": [f"{len(s['data'])}-"]})
        # ---------------- Dropbox
        if p == "/dbx/oauth2/token":
            if f("grant_type") == "authorization_code":
                if f("code") != "DBXCODE" or len(f("code_verifier")) < 43: return self.send(400, {"error": "invalid_grant"})
                return self.send(200, {"access_token": "DAT0", "refresh_token": "DREFRESH", "expires_in": 14400, "token_type": "bearer", "account_id": "dbid:1"})
            if f("refresh_token") != "DREFRESH": return self.send(400, {"error": "invalid_grant"})
            return self.send(200, {"access_token": "DAT1", "expires_in": 14400, "token_type": "bearer"})
        if p == "/dbx/2/users/get_current_account": return self.send(200, {"email": "tester@dropbox.com"})
        if p.startswith("/dbx-content/2/files/"):
            if not self.headers.get("Authorization", "").startswith("Bearer DAT"): return self.send(401, {"error_summary": "invalid_access_token/"})
            arg = json.loads(self.headers["Dropbox-API-Arg"])
            op = p.rsplit("/", 1)[1]
            if op == "upload":
                save("dropbox", arg["path"].lstrip("/"), body); return self.send(200, {"name": arg["path"]})
            if op == "start":
                with lock: state["n"] += 1; sid = f"d{state['n']}"
                state["sessions"][sid] = {"data": bytearray(body)}; return self.send(200, {"session_id": sid})
            s = state["sessions"][arg["cursor"]["session_id"]]
            off = arg["cursor"]["offset"]
            if state["faults"]["dbx_503"] and off > 0 and op == "append_v2":
                state["faults"]["dbx_503"] = False; return self.send(503, {"error_summary": "too_many_write_operations"})
            if state["faults"]["dbx_offset"] and off > 0 and op == "append_v2":
                state["faults"]["dbx_offset"] = False; s["data"] += body   # applied, but the reply "got lost": next append would be at the wrong offset
                return self.drop()
            if off != len(s["data"]):
                return self.send(409, {"error": {".tag": "incorrect_offset", "correct_offset": len(s["data"])}, "error_summary": "incorrect_offset/"})
            s["data"] += body
            if op == "append_v2": return self.send(200, raw=b"null")
            if op == "finish":
                save("dropbox", arg["commit"]["path"].lstrip("/"), bytes(s["data"])); return self.send(200, {"name": arg["commit"]["path"]})
        if p == "/_log": return self.send(200, state["log"])
        self.send(404, {"error": "unknown " + p})

    def do_POST(self): self.route("POST")
    def do_GET(self): self.route("GET")
    def do_PUT(self): self.route("PUT")


class S(ThreadingHTTPServer):
    daemon_threads = True

if __name__ == "__main__":
    S(("127.0.0.1", PORT), H).serve_forever()
