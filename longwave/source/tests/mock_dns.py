#!/usr/bin/env python3
"""A tiny DNS server for the host name tests (UDP, A records only), plus the test driver.

  python3 mock_dns.py PATH_TO_dns_test        runs the whole test: starts the server, runs dns_test against it, checks the answers
  python3 mock_dns.py --serve [port]          only serves (port 5353)
"""
import socket, struct, subprocess, sys, threading, time, os

COUNTS = {}
def name_of(pkt, i=12):
    parts = []
    while pkt[i]:
        n = pkt[i]; parts.append(pkt[i + 1:i + 1 + n].decode()); i += 1 + n
    return ".".join(parts).lower(), i + 1

def reply(pkt, qend, rcode, answers, id_=None):
    h = struct.pack(">HHHHHH", id_ if id_ is not None else struct.unpack(">H", pkt[:2])[0], 0x8180 | rcode, 1, len(answers), 0, 0)
    body = pkt[12:qend + 4] + b"".join(answers)
    return h + body

def a_rr(ip):   # name is a pointer to the question
    return b"\xc0\x0c" + struct.pack(">HHIH", 1, 1, 300, 4) + bytes(int(x) for x in ip.split("."))
def cname_rr(target):
    enc = b"".join(bytes([len(p)]) + p.encode() for p in target.split(".")) + b"\0"
    return b"\xc0\x0c" + struct.pack(">HHIH", 5, 1, 300, len(enc)) + enc

def serve(sock):
    while True:
        try: pkt, addr = sock.recvfrom(512)
        except OSError: return
        if len(pkt) < 17: continue
        name, qend = name_of(pkt)
        COUNTS[name] = COUNTS.get(name, 0) + 1
        qtype = struct.unpack(">H", pkt[qend:qend + 2])[0]
        if qtype != 1: sock.sendto(reply(pkt, qend, 0, []), addr); continue
        if name == "good.test": sock.sendto(reply(pkt, qend, 0, [a_rr("10.1.2.3")]), addr)
        elif name == "multi.test": sock.sendto(reply(pkt, qend, 0, [a_rr("10.0.0.1"), a_rr("10.0.0.2"), a_rr("10.0.0.3")]), addr)
        elif name == "chain.test": sock.sendto(reply(pkt, qend, 0, [cname_rr("real.chain.test"), a_rr("10.9.9.9")]), addr)
        elif name == "radio.test": sock.sendto(reply(pkt, qend, 0, [a_rr("127.0.0.1")]), addr)   # for the end-to-end run with mock_radio.py
        elif name == "gone.test": sock.sendto(reply(pkt, qend, 3, []), addr)
        elif name == "empty.test": sock.sendto(reply(pkt, qend, 0, []), addr)
        elif name == "silent.test": pass
        elif name == "noisy.test":
            sock.sendto(reply(pkt, qend, 0, [a_rr("6.6.6.6")], id_=(struct.unpack(">H", pkt[:2])[0] ^ 0xffff)), addr)   # another question's answer
            sock.sendto(b"\x00\x01garbage", addr)
            sock.sendto(reply(pkt, qend, 0, [a_rr("10.7.7.7")]), addr)
        elif name == "flaky.test":   # the first question is lost, the second one is answered (our retry)
            if COUNTS[name] >= 2: sock.sendto(reply(pkt, qend, 0, [a_rr("10.4.4.4")]), addr)
        elif name == "Mixed.Case.test".lower(): sock.sendto(reply(pkt, qend, 0, [a_rr("10.5.5.5")]), addr)
        else: sock.sendto(reply(pkt, qend, 3, []), addr)

def main():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.bind(("127.0.0.1", 5353 if sys.argv[1] == "--serve" and len(sys.argv) < 3 else (int(sys.argv[2]) if sys.argv[1] == "--serve" else 0)))
    port = s.getsockname()[1]
    if sys.argv[1] == "--serve": serve(s); return
    threading.Thread(target=serve, args=(s,), daemon=True).start()
    env = dict(os.environ, LONGWAVE_DNS="127.0.0.1:%d" % port)
    exe = sys.argv[1]
    fails = []
    def run(names):
        t = time.time()
        p = subprocess.run([exe] + names, env=env, capture_output=True, text=True, timeout=60)
        return [l for l in p.stdout.strip().splitlines() if not l.startswith("[longwave]")], time.time() - t   # (the app's own log lines go to stdout too)
    def check(label, ok):
        print(("PASS " if ok else "FAIL ") + label)
        if not ok: fails.append(label)

    out, _ = run(["good.test"]);              check("one A record: " + out[0], out == ["good.test OK 10.1.2.3"])
    out, _ = run(["multi.test"]);             check("three A records in order: " + out[0], out == ["multi.test OK 10.0.0.1,10.0.0.2,10.0.0.3"])
    out, _ = run(["chain.test"]);             check("CNAME in front of the A record: " + out[0], out == ["chain.test OK 10.9.9.9"])
    out, _ = run(["noisy.test"]);             check("wrong-id and garbage packets are ignored: " + out[0], out == ["noisy.test OK 10.7.7.7"])
    out, _ = run(["Mixed.Case.test"]);        check("upper-case name: " + out[0], out == ["Mixed.Case.test OK 10.5.5.5"])
    out, _ = run(["192.0.2.55"]);             check("a dotted address needs no server: " + out[0], out == ["192.0.2.55 OK 192.0.2.55"])
    COUNTS.clear()
    out, _ = run(["good.test", "good.test", "GOOD.test"])
    check("the answer is remembered (asked %d time)" % COUNTS.get("good.test", 0), out == ["good.test OK 10.1.2.3"] * 2 + ["GOOD.test OK 10.1.2.3"] and COUNTS.get("good.test") == 1)
    out, _ = run(["gone.test"]);              check("no such name: " + out[0], out[0].startswith("gone.test FAIL can't find gone.test") and "no such name" in out[0])
    out, _ = run(["empty.test"]);             check("an answer without an address: " + out[0], out[0].startswith("empty.test FAIL") and "nothing" in out[0])
    COUNTS.clear()
    out, secs = run(["flaky.test"]);          check("a lost question is asked again (%.1f s, asked %d times): %s" % (secs, COUNTS.get("flaky.test", 0), out[0]), out == ["flaky.test OK 10.4.4.4"] and 1 <= secs < 4)
    out, secs = run(["silent.test"]);         check("a silent server gives up in time (%.1f s): %s" % (secs, out[0]), out[0].startswith("silent.test FAIL") and "no answer" in out[0] and secs < 6)
    print("%d check(s) failed" % len(fails) if fails else "all passed")
    sys.exit(1 if fails else 0)

main()
