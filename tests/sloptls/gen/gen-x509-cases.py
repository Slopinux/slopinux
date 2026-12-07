#!/usr/bin/env python3
"""Generate tests/sloptls/x509-cases.rs: certificate chains with expected verdicts.

Usage: gen-x509-cases.py > tests/sloptls/x509-cases.rs

Build-time tool only (Stage 8 #13 part 3, D-115); the output is committed and
`make check` needs neither OpenSSL nor this script. Keys are fresh on every run, so a
rerun gives different (equally valid) certificates.

How the data is made:
- Keys come from `openssl genpkey`, their SubjectPublicKeyInfo from `openssl pkey`.
- Every certificate's tbsCertificate is built here, field by field (derbuild.py), so
  that wrong certificates can be made on purpose; it is signed by `openssl dgst -sign`
  (RSA PKCS#1 v1.5 and PSS, ECDSA) or `openssl pkeyutl -sign -rawin` (Ed25519).
- Each case names the certificates the server sends (in order), the trust anchors, the
  host name and the time, and the verdict sloptls must give: success, or the error kind
  and the certificate it is about. These verdicts are written by hand below.

The generator is not its own oracle: every case is also run through
`openssl verify -x509_strict -purpose sslserver -partial_chain -auth_level 0 -attime T`
with `-verify_hostname` or `-verify_ip`, the anchors as -CAfile and the rest of the
list as -untrusted. OpenSSL must accept exactly the cases expected to succeed, except
where a case names an exception class from EXCEPTIONS: a place where the owners'
policy (or D-115's conservative choice) differs from OpenSSL. A disagreement without an
exception, or an exception that does not happen, stops the generator. The counts per
class are written into the output.
"""

import os
import subprocess
import sys
import tempfile
import hashlib
import base64

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from derbuild import (  # noqa: E402
    CN, O, bit_string, boolean, epoch, explicit, generalized_time, implicit, integer,
    name, null, octet_string, oid, oid_content, printable, seq, set_of, time_value, tlv, utc, utc_time,
    utf8,
)

TMP = tempfile.mkdtemp(prefix="gen-x509-")

# Every place where sloptls deliberately refuses what OpenSSL accepts (or the reverse).
EXCEPTIONS = {
    "sha1": "owners' answer 2 (2026-12-07): chains with a SHA-1 signature are refused; "
            "OpenSSL at -auth_level 0 accepts them",
    "rsa-size": "owners' answer 2 and D-110 answer 1: RSA keys under 2,048 bits are refused",
    "rsa-exponent": "D-110 answer 2: RSA exponent only 65537",
    "ecdsa-mixed": "D-110 answer 3: ECDSA only P-256/SHA-256 and P-384/SHA-384",
    "pss-params": "D-110 answer 5: PSS salt = hash length, MGF1 hash = message hash",
    "curve": "D-094: EC keys only P-256 and P-384",
    "name-constraints": "owners' answer 3: name constraints refuse the chain",
    "policy": "D-115 O-10 (owners, 2026-12-07): policy extensions that need processing "
              "refuse the chain",
    "chain-length": "owners' answer 4: at most 8 certificates (D-115 O-12: counting the "
                    "anchor; the server's list too, ignored certificates included)",
    "path-order": "D-115 O-5 (owners, 2026-12-07): every certificate before the anchor point "
                  "is in the path, in the order sent; OpenSSL searches the list",
    "ca-leaf": "D-115 O-2 (owners, 2026-12-07): a server certificate with cA TRUE that is "
               "not itself an anchor is refused",
    "ku-tls13": "RFC 8446 4.4.2.2: keyUsage, if present, must have digitalSignature",
    "name-bytes": "D-115 O-4 (owners, 2026-12-07): issuer and subject names are compared "
                  "as encoded bytes",
    "serial": "D-115 O-15 (owners, 2026-12-07) / RFC 5280 4.1.2.2: serial numbers over 20 "
              "bytes refused",
    "rsa-even": "slopcrypto refuses an RSA key with an even modulus (it can never verify); "
                "OpenSSL does not look at the server key's modulus when verifying a chain",
    "der": "D-115 F (owners, 2026-12-07), strict DER (X.690 11.1, 11.5): an explicitly "
           "encoded DEFAULT value is refused",
    "san-strict": "review of PR #123 (P2): every subjectAltName entry must be well formed "
                  "(RFC 5280 4.2.1.6) or the certificate is refused; OpenSSL skips entries "
                  "it does not match against",
    "bit-string": "review of PR #123 (P3): BIT STRING unused bits must be zero and a named "
                  "bit list has no trailing zero bits (X.690 11.2); OpenSSL does not check",
}

# ------------------------------------------------------------------ OpenSSL helpers


def run(args, data=None, check=True):
    result = subprocess.run(["openssl", *args], input=data, capture_output=True, check=False)
    if check and result.returncode != 0:
        sys.exit("gen-x509-cases.py: openssl %s failed: %s"
                 % (" ".join(args), result.stderr.decode(errors="replace")))
    return result


def path(name_):
    return os.path.join(TMP, name_)


class Key:
    def __init__(self, label, kind, options):
        self.label = label
        self.kind = kind
        self.file = path(label + ".pem")
        run(["genpkey", *options, "-out", self.file])
        self.spki = run(["pkey", "-in", self.file, "-pubout", "-outform", "DER"]).stdout
        # Key identifier, RFC 5280 4.2.1.2 method (1): SHA-1 of the subjectPublicKey bits.
        bits = parse_spki_bits(self.spki)
        self.key_id = hashlib.sha1(bits).digest()


def parse_spki_bits(spki):
    """The subjectPublicKey BIT STRING value of a DER SubjectPublicKeyInfo."""
    def read(data, pos):
        tag = data[pos]
        n = data[pos + 1]
        pos += 2
        if n & 0x80:
            count = n & 0x7F
            n = int.from_bytes(data[pos:pos + count], "big")
            pos += count
        return tag, data[pos:pos + n], pos + n
    _, body, _ = read(spki, 0)
    _, _, after_alg = read(body, 0)
    _, bits, _ = read(body, after_alg)
    return bits[1:]


class EvenModulusKey:
    """The SubjectPublicKeyInfo of `base` (an RSA key) with the modulus made even."""

    def __init__(self, label, base):
        self.label, self.kind = label, "rsa"
        n = int.from_bytes(rsa_modulus(base.spki), "big") & ~1
        rsakey = seq(integer(n), integer(65537))
        self.spki = seq(seq(oid("1.2.840.113549.1.1.1"), null()), bit_string(rsakey))
        self.key_id = hashlib.sha1(rsakey).digest()


def rsa_modulus(spki):
    def read(data, pos):
        tag, n = data[pos], data[pos + 1]
        pos += 2
        if n & 0x80:
            k = n & 0x7F
            n = int.from_bytes(data[pos:pos + k], "big")
            pos += k
        return data[pos:pos + n], pos + n
    rsakey = seq_content = read(parse_spki_bits(spki), 0)[0]
    return read(seq_content, 0)[0].lstrip(b"\x00") if rsakey else b""


def make_keys():
    keys = {}
    spec = {
        "p256": ("ec", ["-algorithm", "EC", "-pkeyopt", "ec_paramgen_curve:P-256",
                        "-pkeyopt", "ec_param_enc:named_curve"]),
        "p384": ("ec", ["-algorithm", "EC", "-pkeyopt", "ec_paramgen_curve:P-384",
                        "-pkeyopt", "ec_param_enc:named_curve"]),
        "p521": ("ec", ["-algorithm", "EC", "-pkeyopt", "ec_paramgen_curve:P-521",
                        "-pkeyopt", "ec_param_enc:named_curve"]),
        "rsa2048": ("rsa", ["-algorithm", "RSA", "-pkeyopt", "rsa_keygen_bits:2048"]),
        "rsa3072": ("rsa", ["-algorithm", "RSA", "-pkeyopt", "rsa_keygen_bits:3072"]),
        "rsa4096": ("rsa", ["-algorithm", "RSA", "-pkeyopt", "rsa_keygen_bits:4096"]),
        "rsa1024": ("rsa", ["-algorithm", "RSA", "-pkeyopt", "rsa_keygen_bits:1024"]),
        "rsa2048e3": ("rsa", ["-algorithm", "RSA", "-pkeyopt", "rsa_keygen_bits:2048",
                              "-pkeyopt", "rsa_keygen_pubexp:3"]),
        "ed25519": ("ed25519", ["-algorithm", "ED25519"]),
    }
    for label, (kind, options) in spec.items():
        keys[label] = Key(label, kind, options)
    keys["rsa-even"] = EvenModulusKey("rsa-even", keys["rsa2048"])
    # Second keys of the main types, for distinct roots, intermediates and leaves.
    for label in ("p256", "p384", "rsa2048", "ed25519"):
        for n in (2, 3, 4):
            kind, options = spec[label]
            keys["%s-%d" % (label, n)] = Key("%s-%d" % (label, n), kind, options)
    return keys


# ------------------------------------------------------------------ algorithms

RSA_OID = {"sha1": "1.2.840.113549.1.1.5", "sha256": "1.2.840.113549.1.1.11",
           "sha384": "1.2.840.113549.1.1.12", "sha512": "1.2.840.113549.1.1.13"}
ECDSA_OID = {"sha1": "1.2.840.10045.4.1", "sha256": "1.2.840.10045.4.3.2",
             "sha384": "1.2.840.10045.4.3.3", "sha512": "1.2.840.10045.4.3.4"}
HASH_OID = {"sha1": "1.3.14.3.2.26", "sha256": "2.16.840.1.101.3.4.2.1",
            "sha384": "2.16.840.1.101.3.4.2.2", "sha512": "2.16.840.1.101.3.4.2.3"}
HASH_LEN = {"sha1": 20, "sha256": 32, "sha384": 48, "sha512": 64}


class Sig:
    """A signature algorithm: how to encode its identifier and how to sign."""

    def __init__(self, kind, hash_="sha256", salt=None, mgf=None, params="null"):
        self.kind, self.hash, self.params = kind, hash_, params
        self.salt = HASH_LEN[hash_] if salt is None else salt
        self.mgf = hash_ if mgf is None else mgf

    def identifier(self):
        if self.kind == "rsa":
            return seq(oid(RSA_OID[self.hash]), null()) if self.params == "null" \
                else seq(oid(RSA_OID[self.hash]))
        if self.kind == "pss":
            return seq(oid("1.2.840.113549.1.1.10"), seq(
                explicit(0, seq(oid(HASH_OID[self.hash]), null())),
                explicit(1, seq(oid("1.2.840.113549.1.1.8"),
                                seq(oid(HASH_OID[self.mgf]), null()))),
                explicit(2, integer(self.salt))))
        if self.kind == "ecdsa":
            return seq(oid(ECDSA_OID[self.hash]))
        if self.kind == "ed25519":
            return seq(oid("1.3.101.112"))
        raise ValueError(self.kind)

    def sign(self, key, data):
        tbs = path("tbs.bin")
        with open(tbs, "wb") as f:
            f.write(data)
        if self.kind == "ed25519":
            return run(["pkeyutl", "-sign", "-rawin", "-inkey", key.file, "-in", tbs]).stdout
        args = ["dgst", "-" + self.hash, "-sign", key.file, "-binary"]
        if self.kind == "pss":
            args += ["-sigopt", "rsa_padding_mode:pss",
                     "-sigopt", "rsa_pss_saltlen:%d" % self.salt,
                     "-sigopt", "rsa_mgf1_md:" + self.mgf]
        return run(args + [tbs]).stdout


def default_sig(key):
    return {"rsa": Sig("rsa"), "ed25519": Sig("ed25519")}.get(
        key.kind, Sig("ecdsa", "sha384" if key.label.startswith("p384") else
                      "sha512" if key.label.startswith("p521") else "sha256"))


# ------------------------------------------------------------------ extensions


def ext(oid_text, value, critical=False):
    return seq(oid(oid_text), *( [boolean(True)] if critical else []), octet_string(value))


def bc(ca=True, pathlen=None, critical=True, explicit_false=False):
    items = []
    if ca:
        items.append(boolean(True))
    elif explicit_false:
        items.append(boolean(False))
    if pathlen is not None:
        items.append(integer(pathlen))
    return ext("2.5.29.19", seq(*items), critical)


KU_BITS = {"digitalSignature": 0, "keyEncipherment": 2, "keyAgreement": 4,
           "keyCertSign": 5, "cRLSign": 6}


def ku(*names, critical=True):
    value = 0
    for n in names:
        value |= 1 << KU_BITS[n]
    top = max(KU_BITS[n] for n in names)
    nbytes = top // 8 + 1
    data = bytearray(nbytes)
    for bit in range(top + 1):
        if value >> bit & 1:
            data[bit // 8] |= 0x80 >> (bit % 8)
    unused = nbytes * 8 - (top + 1)
    return ext("2.5.29.15", bit_string(bytes(data), unused), critical)


SERVER_AUTH = "1.3.6.1.5.5.7.3.1"
CLIENT_AUTH = "1.3.6.1.5.5.7.3.2"
ANY_EKU = "2.5.29.37.0"


def eku(*oids, critical=False):
    return ext("2.5.29.37", seq(*[oid(o) for o in oids]), critical)


SAN_NAMES = {}


def san_raw(*entries, names=(), critical=False):
    """A subjectAltName of encoded GeneralName entries; `names` are the ones a host can
    match, as text for the fuzz oracle."""
    value = ext("2.5.29.17", seq(*entries), critical)
    SAN_NAMES[value] = list(names)
    return value


def san(dns=(), ip=(), critical=False):
    import ipaddress
    entries = [tlv(0x82, d.encode()) for d in dns] + [tlv(0x87, a) for a in ip]
    value = ext("2.5.29.17", seq(*entries), critical)
    # The entries as text, for the fuzz oracle's metadata.
    SAN_NAMES[value] = list(dns) + [ipaddress.ip_address(a).compressed for a in ip]
    return value


def ski(key):
    return ext("2.5.29.14", octet_string(key.key_id))


def aki(key):
    return ext("2.5.29.35", seq(implicit(0, key.key_id)))


def name_constraints():
    return ext("2.5.29.30", seq(tlv(0xA0, seq(tlv(0x82, b"example.test")))), True)


def policy_constraints():
    return ext("2.5.29.36", seq(implicit(0, b"\x00")), True)


def certificate_policies(critical):
    return ext("2.5.29.32", seq(seq(oid("2.5.29.32.0"))), critical)


def unknown_ext(critical):
    return ext("1.3.6.1.4.1.55555.1.1", null(), critical)


def ipv4(text):
    return bytes(int(p) for p in text.split("."))


def ipv6(text):
    import ipaddress
    return ipaddress.IPv6Address(text).packed


# ------------------------------------------------------------------ certificates

NB = utc(2026, 1, 1)
NA = utc(2030, 1, 1)
NOW = epoch(utc(2027, 1, 1))
HOST = "www.example.test"


class Cert:
    pass


CERTS = {}


def certificate(label, cn, key, issuer=None, issuer_key=None, sig=None, serial=None,
                not_before=NB, not_after=NA, extensions=None, ca=False, version=3,
                outer_sig=None, subject=None, issuer_name=None, validity=None,
                corrupt_signature=False, leaf_san=None, extra=(), drop=(), unique_ids=b""):
    """Builds and signs one certificate. `issuer` None means self-signed."""
    c = Cert()
    c.label = label
    c.key = key
    c.subject = subject if subject is not None else name((O, "Slopinux test"), (CN, cn))
    signer = issuer.key if issuer is not None else key
    if issuer_key is not None:
        signer = issuer_key
    c.issuer = issuer
    issuer_der = issuer_name if issuer_name is not None else \
        (issuer.subject if issuer is not None else c.subject)
    sig = sig or default_sig(signer)
    if extensions is None:
        if ca:
            extensions = [bc(True), ku("keyCertSign", "cRLSign"), ski(key)]
        else:
            extensions = [ku("digitalSignature"), eku(SERVER_AUTH),
                          san(**(leaf_san or {"dns": [HOST]})), ski(key)]
        if issuer is not None:
            extensions.append(aki(signer))
        extensions = [e for e in extensions if e not in drop] + list(extra)
    serial = serial if serial is not None else integer(1000 + len(CERTS))
    if isinstance(serial, int):
        serial = integer(serial)
    fields = []
    if version != 1:
        fields.append(explicit(0, integer(version - 1)))
    fields += [serial, sig.identifier(), issuer_der,
               validity if validity is not None else seq(time_value(not_before), time_value(not_after)),
               c.subject, key.spki]
    if unique_ids:
        fields.append(unique_ids)
    if extensions and version == 3:
        fields.append(explicit(3, seq(*extensions)))
    tbs = seq(*fields)
    c.names = [n for e in (extensions if version == 3 else []) for n in SAN_NAMES.get(e, [])]
    signature = sig.sign(signer, tbs)
    if corrupt_signature:
        signature = signature[:-6] + bytes([signature[-6] ^ 0x01]) + signature[-5:]
    outer = (outer_sig or sig).identifier()
    c.der = seq(tbs, outer, bit_string(signature))
    c.not_before, c.not_after = not_before, not_after
    c.issuer_label = issuer.label if issuer is not None else label
    # Identities for the fuzz oracle (review of #123, finding 12): a certificate is
    # issued by every certificate whose (subject, key) is (issuer name, signer key),
    # and by none when its signature cannot verify.
    c.subject_id = c.subject.hex() + "|" + key.label
    valid_signature = not corrupt_signature and outer_sig is None and \
        (issuer_key is None or issuer is None or issuer_key is issuer.key)
    c.issuer_id = issuer_der.hex() + "|" + signer.label if valid_signature else "-"
    # The key whose holder signed this tbsCertificate, even when the certificate's
    # signature or outer algorithm was then damaged (the x509 fuzz oracle).
    c.signer = signer.label
    CERTS[label] = c
    return c


CASES = []


def case(label, chain, anchors, expect, host=HOST, at=NOW, exception=None):
    if exception is not None and exception not in EXCEPTIONS:
        sys.exit("unknown exception class " + exception)
    CASES.append({"name": label, "chain": chain, "anchors": anchors, "expect": expect,
                  "host": host, "at": at, "exception": exception})


def build(keys):
    k = keys
    # --- the main ECDSA P-256 hierarchy
    root = certificate("root", "Root A", k["p256"], ca=True)
    inter = certificate("inter", "Intermediate A", k["p256-2"], issuer=root, ca=True)
    leaf_san = {"dns": ["www.example.test", "example.test", "*.wild.example.test",
                        "xn--bcher-kva.example.test"],
                "ip": [ipv4("192.0.2.1"), ipv6("2001:db8::1")]}
    leaf = certificate("leaf", "www.example.test", k["p256-3"], issuer=inter, leaf_san=leaf_san)
    other_root = certificate("other-root", "Root B", k["p256-4"], ca=True)

    case("ok", ["leaf", "inter"], ["root"], "ok:p256")
    case("ok-root-sent", ["leaf", "inter", "root"], ["root"], "ok:p256")
    case("ok-anchor-list", ["leaf", "inter"], ["other-root", "root"], "ok:p256")
    case("ok-apex", ["leaf", "inter"], ["root"], "ok:p256", host="example.test")
    case("ok-upper-case", ["leaf", "inter"], ["root"], "ok:p256", host="WWW.Example.TEST")
    case("ok-a-label", ["leaf", "inter"], ["root"], "ok:p256", host="xn--bcher-kva.example.test")
    case("ok-wildcard", ["leaf", "inter"], ["root"], "ok:p256", host="a.wild.example.test")
    case("ok-wildcard-a-label", ["leaf", "inter"], ["root"], "ok:p256",
         host="xn--bcher-kva.wild.example.test")
    case("wildcard-two-labels", ["leaf", "inter"], ["root"], "HostNameMismatch@R0",
         host="a.b.wild.example.test")
    case("wildcard-no-label", ["leaf", "inter"], ["root"], "HostNameMismatch@R0",
         host="wild.example.test")
    case("ok-ipv4", ["leaf", "inter"], ["root"], "ok:p256", host="192.0.2.1")
    case("ok-ipv6", ["leaf", "inter"], ["root"], "ok:p256", host="2001:db8::1")
    case("ok-ipv6-long", ["leaf", "inter"], ["root"], "ok:p256",
         host="2001:0db8:0000:0000:0000:0000:0000:0001")
    case("ipv4-other", ["leaf", "inter"], ["root"], "HostNameMismatch@R0", host="192.0.2.2")
    case("ipv6-other", ["leaf", "inter"], ["root"], "HostNameMismatch@R0", host="2001:db8::2")
    case("host-other", ["leaf", "inter"], ["root"], "HostNameMismatch@R0",
         host="other.example.test")
    case("host-suffix", ["leaf", "inter"], ["root"], "HostNameMismatch@R0",
         host="www.example.test.evil")
    case("unknown-ca", ["leaf", "inter"], ["other-root"], "UnknownIssuer@R1")
    case("missing-intermediate", ["leaf"], ["root"], "UnknownIssuer@R0")
    # Owners' answer to O-6 (2026-12-07): certificates after the anchor point are ignored.
    case("wrong-order", ["inter", "leaf"], ["root"], "LeafIsCa@R0")
    case("extra-cert", ["leaf", "inter", "other-root"], ["root"], "ok:p256")
    case("extra-certs-after-root", ["leaf", "inter", "root", "other-root", "leaf"], ["root"],
         "ok:p256")
    case("pinned-intermediate", ["leaf", "inter"], ["inter"], "ok:p256")
    case("pinned-leaf-only", ["leaf"], ["leaf"], "ok:p256")

    # --- validity: inclusive at both ends, no tolerance (owners' answer 5)
    nb, na = epoch(NB), epoch(NA)
    case("at-not-before", ["leaf", "inter"], ["root"], "ok:p256", at=nb)
    case("before-not-before", ["leaf", "inter"], ["root"], "NotYetValid@A", at=nb - 1)
    case("at-not-after", ["leaf", "inter"], ["root"], "ok:p256", at=na)
    case("after-not-after", ["leaf", "inter"], ["root"], "Expired@A", at=na + 1)
    short = certificate("leaf-expired", "www.example.test", k["p256-3"], issuer=inter,
                        not_after=utc(2026, 6, 1))
    case("leaf-expired", ["leaf-expired", "inter"], ["root"], "Expired@R0")
    certificate("leaf-future", "www.example.test", k["p256-3"], issuer=inter,
                not_before=utc(2027, 1, 1, 0, 0, 1))
    case("leaf-not-yet-valid", ["leaf-future", "inter"], ["root"], "NotYetValid@R0")
    certificate("inter-expired", "Intermediate A", k["p256-2"], issuer=root, ca=True,
                not_after=utc(2026, 6, 1))
    case("intermediate-expired", ["leaf", "inter-expired"], ["root"], "Expired@R1")
    certificate("root-expired", "Root A", k["p256"], ca=True, not_after=utc(2026, 6, 1))
    case("anchor-expired", ["leaf", "inter"], ["root-expired"], "Expired@A")
    certificate("leaf-2050", "www.example.test", k["p256-3"], issuer=inter,
                not_after=utc(2050, 1, 1))
    case("generalized-2050", ["leaf-2050", "inter"], ["root"], "ok:p256")
    certificate("leaf-2049", "www.example.test", k["p256-3"], issuer=inter,
                not_after=utc(2049, 12, 31, 23, 59, 59))
    case("utc-2049", ["leaf-2049", "inter"], ["root"], "ok:p256")
    certificate("leaf-gt-2030", "www.example.test", k["p256-3"], issuer=inter,
                validity=seq(utc_time(NB), generalized_time(utc(2030, 1, 1))))
    # Owners' answer to O-14 (2026-12-07): accepted before 2050, still strictly encoded.
    case("generalized-before-2050", ["leaf-gt-2030", "inter"], ["root"], "ok:p256")
    certificate("leaf-gt-nb", "www.example.test", k["p256-3"], issuer=inter,
                validity=seq(generalized_time(NB), utc_time(NA)))
    case("generalized-not-before-2026", ["leaf-gt-nb", "inter"], ["root"], "ok:p256")
    certificate("leaf-gt-fraction", "www.example.test", k["p256-3"], issuer=inter,
                validity=seq(utc_time(NB), tlv(0x18, b"20300101000000.5Z")))
    case("generalized-fraction", ["leaf-gt-fraction", "inter"], ["root"], "Der(BadTime)@R0")
    certificate("leaf-gt-offset", "www.example.test", k["p256-3"], issuer=inter,
                validity=seq(utc_time(NB), tlv(0x18, b"20300101000000+0000")))
    case("generalized-offset", ["leaf-gt-offset", "inter"], ["root"], "Der(BadTime)@R0")

    # --- signatures
    certificate("leaf-badsig", "www.example.test", k["p256-3"], issuer=inter,
                corrupt_signature=True)
    case("bad-signature-leaf", ["leaf-badsig", "inter"], ["root"], "BadSignature@R0")
    certificate("inter-badsig", "Intermediate A", k["p256-2"], issuer=root, ca=True,
                corrupt_signature=True)
    case("bad-signature-intermediate", ["leaf", "inter-badsig"], ["root"], "BadSignature@R1")
    certificate("leaf-wrongkey", "www.example.test", k["p256-3"], issuer=inter,
                issuer_key=k["p256-4"])
    case("signed-by-other-key", ["leaf-wrongkey", "inter"], ["root"], "BadSignature@R0")
    # The anchor is in the received list (pinned intermediate): the link into it is still
    # verified (round 2: a mutant skipping it was caught only by the fuzz oracle).
    case("bad-link-into-received-anchor", ["leaf-wrongkey", "inter"], ["inter"],
         "BadSignature@R0")
    # Outer algorithm differs from the inner one (RFC 5280 4.1.1.2).
    certificate("leaf-algmismatch", "www.example.test", k["p256-3"], issuer=inter,
                outer_sig=Sig("ecdsa", "sha384"))
    case("outer-inner-mismatch", ["leaf-algmismatch", "inter"], ["root"],
         "SignatureAlgorithmMismatch@R0")

    # --- CA rules (RFC 5280 6.1.4)
    certificate("inter-nobc", "Intermediate A", k["p256-2"], issuer=root, ca=True,
                extensions=[ku("keyCertSign", "cRLSign"), ski(k["p256-2"]), aki(k["p256"])])
    case("intermediate-without-basic-constraints", ["leaf", "inter-nobc"], ["root"], "NotCa@R1")
    certificate("inter-notca", "Intermediate A", k["p256-2"], issuer=root, ca=True,
                extensions=[bc(False), ku("keyCertSign", "cRLSign"), ski(k["p256-2"]),
                            aki(k["p256"])])
    case("intermediate-ca-false", ["leaf", "inter-notca"], ["root"], "NotCa@R1")
    certificate("inter-nocertsign", "Intermediate A", k["p256-2"], issuer=root, ca=True,
                extensions=[bc(True), ku("digitalSignature", "cRLSign"), ski(k["p256-2"]),
                            aki(k["p256"])])
    case("intermediate-without-keycertsign", ["leaf", "inter-nocertsign"], ["root"],
         "MissingKeyCertSign@R1")
    certificate("inter-noku", "Intermediate A", k["p256-2"], issuer=root, ca=True,
                extensions=[bc(True), ski(k["p256-2"]), aki(k["p256"])])
    case("intermediate-without-key-usage", ["leaf", "inter-noku"], ["root"],
         "MissingKeyCertSign@R1")
    # Path length.
    certificate("root-pl0", "Root PL0", k["p256"], ca=True,
                extensions=[bc(True, 0), ku("keyCertSign", "cRLSign"), ski(k["p256"])])
    pl0_inter = certificate("inter-under-pl0", "Intermediate PL0", k["p256-2"],
                            issuer=CERTS["root-pl0"], ca=True)
    certificate("leaf-under-pl0", "www.example.test", k["p256-3"], issuer=pl0_inter)
    case("anchor-pathlen-0", ["leaf-under-pl0", "inter-under-pl0"], ["root-pl0"],
         "PathLengthExceeded@R1")
    certificate("leaf-direct-pl0", "www.example.test", k["p256-3"], issuer=CERTS["root-pl0"])
    case("anchor-pathlen-0-direct", ["leaf-direct-pl0"], ["root-pl0"], "ok:p256")
    i1 = certificate("inter-pl0", "Intermediate PL0 child", k["p256-2"], issuer=root, ca=True,
                     extensions=[bc(True, 0), ku("keyCertSign", "cRLSign"), ski(k["p256-2"]),
                                 aki(k["p256"])])
    i2 = certificate("inter-below-pl0", "Intermediate below", k["p256-4"], issuer=i1, ca=True)
    certificate("leaf-below-pl0", "www.example.test", k["p256-3"], issuer=i2)
    case("intermediate-pathlen-0", ["leaf-below-pl0", "inter-below-pl0", "inter-pl0"],
         ["root"], "PathLengthExceeded@R1")
    certificate("leaf-under-inter-pl0", "www.example.test", k["p256-3"], issuer=i1)
    case("intermediate-pathlen-0-direct", ["leaf-under-inter-pl0", "inter-pl0"], ["root"],
         "ok:p256")
    certificate("root-pl1", "Root PL1", k["p256"], ca=True,
                extensions=[bc(True, 1), ku("keyCertSign", "cRLSign"), ski(k["p256"])])
    j1 = certificate("inter-pl1-a", "Intermediate PL1 a", k["p256-2"],
                     issuer=CERTS["root-pl1"], ca=True)
    j2 = certificate("inter-pl1-b", "Intermediate PL1 b", k["p256-4"], issuer=j1, ca=True)
    certificate("leaf-pl1-2", "www.example.test", k["p256-3"], issuer=j2)
    certificate("leaf-pl1-1", "www.example.test", k["p256-3"], issuer=j1)
    case("anchor-pathlen-1-one", ["leaf-pl1-1", "inter-pl1-a"], ["root-pl1"], "ok:p256")
    case("anchor-pathlen-1-two", ["leaf-pl1-2", "inter-pl1-b", "inter-pl1-a"], ["root-pl1"],
         "PathLengthExceeded@R1")

    # --- the server certificate (purpose, key usage, CA flag, names)
    def leaf_variant(label, extensions=None, **kw):
        return certificate(label, "www.example.test", k["p256-3"], issuer=inter,
                           extensions=extensions, **kw)

    ski3, aki2 = ski(k["p256-3"]), aki(k["p256-2"])
    leaf_variant("leaf-client-eku", [ku("digitalSignature"), eku(CLIENT_AUTH),
                                     san(dns=[HOST]), ski3, aki2])
    case("eku-client-only", ["leaf-client-eku", "inter"], ["root"], "NotServerAuth@R0")
    leaf_variant("leaf-any-eku", [ku("digitalSignature"), eku(ANY_EKU), san(dns=[HOST]),
                                  ski3, aki2])
    case("eku-any-only", ["leaf-any-eku", "inter"], ["root"], "NotServerAuth@R0")
    leaf_variant("leaf-both-eku", [ku("digitalSignature"), eku(CLIENT_AUTH, SERVER_AUTH),
                                   san(dns=[HOST]), ski3, aki2])
    case("eku-client-and-server", ["leaf-both-eku", "inter"], ["root"], "ok:p256")
    leaf_variant("leaf-no-eku", [ku("digitalSignature"), san(dns=[HOST]), ski3, aki2])
    # Owners' answer to O-1 (2026-12-07): no extendedKeyUsage is accepted.
    case("eku-absent", ["leaf-no-eku", "inter"], ["root"], "ok:p256")
    leaf_variant("leaf-no-eku-no-ku", [san(dns=[HOST]), ski3, aki2])
    case("eku-and-key-usage-absent", ["leaf-no-eku-no-ku", "inter"], ["root"], "ok:p256")
    leaf_variant("leaf-no-ku", [eku(SERVER_AUTH), san(dns=[HOST]), ski3, aki2])
    case("key-usage-absent", ["leaf-no-ku", "inter"], ["root"], "ok:p256")
    leaf_variant("leaf-ku-agreement", [ku("keyAgreement"), eku(SERVER_AUTH), san(dns=[HOST]),
                                       ski3, aki2])
    case("key-usage-without-digital-signature", ["leaf-ku-agreement", "inter"], ["root"],
         "MissingDigitalSignature@R0", exception="ku-tls13")
    leaf_variant("leaf-ca", [bc(True), ku("digitalSignature", "keyCertSign"), eku(SERVER_AUTH),
                             san(dns=[HOST]), ski3, aki2])
    case("leaf-is-ca", ["leaf-ca", "inter"], ["root"], "LeafIsCa@R0", exception="ca-leaf")
    leaf_variant("leaf-no-san", [ku("digitalSignature"), eku(SERVER_AUTH), ski3, aki2])
    case("no-subject-alt-name-cn-matches", ["leaf-no-san", "inter"], ["root"],
         "NoSubjectAltName@R0")
    leaf_variant("leaf-ip-only", [ku("digitalSignature"), eku(SERVER_AUTH),
                                  san(ip=[ipv4("192.0.2.1")]), ski3, aki2])
    case("dns-host-ip-entries-only", ["leaf-ip-only", "inter"], ["root"],
         "HostNameMismatch@R0", host="www.example.test")
    leaf_variant("leaf-dns-ip-text", [ku("digitalSignature"), eku(SERVER_AUTH),
                                      san(dns=["192.0.2.1"]), ski3, aki2])
    case("ip-host-dns-entry", ["leaf-dns-ip-text", "inter"], ["root"], "HostNameMismatch@R0",
         host="192.0.2.1")
    leaf_variant("leaf-partial-wildcard", [ku("digitalSignature"), eku(SERVER_AUTH),
                                           san(dns=["w*.example.test"]), ski3, aki2])
    case("partial-wildcard", ["leaf-partial-wildcard", "inter"], ["root"],
         "Malformed@R0", exception="san-strict")
    # Review of PR #123, P2: a malformed subjectAltName entry next to one that matches
    # refuses the certificate (every GeneralName form is checked when parsing).
    host_entry = tlv(0x82, HOST.encode())
    for label, entry in [
            ("ip-5-bytes", tlv(0x87, bytes([192, 0, 2, 1, 9]))),
            ("ip-0-bytes", tlv(0x87, b"")),
            ("ip-8-bytes", tlv(0x87, bytes([192, 0, 2, 0, 255, 255, 255, 0]))),
            ("dns-empty", tlv(0x82, b"")),
            ("dns-space", tlv(0x82, b" ")),
            ("dns-non-ascii", tlv(0x82, "b\u00fccher.example.test".encode())),
            ("dns-underscore", tlv(0x82, b"a_b.example.test")),
            ("dns-trailing-dot", tlv(0x82, b"other.example.test.")),
            ("email-no-at", tlv(0x81, b"example.test")),
            ("uri-relative", tlv(0x86, b"www.example.test/")),
            ("other-name-no-value", tlv(0xA0, oid("1.3.6.1.4.1.55555.2"))),
            ("directory-name-empty", tlv(0xA4, seq())),
            ("unknown-tag", tlv(0x89, b"x"))]:
        leaf_variant("leaf-san-" + label, [ku("digitalSignature"), eku(SERVER_AUTH),
                                           san_raw(host_entry, entry, names=[HOST]), ski3, aki2])
        # OpenSSL refuses entries its DER decoder cannot read (otherName, unknown tags).
        exception = None if label in ("other-name-no-value", "unknown-tag") else "san-strict"
        expect = "Der(Truncated)@R0" if label == "other-name-no-value" else "Malformed@R0"
        case("san-" + label + "-next-to-match", ["leaf-san-" + label, "inter"], ["root"],
             expect, exception=exception)
    leaf_variant("leaf-san-all-forms", [ku("digitalSignature"), eku(SERVER_AUTH), san_raw(
        tlv(0xA0, oid("1.3.6.1.4.1.55555.2") + explicit(0, utf8("other"))),
        tlv(0x81, b"user@example.test"), host_entry,
        tlv(0xA4, name((CN, "Directory"))), tlv(0x86, b"https://www.example.test/"),
        tlv(0x87, bytes([192, 0, 2, 7])), tlv(0x88, oid_content("1.3.6.1.4.1.55555.3")),
        names=[HOST, "192.0.2.7"]), ski3, aki2])
    case("san-all-forms-well-formed", ["leaf-san-all-forms", "inter"], ["root"], "ok:p256")
    leaf_variant("leaf-san-empty", [ku("digitalSignature"), eku(SERVER_AUTH), san_raw(),
                                    ski3, aki2])
    case("san-empty-sequence", ["leaf-san-empty", "inter"], ["root"], "Malformed@R0")
    # Review of PR #123, P3: unique identifiers' unused bits, keyUsage's trailing bits.
    leaf_variant("leaf-unique-id", None, unique_ids=implicit(1, bytes([4, 0x12, 0x30])))
    case("unique-id-unused-bits-zero", ["leaf-unique-id", "inter"], ["root"], "ok:p256")
    leaf_variant("leaf-unique-id-padding", None, unique_ids=implicit(2, bytes([4, 0x12, 0x38])))
    case("unique-id-unused-bits-set", ["leaf-unique-id-padding", "inter"], ["root"],
         "Der(BadBitString)@R0", exception="bit-string")
    leaf_variant("leaf-ku-trailing-zero", [ext("2.5.29.15", bit_string(b"\x80", 6), True),
                                           eku(SERVER_AUTH), san(dns=[HOST]), ski3, aki2])
    case("key-usage-trailing-zero-bit", ["leaf-ku-trailing-zero", "inter"], ["root"],
         "Der(BadBitString)@R0", exception="bit-string")
    leaf_variant("leaf-ku-unused-set", [ext("2.5.29.15", bit_string(b"\x81", 7), True),
                                        eku(SERVER_AUTH), san(dns=[HOST]), ski3, aki2])
    case("key-usage-unused-bit-set", ["leaf-ku-unused-set", "inter"], ["root"],
         "Der(BadBitString)@R0", exception="bit-string")
    leaf_variant("leaf-tld-wildcard", [ku("digitalSignature"), eku(SERVER_AUTH),
                                       san(dns=["*.test"]), ski3, aki2])
    case("wildcard-one-label-suffix", ["leaf-tld-wildcard", "inter"], ["root"],
         "HostNameMismatch@R0", host="example.test")
    leaf_variant("leaf-many-san", [ku("digitalSignature"), eku(SERVER_AUTH),
                                   san(dns=["h%d.example.test" % i for i in range(300)]),
                                   ski3, aki2])
    case("many-san-last", ["leaf-many-san", "inter"], ["root"], "ok:p256",
         host="h299.example.test")
    case("many-san-none", ["leaf-many-san", "inter"], ["root"], "HostNameMismatch@R0",
         host="h300.example.test")
    leaf_variant("leaf-empty-subject", [ku("digitalSignature"), eku(SERVER_AUTH),
                                        san(dns=[HOST], critical=True), ski3, aki2],
                 subject=seq())
    case("empty-subject-critical-san", ["leaf-empty-subject", "inter"], ["root"], "ok:p256")

    # --- extensions
    leaf_variant("leaf-unknown-critical", [ku("digitalSignature"), eku(SERVER_AUTH),
                                           san(dns=[HOST]), unknown_ext(True), ski3, aki2])
    case("unknown-critical-extension", ["leaf-unknown-critical", "inter"], ["root"],
         "UnknownCriticalExtension@R0")
    leaf_variant("leaf-unknown-noncritical", [ku("digitalSignature"), eku(SERVER_AUTH),
                                              san(dns=[HOST]), unknown_ext(False), ski3, aki2])
    case("unknown-noncritical-extension", ["leaf-unknown-noncritical", "inter"], ["root"],
         "ok:p256")
    certificate("inter-unknown-critical", "Intermediate A", k["p256-2"], issuer=root, ca=True,
                extensions=[bc(True), ku("keyCertSign"), unknown_ext(True), ski(k["p256-2"]),
                            aki(k["p256"])])
    case("intermediate-unknown-critical", ["leaf", "inter-unknown-critical"], ["root"],
         "UnknownCriticalExtension@R1")
    certificate("inter-nc", "Intermediate A", k["p256-2"], issuer=root, ca=True,
                extensions=[bc(True), ku("keyCertSign"), name_constraints(), ski(k["p256-2"]),
                            aki(k["p256"])])
    case("name-constraints", ["leaf", "inter-nc"], ["root"], "NameConstraints@R1",
         exception="name-constraints")
    certificate("inter-pc", "Intermediate A", k["p256-2"], issuer=root, ca=True,
                extensions=[bc(True), ku("keyCertSign"), policy_constraints(),
                            ski(k["p256-2"]), aki(k["p256"])])
    case("policy-constraints", ["leaf", "inter-pc"], ["root"], "PolicyProcessing@R1",
         exception="policy")
    leaf_variant("leaf-policies-critical", [ku("digitalSignature"), eku(SERVER_AUTH),
                                            san(dns=[HOST]), certificate_policies(True),
                                            ski3, aki2])
    case("certificate-policies-critical", ["leaf-policies-critical", "inter"], ["root"],
         "PolicyProcessing@R0", exception="policy")
    leaf_variant("leaf-policies", [ku("digitalSignature"), eku(SERVER_AUTH), san(dns=[HOST]),
                                   certificate_policies(False), ski3, aki2])
    case("certificate-policies-noncritical", ["leaf-policies", "inter"], ["root"], "ok:p256")
    leaf_variant("leaf-dup-ext", [ku("digitalSignature"), eku(SERVER_AUTH), san(dns=[HOST]),
                                  san(dns=["x.example.test"]), ski3, aki2])
    case("duplicate-extension", ["leaf-dup-ext", "inter"], ["root"], "DuplicateExtension@R0")
    certificate("inter-eku-client", "Intermediate A", k["p256-2"], issuer=root, ca=True,
                extensions=[bc(True), ku("keyCertSign"), eku(CLIENT_AUTH), ski(k["p256-2"]),
                            aki(k["p256"])])
    case("intermediate-eku-client", ["leaf", "inter-eku-client"], ["root"], "NotServerAuth@R1")
    certificate("inter-eku-server", "Intermediate A", k["p256-2"], issuer=root, ca=True,
                extensions=[bc(True), ku("keyCertSign"), eku(SERVER_AUTH), ski(k["p256-2"]),
                            aki(k["p256"])])
    case("intermediate-eku-server", ["leaf", "inter-eku-server"], ["root"], "ok:p256")
    leaf_variant("leaf-critical-false", [ku("digitalSignature"), eku(SERVER_AUTH),
                                         seq(oid("2.5.29.17"), boolean(False),
                                             octet_string(seq(tlv(0x82, HOST.encode())))),
                                         ski3, aki2])
    case("critical-false-explicit", ["leaf-critical-false", "inter"], ["root"],
         "Malformed@R0", exception="der")

    # --- names and serial numbers
    certificate("root-printable", "Root A", k["p256"], ca=True,
                subject=name((O, "Slopinux test"), (CN, "Root A"), string=printable))
    certificate("inter-issuer-utf8", "Intermediate A", k["p256-2"], issuer=root, ca=True)
    case("name-encoding-differs", ["leaf", "inter-issuer-utf8"], ["root-printable"],
         "UnknownIssuer@R1", exception="name-bytes")
    leaf_variant("leaf-serial-20", None, serial=integer(bytes([0x7f] + [0x55] * 19)))
    case("serial-20-bytes", ["leaf-serial-20", "inter"], ["root"], "ok:p256")
    leaf_variant("leaf-serial-21", None, serial=integer(bytes([0x7f] + [0x55] * 20)))
    case("serial-21-bytes", ["leaf-serial-21", "inter"], ["root"], "Malformed@R0",
         exception="serial")

    # --- algorithms and keys
    rroot = certificate("rsa-root", "RSA Root", k["rsa4096"], ca=True,
                        sig=Sig("rsa", "sha512"))
    for h in ("sha256", "sha384", "sha512"):
        ri = certificate("rsa-inter-" + h, "RSA Intermediate " + h, k["rsa2048"],
                         issuer=rroot, ca=True, sig=Sig("rsa", h))
        certificate("rsa-leaf-" + h, "www.example.test", k["rsa3072"], issuer=ri,
                    sig=Sig("rsa", h))
        case("rsa-pkcs1-" + h, ["rsa-leaf-" + h, "rsa-inter-" + h], ["rsa-root"], "ok:rsa")
        pi = certificate("pss-inter-" + h, "PSS Intermediate " + h, k["rsa2048-2"],
                         issuer=rroot, ca=True, sig=Sig("pss", h))
        certificate("pss-leaf-" + h, "www.example.test", k["rsa2048-3"], issuer=pi,
                    sig=Sig("pss", h))
        case("rsa-pss-" + h, ["pss-leaf-" + h, "pss-inter-" + h], ["rsa-root"], "ok:rsa")
    certificate("rsa-leaf-absent-params", "www.example.test", k["rsa2048-3"],
                issuer=CERTS["rsa-inter-sha256"], sig=Sig("rsa", "sha256", params="absent"))
    case("rsa-pkcs1-absent-parameters", ["rsa-leaf-absent-params", "rsa-inter-sha256"],
         ["rsa-root"], "ok:rsa")
    certificate("pss-salt-20", "www.example.test", k["rsa2048-3"],
                issuer=CERTS["rsa-inter-sha256"], sig=Sig("pss", "sha256", salt=20))
    case("pss-salt-20", ["pss-salt-20", "rsa-inter-sha256"], ["rsa-root"],
         "PssParameters@R0", exception="pss-params")
    certificate("pss-mgf-sha512", "www.example.test", k["rsa2048-3"],
                issuer=CERTS["rsa-inter-sha256"], sig=Sig("pss", "sha256", mgf="sha512"))
    case("pss-mgf1-other-hash", ["pss-mgf-sha512", "rsa-inter-sha256"], ["rsa-root"],
         "PssParameters@R0", exception="pss-params")
    certificate("rsa-sha1-leaf", "www.example.test", k["rsa2048-3"],
                issuer=CERTS["rsa-inter-sha256"], sig=Sig("rsa", "sha1"))
    case("sha1-leaf-signature", ["rsa-sha1-leaf", "rsa-inter-sha256"], ["rsa-root"],
         "Sha1Signature@R0", exception="sha1")
    certificate("rsa-sha1-root", "RSA SHA-1 Root", k["rsa2048-4"], ca=True,
                sig=Sig("rsa", "sha1"))
    r1i = certificate("under-sha1-root", "Under SHA-1 root", k["rsa2048-2"],
                      issuer=CERTS["rsa-sha1-root"], ca=True)
    certificate("leaf-under-sha1-root", "www.example.test", k["p256-3"], issuer=r1i)
    # Owners' answers to O-16 and G (2026-12-07): an anchor's own signature is never
    # judged, its algorithm included; its key still is (owners' answer 2).
    case("sha1-anchor-self-signature", ["leaf-under-sha1-root", "under-sha1-root"],
         ["rsa-sha1-root"], "ok:p256")
    root_sha512 = certificate("root-ecdsa-sha512", "Root A", k["p256"], ca=True,
                              sig=Sig("ecdsa", "sha512"))
    case("anchor-self-signature-unsupported-algorithm", ["leaf", "inter"],
         ["root-ecdsa-sha512"], "ok:p256")
    case("sha1-root-sent-as-intermediate", ["leaf-under-sha1-root", "under-sha1-root",
                                            "rsa-sha1-root"], ["rsa-sha1-root"], "ok:p256")
    certificate("rsa1024-sha1-root", "RSA SHA-1 Root", k["rsa1024"], ca=True,
                sig=Sig("rsa", "sha1"))
    certificate("under-rsa1024-sha1-root", "Under SHA-1 root", k["rsa2048-2"],
                issuer=CERTS["rsa1024-sha1-root"], ca=True)
    certificate("leaf-under-rsa1024-sha1-root", "www.example.test", k["p256-3"],
                issuer=CERTS["under-rsa1024-sha1-root"])
    case("sha1-anchor-with-small-key", ["leaf-under-rsa1024-sha1-root",
                                        "under-rsa1024-sha1-root"], ["rsa1024-sha1-root"],
         "RsaKeyTooSmall@A", exception="rsa-size")
    small = certificate("rsa1024-inter", "RSA 1024 Intermediate", k["rsa1024"], issuer=rroot,
                        ca=True)
    certificate("leaf-under-rsa1024", "www.example.test", k["p256-3"], issuer=small)
    case("rsa-1024-intermediate", ["leaf-under-rsa1024", "rsa1024-inter"], ["rsa-root"],
         "RsaKeyTooSmall@R1", exception="rsa-size")
    certificate("rsa1024-leaf", "www.example.test", k["rsa1024"],
                issuer=CERTS["rsa-inter-sha256"])
    case("rsa-1024-leaf", ["rsa1024-leaf", "rsa-inter-sha256"], ["rsa-root"],
         "RsaKeyTooSmall@R0", exception="rsa-size")
    certificate("rsa-e3-leaf", "www.example.test", k["rsa2048e3"],
                issuer=CERTS["rsa-inter-sha256"])
    case("rsa-exponent-3", ["rsa-e3-leaf", "rsa-inter-sha256"], ["rsa-root"],
         "RsaExponent@R0", exception="rsa-exponent")
    certificate("rsa-4096-leaf", "www.example.test", k["rsa4096"],
                issuer=CERTS["rsa-inter-sha256"])
    case("rsa-4096-leaf", ["rsa-4096-leaf", "rsa-inter-sha256"], ["rsa-root"], "ok:rsa")
    # ECDSA P-384, mixed pairs, P-521.
    proot = certificate("p384-root", "P-384 Root", k["p384"], ca=True)
    pinter = certificate("p384-inter", "P-384 Intermediate", k["p384-2"], issuer=proot, ca=True)
    certificate("p384-leaf", "www.example.test", k["p384-3"], issuer=pinter)
    case("ecdsa-p384", ["p384-leaf", "p384-inter"], ["p384-root"], "ok:p384")
    certificate("p384-leaf-sha256", "www.example.test", k["p384-3"], issuer=pinter,
                sig=Sig("ecdsa", "sha256"))
    case("ecdsa-p384-with-sha256", ["p384-leaf-sha256", "p384-inter"], ["p384-root"],
         "AlgorithmKeyMismatch@R0", exception="ecdsa-mixed")
    certificate("p256-leaf-sha384", "www.example.test", k["p256-3"], issuer=inter,
                sig=Sig("ecdsa", "sha384"))
    case("ecdsa-p256-with-sha384", ["p256-leaf-sha384", "inter"], ["root"],
         "AlgorithmKeyMismatch@R0", exception="ecdsa-mixed")
    certificate("p256-leaf-sha512", "www.example.test", k["p256-3"], issuer=inter,
                sig=Sig("ecdsa", "sha512"))
    case("ecdsa-with-sha512", ["p256-leaf-sha512", "inter"], ["root"],
         "UnsupportedSignatureAlgorithm@R0", exception="ecdsa-mixed")
    certificate("p521-leaf", "www.example.test", k["p521"], issuer=inter)
    case("p521-leaf-key", ["p521-leaf", "inter"], ["root"], "UnsupportedCurve@R0",
         exception="curve")
    # Ed25519 issuers and keys.
    eroot = certificate("ed-root", "Ed25519 Root", k["ed25519"], ca=True)
    einter = certificate("ed-inter", "Ed25519 Intermediate", k["ed25519-2"], issuer=eroot,
                         ca=True)
    certificate("ed-leaf", "www.example.test", k["ed25519-3"], issuer=einter)
    case("ed25519", ["ed-leaf", "ed-inter"], ["ed-root"], "ok:ed25519")
    certificate("ed-leaf-badsig", "www.example.test", k["ed25519-3"], issuer=einter,
                corrupt_signature=True)
    case("ed25519-bad-signature", ["ed-leaf-badsig", "ed-inter"], ["ed-root"],
         "BadSignature@R0")
    # An anchor is trusted by being in the file (RFC 5280 6.1.1 (d)): its own signature
    # is never verified, also when it is bad (fuzz report of 2026-12-07, round 2).
    case("anchor-own-signature-bad", ["leaf"], ["inter-badsig"], "ok:p256")
    case("pinned-own-signature-bad", ["ed-leaf-badsig"], ["ed-leaf-badsig"], "ok:ed25519")
    # Mixed hierarchy: RSA root, P-384 intermediate, Ed25519 leaf.
    mi = certificate("mixed-inter", "Mixed Intermediate", k["p384-4"], issuer=rroot, ca=True,
                     sig=Sig("pss", "sha384"))
    certificate("mixed-leaf", "www.example.test", k["ed25519-4"], issuer=mi)
    case("mixed-algorithms", ["mixed-leaf", "mixed-inter"], ["rsa-root"], "ok:ed25519")

    # --- review of #123, finding 4: the anchor's own role (same name and key as root)
    certificate("root-nobc", "Root A", k["p256"], ca=True,
                extensions=[ku("keyCertSign", "cRLSign"), ski(k["p256"])])
    case("anchor-without-basic-constraints", ["leaf", "inter"], ["root-nobc"], "NotCa@A")
    certificate("root-noku", "Root A", k["p256"], ca=True, extensions=[bc(True), ski(k["p256"])])
    case("anchor-without-key-usage", ["leaf", "inter"], ["root-noku"], "MissingKeyCertSign@A")
    certificate("root-nocertsign", "Root A", k["p256"], ca=True,
                extensions=[bc(True), ku("digitalSignature", "cRLSign"), ski(k["p256"])])
    case("anchor-without-keycertsign", ["leaf", "inter"], ["root-nocertsign"],
         "MissingKeyCertSign@A")
    certificate("root-eku-client", "Root A", k["p256"], ca=True,
                extensions=[bc(True), ku("keyCertSign", "cRLSign"), eku(CLIENT_AUTH),
                            ski(k["p256"])])
    case("anchor-eku-client", ["leaf", "inter"], ["root-eku-client"], "NotServerAuth@A")

    # --- finding 5: inner and outer algorithms differ only in their parameters
    certificate("rsa-leaf-params-differ", "www.example.test", k["rsa2048-3"],
                issuer=CERTS["rsa-inter-sha256"], sig=Sig("rsa", "sha256"),
                outer_sig=Sig("rsa", "sha256", params="absent"))
    case("outer-absent-inner-null", ["rsa-leaf-params-differ", "rsa-inter-sha256"],
         ["rsa-root"], "SignatureAlgorithmMismatch@R0")
    certificate("pss-leaf-salt-differs", "www.example.test", k["rsa2048-3"],
                issuer=CERTS["rsa-inter-sha256"], sig=Sig("pss", "sha256"),
                outer_sig=Sig("pss", "sha256", salt=48))
    case("pss-salt-differs-outside", ["pss-leaf-salt-differs", "rsa-inter-sha256"],
         ["rsa-root"], "SignatureAlgorithmMismatch@R0")

    # --- finding 7: an anchor found by name whose key is refused is blamed on the anchor
    certificate("rsa1024-root", "RSA 1024 Root", k["rsa1024"], ca=True)
    certificate("leaf-under-rsa1024-root", "www.example.test", k["p256-3"],
                issuer=CERTS["rsa1024-root"])
    case("anchor-rsa-1024", ["leaf-under-rsa1024-root"], ["rsa1024-root"],
         "RsaKeyTooSmall@A", exception="rsa-size")
    certificate("p521-root", "P-521 Root", k["p521"], ca=True)
    certificate("leaf-under-p521-root", "www.example.test", k["p256-3"],
                issuer=CERTS["p521-root"])
    case("anchor-p521", ["leaf-under-p521-root"], ["p521-root"], "UnsupportedCurve@A",
         exception="curve")

    # --- finding 9: an RSA key with an even modulus can never verify
    certificate("rsa-even-leaf", "www.example.test", k["rsa-even"],
                issuer=CERTS["rsa-inter-sha256"])
    case("leaf-even-modulus", ["rsa-even-leaf", "rsa-inter-sha256"], ["rsa-root"],
         "InvalidPublicKey@R0", exception="rsa-even")
    certificate("root-even", "Root A", k["rsa-even"], issuer_key=k["p256"], ca=True)
    case("anchor-even-modulus", ["leaf", "inter"], ["root-even"], "InvalidPublicKey@A")

    # --- finding 6: owners' answer 8 on the anchor, and today's behaviour for the review's
    # questions B, C, D and G (D-115), as the owners answered them on 2026-12-07
    certificate("root-unknown-critical", "Root A", k["p256"], ca=True,
                extensions=[bc(True), ku("keyCertSign", "cRLSign"), unknown_ext(True),
                            ski(k["p256"])])
    case("anchor-unknown-critical", ["leaf", "inter"], ["root-unknown-critical"],
         "UnknownCriticalExtension@A")
    # Owners' answers to B and D (2026-12-07).
    case("question-b-pinned-leaf-sent-with-chain", ["leaf", "inter"], ["leaf"], "ok:p256")
    case("question-b-pinned-leaf-sent-with-unrelated", ["leaf", "other-root", "leaf-expired"],
         ["leaf"], "ok:p256")
    case("question-d-expired-anchor-first", ["leaf", "inter"], ["root-expired", "root"],
         "ok:p256")
    case("question-d-expired-anchor-second", ["leaf", "inter"], ["root", "root-expired"],
         "ok:p256")
    # Every matching anchor fails its own checks: the error of the first whose key
    # verified; an anchor whose key does not verify or is refused is passed over.
    case("question-d-all-anchors-fail", ["leaf", "inter"], ["root-expired", "root-nobc"],
         "Expired@A")
    case("question-d-all-anchors-fail-other-order", ["leaf", "inter"],
         ["root-nobc", "root-expired"], "NotCa@A")
    case("question-d-refused-key-first", ["leaf", "inter"], ["root-even", "root"], "ok:p256")
    case("question-d-wrong-key-then-failing", ["leaf", "inter"], ["root-even", "root-expired"],
         "Expired@A")
    certificate("root-p384-sha256", "P-384 Root", k["p384"], ca=True, sig=Sig("ecdsa", "sha256"))
    case("question-g-anchor-self-signature-mixed-pair", ["p384-leaf", "p384-inter"],
         ["root-p384-sha256"], "ok:p384")

    # --- self-signed and pinned server certificates (owners' answer 6)
    certificate("self-signed", "www.example.test", k["p256-4"],
                extensions=[bc(True), ku("digitalSignature", "keyCertSign"), eku(SERVER_AUTH),
                            san(dns=[HOST]), ski(k["p256-4"])])
    case("self-signed-pinned", ["self-signed"], ["self-signed"], "ok:p256")
    case("self-signed-pinned-wrong-host", ["self-signed"], ["self-signed"],
         "HostNameMismatch@A", host="other.example.test")
    case("self-signed-unknown", ["self-signed"], ["root"], "UnknownIssuer@R0")
    certificate("self-signed-expired", "www.example.test", k["p256-4"],
                not_after=utc(2026, 6, 1),
                extensions=[bc(True), ku("digitalSignature", "keyCertSign"), eku(SERVER_AUTH),
                            san(dns=[HOST]), ski(k["p256-4"])])
    case("self-signed-pinned-expired", ["self-signed-expired"], ["self-signed-expired"],
         "Expired@A")
    certificate("self-signed-v1", "www.example.test", k["p256-4"], version=1)
    certificate("leaf-under-v1", "www.example.test", k["p256-3"],
                issuer=CERTS["self-signed-v1"])
    # Question C: what `openssl req -x509 -addext subjectAltName=...` makes (cA TRUE, no
    # keyUsage, no extendedKeyUsage), pinned.
    certificate("self-signed-no-eku", "www.example.test", k["p256-4"],
                extensions=[bc(True), san(dns=[HOST]), ski(k["p256-4"])])
    case("question-c-pinned-without-eku", ["self-signed-no-eku"], ["self-signed-no-eku"],
         "ok:p256")
    case("v1-anchor", ["leaf-under-v1"], ["self-signed-v1"], "UnsupportedVersion@A")

    # --- chain length (owners' answer 4: 8 certificates, counting the anchor)
    parent = certificate("len-root", "Length Root", k["p256"], ca=True)
    chain_names = []
    for i in range(1, 9):
        parent = certificate("len-inter-%d" % i, "Length Intermediate %d" % i,
                             k["p256-2" if i % 2 else "p256-4"], issuer=parent, ca=True)
        chain_names.insert(0, parent.label)
        certificate("len-leaf-%d" % i, "www.example.test", k["p256-3"], issuer=parent)
    case("chain-8-with-anchor", ["len-leaf-6"] + chain_names[-6:], ["len-root"], "ok:p256")
    case("chain-9-with-anchor", ["len-leaf-7"] + chain_names[-7:], ["len-root"],
         "ChainTooLong@-", exception="chain-length")
    case("chain-9-received", ["len-leaf-8"] + chain_names[-8:], ["len-root"],
         "ChainTooLong@-", exception="chain-length")
    case("chain-8-pinned-top", ["len-leaf-7"] + chain_names[-7:], ["len-inter-1"], "ok:p256")
    # Ignored certificates still count against the 8 the server may send (O-12).
    case("chain-9-received-mostly-ignored", ["leaf", "inter"] + ["other-root"] * 7, ["root"],
         "ChainTooLong@-", exception="chain-length")

    # --- owners' answer to O-6 (2026-12-07): the anchor point, and nothing skipped before it
    case("ignored-unparseable-after-anchor", ["leaf", "inter", "leaf-serial-21"], ["root"],
         "ok:p256")
    case("ignored-bad-san-after-anchor", ["leaf", "inter", "leaf-san-ip-5-bytes"], ["root"],
         "ok:p256")
    case("ignored-after-pinned-intermediate", ["leaf", "inter", "leaf-serial-21"], ["inter"],
         "ok:p256")
    case("unparseable-before-anchor", ["leaf", "leaf-serial-21", "inter"], ["root"],
         "Malformed@R1", exception="path-order")
    case("unrelated-before-anchor", ["leaf", "other-root", "inter"], ["root"],
         "IssuerMismatch@R1", exception="path-order")
    case("anchor-point-at-bad-certificate", ["leaf", "inter-expired", "inter"], ["root"],
         "Expired@R1", exception="path-order")
    case("anchor-point-before-a-better-anchor", ["leaf", "inter-expired", "root"],
         ["root", "inter-expired"], "Expired@A")


# ------------------------------------------------------------------ OpenSSL oracle


def pem(der):
    text = base64.b64encode(der).decode()
    lines = [text[i:i + 64] for i in range(0, len(text), 64)]
    return "-----BEGIN CERTIFICATE-----\n" + "\n".join(lines) + "\n-----END CERTIFICATE-----\n"


def openssl_accepts(c):
    def write(fname, labels):
        with open(path(fname), "w") as f:
            for label in labels:
                f.write(pem(CERTS[label].der))
    write("anchors.pem", c["anchors"])
    write("leaf.pem", c["chain"][:1])
    args = ["verify", "-x509_strict", "-purpose", "sslserver", "-partial_chain",
            "-auth_level", "0", "-attime", str(c["at"]), "-CAfile", path("anchors.pem")]
    if len(c["chain"]) > 1:
        write("untrusted.pem", c["chain"][1:])
        args += ["-untrusted", path("untrusted.pem")]
    host = c["host"]
    is_ip = ":" in host or all(p.isdigit() for p in host.split("."))
    args += ["-verify_ip" if is_ip else "-verify_hostname", host, path("leaf.pem")]
    result = run(args, check=False)
    out = (result.stdout + result.stderr).decode(errors="replace").strip().replace("\n", " | ")
    return result.returncode == 0, out


def main():
    keys = make_keys()
    build(keys)
    counts = {name_: 0 for name_ in EXCEPTIONS}
    report = []
    problems = []
    for c in CASES:
        accepted, out = openssl_accepts(c)
        expected_ok = c["expect"].startswith("ok")
        agrees = accepted == expected_ok
        if c["exception"] is None and not agrees:
            problems.append("%s: sloptls expects %s, OpenSSL %s: %s"
                            % (c["name"], c["expect"], "accepts" if accepted else "refuses", out))
        elif c["exception"] is not None and agrees:
            problems.append("%s: exception %s named but OpenSSL agrees (%s): %s"
                            % (c["name"], c["exception"], c["expect"], out))
        elif c["exception"] is not None:
            counts[c["exception"]] += 1
        c["openssl"] = accepted
        report.append((c["name"], accepted, out))
    if problems:
        sys.exit("gen-x509-cases.py: disagreement with OpenSSL:\n  " + "\n  ".join(problems))
    version = run(["version"]).stdout.decode().strip()
    agree = sum(1 for c in CASES if c["exception"] is None)
    w = sys.stdout.write
    w("// Generated by tests/sloptls/gen/gen-x509-cases.py; do not edit.\n")
    w("// OpenSSL used for keys, signatures and as the oracle: %s\n" % version)
    w("// Cases: %d; OpenSSL agreed on %d; named exceptions %d:\n"
      % (len(CASES), agree, len(CASES) - agree))
    for name_, reason in EXCEPTIONS.items():
        if counts[name_]:
            w("//   %-16s %d  %s\n" % (name_, counts[name_], reason))
    unused = [n for n in EXCEPTIONS if counts[n] == 0]
    if unused:
        sys.exit("gen-x509-cases.py: exception classes without a case: " + ", ".join(unused))
    w("\npub struct Cert {\n    pub name: &'static str,\n"
      "    /// The generator's issuer (the certificate it was made under).\n"
      "    pub issuer: &'static str,\n"
      "    /// Subject name (hex) and key label.\n    pub subject_id: &'static str,\n"
      "    /// Issuer name (hex) and the label of the key that really signed it, or \"-\"\n"
      "    /// when the signature cannot verify (corrupted, wrong key, mismatched algorithm).\n"
      "    pub issuer_id: &'static str,\n"
      "    /// The label of the key that signed the tbsCertificate (also when the signature\n"
      "    /// was then damaged).\n    pub signer: &'static str,\n"
      "    pub not_before: i64,\n    pub not_after: i64,\n"
      "    /// subjectAltName dNSName and iPAddress entries as text, comma-separated.\n"
      "    pub names: &'static str,\n    pub der: &'static str,\n}\n\n")
    w("pub const CERTIFICATES: &[Cert] = &[\n")
    for label, cert in CERTS.items():
        w('    Cert { name: "%s", issuer: "%s", subject_id: "%s", issuer_id: "%s", '
          'signer: "%s", not_before: %d, not_after: %d, names: "%s", der: "%s" },\n'
          % (label, cert.issuer_label, cert.subject_id, cert.issuer_id, cert.signer,
             epoch(cert.not_before), epoch(cert.not_after), ",".join(cert.names),
             cert.der.hex()))
    w("];\n\n")
    w("pub struct Case {\n    pub name: &'static str,\n    pub chain: &'static [&'static str],\n"
      "    pub anchors: &'static [&'static str],\n    pub host: &'static str,\n"
      "    pub time: i64,\n    /// \"ok:KEY\" or \"ErrorKind@POSITION\" (R<i>, A, -).\n"
      "    pub expect: &'static str,\n    /// What `openssl verify` said.\n"
      "    pub openssl_accepts: bool,\n    /// The EXCEPTIONS class, or \"\".\n"
      "    pub exception: &'static str,\n}\n\n")
    w("pub const CASES: &[Case] = &[\n")
    for c in CASES:
        w("    Case { name: %s, chain: &[%s], anchors: &[%s], host: %s, time: %d, expect: %s, "
          "openssl_accepts: %s, exception: %s },\n"
          % ('"%s"' % c["name"], ", ".join('"%s"' % x for x in c["chain"]),
             ", ".join('"%s"' % x for x in c["anchors"]), '"%s"' % c["host"], c["at"],
             '"%s"' % c["expect"], "true" if c["openssl"] else "false",
             '"%s"' % (c["exception"] or "")))
    w("];\n")
    for name_, accepted, out in report:
        sys.stderr.write("%-45s openssl %s: %s\n" % (name_, "OK " if accepted else "ERR", out[:150]))


if __name__ == "__main__":
    main()
