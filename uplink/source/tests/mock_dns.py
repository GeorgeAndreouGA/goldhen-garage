#!/usr/bin/env python3
"""A tiny DNS server for tests/dns_test.cpp. Answers by name:
  plain.test      A 192.0.2.10
  multi.test      A 192.0.2.21, .22, .23
  chain.test      CNAME alias.test + A 192.0.2.11 in one answer (names compressed)
  cnameonly.test  CNAME target.test and nothing else; target.test is A 192.0.2.12
  missing.test    NXDOMAIN
  broken.test     SERVFAIL
  flaky.test      the first query is dropped, the second is answered (A 192.0.2.13)
  stray.test      a packet with the wrong id first, then the right answer (A 192.0.2.14)
  dead.test       never answers
  nodata.test     no error, no records
Usage: mock_dns.py <port>
"""
import socket, struct, sys

port = int(sys.argv[1])
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.bind(("127.0.0.1", port))
seen = {}

def parse_q(d):
    p = 12
    labels = []
    while d[p]:
        l = d[p]; labels.append(d[p+1:p+1+l].decode()); p += 1 + l
    p += 1
    qtype, qclass = struct.unpack(">HH", d[p:p+4])
    return ".".join(labels), qtype, qclass, p + 4

def enc(name):
    return b"".join(bytes([len(x)]) + x.encode() for x in name.split(".")) + b"\0"

def rr(name_bytes, typ, rdata, ttl=60):
    return name_bytes + struct.pack(">HHIH", typ, 1, ttl, len(rdata)) + rdata

def reply(d, rcode, answers, qend):
    hdr = d[:2] + struct.pack(">HHHHH", 0x8180 | rcode, 1, len(answers), 0, 0)
    return hdr + d[12:qend] + b"".join(answers)

def a(ip): return bytes(int(x) for x in ip.split("."))

print("mock dns on", port, flush=True)
while True:
    d, addr = s.recvfrom(1500)
    name, qtype, qclass, qend = parse_q(d)
    seen[name] = seen.get(name, 0) + 1
    ptr = b"\xc0\x0c"
    if name == "plain.test":
        out = reply(d, 0, [rr(ptr, 1, a("192.0.2.10"))], qend)
    elif name == "multi.test":
        out = reply(d, 0, [rr(ptr, 1, a("192.0.2.%d" % i)) for i in (21, 22, 23)], qend)
    elif name == "chain.test":
        alias = enc("alias.test")
        alias_ptr = struct.pack(">H", 0xC000 | (qend + 12))   # points at the CNAME's own data (qend + 2 name + 10 fixed)
        out = reply(d, 0, [rr(ptr, 5, alias), rr(alias_ptr, 1, a("192.0.2.11"))], qend)
    elif name == "cnameonly.test":
        out = reply(d, 0, [rr(ptr, 5, enc("target.test"))], qend)
    elif name == "target.test":
        out = reply(d, 0, [rr(ptr, 1, a("192.0.2.12"))], qend)
    elif name == "missing.test":
        out = reply(d, 3, [], qend)
    elif name == "broken.test":
        out = reply(d, 2, [], qend)
    elif name == "flaky.test":
        if seen[name] == 1:
            continue
        out = reply(d, 0, [rr(ptr, 1, a("192.0.2.13"))], qend)
    elif name == "stray.test":
        wrong = bytes([d[0] ^ 0xFF, d[1]]) + d[2:]
        s.sendto(reply(wrong, 0, [rr(ptr, 1, a("203.0.113.99"))], qend), addr)
        out = reply(d, 0, [rr(ptr, 1, a("192.0.2.14"))], qend)
    elif name == "nodata.test":
        out = reply(d, 0, [], qend)
    elif name == "dead.test":
        continue
    else:
        out = reply(d, 3, [], qend)
    s.sendto(out, addr)
