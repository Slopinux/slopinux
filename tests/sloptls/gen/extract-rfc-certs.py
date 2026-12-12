#!/usr/bin/env python3
"""Print the certificates of RFC 5280 appendix C and RFC 8448 as Rust source.

Usage: extract-rfc-certs.py RFC5280.TXT RFC8448.TXT > tests/sloptls/rfc-certs.rs

The inputs are the plain-text RFCs from https://www.rfc-editor.org/rfc/rfc5280.txt and
https://www.rfc-editor.org/rfc/rfc8448.txt (not kept in the repository). Build-time
tool only (Stage 8 #13 part 3, D-115).

- RFC 5280 C.1, C.2 and C.3 are annotated dumpasn1 listings, not hex dumps. Each is
  re-encoded here from the listing: every line gives a value's offset, its length and
  its type and value. The re-encoding must reproduce every offset and length of the
  listing and the stated total size, or the script stops. The signatures are checked
  as well, with exact integers (no crypto library): C.1 is self-signed and C.2 is signed
  by C.1's key, both RSA PKCS#1 v1.5 with SHA-1, so EM = s^e mod n must be
  00 01 FF..FF 00 || DigestInfo(SHA-1) || SHA-1(tbsCertificate). C.3 (DSA) is signed
  by a CA whose key the RFC does not give: only its listing is checked.
- RFC 8448 prints its Certificate handshake messages as hex. Each message is parsed
  (RFC 8446 4.4.2) and its certificates are taken out; duplicates are dropped. The
  ECDSA certificate's self-signature is checked by the test suite, not here.
"""

import hashlib
import re
import sys

PAGE_BREAK = r"\n\n\n[^\n]*\[Page \d+\]\n\f\nRFC %s[^\n]*\n\n"


def text(path, rfc):
    with open(path, encoding="ascii") as f:
        return re.sub(PAGE_BREAK % rfc, "\n", f.read())


# ------------------------------------------------------------------ DER encoding


def der_length(n):
    if n < 0x80:
        return bytes([n])
    body = n.to_bytes((n.bit_length() + 7) // 8, "big")
    return bytes([0x80 | len(body)]) + body


def oid_bytes(arcs):
    out = bytearray()
    for arc in [arcs[0] * 40 + arcs[1]] + arcs[2:]:
        groups = [arc & 0x7F]
        arc >>= 7
        while arc:
            groups.append(0x80 | (arc & 0x7F))
            arc >>= 7
        out += bytes(reversed(groups))
    return bytes(out)


STRING_TAGS = {"PrintableString": 0x13, "IA5String": 0x16, "UTF8String": 0x0C,
               "TeletexString": 0x14}
HEADER = re.compile(r"^\s*(\d+)\s+(\d+):\s(.*)$")
CONT = re.compile(r"^\s*:\s(.*)$")


def listing(body, heading, end):
    a = body.rindex("\n" + heading)
    b = body.index("\n" + end, a)
    lines = body[a:b].split("\n")
    nodes = []
    for line in lines:
        m = HEADER.match(line)
        if m:
            nodes.append({"offset": int(m.group(1)), "length": int(m.group(2)),
                          "text": m.group(3).strip(), "more": []})
        elif nodes:
            c = CONT.match(line)
            if c:
                nodes[-1]["more"].append(c.group(1).strip())
    return nodes


def quoted(parts):
    return "".join(re.findall(r"'([^']*)'", " ".join(parts)))


def hex_bytes(parts):
    data = bytearray()
    for p in parts:
        if re.fullmatch(r"([0-9A-F]{2} ?)+", p):
            data += bytes.fromhex(p.replace(" ", ""))
    return bytes(data)


def primitive(node):
    t, more = node["text"], node["more"]
    if t.startswith("INTEGER"):
        rest = t[len("INTEGER"):].strip()
        if rest:
            v = int(rest)
            return 0x02, v.to_bytes((v.bit_length() + 8) // 8, "big")
        return 0x02, hex_bytes(more)
    if t.startswith("OBJECT IDENTIFIER"):
        joined = " ".join([t] + more)
        m = re.search(r"\(([\d ]+)\)", joined) or re.search(r"'([\d ]+)'", joined)
        return 0x06, oid_bytes([int(x) for x in m.group(1).split()])
    if t == "NULL":
        return 0x05, b""
    if t.startswith("BOOLEAN"):
        return 0x01, b"\xff" if "TRUE" in t else b"\x00"
    for name, tag in STRING_TAGS.items():
        if t.startswith(name):
            return tag, quoted([t[len(name):]] + more).encode()
    if t.startswith("UTCTime"):
        d, mo, y, h, mi, s = re.search(r"(\d\d)/(\d\d)/(\d{4}) (\d\d):(\d\d):(\d\d) GMT", t).groups()
        return 0x17, ("%s%s%s%s%s%sZ" % (y[2:], mo, d, h, mi, s)).encode()
    if t.startswith("BIT STRING"):
        m = re.search(r"(\d+) unused bits", t)
        if m:
            bits = re.search(r"'([01]+)'B", " ".join(more)).group(1)
            unused = int(m.group(1))
            value = int(bits + "0" * unused, 2)
            nbytes = (len(bits) + unused) // 8
            return 0x03, bytes([unused]) + value.to_bytes(nbytes, "big")
        return 0x03, b"\x00" + hex_bytes(more)
    if t.startswith("OCTET STRING"):
        return 0x04, hex_bytes(more)
    m = re.match(r"\[(\d+)\]\s*(.*)$", t)
    if m:
        rest = [m.group(2)] + more
        q = quoted(rest)
        return 0x80 | int(m.group(1)), q.encode() if q else hex_bytes(more)
    sys.exit("extract-rfc-certs.py: unknown listing line: " + t)


def constructed_tag(t):
    if t.startswith("SEQUENCE"):
        return 0x30, 0
    if t.startswith("SET"):
        return 0x31, 0
    if t.startswith("BIT STRING, encapsulates"):
        return 0x03, 1
    if t.startswith("OCTET STRING, encapsulates"):
        return 0x04, 0
    m = re.match(r"\[(\d+)\] \{", t)
    if m:
        return 0xA0 | int(m.group(1)), 0
    return None


def encode(nodes, i):
    """Encodes node i and its children; returns (bytes, index after the subtree)."""
    node = nodes[i]
    kind = constructed_tag(node["text"]) if node["text"].endswith("{") else None
    if kind is None:
        tag, content = primitive(node)
        j = i + 1
    else:
        tag, prefix = kind
        header = 1 + len(der_length(node["length"]))
        end = node["offset"] + header + node["length"]
        content = b"\x00" * prefix
        j = i + 1
        while j < len(nodes) and nodes[j]["offset"] < end:
            if nodes[j]["offset"] != node["offset"] + header + len(content):
                sys.exit("extract-rfc-certs.py: offset mismatch at %d" % nodes[j]["offset"])
            child, j = encode(nodes, j)
            content += child
    if len(content) != node["length"]:
        sys.exit("extract-rfc-certs.py: length mismatch at offset %d: %d, listing %d"
                 % (node["offset"], len(content), node["length"]))
    return bytes([tag]) + der_length(len(content)) + content, j


def read_tlv(data, pos):
    tag, n = data[pos], data[pos + 1]
    pos += 2
    if n & 0x80:
        k = n & 0x7F
        n = int.from_bytes(data[pos:pos + k], "big")
        pos += k
    return tag, data[pos:pos + n], pos + n


def rsa_key_and_tbs(cert):
    _, body, _ = read_tlv(cert, 0)
    _, tbs_content, tbs_end = read_tlv(body, 0)
    tbs = body[:tbs_end]
    _, _, after_alg = read_tlv(body, tbs_end)
    _, sig, _ = read_tlv(body, after_alg)
    # tbs: version, serial, signature, issuer, validity, subject, spki
    pos = 0
    fields = []
    for _ in range(7):
        tag, content, nxt = read_tlv(tbs_content, pos)
        fields.append(content)
        pos = nxt
    spki = fields[6]
    _, _, after = read_tlv(spki, 0)
    _, bits, _ = read_tlv(spki, after)
    _, rsakey, _ = read_tlv(bits[1:], 0)
    _, n, after = read_tlv(rsakey, 0)
    _, e, _ = read_tlv(rsakey, after)
    return int.from_bytes(n, "big"), int.from_bytes(e, "big"), tbs, sig[1:]


SHA1_DIGEST_INFO = bytes.fromhex("3021300906052b0e03021a05000414")


def check_rsa_sha1(cert, issuer):
    n, e, _, _ = rsa_key_and_tbs(issuer)
    _, _, tbs, sig = rsa_key_and_tbs(cert)
    k = (n.bit_length() + 7) // 8
    em = pow(int.from_bytes(sig, "big"), e, n).to_bytes(k, "big")
    t = SHA1_DIGEST_INFO + hashlib.sha1(tbs).digest()
    expected = b"\x00\x01" + b"\xff" * (k - len(t) - 3) + b"\x00" + t
    if em != expected:
        sys.exit("extract-rfc-certs.py: RSA signature check failed")


def rfc5280(path):
    body = text(path, "5280")
    certs = {}
    for label, heading, end, size in (("RFC5280_C1", "C.1.  RSA Self-Signed", "C.2.  ", 578),
                                      ("RFC5280_C2", "C.2.  End Entity Certificate Using RSA",
                                       "C.3.  ", 629),
                                      ("RFC5280_C3", "C.3.  End Entity Certificate Using DSA",
                                       "C.4.  ", 914)):
        nodes = listing(body, heading, end)
        der, used = encode(nodes, 0)
        if used != len(nodes) or len(der) != size:
            sys.exit("extract-rfc-certs.py: %s: %d bytes from %d of %d lines"
                     % (label, len(der), used, len(nodes)))
        certs[label] = der
    check_rsa_sha1(certs["RFC5280_C1"], certs["RFC5280_C1"])
    check_rsa_sha1(certs["RFC5280_C2"], certs["RFC5280_C1"])
    return certs


def rfc8448(path):
    body = text(path, "8448")
    found = []
    for m in re.finditer(r"Certificate \((\d+) octets\):((?:\s+[0-9a-f]{2})+)", body):
        size, data = int(m.group(1)), bytes.fromhex("".join(m.group(2).split()))
        if len(data) != size or data[0] != 0x0B:
            sys.exit("extract-rfc-certs.py: bad Certificate message")
        # Handshake header (4), context (1 + n), certificate_list length (3), entries.
        pos = 4
        pos += 1 + data[pos]
        list_end = pos + 3 + int.from_bytes(data[pos:pos + 3], "big")
        pos += 3
        while pos < list_end:
            n = int.from_bytes(data[pos:pos + 3], "big")
            der = data[pos + 3:pos + 3 + n]
            pos += 3 + n
            pos += 2 + int.from_bytes(data[pos:pos + 2], "big")
            if der not in found:
                found.append(der)
        if pos != len(data):
            sys.exit("extract-rfc-certs.py: Certificate message length mismatch")
    return found


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    certs = rfc5280(sys.argv[1])
    found = rfc8448(sys.argv[2])
    w = sys.stdout.write
    w("// Generated by tests/sloptls/gen/extract-rfc-certs.py from the texts of RFC 5280 and\n")
    w("// RFC 8448; do not edit.\n\n")
    for label, der in certs.items():
        w("/// RFC 5280 appendix %s (%d bytes, re-encoded from the dumpasn1 listing).\n"
          % (label[-2] + "." + label[-1], len(der)))
        w('pub const %s: &str = "%s";\n' % (label, der.hex()))
    w("\n/// The certificates of RFC 8448's Certificate messages, in order of appearance.\n")
    w("pub const RFC8448: &[&str] = &[\n")
    for der in found:
        w('    "%s",\n' % der.hex())
    w("];\n")


if __name__ == "__main__":
    main()
