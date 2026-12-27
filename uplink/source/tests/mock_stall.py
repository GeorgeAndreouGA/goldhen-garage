#!/usr/bin/env python3
"""A TLS server that accepts a connection, reads the start of the request and then stops reading for good: what a dropped
Wi-Fi link looks like to an upload.   mock_stall.py PORT CERT KEY"""
import socket, ssl, sys, time

ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
ctx.load_cert_chain(sys.argv[2], sys.argv[3])
srv = socket.socket()
srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
srv.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 65536)
srv.bind(("127.0.0.1", int(sys.argv[1])))
srv.listen(8)
held = []
while True:
    s, _ = srv.accept()
    try:
        t = ctx.wrap_socket(s, server_side=True)
        t.recv(1024)
        held.append(t)   # never read again, never close
    except OSError:
        pass
