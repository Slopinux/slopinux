#!/usr/bin/env python3
"""List the hex dumps of RFC 8439 as C string literals.

Usage: extract-rfc8439.py RFC8439.TXT

The input is the plain-text RFC from https://www.rfc-editor.org/rfc/rfc8439.txt (it is
not kept in the repository). RFC 8439 prints its test vectors as hex dumps:

    000  4c 61 64 69 65 73 20 61 6e 64 20 47 65 6e 74 6c  Ladies and Gentl

Each run of dump lines (page breaks inside a run are skipped) becomes one value,
printed as a C string literal split into lines of 64 hex digits, the form used in
tests/slopcrypto/slopcrypto-test-tls-chacha.c, under a comment that names the dump's
number, its line in the RFC, the last section and test vector headings above it, and
its length. The (decimal) offsets of each run must count up by 16 from 000. Values the
RFC gives in other forms (the Poly1305 edge cases of A.3 #5-#11) were typed in.
Build-time tool only (Stage 8 #13, D-094).
"""

import re
import sys

DUMP_RE = re.compile(r"^\s*([0-9]{3})\s+((?:[0-9a-f]{2} ){0,15}[0-9a-f]{2})(\s{2,}.*)?$")
PAGE_RE = re.compile(r"^(Nir & Langley|RFC 8439|\f)")
SECTION_RE = re.compile(r"^((?:[0-9]+\.)+[0-9]*|[A-Z]\.(?:[0-9]+\.?)*)\s{2,}\S")
VECTOR_RE = re.compile(r"^\s*Test Vector #\d+:")


def dumps(lines):
    """Yield (line number, section, vector, hex) for each run of dump lines."""
    section = vector = ""
    run, start, expected = [], 0, 0
    for number, line in enumerate(lines, 1):
        match = DUMP_RE.match(line)
        if match:
            offset = int(match.group(1))
            if not run:
                start, expected = number, 0
            if offset != expected:
                sys.exit("extract-rfc8439.py: line %d: offset %03d, expected %03d"
                         % (number, offset, expected))
            run.append(match.group(2).replace(" ", ""))
            expected += 16
            continue
        if run and (not line.strip() or PAGE_RE.match(line)):
            continue
        if run:
            yield start, section, vector, "".join(run)
            run = []
        if SECTION_RE.match(line):
            section, vector = line.split()[0], ""
        elif VECTOR_RE.match(line):
            vector = line.strip().rstrip(":")
    if run:
        yield start, section, vector, "".join(run)


def c_literal(text, indent=0):
    parts = [text[i:i + 64] for i in range(0, len(text), 64)]
    return ("\n" + " " * indent).join('"%s"' % part for part in parts)


def main():
    if len(sys.argv) != 2:
        sys.exit("usage: extract-rfc8439.py RFC8439.TXT")
    with open(sys.argv[1], encoding="ascii", errors="replace") as handle:
        lines = handle.read().split("\n")
    for index, (line, section, vector, text) in enumerate(dumps(lines)):
        label = "section " + section if section else "front matter"
        if vector:
            label += ", " + vector
        print("/* dump %d, line %d, %s: %d bytes */" % (index, line, label, len(text) // 2))
        print(c_literal(text))


main()
