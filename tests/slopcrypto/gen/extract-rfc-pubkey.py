#!/usr/bin/env python3
"""Print the P-256/P-384 values of RFC 5903 and RFC 6979 as C source.

Usage: extract-rfc-pubkey.py RFC5903.TXT RFC6979.TXT

The inputs are the plain-text RFCs from https://www.rfc-editor.org/rfc/rfc5903.txt and
https://www.rfc-editor.org/rfc/rfc6979.txt (they are not kept in the repository).
Printed, in this order:
- the curve parameters p, b, n, gx and gy of RFC 5903 sections 3.1 (P-256) and 3.2
  (P-384) as the big-endian byte arrays of slopcrypto/src/ecp.c;
- the Diffie-Hellman examples of RFC 5903 sections 8.1 and 8.2 (i, g^i, r, g^r, girx)
  as the rfc5903_case initialisers of tests/slopcrypto/slopcrypto-test-pubkey-ec.c;
- the key pairs and the SHA-256, SHA-384 and SHA-512 signatures of RFC 6979 appendix
  A.2.5 (P-256) and A.2.6 (P-384) as the initialisers of
  tests/slopcrypto/slopcrypto-test-pubkey-ecdsa.c (slopcrypto has no SHA-1 or SHA-224,
  so those signatures are left out).
Page breaks inside a value are skipped; every value is checked for its length.
Build-time tool only (Stage 8 #13 part 2, D-110).
"""

import re
import sys

PAGE_BREAK = r"\n\n\n[^\n]*\[Page \d+\]\n\f\nRFC %s[^\n]*\n\n"


def text(path, rfc):
    with open(path, encoding="ascii") as f:
        return re.sub(PAGE_BREAK % rfc, "\n", f.read())


def section(body, start, end):
    """The text between the last heading `start` and the next `end` (the table of
    contents names the headings too)."""
    a = body.rindex("\n" + start)
    return body[a:body.index("\n" + end, a)]


def block_value(body, label):
    """A value of RFC 5903: the label on its own line, then lines of hex words."""
    i = body.index("\n" + label + "\n") + len(label) + 2
    words = []
    for line in body[i:].split("\n"):
        if not re.fullmatch(r" [0-9A-F ]+", line):
            break
        words.append(line.replace(" ", ""))
    return "".join(words).lower()


def c_bytes(name, value, size):
    data = bytes.fromhex(value)
    assert len(data) == size, (name, len(data))
    out = ["static const unsigned char %s[%d] = {" % (name, size)]
    for j in range(0, size, 12):
        out.append("    " + ", ".join("0x%02x" % x for x in data[j:j + 12]) + ",")
    out.append("};")
    return "\n".join(out)


def c_string(value, indent):
    parts = [value[i:i + 64] for i in range(0, len(value), 64)]
    return ("\n" + " " * indent).join('"%s"' % p for p in parts)


def main():
    if len(sys.argv) != 3:
        sys.exit("usage: extract-rfc-pubkey.py RFC5903.TXT RFC6979.TXT")
    rfc5903 = text(sys.argv[1], "5903")
    rfc6979 = text(sys.argv[2], "6979")
    out = ["/* slopcrypto/src/ecp.c: RFC 5903 sections 3.1 and 3.2 */"]
    for name, start, end, size in (("P256", "3.1.  256", "3.2.  384", 32),
                                   ("P384", "3.2.  384", "3.3.  521", 48)):
        body = section(rfc5903, start, end)
        for label, key in (("Group Prime/Irreducible Polynomial:", "p"),
                           ("Group Curve b:", "b"), ("Group Order:", "n"), ("gx:", "gx"),
                           ("gy:", "gy")):
            out.append(c_bytes("%s_%s" % (name, key), block_value(body, label), size))
    out.append("")
    for number, name, start, end, size in (("8.1", "p256", "8.1.  256", "8.2.  384", 32),
                                           ("8.2", "p384", "8.2.  384", "8.3.  521", 48)):
        body = section(rfc5903, start, end)
        out.append("/* RFC 5903 section %s: i, g^i, r, g^r and the shared secret girx. */"
                   % number)
        out.append("static const struct rfc5903_case rfc5903_%s = {" % name)
        for label in ("i:", "gix:", "giy:", "r:", "grx:", "gry:", "girx:"):
            value = block_value(body, label)
            assert len(value) == 2 * size, (number, label)
            out.append("    %s," % c_string(value, 4))
        out.append("};\n")
    for appendix, name, start, end, size in (("A.2.5", "p256", "A.2.5.  ", "A.2.6.  ", 32),
                                             ("A.2.6", "p384", "A.2.6.  ", "A.2.7.  ", 48)):
        body = section(rfc6979, start, end)
        body = re.sub(r"\n {6,}([0-9A-F]+)(?=\n)", r"\1", body)  # continuation lines
        values = {}
        for key in ("x", "Ux", "Uy"):
            values[key] = re.search(r"\n\s*%s = ([0-9A-F]+)" % key, body).group(1).lower()
            assert len(values[key]) == 2 * size, (appendix, key)
        out.append("/* RFC 6979 appendix %s: private key x, public key U, and r || s for the"
                   % appendix)
        out.append(" * messages \"sample\" and \"test\" (the SHA-1 and SHA-224 signatures are"
                   " not used:")
        out.append(" * slopcrypto has neither hash). */")
        out.append("static const struct rfc6979_key rfc6979_%s_key = {\n    %s,\n    %s,\n"
                   "    %s};" % (name, c_string(values["x"], 4), c_string(values["Ux"], 4),
                                 c_string(values["Uy"], 4)))
        out.append("static const struct rfc6979_signature rfc6979_%s_signatures[] = {" % name)
        pattern = (r'With (SHA-\d+), message = "(\w+)":\s*k = [0-9A-F]+\s*r = ([0-9A-F]+)'
                   r'\s*s = ([0-9A-F]+)')
        found = 0
        for match in re.finditer(pattern, body):
            hash_name, message, r, s = match.groups()
            assert len(r) == len(s) == 2 * size, (appendix, hash_name, message)
            found += 1
            if hash_name in ("SHA-1", "SHA-224"):
                continue
            out.append('    {SLOP_HASH_%s, "%s",\n     %s},'
                       % (hash_name.replace("-", ""), message,
                          c_string((r + s).lower(), 5)))
        assert found == 10, (appendix, found)
        out.append("};\n")
    print("\n".join(out))


main()
