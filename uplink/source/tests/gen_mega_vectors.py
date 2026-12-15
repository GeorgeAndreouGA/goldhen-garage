# Test vectors for MEGA's sign-in maths, produced with mega.py's own crypto + pycryptodome (independent of the C++ code).
# Needs: pip install mega.py pycryptodome. Writes the JSON that mega_crypto_test.cpp reads (tests/mega_vectors.json).
import json, os, hashlib, base64
from Crypto.PublicKey import RSA
from Crypto.Cipher import AES
from mega.crypto import prepare_key, stringhash, str_to_a32, a32_to_str, a32_to_base64, base64_url_encode, encrypt_key, base64_to_a32

def b64(b): return base64.urlsafe_b64encode(b).decode().rstrip('=')
def mpi(n):
    bl = n.bit_length(); nb = (bl + 7)//8
    return bytes([bl >> 8, bl & 255]) + n.to_bytes(nb, 'big')

vec = {}
# --- v2 account
pw = "correct horse battery staple ünï"; email = "someone@example.com"
salt = os.urandom(32)
dk = hashlib.pbkdf2_hmac('sha512', pw.encode(), salt, 100000, 32)
pw_key = dk[:16]; uh = b64(dk[16:32])
master = os.urandom(16)
key = RSA.generate(2048)
p, q, d = key.p, key.q, key.d
u = pow(q, -1, p)
priv = mpi(p) + mpi(q) + mpi(d) + mpi(u)
while len(priv) % 16: priv += b'\0'
privk = b64(AES.new(master, AES.MODE_ECB).encrypt(priv))
sid = bytes([1 + (x % 250) for x in os.urandom(43)])
plain = sid + os.urandom(5)
c = pow(int.from_bytes(plain, 'big'), key.e, key.n)
csid = b64(mpi(c))
k = b64(AES.new(pw_key, AES.MODE_ECB).encrypt(master))
vec['v2'] = dict(version=2, email=email, password=pw, salt=b64(salt), pw_key=pw_key.hex(), uh=uh, master=master.hex(),
                 reply=json.dumps({"k": k, "csid": csid, "privk": privk, "u": "abcdefghijk"}), sid=b64(sid))
# --- v1 account (mega.py's own functions)
pw1 = "oldpassword1"; email1 = "legacy@example.com"
pk1 = prepare_key(str_to_a32(pw1))
uh1 = stringhash(email1, pk1)
vec['v1'] = dict(version=1, email=email1, password=pw1, salt="", pw_key=a32_to_str(pk1).hex(), uh=uh1)
json.dump(vec, open('/tmp/vectors.json', 'w'), indent=1)
print("vectors written")
