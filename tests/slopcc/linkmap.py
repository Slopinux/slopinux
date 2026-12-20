"""Parsing the link maps of GNU ld and slopld (the part the slopld tests compare).

Both print the same layout (docs/slopcc/README.md §12, "Link map"): the archive members
linked and why, then after "Linker script and memory map" one LOAD line per input file
and, under each output section, its input sections

     .text          0x0000000000401000       0x8d FILE
                    0x0000000000401000                main

(a section name of 14 characters or more on a line of its own). slopld names each
archive member on a line of its own and the reference on the next; GNU ld does that only
for a name of 30 characters or more, and otherwise puts both on one line, the reference
from column 31. For a member linked because of the option -u SYMBOL (slopld has none) GNU
ld writes only "(SYMBOL)", without a referring file. GNU ld's map also has
linker-script lines (patterns starting with "*", assignments, PROVIDE), which are skipped.
"""

import re

ADDR = r"0x[0-9a-fA-F]+"
OUT_RE = re.compile(rf"^(\.[^\s]+)(?:\s+({ADDR})\s+({ADDR}))?\s*$")
OUT_REST_RE = re.compile(rf"^\s+({ADDR})\s+({ADDR})\s*$")
REF_RE = re.compile(r"^(?:(.*) )?\(([^()]*)\)$")
IN_RE = re.compile(rf"^ ([^\s*][^\s]*)\s+({ADDR})\s+({ADDR})\s+(\S.*?)\s*$")
IN_NAME_RE = re.compile(r"^ ([^\s*][^\s]*)\s*$")
IN_REST_RE = re.compile(rf"^\s+({ADDR})\s+({ADDR})\s+(\S.*?)\s*$")
SYM_RE = re.compile(rf"^\s+({ADDR})\s+(\S+)\s*$")


class LinkMap:
    def __init__(self, text):
        # (member "ARCHIVE(MEMBER)", referrer or None for -u SYMBOL, symbol)
        self.pulled = []
        self.loads = []         # LOAD paths
        self.sections = []      # (output section, input section name, addr, size, where)
        self.symbols = []       # (output section, input section index, addr, name)
        lines = text.splitlines()
        i = 0
        if lines and lines[0].startswith("Archive member included"):
            i = 1
            while i < len(lines) and not lines[i].startswith(("Discarded", "Allocating", "Merging",
                                                              "Memory Configuration",
                                                              "Linker script")):
                line = lines[i]
                # GNU ld puts a member name shorter than 30 characters and the
                # reference on one line, the reference starting in column 31.
                if len(line) > 30 and line[0] != " " and line[29] == " " and line[30] != " ":
                    m = REF_RE.match(line[30:].strip())
                    if not m:
                        raise ValueError(f"cannot parse map line {line!r}")
                    self.pulled.append((line[:30].strip(), m.group(1), m.group(2)))
                    i += 1
                    continue
                if line and not line.startswith(" "):
                    member = line.strip()
                    nxt = lines[i + 1].strip() if i + 1 < len(lines) else ""
                    m = REF_RE.match(nxt)
                    if not m:
                        raise ValueError(f"cannot parse map line after {member!r}: {nxt!r}")
                    self.pulled.append((member, m.group(1), m.group(2)))
                    i += 2
                    continue
                i += 1
        while i < len(lines) and not lines[i].startswith("Linker script and memory map"):
            i += 1
        out = None
        pending_name = None
        pending_out = None
        for line in lines[i + 1:]:
            if line.startswith("LOAD "):
                self.loads.append(line[5:])
                continue
            if pending_out is not None:
                m = OUT_REST_RE.match(line)
                out = pending_out
                pending_out = None
                if m:
                    continue
            if pending_name is not None:
                m = IN_REST_RE.match(line)
                name, pending_name = pending_name, None
                if m:
                    self.sections.append((out, name, int(m.group(1), 16), int(m.group(2), 16),
                                          m.group(3)))
                    continue
            m = OUT_RE.match(line)
            if m and not line.startswith(" "):
                if m.group(2) is None:
                    pending_out = m.group(1)
                out = m.group(1)
                continue
            m = IN_RE.match(line)
            if m:
                self.sections.append((out, m.group(1), int(m.group(2), 16),
                                      int(m.group(3), 16), m.group(4)))
                continue
            m = IN_NAME_RE.match(line)
            if m:
                pending_name = m.group(1)
                continue
            m = SYM_RE.match(line)
            if m and self.sections:
                self.symbols.append((out, len(self.sections) - 1, int(m.group(1), 16),
                                     m.group(2)))


def parse(path):
    with open(path, encoding="utf-8", errors="replace") as f:
        return LinkMap(f.read())
