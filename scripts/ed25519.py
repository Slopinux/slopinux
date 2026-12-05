#!/usr/bin/env python3
"""Ed25519 (RFC 8032 §5.1) in plain Python: a build-time oracle, not runtime code.

It signs the test packages and repositories at build time (Stage 8, D-061) and
cross-checks slopcrypto's C implementation. It is written independently of the C code
on purpose: projective (X:Y:Z) coordinates with the unified twisted-Edwards addition
law, square roots by the (p+3)/8 exponent, and Python integers for everything mod L.
It is not constant time and must never handle a real secret key.

Usage:
  ed25519.py selftest VECTORS          check the RFC 8032 vector file
  ed25519.py public SEEDHEX            print the public key
  ed25519.py sign SEEDHEX FILE         print the signature of FILE's bytes
  ed25519.py cases COUNT               print COUNT deterministic cross-check cases:
                                       seed message public signature sha512(message)
"""

import hashlib
import sys

P = 2**255 - 19
L = 2**252 + 27742317777372353535851937790883648493
D = (-121665 * pow(121666, P - 2, P)) % P
SQRT_M1 = pow(2, (P - 1) // 4, P)


def _add(p1, p2):
    x1, y1, z1 = p1
    x2, y2, z2 = p2
    a = z1 * z2 % P
    b = a * a % P
    c = x1 * x2 % P
    d = y1 * y2 % P
    e = D * c % P * d % P
    f = (b - e) % P
    g = (b + e) % P
    x3 = a * f % P * (((x1 + y1) * (x2 + y2) - c - d) % P) % P
    y3 = a * g % P * ((d + c) % P) % P  # a = -1, so D - aC = D + C
    z3 = f * g % P
    return (x3, y3, z3)


def _mul(scalar, point):
    result = (0, 1, 1)
    addend = point
    while scalar:
        if scalar & 1:
            result = _add(result, addend)
        addend = _add(addend, addend)
        scalar >>= 1
    return result


def _encode(point):
    x, y, z = point
    zinv = pow(z, P - 2, P)
    x, y = x * zinv % P, y * zinv % P
    return (y | ((x & 1) << 255)).to_bytes(32, "little")


def _recover_x(y, sign):
    x2 = (y * y - 1) * pow(D * y * y + 1, P - 2, P) % P
    if x2 == 0:
        return None if sign else 0
    x = pow(x2, (P + 3) // 8, P)
    if (x * x - x2) % P != 0:
        x = x * SQRT_M1 % P
    if (x * x - x2) % P != 0:
        return None
    if (x & 1) != sign:
        x = P - x
    return x


def _decode(data):
    if len(data) != 32:
        return None
    value = int.from_bytes(data, "little")
    y = value & ((1 << 255) - 1)
    if y >= P:
        return None
    x = _recover_x(y, value >> 255)
    if x is None:
        return None
    return (x, y, 1)


_BY = 4 * pow(5, P - 2, P) % P
BASE = (_recover_x(_BY, 0), _BY, 1)


def _h(*parts):
    digest = hashlib.sha512()
    for part in parts:
        digest.update(part)
    return digest.digest()


def _expand(seed):
    if len(seed) != 32:
        raise ValueError("an Ed25519 seed is 32 bytes")
    h = _h(seed)
    s = int.from_bytes(h[:32], "little")
    s &= (1 << 254) - 8
    s |= 1 << 254
    return s, h[32:]


def public_key(seed):
    s, _ = _expand(seed)
    return _encode(_mul(s, BASE))


def sign(seed, message):
    s, prefix = _expand(seed)
    a = _encode(_mul(s, BASE))
    r = int.from_bytes(_h(prefix, message), "little") % L
    rb = _encode(_mul(r, BASE))
    k = int.from_bytes(_h(rb, a, message), "little") % L
    return rb + ((r + k * s) % L).to_bytes(32, "little")


def verify(public, message, signature):
    if len(public) != 32 or len(signature) != 64:
        return False
    a = _decode(public)
    r = _decode(signature[:32])
    s = int.from_bytes(signature[32:], "little")
    if a is None or r is None or s >= L:
        return False
    k = int.from_bytes(_h(signature[:32], public, message), "little") % L
    neg_a = ((P - a[0]) % P, a[1], a[2])
    return _encode(_add(_mul(s, BASE), _mul(k, neg_a))) == signature[:32]


def read_vectors(path):
    vectors = []
    with open(path, encoding="ascii") as handle:
        for line in handle:
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            name, seed, public, message, signature = line.split()
            vectors.append((name, bytes.fromhex(seed), bytes.fromhex(public),
                            b"" if message == "-" else bytes.fromhex(message),
                            bytes.fromhex(signature)))
    return vectors


def selftest(path):
    failures = 0
    vectors = read_vectors(path)
    for name, seed, public, message, signature in vectors:
        if public_key(seed) != public:
            print("ed25519.py: FAIL: %s public key" % name, file=sys.stderr)
            failures += 1
        if sign(seed, message) != signature:
            print("ed25519.py: FAIL: %s signature" % name, file=sys.stderr)
            failures += 1
        if not verify(public, message, signature):
            print("ed25519.py: FAIL: %s verify" % name, file=sys.stderr)
            failures += 1
        bad = bytearray(signature)
        bad[0] ^= 1
        if verify(public, message, bytes(bad)):
            print("ed25519.py: FAIL: %s accepted a flipped bit" % name, file=sys.stderr)
            failures += 1
    if len(vectors) != 5:
        print("ed25519.py: FAIL: expected 5 vectors, read %d" % len(vectors),
              file=sys.stderr)
        failures += 1
    if failures:
        return 1
    print("ed25519.py: selftest PASS (%d RFC 8032 vectors)" % len(vectors))
    return 0


def cases(count):
    """Deterministic (seed, message) pairs: message lengths 0..299 and beyond a block."""
    for i in range(count):
        seed = hashlib.sha256(b"slopinux-ed25519-case-%d" % i).digest()
        length = (i * 37) % 300
        stream = b""
        block = seed
        while len(stream) < length:
            block = hashlib.sha512(block).digest()
            stream += block
        message = stream[:length]
        public = public_key(seed)
        signature = sign(seed, message)
        print(seed.hex(), message.hex() or "-", public.hex(), signature.hex(),
              hashlib.sha512(message).hexdigest())


def main(argv):
    if len(argv) == 3 and argv[1] == "selftest":
        return selftest(argv[2])
    if len(argv) == 3 and argv[1] == "public":
        print(public_key(bytes.fromhex(argv[2])).hex())
        return 0
    if len(argv) == 4 and argv[1] == "sign":
        with open(argv[3], "rb") as handle:
            print(sign(bytes.fromhex(argv[2]), handle.read()).hex())
        return 0
    if len(argv) == 3 and argv[1] == "cases":
        cases(int(argv[2]))
        return 0
    print(__doc__, file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
