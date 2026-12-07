#!/usr/bin/env python3
"""Generate tests/slopcrypto/pubkey-cases.h: public-key cross-checks.

Usage: gen-pubkey-cases.py > tests/slopcrypto/pubkey-cases.h

Two independent sources, neither of them slopcrypto:
- OpenSSL (the `openssl` command): P-256 key pairs and ECDH shared secrets, ECDSA
  P-256/SHA-256 and P-384/SHA-384 signatures, RSA keys of 2048, 3072 and 4096 bits (and
  a few other sizes for the bounds) with PKCS#1 v1.5 and PSS signatures for SHA-256,
  SHA-384 and SHA-512, and PSS signatures with other salt lengths and MGF1 hashes.
- A small model in exact Python integers, written here from the same specifications
  (SEC 1 group law, FIPS 186-5 ECDSA, RFC 8017 encodings): Montgomery-domain bignum
  results to compare slopcrypto's limb arithmetic against, ECDSA signatures on chosen
  digests that reach the edge cases of verification, and RSA signatures (m^d mod n
  with OpenSSL's private exponent) over deliberately malformed encodings.

Each case carries the result slopcrypto must give (the reason codes of
slopcrypto/src/ecp.h and rsa.h). Build-time tool only (Stage 8 #13 part 2, D-110);
the output is committed and `make check` needs neither OpenSSL nor this script.
Key generation is not seeded, so a rerun gives different (equally valid) cases.
"""

import hashlib
import os
import random
import re
import subprocess
import sys
import tempfile

RNG = random.Random(8017)
TMP = tempfile.mkdtemp(prefix="gen-pubkey-")

# ------------------------------------------------------------------ OpenSSL helpers


def run(*args, data=None):
    result = subprocess.run(["openssl", *args], input=data, capture_output=True,
                            check=False)
    if result.returncode != 0:
        sys.exit("gen-pubkey-cases.py: openssl %s failed: %s"
                 % (" ".join(args), result.stderr.decode(errors="replace")))
    return result.stdout


def path(name):
    return os.path.join(TMP, name)


def write(name, data):
    with open(path(name), "wb") as f:
        f.write(data)
    return path(name)


def text_fields(pem_path):
    """The hex blocks of `openssl pkey -text`, by label."""
    text = run("pkey", "-in", pem_path, "-text", "-noout").decode()
    fields, label = {}, None
    for line in text.splitlines():
        m = re.match(r"^(\w[\w ]*?):\s*(.*)$", line)
        if m and not line.startswith(" "):
            label = m.group(1)
            fields[label] = m.group(2).strip()
        elif label is not None and line.startswith(" "):
            fields[label] = fields[label] + line.strip()
    return fields


def hex_int(text):
    return int(text.replace(":", ""), 16)


def ec_key(curve, name):
    pem = path(name + ".pem")
    run("genpkey", "-algorithm", "EC", "-pkeyopt", "ec_paramgen_curve:" + curve,
        "-out", pem)
    der = run("pkey", "-in", pem, "-pubout", "-outform", "DER")
    size = 32 if curve == "P-256" else 48
    public = der[-(1 + 2 * size):]
    assert public[0] == 4
    private = hex_int(text_fields(pem)["priv"])
    write(name + ".pub.der", der)
    return pem, private, public


def der_integers(der):
    """r and s of a DER ECDSA-Sig-Value."""
    assert der[0] == 0x30
    pos, values = 2 if der[1] < 0x80 else 3, []
    for _ in range(2):
        assert der[pos] == 0x02
        length = der[pos + 1]
        values.append(int.from_bytes(der[pos + 2:pos + 2 + length], "big"))
        pos += 2 + length
    return values


def probable_prime(bits):
    """A random prime of exactly `bits` bits with the two top bits set (Miller-Rabin)."""
    while True:
        candidate = RNG.getrandbits(bits) | (3 << (bits - 2)) | 1
        if candidate % 65537 == 1 or any(candidate % q == 0 for q in (3, 5, 7, 11, 13)):
            continue
        d, r = candidate - 1, 0
        while d % 2 == 0:
            d, r = d // 2, r + 1
        for _ in range(40):
            x = pow(RNG.randrange(2, candidate - 1), d, candidate)
            if x in (1, candidate - 1):
                continue
            for _ in range(r - 1):
                x = x * x % candidate
                if x == candidate - 1:
                    break
            else:
                break
        else:
            return candidate


def der_rsa_private_key(n, e, d, p, q):
    """RFC 8017 appendix A.1.2 RSAPrivateKey (version 0) in DER."""
    def length(size):
        if size < 0x80:
            return bytes([size])
        raw = size.to_bytes((size.bit_length() + 7) // 8, "big")
        return bytes([0x80 | len(raw)]) + raw

    def integer(value):
        raw = value.to_bytes(value.bit_length() // 8 + 1, "big")
        return b"\x02" + length(len(raw)) + raw
    body = b"".join(integer(v) for v in (0, n, e, d, p, q, d % (p - 1), d % (q - 1),
                                           pow(q, -1, p)))
    return b"\x30" + length(len(body)) + body


KEY_NOTES = []
ORACLE_NOTES = []


def rsa_key(bits):
    pem = path("rsa%d.pem" % bits)
    run("genpkey", "-algorithm", "RSA", "-pkeyopt", "rsa_keygen_bits:%d" % bits,
        "-pkeyopt", "rsa_keygen_pubexp:65537", "-out", pem)
    fields = text_fields(pem)
    n, d = hex_int(fields["modulus"]), hex_int(fields["privateExponent"])
    if n.bit_length() != bits:
        # OpenSSL's key can come out shorter than asked for (the run that made the
        # committed header records which sizes, in KEY_NOTES): make the primes here and
        # hand OpenSSL the key to sign with.
        KEY_NOTES.append("%d bits: OpenSSL returned a %d-bit modulus; the model made the key"
                         % (bits, n.bit_length()))
        while True:
            p = probable_prime((bits + 1) // 2)
            q = probable_prime(bits // 2)
            n = p * q
            if p != q and n.bit_length() == bits:
                break
        d = pow(65537, -1, (p - 1) * (q - 1))
        der = write("rsa%d.der" % bits, der_rsa_private_key(n, 65537, d, p, q))
        run("pkey", "-inform", "DER", "-in", der, "-out", pem)
        fields = text_fields(pem)
        assert hex_int(fields["modulus"]) == n
    assert n.bit_length() == bits and pow(pow(5, 65537, n), d, n) == 5
    return pem, n, d


HASHES = {"sha256": (hashlib.sha256, "SLOP_HASH_SHA256", bytes.fromhex(
    "3031300d060960864801650304020105000420")),
          "sha384": (hashlib.sha384, "SLOP_HASH_SHA384", bytes.fromhex(
              "3041300d060960864801650304020205000430")),
          "sha512": (hashlib.sha512, "SLOP_HASH_SHA512", bytes.fromhex(
              "3051300d060960864801650304020305000440"))}


def rsa_sign(pem, message, hash_name, pss=False, salt="digest", mgf=None):
    args = ["dgst", "-" + hash_name, "-sign", pem]
    if pss:
        args += ["-sigopt", "rsa_padding_mode:pss", "-sigopt", "rsa_pss_saltlen:" + salt,
                 "-sigopt", "rsa_mgf1_md:" + (mgf or hash_name)]
    return run(*args, data=message)

def openssl_accepts(pem, padding, hash_name, message, signature):
    """OpenSSL's own verdict on one RSA row: `openssl pkeyutl -verify` on the message
    digest, PKCS#1 v1.5, or PSS with MGF1 of the same hash and salt length = digest
    length (D-110's rules)."""
    digest = write("oracle.digest", HASHES[hash_name][0](message).digest())
    sig = write("oracle.sig", signature)
    args = ["openssl", "pkeyutl", "-verify", "-inkey", pem, "-in", digest, "-sigfile", sig,
            "-pkeyopt", "digest:" + hash_name]
    if padding == "RSA_PSS":
        args += ["-pkeyopt", "rsa_padding_mode:pss", "-pkeyopt", "rsa_pss_saltlen:digest",
                 "-pkeyopt", "rsa_mgf1_md:" + hash_name]
    else:
        args += ["-pkeyopt", "rsa_padding_mode:pkcs1"]
    result = subprocess.run(args, capture_output=True, check=False)
    if result.returncode not in (0, 1):
        sys.exit("gen-pubkey-cases.py: openssl pkeyutl -verify failed to run: "
                 + result.stderr.decode(errors="replace"))
    return result.returncode == 0


# Row classes where OpenSSL accepts and D-110 refuses on purpose: the reason, and the
# expected result. Every other row must get the same verdict from OpenSSL as from the
# expectation; a disagreement stops the generator.
ORACLE_EXCEPTIONS = {
    "RSA_BAD_MODULUS_SIZE": "the modulus is outside 2048..4096 bits (the owners'\n"
                            " *   answer 1); OpenSSL verified these signatures",
    "DigestInfo without the NULL parameters": "DigestInfo without NULL (the owners'\n"
                                              " *   answer 4); OpenSSL verified it",
}


def oracle_check(rows, keys, names):
    agree = 0
    exceptions = {}
    for key, padding, hash_id, message, signature, expected, what in rows:
        bits = names[key]
        hash_name = next(h for h, v in HASHES.items() if v[1] == hash_id)
        accepted = openssl_accepts(keys[bits][0], padding, hash_name, message, signature)
        if accepted == (expected == "RSA_VALID"):
            agree += 1
            continue
        reason = ORACLE_EXCEPTIONS.get(expected) or ORACLE_EXCEPTIONS.get(what)
        if reason is None or not accepted:
            sys.exit("gen-pubkey-cases.py: OpenSSL %s the row \"%s\" (%d bits, %s, %s), "
                     "expected %s" % ("accepts" if accepted else "refuses", what, bits,
                                      padding, hash_name, expected))
        exceptions[reason] = exceptions.get(reason, 0) + 1
    ORACLE_NOTES.append("OpenSSL `pkeyutl -verify` agrees with %d of %d RSA rows" %
                        (agree, len(rows)))
    for reason, count in sorted(exceptions.items()):
        ORACLE_NOTES.append("exception: %d row(s) OpenSSL accepts and D-110 refuses:\n"
                            " *   %s" % (count, reason))


# --------------------------------------------------------- Python model: EC groups

CURVES = {
    "P-256": dict(
        p=2**256 - 2**224 + 2**192 + 2**96 - 1,
        n=0xFFFFFFFF00000000FFFFFFFFFFFFFFFFBCE6FAADA7179E84F3B9CAC2FC632551,
        b=0x5AC635D8AA3A93E7B3EBBD55769886BC651D06B0CC53B0F63BCE3C3E27D2604B,
        g=(0x6B17D1F2E12C4247F8BCE6E563A440F277037D812DEB33A0F4A13945D898C296,
           0x4FE342E2FE1A7F9B8EE7EB4A7C0F9E162BCE33576B315ECECBB6406837BF51F5),
        size=32),
    "P-384": dict(
        p=2**384 - 2**128 - 2**96 + 2**32 - 1,
        n=int("FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFC7634D81F4372DDF"
              "581A0DB248B0A77AECEC196ACCC52973", 16),
        b=int("B3312FA7E23EE7E4988E056BE3F82D19181D9C6EFE8141120314088F5013875A"
              "C656398D8A2ED19D2A85C8EDD3EC2AEF", 16),
        g=(int("AA87CA22BE8B05378EB1C71EF320AD746E1D3B628BA79B9859F741E082542A38"
               "5502F25DBF55296C3A545E3872760AB7", 16),
           int("3617DE4A96262C6F5D9E98BF9292DC29F8F41DBD289A147CE9DA3113B5F0B8C0"
               "0A60B1CE1D7E819D7A431D7C90EA0E5F", 16)),
        size=48),
}


def ec_add(c, a, b):
    p = c["p"]
    if a is None:
        return b
    if b is None:
        return a
    if a[0] == b[0] and (a[1] + b[1]) % p == 0:
        return None
    if a == b:
        lam = (3 * a[0] * a[0] - 3) * pow(2 * a[1], -1, p) % p
    else:
        lam = (b[1] - a[1]) * pow(b[0] - a[0], -1, p) % p
    x = (lam * lam - a[0] - b[0]) % p
    return (x, (lam * (a[0] - x) - a[1]) % p)


def ec_mul(c, k, point):
    result = None
    for bit in bin(k)[2:] if k > 0 else "":
        result = ec_add(c, result, result)
        if bit == "1":
            result = ec_add(c, result, point)
    return result


def encode_point(c, point):
    return b"\x04" + point[0].to_bytes(c["size"], "big") + point[1].to_bytes(c["size"], "big")


def on_curve(c, x, y):
    p = c["p"]
    return (y * y - (x * x * x - 3 * x + c["b"])) % p == 0


def lift_x(c, x):
    """A point with this x, or None (p = 3 mod 4 for both curves)."""
    p = c["p"]
    rhs = (x * x * x - 3 * x + c["b"]) % p
    y = pow(rhs, (p + 1) // 4, p)
    return (x, y) if y * y % p == rhs else None


def digest_int(c, digest):
    return int.from_bytes(digest[:c["size"]], "big")


def ecdsa_sign(c, d, e, k):
    n = c["n"]
    r = ec_mul(c, k, c["g"])[0] % n
    s = pow(k, -1, n) * (e + r * d) % n
    assert r != 0 and s != 0
    return r, s


def ecdsa_ok(c, q, e, r, s):
    n = c["n"]
    if not (0 < r < n and 0 < s < n):
        return False
    w = pow(s, -1, n)
    x = ec_add(c, ec_mul(c, e % n * w % n, c["g"]), ec_mul(c, r * w % n, q))
    return x is not None and x[0] % n == r

# -------------------------------------------------------- Python model: RSA encodings


def mgf1(hash_fn, seed, length):
    out, counter = b"", 0
    while len(out) < length:
        out += hash_fn(seed + counter.to_bytes(4, "big")).digest()
        counter += 1
    return out[:length]


def pss_encode(hash_fn, message, mod_bits, salt_length=None, trailer=0xbc, top=0,
               separator=0x01, ps_byte=0, other_hash=False):
    """EMSA-PSS-ENCODE (RFC 8017 9.1.1) with optional faults; returns EM as an int."""
    h_length = hash_fn().digest_size
    salt_length = h_length if salt_length is None else salt_length
    em_bits = mod_bits - 1
    em_length = (em_bits + 7) // 8
    m_hash = hash_fn(message + (b"x" if other_hash else b"")).digest()
    salt = bytes(RNG.getrandbits(8) for _ in range(salt_length))
    h = hash_fn(bytes(8) + m_hash + salt).digest()
    ps_length = em_length - salt_length - h_length - 2
    ps = bytearray(ps_length)
    if ps_byte:
        ps[ps_length // 2] = ps_byte
    db = bytes(ps) + bytes([separator]) + salt
    masked = bytearray(a ^ b for a, b in zip(db, mgf1(hash_fn, h, len(db))))
    clear = 8 * em_length - em_bits
    masked[0] &= 0xff >> clear
    masked[0] |= top
    return int.from_bytes(bytes(masked) + h + bytes([trailer]), "big")


def pkcs1_encode(k, body, ps_fill=0xff, ps_length=None, block_type=1, first=0,
                 separator=0):
    """00 01 FF..FF 00 || body, with optional faults; returns EM as an int."""
    ps_length = k - len(body) - 3 if ps_length is None else ps_length
    em = (bytes([first, block_type]) + bytes([ps_fill]) * ps_length + bytes([separator]) +
          body)
    em = em + bytes(k - len(em)) if len(em) < k else em
    assert len(em) == k, (len(em), k)
    return int.from_bytes(em, "big")

# ---------------------------------------------------------------------- C output


def c_hex(data, indent):
    text = data.hex()
    if not text:
        return '""'
    parts = [text[i:i + 64] for i in range(0, len(text), 64)]
    return ("\n" + " " * indent).join('"%s"' % p for p in parts)


def nbytes(value, length):
    return value.to_bytes(length, "big")


def bn_cases(out):
    out.append("/* Montgomery arithmetic against Python integers: m odd, a and b below m,")
    out.append(" * all n_limbs * 8 bytes; sum = a + b, difference = a - b, product = a b (mod m),")
    out.append(" * power = a^e mod m. */")
    out.append("static const struct bn_case bn_cases[] = {")
    shapes = []
    for limbs in (1, 2, 3, 4, 5, 6, 7, 8, 17, 64):
        top = 2 ** (64 * limbs)
        shapes.append((limbs, RNG.randrange(top // 2, top) | 1))        # top bit set
    for limbs in (1, 4, 6, 33):
        top = 2 ** (64 * limbs)
        shapes.append((limbs, RNG.randrange(top >> 63, top >> 1) | 1))  # top bit clear
    for limbs in (1, 4, 6):
        top = 2 ** (64 * limbs)
        shapes.append((limbs, top - 1))                                 # all ones
        shapes.append((limbs, 5 if limbs == 1 else top // 2 ** 64 + 1)) # top limb 1, ..., 1
        shapes.append((limbs, 3 if limbs == 1 else top // 2 ** 64 * 3 + 1))
    for limbs, m in shapes:
        size = 8 * limbs
        pairs = [(RNG.randrange(m), RNG.randrange(m))]
        if limbs <= 6:
            pairs += [(m - 1, m - 1), (0, m - 1), (1, m - 1)]
        for a, b in pairs:
            e = RNG.getrandbits(RNG.choice((1, 17, 64, 200)))
            out.append("    {%d,\n     %s,\n     %s,\n     %s,\n     %s,\n     %s,\n"
                       "     %s,\n     %s,\n     %s},"
                       % (limbs, c_hex(nbytes(m, size), 5), c_hex(nbytes(a, size), 5),
                          c_hex(nbytes(b, size), 5), c_hex(nbytes((a + b) % m, size), 5),
                          c_hex(nbytes((a - b) % m, size), 5),
                          c_hex(nbytes(a * b % m, size), 5),
                          c_hex(nbytes(e, (e.bit_length() + 7) // 8), 5),
                          c_hex(nbytes(pow(a, e, m), size), 5)))
    out.append("};\n")


def ecdh_cases(out):
    out.append("/* P-256 ECDH from OpenSSL: private keys, public keys, shared secret. */")
    out.append("static const struct ecdh_case p256_ecdh_cases[] = {")
    for i in range(12):
        pem_a, d_a, pub_a = ec_key("P-256", "ecdh-a%d" % i)
        pem_b, d_b, pub_b = ec_key("P-256", "ecdh-b%d" % i)
        shared = run("pkeyutl", "-derive", "-inkey", pem_a, "-peerkey",
                     path("ecdh-b%d.pub.der" % i), "-peerform", "DER")
        other = run("pkeyutl", "-derive", "-inkey", pem_b, "-peerkey",
                    path("ecdh-a%d.pub.der" % i), "-peerform", "DER")
        assert shared == other and len(shared) == 32
        c = CURVES["P-256"]
        assert encode_point(c, ec_mul(c, d_a, c["g"])) == pub_a
        out.append("    {%s,\n     %s,\n     %s,\n     %s,\n     %s},"
                   % (c_hex(nbytes(d_a, 32), 5), c_hex(pub_a, 5), c_hex(nbytes(d_b, 32), 5),
                      c_hex(pub_b, 5), c_hex(shared, 5)))
    out.append("};\n")


def ecdsa_cases(out):
    for curve, hash_name, name in (("P-256", "sha256", "p256"), ("P-384", "sha384", "p384")):
        c = CURVES[curve]
        out.append("/* ECDSA %s/%s signatures from OpenSSL (r || s). */"
                   % (curve, hash_name.upper()))
        out.append("static const struct ecdsa_case %s_ecdsa_cases[] = {" % name)
        for i in range(8):
            pem, d, public = ec_key(curve, "%s-%d" % (name, i))
            message = RNG.randbytes(RNG.choice((0, 1, 31, 64, 100, 200)))
            r, s = der_integers(run("dgst", "-" + hash_name, "-sign", pem, data=message))
            q = ec_mul(c, d, c["g"])
            assert encode_point(c, q) == public
            e = digest_int(c, HASHES[hash_name][0](message).digest())
            assert ecdsa_ok(c, q, e, r, s)
            out.append("    {%s,\n     %s,\n     %s},"
                       % (c_hex(public, 5), c_hex(message, 5),
                          c_hex(nbytes(r, c["size"]) + nbytes(s, c["size"]), 5)))
        out.append("};\n")


def ecdsa_edge_cases(out):
    out.append("/* ECDSA on chosen digests (Python model), each with the result of")
    out.append(" * ecdsa_verify_digest and what it exercises. */")
    out.append("static const struct ecdsa_digest_case ecdsa_digest_cases[] = {")
    rows = []
    for curve, cid in (("P-256", "EC_P256"), ("P-384", "EC_P384")):
        c = CURVES[curve]
        n, size = c["n"], c["size"]
        d = RNG.randrange(1, n)
        q = ec_mul(c, d, c["g"])
        k = RNG.randrange(1, n)
        r = ec_mul(c, k, c["g"])[0] % n

        def row(public, digest, r_value, s_value, expected, what):
            rows.append((cid, public, digest, nbytes(r_value, size), nbytes(s_value, size),
                         expected, what))

        # u1 G = u2 Q, so the final addition is a doubling: e = r d.
        e = r * d % n
        s = pow(k, -1, n) * (e + r * d) % n
        assert ecdsa_ok(c, q, e, r, s)
        row(encode_point(c, q), nbytes(e, size), r, s, "ECDSA_VALID",
            "u1 G = u2 Q (doubling in the last addition)")
        # u1 G + u2 Q = O: e = -r d, any s.
        e = -r * d % n
        row(encode_point(c, q), nbytes(e, size), r, 1234567, "ECDSA_INFINITY",
            "u1 G + u2 Q at infinity")
        # The x-coordinate of the sum is n or more and must be reduced: Q is such a point,
        # e = 0 so u1 = 0, and s = r so u2 = 1, hence the sum is Q.
        for x in range(n + 1, c["p"]):
            big = lift_x(c, x)
            if big is not None:
                break
        rr = big[0] - n
        assert ecdsa_ok(c, big, 0, rr, rr)
        row(encode_point(c, big), bytes(size), rr, rr, "ECDSA_VALID",
            "x of the sum >= n, reduced mod n")
        row(encode_point(c, big), bytes(size), big[0], rr, "ECDSA_BAD_RANGE",
            "r = x of the sum without the reduction (>= n)")
        # A tiny s and s + n.
        s_small = 1 + RNG.randrange(5)
        e = (s_small * k - r * d) % n
        assert ecdsa_ok(c, q, e, r, s_small)
        row(encode_point(c, q), nbytes(e, size), r, s_small, "ECDSA_VALID", "small s")
        row(encode_point(c, q), nbytes(e, size), r, s_small + n, "ECDSA_BAD_RANGE",
            "small s plus n")
        # e = 0, and e = n which reduces to 0: the same signature.
        s = pow(k, -1, n) * (r * d) % n
        assert ecdsa_ok(c, q, 0, r, s)
        row(encode_point(c, q), bytes(size), r, s, "ECDSA_VALID", "e = 0")
        row(encode_point(c, q), nbytes(n, size), r, s, "ECDSA_VALID", "e = n, reduced to 0")
        e_big = 2 ** (8 * size) - 1
        s = pow(k, -1, n) * (e_big - n + r * d) % n
        row(encode_point(c, q), nbytes(e_big, size), r, s, "ECDSA_VALID",
            "e = 2^bits - 1, reduced once")
        # Digests longer and shorter than the order: only the leftmost bytes count.
        long_digest = RNG.randbytes(size + 16)
        e = int.from_bytes(long_digest[:size], "big") % n
        s = pow(k, -1, n) * (e + r * d) % n
        row(encode_point(c, q), long_digest, r, s, "ECDSA_VALID", "digest longer than n")
        tail = bytearray(long_digest)
        tail[-1] ^= 1
        row(encode_point(c, q), bytes(tail), r, s, "ECDSA_VALID",
            "digest longer than n, bits beyond n ignored")
        short_digest = RNG.randbytes(20)
        e = int.from_bytes(short_digest, "big")
        s = pow(k, -1, n) * (e + r * d) % n
        row(encode_point(c, q), short_digest, r, s, "ECDSA_VALID", "20-byte digest")
        # Public keys refused for the stated reason.
        small = next(lift_x(c, x) for x in range(1, 1000) if lift_x(c, x) is not None)
        assert small[0] + c["p"] < 2 ** (8 * size)
        e = RNG.randrange(n)
        s = 1 + RNG.randrange(n - 1)
        raw = encode_point(c, small)
        row(raw, nbytes(e, size), r, s, "ECDSA_MISMATCH", "valid point with a small x")
        row(b"\x04" + nbytes(small[0] + c["p"], size) + raw[1 + size:], nbytes(e, size),
            r, s, "ECDSA_BAD_KEY_RANGE", "x + p for a valid x")
        row(b"\x04" + raw[1:1 + size] + nbytes(c["p"], size), nbytes(e, size), r, s,
            "ECDSA_BAD_KEY_RANGE", "y = p")
        row(b"\x04" + bytes(2 * size), nbytes(e, size), r, s, "ECDSA_BAD_KEY_NOT_ON_CURVE",
            "(0, 0), an infinity encoding of some libraries")
        row(b"\x04" + raw[1:-1] + bytes([raw[-1] ^ 1]), nbytes(e, size), r, s,
            "ECDSA_BAD_KEY_NOT_ON_CURVE", "y changed by one")
        row(b"\x00" + bytes(2 * size), nbytes(e, size), r, s, "ECDSA_BAD_KEY_FORMAT",
            "leading 00")
        row(b"\x02" + raw[1:], nbytes(e, size), r, s, "ECDSA_BAD_KEY_FORMAT",
            "compressed prefix")
        row(b"\x00", nbytes(e, size), r, s, "ECDSA_BAD_KEY_FORMAT",
            "SEC 1 encoding of infinity (length 1)")
        # r, s at the boundaries.
        for r_value, s_value, what in ((0, s, "r = 0"), (r, 0, "s = 0"), (n, s, "r = n"),
                                       (r, n, "s = n"), (n + 1, s, "r = n + 1"),
                                       (r, n + 1, "s = n + 1"),
                                       (2 ** (8 * size) - 1, s, "r = 2^bits - 1"),
                                       (r, 2 ** (8 * size) - 1, "s = 2^bits - 1")):
            row(encode_point(c, q), nbytes(e, size), r_value, s_value, "ECDSA_BAD_RANGE",
                what)
        row(encode_point(c, q), nbytes(e, size), n - 1, n - 1, "ECDSA_MISMATCH",
            "r = s = n - 1 (in range, wrong)")
    for cid, public, digest, r_value, s_value, expected, what in rows:
        out.append("    {%s, %s,\n     %s,\n     %s,\n     %s,\n     \"%s\"},"
                   % (cid, expected, c_hex(public, 5), c_hex(digest, 5),
                      c_hex(r_value + s_value, 5), what))
    out.append("};\n")


def rsa_cases(out):
    keys = {}
    for bits in (2048, 3072, 4096, 2049, 2050, 2051, 2052, 2053, 2054, 2055, 1024, 2047,
                 4097):
        keys[bits] = rsa_key(bits)
    names = sorted(keys)
    out.append("/* RSA moduli from OpenSSL (public exponent 65537), indexed by rsa_cases. */")
    out.append("static const char *const rsa_moduli[] = {")
    for bits in names:
        k = (bits + 7) // 8
        out.append("    /* %d bits */\n    %s," % (bits, c_hex(nbytes(keys[bits][1], k), 4)))
    out.append("};\n")
    rows = []

    def add(bits, padding, hash_name, message, signature, expected, what):
        rows.append((names.index(bits), padding, HASHES[hash_name][1], message, signature,
                     expected, what))

    def raw_sign(bits, em):
        _, n, d = keys[bits]
        assert em < n
        return nbytes(pow(em, d, n), (bits + 7) // 8)

    def pss_below_n(bits, *args, **options):
        """A PSS encoding below the modulus (a set top bit can push it above n; a new
        salt gives another encoding)."""
        for _ in range(1000):
            em = pss_encode(*args, **options)
            if em < keys[bits][1]:
                return em
        sys.exit("gen-pubkey-cases.py: no PSS encoding below n")

    # OpenSSL signatures for every accepted size, hash and padding.
    for bits, hash_names in ((2048, HASHES), (3072, HASHES), (4096, HASHES),
                             (2049, ("sha256",)), (2050, ("sha512",))):
        pem = keys[bits][0]
        for hash_name in hash_names:
            message = RNG.randbytes(RNG.choice((0, 3, 64, 150)))
            add(bits, "RSA_PKCS1_V15", hash_name, message, rsa_sign(pem, message, hash_name),
                "RSA_VALID", "OpenSSL PKCS#1 v1.5")
            add(bits, "RSA_PSS", hash_name, message,
                rsa_sign(pem, message, hash_name, pss=True), "RSA_VALID", "OpenSSL PSS")
    # Size bounds: valid signatures under keys outside 2048..4096 bits.
    for bits in (1024, 2047, 4097):
        message = b"size bound"
        add(bits, "RSA_PKCS1_V15", "sha256", message,
            rsa_sign(keys[bits][0], message, "sha256"), "RSA_BAD_MODULUS_SIZE",
            "%d-bit modulus" % bits)
    # PSS from OpenSSL with parameters outside the TLS 1.3 rule (salt = hash length).
    pem = keys[2048][0]
    message = b"pss parameters"
    for salt, what in (("0", "salt length 0"), ("20", "salt length 20"),
                       ("33", "salt length 33"), ("max", "maximum salt length")):
        add(2048, "RSA_PSS", "sha256", message,
            rsa_sign(pem, message, "sha256", pss=True, salt=salt), "RSA_PSS_PADDING", what)
    add(2048, "RSA_PSS", "sha256", message,
        rsa_sign(pem, message, "sha256", pss=True, mgf="sha512"), "RSA_PSS_PADDING",
        "MGF1 with SHA-512")
    add(2048, "RSA_PSS", "sha384", message,
        rsa_sign(pem, message, "sha256", pss=True), "RSA_PSS_PADDING",
        "SHA-256 signature checked as SHA-384")

    # Malformed PKCS#1 v1.5 encodings, signed with the private exponent.
    for bits, hash_names in ((2048, ("sha256", "sha512")), (4096, ("sha384",))):
        k = (bits + 7) // 8
        message = RNG.randbytes(40)
        for hash_name in hash_names:
            hash_fn, _, prefix = HASHES[hash_name]
            h = hash_fn(message).digest()
            t = prefix + h
            add(bits, "RSA_PKCS1_V15", hash_name, message, raw_sign(bits, pkcs1_encode(k, t)),
                "RSA_VALID", "model encoding")
            for em, what in (
                    (pkcs1_encode(k, t + b"\x00", ps_length=k - len(t) - 4),
                     "a byte after the digest"),
                    (pkcs1_encode(k, t + RNG.randbytes(k - len(t) - 11), ps_length=8),
                     "8 bytes of padding, garbage after the digest"),
                    (pkcs1_encode(k, t, ps_length=7), "7 bytes of padding, zeros after"),
                    (pkcs1_encode(k, t, ps_length=0), "no padding, zeros after"),
                    (pkcs1_encode(k, h), "no DigestInfo"),
                    (pkcs1_encode(k, HASHES["sha384" if hash_name != "sha384" else
                                             "sha256"][2][:-1] + bytes([len(h)]) + h),
                     "the DigestInfo of another hash"),
                    (pkcs1_encode(k, bytes([prefix[0], prefix[1] - 2, prefix[2],
                                            prefix[3] - 2]) + prefix[4:15] + prefix[17:] + h),
                     "DigestInfo without the NULL parameters"),
                    (pkcs1_encode(k, prefix[:-1] + bytes([prefix[-1] + 1]) + h + b"\x00",
                                  ps_length=k - len(t) - 4),
                     "digest length octet one too large"),
                    (pkcs1_encode(k, b"\x30\x81" + t[1:], ps_length=k - len(t) - 4),
                     "BER long-form length of the DigestInfo SEQUENCE"),
                    (pkcs1_encode(k, t, block_type=2), "block type 02"),
                    (pkcs1_encode(k, t, block_type=0), "block type 00"),
                    (pkcs1_encode(k, t, first=1), "first byte 01"),
                    (pkcs1_encode(k, t, ps_fill=0xfe), "padding bytes FE"),
                    (pkcs1_encode(k, t, separator=0xff), "no 00 after the padding"),
                    (pkcs1_encode(k, prefix + hash_fn(message + b"x").digest()),
                     "digest of another message")):
                add(bits, "RSA_PKCS1_V15", hash_name, message, raw_sign(bits, em),
                    "RSA_MISMATCH", what)

    # Malformed PSS encodings: 2048 bits (one top bit), 2049 (emLen = k - 1, no top
    # bit), 2050 (seven top bits).
    for bits, hash_names in ((2048, ("sha256", "sha384")), (2049, ("sha256",)),
                             (2050, ("sha512",))):
        for hash_name in hash_names:
            hash_fn = HASHES[hash_name][0]
            message = RNG.randbytes(33)
            add(bits, "RSA_PSS", hash_name, message,
                raw_sign(bits, pss_encode(hash_fn, message, bits)), "RSA_VALID",
                "model encoding")
            top_bit = {2048: 0x80, 2049: 0, 2050: 0x02}[bits]
            faults = [(dict(trailer=0xbb), "RSA_PSS_TRAILER", "trailer bb"),
                      (dict(trailer=0x00), "RSA_PSS_TRAILER", "trailer 00"),
                      (dict(separator=0x02), "RSA_PSS_PADDING", "separator 02"),
                      (dict(separator=0x00), "RSA_PSS_PADDING", "separator 00"),
                      (dict(ps_byte=0x01), "RSA_PSS_PADDING", "a nonzero padding byte"),
                      (dict(salt_length=0), "RSA_PSS_PADDING", "salt length 0"),
                      (dict(salt_length=hash_fn().digest_size - 1), "RSA_PSS_PADDING",
                       "salt one byte short"),
                      (dict(other_hash=True), "RSA_MISMATCH", "digest of another message")]
            if top_bit:
                faults.append((dict(top=top_bit), "RSA_PSS_TOP_BITS", "a top bit set"))
            for options, expected, what in faults:
                add(bits, "RSA_PSS", hash_name, message,
                    raw_sign(bits, pss_below_n(bits, hash_fn, message, bits, **options)),
                    expected, what)
        if bits == 2049:
            # m >= 256^emLen (2^2048 <= m < n): I2OSP(m, emLen) fails.
            n = keys[bits][1]
            em = 2 ** 2048 + pss_encode(HASHES["sha256"][0], b"too large", bits) % (
                n - 2 ** 2048)
            assert 2 ** 2048 <= em < n
            add(bits, "RSA_PSS", "sha256", b"too large", raw_sign(bits, em),
                "RSA_PSS_TOO_LARGE", "m >= 256^emLen")

    # The top-bit mask covers 8 emLen - emBits bits: 7 to 2 bits for moduli of 2 to 7
    # bits mod 8. RSAVP1 gives m < n < 2^modBits, so of those bits only the lowest (bit
    # modBits - 1 = emBits) can ever be set in a signature; the higher ones cannot occur.
    # For each class: a valid model encoding, then that lowest masked bit set.
    for bits in (2050, 2051, 2052, 2053, 2054, 2055):
        hash_fn = HASHES["sha256"][0]
        clear = 8 * ((bits - 1 + 7) // 8) - (bits - 1)
        assert 2 <= clear <= 7
        message = RNG.randbytes(20)
        add(bits, "RSA_PSS", "sha256", message,
            raw_sign(bits, pss_encode(hash_fn, message, bits)), "RSA_VALID",
            "model encoding, %d-bit top mask" % clear)
        add(bits, "RSA_PSS", "sha256", message,
            raw_sign(bits, pss_below_n(bits, hash_fn, message, bits,
                                       top=0x80 >> (clear - 1))),
            "RSA_PSS_TOP_BITS", "lowest of %d masked top bits set" % clear)

    oracle_check(rows, keys, names)
    out.append("/* RSA signatures: modulus index, padding, hash, message, signature, the")
    out.append(" * result of rsa_verify and what the case is. */")
    out.append("static const struct rsa_case rsa_cases[] = {")
    for key, padding, hash_id, message, signature, expected, what in rows:
        out.append("    {%d, %s, %s, %s,\n     %s,\n     %s,\n     \"%s\"},"
                   % (key, padding, hash_id, expected, c_hex(message, 5),
                      c_hex(signature, 5), what))
    out.append("};")


def main():
    version = run("version").decode().strip()
    out = ["/* Generated by tests/slopcrypto/gen/gen-pubkey-cases.py from OpenSSL (the openssl",
           " * command) and an exact-integer Python model; do not edit (Stage 8 #13 part 2,",
           " * D-110). */\n"]
    # Each test file defines the macro of the cases it uses before including the header,
    # so no file holds unused static arrays.
    for macro, section in (("PUBKEY_BIGNUM_CASES", bn_cases),
                           ("PUBKEY_ECDH_CASES", ecdh_cases),
                           ("PUBKEY_ECDSA_CASES", ecdsa_cases),
                           ("PUBKEY_ECDSA_DIGEST_CASES", ecdsa_edge_cases),
                           ("PUBKEY_RSA_CASES", rsa_cases)):
        out.append("#ifdef " + macro)
        section(out)
        out[-1] = out[-1].rstrip("\n")
        out.append("#endif\n")
    notes = ["/* This run: " + version + "."]
    notes += [" * " + note + "." for note in KEY_NOTES + ORACLE_NOTES]
    notes[-1] += " */\n"
    out[3:3] = notes
    print("\n".join(out).rstrip("\n"))


main()
