#!/usr/bin/env python3
"""A throwaway certificate authority and two certificates for 127.0.0.1 (one good, one long expired), for the tests.
  make_test_certs.py OUTDIR      writes ca.pem, good.pem, expired.pem, server.key
Needs the "cryptography" package.
"""
import datetime as dt, ipaddress, sys

from cryptography import x509
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec
from cryptography.x509.oid import NameOID

out = sys.argv[1]
now = dt.datetime.now(dt.timezone.utc)
day = dt.timedelta(days=1)
ca_key, key = ec.generate_private_key(ec.SECP256R1()), ec.generate_private_key(ec.SECP256R1())
name = lambda cn: x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, cn)])


def cert(subject, pub, start, end, ca):
    b = (x509.CertificateBuilder().subject_name(name(subject)).issuer_name(name("Uplink test CA")).public_key(pub)
         .serial_number(x509.random_serial_number()).not_valid_before(start).not_valid_after(end)
         .add_extension(x509.BasicConstraints(ca=ca, path_length=None), critical=True))
    if not ca:
        b = b.add_extension(x509.SubjectAlternativeName([x509.DNSName("127.0.0.1"),
                                                         x509.IPAddress(ipaddress.ip_address("127.0.0.1"))]), critical=False)
    return b.sign(ca_key, hashes.SHA256()).public_bytes(serialization.Encoding.PEM)


open(out + "/ca.pem", "wb").write(cert("Uplink test CA", ca_key.public_key(), now - 3650 * day, now + 3650 * day, True))
open(out + "/good.pem", "wb").write(cert("127.0.0.1", key.public_key(), now - day, now + 30 * day, False))
open(out + "/expired.pem", "wb").write(cert("127.0.0.1", key.public_key(), now - 800 * day, now - 400 * day, False))
open(out + "/server.key", "wb").write(key.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8,
                                                        serialization.NoEncryption()))
