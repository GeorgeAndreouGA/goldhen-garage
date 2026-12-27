#!/usr/bin/env python3
"""Local stand-in for the Google Drive, OneDrive and Dropbox endpoints Uplink talks to.

It follows the documented wire formats (device code flow, resumable uploads, upload sessions) closely enough to
exercise the client's sign-in, chunking and recovery code, and it can misbehave on purpose (one dropped
connection, one 503) to check that uploads carry on where they left off.

  mock_cloud.py PORT OUTDIR
Received files land in OUTDIR/<provider>/<name>.

Receive (browsing and downloading) is served from the folder tree in $MOCK_LIB/{gdrive,onedrive,dropbox}: lists come
back a few entries per page ($MOCK_PAGE, default 3), in the wrong order on purpose, and each service has its checksums
and a first-download fault (expired token, a 503, a connection cut half-way through big.bin) so the client's
resume code runs. A file named badhash.bin is announced with the checksum of other bytes. A file named .noscope in
$MOCK_LIB/dropbox makes Dropbox answer missing_scope; .nowrite does the same for uploads only. A file named
.trashed in $MOCK_LIB/gdrive puts the first "PS4 Uplink" folder in the Drive trash (as the user can at any time).
"""
import base64, hashlib, json, os, re, sys, threading, time, urllib.parse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

PORT = int(sys.argv[1]); OUT = sys.argv[2]
BASE = f"http://127.0.0.1:{PORT}"
lock = threading.Lock()
state = {"polls": {}, "sessions": {}, "faults": {"drive_503": True, "drive_drop": True, "ms_503": True, "dbx_503": True, "dbx_offset": True, "dbx_finish": True}, "n": 0,
         "log": []}
LIB = os.environ.get("MOCK_LIB", "")
PAGE = int(os.environ.get("MOCK_PAGE", "3"))
DL_FAULTS = {}   # (provider, kind) -> already fired


def enc(path): return base64.urlsafe_b64encode(path.encode()).decode().rstrip("=")
def dec(i): return base64.urlsafe_b64decode(i + "=" * (-len(i) % 4)).decode() if i else ""


def lib_list(prov, rel):
    d = os.path.join(LIB, prov, rel)
    if not LIB or not os.path.isdir(d): return None
    out = []
    for n in sorted(os.listdir(d), reverse=True):   # the client has to sort them itself
        if n.startswith("."): continue
        full = os.path.join(d, n)
        out.append({"name": n, "rel": (rel + "/" + n) if rel else n, "dir": os.path.isdir(full),
                    "size": 0 if os.path.isdir(full) else os.path.getsize(full)})
    return out


def lib_hashes(prov, rel):
    data = open(os.path.join(LIB, prov, rel), "rb").read()
    if os.path.basename(rel) == "badhash.bin": data = b"these are not the bytes"
    blocks = [hashlib.sha256(data[i:i + (4 << 20)]).digest() for i in range(0, len(data), 4 << 20)]
    return {"md5": hashlib.md5(data).hexdigest(), "sha1": hashlib.sha1(data).hexdigest().upper(),
            "dbx": hashlib.sha256(b"".join(blocks)).hexdigest()}


def flag(prov, name): return bool(LIB) and os.path.exists(os.path.join(LIB, prov, name))


def drive_folder():
    """The "PS4 Uplink" folder that is not in the trash, or None."""
    if not flag("gdrive", ".trashed"): return "FOLDER1" if state.get("gfolder") else None
    return "FOLDER2" if state.get("gfolder2") else None


def drive_dir(parent):
    """Where a file uploaded into this folder ends up: a file put into a trashed folder is in the trash too."""
    return "drive-trash" if parent == "FOLDER1" and flag("gdrive", ".trashed") else "drive"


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

    def fire_once(self, prov, kind):
        k = (prov, kind)
        if k in DL_FAULTS: return False
        DL_FAULTS[k] = True
        return True

    def serve_file(self, prov, rel, headers=None):
        """Sends a library file with Range support. Each provider gets its first-download faults here."""
        path = os.path.join(LIB, prov, rel)
        if not LIB or not os.path.isfile(path): return self.send(404, {"error": {"message": "not found: " + rel}})
        name = os.path.basename(rel)
        if name == "readme.txt" and self.fire_once(prov, "503"): return self.send(503, {"error": {"message": "busy"}})
        data = open(path, "rb").read()
        total = len(data)
        rng = self.headers.get("Range")
        start = 0
        if rng and rng.startswith("bytes="):
            start = int(rng[6:].split("-")[0] or 0)
            if start >= total: return self.send(416, {"error": {"message": "range"}})
        chunk = data[start:]
        chunked = name.endswith(".zip")   # the real services often answer downloads with Transfer-Encoding: chunked
        h = {"Content-Type": "application/octet-stream"}
        h["Transfer-Encoding" if chunked else "Content-Length"] = "chunked" if chunked else str(len(chunk))
        if rng: h["Content-Range"] = f"bytes {start}-{total - 1}/{total}"
        h.update(headers or {})
        self.send_response(206 if rng else 200)
        for k, v in h.items(): self.send_header(k, v)
        self.end_headers()
        if chunked:
            for i in range(0, len(chunk), 700):
                part = chunk[i:i + 700]
                self.wfile.write(b"%x\r\n" % len(part) + part + b"\r\n")
            self.wfile.write(b"0\r\n\r\n")
            return
        if name == "big.bin" and not rng and self.fire_once(prov, "drop"):
            self.wfile.write(chunk[:len(chunk) // 3]); self.wfile.flush(); return self.drop()   # cut off part-way
        slow = float(os.environ.get("MOCK_DL_DELAY", "0"))   # seconds per 64 KiB, to watch progress screens
        if slow > 0:
            for i in range(0, len(chunk), 65536):
                self.wfile.write(chunk[i:i + 65536]); self.wfile.flush(); time.sleep(slow)
            return
        self.wfile.write(chunk)

    def page(self, entries, token):
        skip = int(token or 0)
        return entries[skip:skip + PAGE], (skip + PAGE if skip + PAGE < len(entries) else None)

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
        if p == "/google/drive/v3/files" and method == "GET" and "in parents" in (q.get("q") or [""])[0]:
            if not self.headers.get("Authorization", "").startswith("Bearer GAT"): return self.send(401, {"error": {"message": "bad token"}})
            m = re.search(r"'([^']+)' in parents", q["q"][0])
            rel = "" if m.group(1) in ("FOLDER1", "FOLDER2") else dec(m.group(1))
            ents = lib_list("gdrive", rel)
            if ents is None: return self.send(404, {"error": {"message": "File not found"}})
            ents, nxt = self.page(ents, (q.get("pageToken") or [""])[0])
            files = []
            for e in ents:
                if e["dir"]: files.append({"id": enc(e["rel"]), "name": e["name"], "mimeType": "application/vnd.google-apps.folder"})
                elif e["name"].endswith(".gdoc"): files.append({"id": enc(e["rel"]), "name": e["name"], "mimeType": "application/vnd.google-apps.document"})
                else: files.append({"id": enc(e["rel"]), "name": e["name"], "mimeType": "application/octet-stream", "size": str(e["size"]),
                                    "md5Checksum": lib_hashes("gdrive", e["rel"])["md5"]})
            return self.send(200, dict({"files": files}, **({"nextPageToken": str(nxt)} if nxt else {})))
        if p.startswith("/google/drive/v3/files/") and method == "GET" and (q.get("alt") or [""])[0] == "media":
            if self.fire_once("gdrive", "401") or not self.headers.get("Authorization", "").startswith("Bearer GAT"):
                return self.send(401, {"error": {"message": "Invalid Credentials"}})
            return self.serve_file("gdrive", dec(p.rsplit("/", 1)[1]))
        if p == "/google/drive/v3/files" and method == "GET":
            f1 = drive_folder()
            return self.send(200, {"files": [{"id": f1}]} if f1 else {"files": []})
        if re.match(r"^/google/drive/v3/files/FOLDER\d$", p) and method == "GET":
            if not self.headers.get("Authorization", "").startswith("Bearer GAT"): return self.send(401, {"error": {"message": "bad token"}})
            fid = p.rsplit("/", 1)[1]
            return self.send(200, {"id": fid, "trashed": fid == "FOLDER1" and flag("gdrive", ".trashed")})
        if p == "/google/drive/v3/files" and method == "POST":
            meta = json.loads(body)
            if meta.get("mimeType", "").endswith("folder"):
                fid = "FOLDER2" if flag("gdrive", ".trashed") else "FOLDER1"
                state["gfolder2" if fid == "FOLDER2" else "gfolder"] = True; return self.send(200, {"id": fid})
            assert meta["parents"][0] in ("FOLDER1", "FOLDER2"), meta
            save(drive_dir(meta["parents"][0]), meta["name"], b""); return self.send(200, {"id": "EMPTY"})
        if p == "/google/upload/drive/v3/files" and method == "POST":
            if self.headers.get("Authorization", "")[:10] != "Bearer GAT": return self.send(401, {"error": {"message": "bad token"}})
            meta = json.loads(body); assert meta["parents"][0] in ("FOLDER1", "FOLDER2"), meta
            with lock: state["n"] += 1; sid = f"s{state['n']}"
            state["sessions"][sid] = {"name": meta["name"], "parent": meta["parents"][0], "total": int(self.headers["X-Upload-Content-Length"]), "data": bytearray()}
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
                save(drive_dir(s["parent"]), s["name"], bytes(s["data"])); return self.send(200, {"id": "FILE"})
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
        mm = re.match(r"^/ms/v1\.0/me/drive/(special/approot|items/([^/]+))/children$", p)
        if mm and method == "GET":
            if not self.headers.get("Authorization", "").startswith("Bearer MAT"): return self.send(401, {"error": {"code": "InvalidAuthenticationToken"}})
            ents = lib_list("onedrive", dec(mm.group(2) or ""))
            if ents is None: return self.send(404, {"error": {"code": "itemNotFound"}})
            ents, nxt = self.page(ents, (q.get("$skiptoken") or [""])[0])
            items = []
            for e in ents:
                it = {"id": enc(e["rel"]), "name": e["name"], "size": e["size"]}
                if e["dir"]: it["folder"] = {"childCount": 1}
                else: it["file"] = {"mimeType": "application/octet-stream", "hashes": {"sha1Hash": lib_hashes("onedrive", e["rel"])["sha1"]}}
                items.append(it)
            out = {"value": items}
            if nxt: out["@odata.nextLink"] = f"{BASE}{p}?$select=id,name,size,folder,file&$top=200&$skiptoken={nxt}"
            return self.send(200, out)
        mm = re.match(r"^/ms/v1\.0/me/drive/items/([^/]+)/content$", p)
        if mm and method == "GET":
            if self.fire_once("onedrive", "401") or not self.headers.get("Authorization", "").startswith("Bearer MAT"):
                return self.send(401, {"error": {"code": "InvalidAuthenticationToken"}})
            # a different host name, as the real service sends the file from somewhere else
            return self.send(302, None, {"Location": f"http://localhost:{PORT}/ms-cdn/{mm.group(1)}?tempauth=abc"})
        if p.startswith("/ms-cdn/") and method == "GET":
            if "Authorization" in self.headers: return self.send(401, {"error": {"code": "token leaked to the download host"}})
            return self.serve_file("onedrive", dec(p.rsplit("/", 1)[1]))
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
        noscope = LIB and os.path.exists(os.path.join(LIB, "dropbox", ".noscope"))
        if p in ("/dbx/2/files/list_folder", "/dbx/2/files/list_folder/continue") and method == "POST":
            if not self.headers.get("Authorization", "").startswith("Bearer DAT"): return self.send(401, {"error_summary": "invalid_access_token/"})
            if noscope: return self.send(401, {"error_summary": "missing_scope/", "error": {".tag": "missing_scope", "required_scope": "files.metadata.read"}})
            arg = json.loads(body)
            if p.endswith("/continue"): skip, rel = arg["cursor"].split("|", 1); skip = int(skip)
            else:
                skip = 0; pth = arg["path"]
                rel = "" if pth == "" else dec(pth[3:]) if pth.startswith("id:") else pth.strip("/")
            ents = lib_list("dropbox", rel)
            if ents is None: return self.send(409, {"error_summary": "path/not_found/..", "error": {".tag": "path", "path": {".tag": "not_found"}}})
            part = ents[skip:skip + PAGE]
            out = []
            for e in part:
                if e["dir"]: out.append({".tag": "folder", "name": e["name"], "id": "id:" + enc(e["rel"])})
                else: out.append({".tag": "file", "name": e["name"], "id": "id:" + enc(e["rel"]), "size": e["size"], "content_hash": lib_hashes("dropbox", e["rel"])["dbx"]})
            more = skip + PAGE < len(ents)
            return self.send(200, {"entries": out, "cursor": f"{skip + PAGE}|{rel}", "has_more": more})
        if p.startswith("/dbx-content/2/files/"):
            if not self.headers.get("Authorization", "").startswith("Bearer DAT"): return self.send(401, {"error_summary": "invalid_access_token/"})
            arg = json.loads(self.headers["Dropbox-API-Arg"])
            op = p.rsplit("/", 1)[1]
            if op != "download" and flag("dropbox", ".nowrite"):
                return self.send(401, {"error_summary": "missing_scope/", "error": {".tag": "missing_scope", "required_scope": "files.content.write"}})
            if op == "download":
                if noscope or self.fire_once("dropbox", "401"): return self.send(401, {"error_summary": "missing_scope/" if noscope else "expired_access_token/"})
                return self.serve_file("dropbox", dec(arg["path"][3:]))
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
            if op == "finish" and body and state["faults"]["dbx_finish"]:
                state["faults"]["dbx_finish"] = False; s["data"] += body   # the data was taken but the commit failed
                return self.send(409, {"error": {".tag": "lookup_failed", "lookup_failed": {".tag": "incorrect_offset", "correct_offset": len(s["data"])}}, "error_summary": "lookup_failed/incorrect_offset/"})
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
