#!/usr/bin/env python3
"""The slopcc build of sloplibc and libc-test against the GCC build (make
slopcc-libc-compare; Stage 8 #14i, D-145, docs/slopcc/README.md §15), and since 14j
(D-149, README §17) of every other C component and C test program.

Run after `make slopcc-libc` (the objects under BUILD/slop) and the GCC build of the same
files (BUILD/obj, BUILD/lib, BUILD/bin). For every object of the slopcc build:

  1. the assembler: its assembly (X.s, written by slopcc) assembled again by GNU as must
     give an object equal to slopas's under as_elf.py's comparison (the
     same sections, contents, symbols and relocations; not byte identity);
  2. the GCC-compiled object of the same source with the same options must have
       - the same global and weak symbols defined, each with the same binding, type
         (function, object, untyped) and kind of section (text, data, bss, rodata,
         common),
       - the same undefined symbols, except where GCC_CALLS lists a function GCC's object
         calls although the source does not name it (memset, to zero a large object,
         and memcpy, to copy one; slopcc does both in place, D-140 choice 3): the listed
         name must be missing in slopcc's object, undefined in GCC's and absent from the
         source's text,
       - the same sizes of the global objects, thread-local ones included (here and in
         the next three points),
       - the same local objects with the same section kind (data, read-only data,
         bss, tdata, tbss) and the same sizes, except GCC's names for block-scope statics (NAME.N)
         and GCC's switch tables (CSWTCH.N, an optimisation slopcc does not make,
         counted);
       - the same initial contents of every named object in data, read-only data, tdata,
         bss and tbss, over the objects of both sides (global and local, block-scope statics
         apart; an object in bss or tbss counts as zero bytes without relocations, so an
         explicit `= 0` compares equal in either section and a lost or gained
         initialiser does not): the same bytes where no
         relocation applies, and at each relocation the same type and the same target,
         read as the named object it points into (and the offset in it) or, for an
         unnamed constant such as a string literal, as the complete bytes before its
         terminating NUL (the extent known from a string section's entries, the next
         symbol or constant boundary, or slopcc's `.Lstr` labels in its assembly; an
         unnamed constant whose extent cannot be established is reported as ambiguous,
         not truncated at its first NUL);
       - for the block-scope statics, which slopcc names `.LsN` (local labels, not in
         the symbol table; D-140): each of GCC's NAME.N objects has one in slopcc's
         assembly (X.s) of the same size in the same kind of section (data, bss,
         rodata, tdata, tbss); slopcc may have more only where FOLDED lists them, read-only statics
         GCC folds away (a constant static it never needs in memory, such as a
         `static const char *const`), each counted. Their contents are not compared
         (the names do not pair them). The totals of .data and .bss are not compared:
         the padding differs (both meet the ABI's 16-byte alignment of arrays of 16
         bytes or more; GCC -O2 aligns larger arrays to 32);
       - every local function GCC keeps under its own name is one slopcc has too (GCC's
         clones NAME.isra.N, NAME.part.N and the like are counted). Each of slopcc's
         local functions GCC lacks is counted as one of two kinds: never referenced in
         slopcc's own assembly (a static function of an included header the file does
         not call: slopcc emits every one it sees), or called there, which GCC inlined.
         The comparison cannot tell the second kind from a function the source lacks:
         code is not compared.
     Not compared, with the reason: function sizes (slopcc writes no `.size` for
     functions; the owners' decision keeps them as they are), code and unnamed
     read-only data (no optimisation yet, 14l; GCC merges strings and constants), the
     contents of block-scope statics, the STT_FILE symbol (slopcc writes no `.file`).
  3. each archive must have the same members in the same order as GCC's, and a symbol
     index that lists the members in the same order with the same symbols each (the
     order of the symbols of one member follows that object's symbol table, which
     differs between the compilers, and is not compared);
  4. each libc-test program must have linked the same archive members (the link maps)
     and define the same global symbols (name and type; GNU ld's own __bss_start,
     _edata and _end apart); since 14k also the same objects (the maps' LOAD lines,
     each path relative to its build), so a plain object linked where GCC links the
     UBSan one fails;
  5. since 14k, each UBSan object (obj/ubsan/) whose GCC build has a trap instruction
     (ud2, in GNU objdump's disassembly) must have one in slopcc's assembly: an object
     compiled without UBSAN_FLAGS has the same symbols as an instrumented one, so only
     this check sees it.

Since 14j every archive under BUILD/slop/lib and every program under BUILD/slop/bin is
compared; since 14k (D-150) that includes the UBSan builds (objects under obj/ubsan/,
the UBSan archives and programs), each against the GCC build's UBSan file of the same
path. The components show GCC -O2 effects libc-test did not; each is accepted only
where a named list expects it, each counted:
  - DROPPED_REFS: an undefined symbol only in slopcc's object that only local functions
    GCC does not keep refer to (checked through the relocations of .text);
  - FOLDED_GLOBAL: a file-scope static only in slopcc's object, by object and name with
    its section kind and size there, that GCC folded into its uses or removed. It has no
    counterpart whose initial contents could be compared, so the contents check skips it
    (counted apart); a listed static found anywhere else (on both sides, on GCC's side,
    nowhere, or of another kind or size) fails as an entry that no longer applies;
  - MOVED_STATICS and REMOVED_STATICS: a block-scope static GCC put in read-only data
    because nothing writes it (matched by one of slopcc's in data of the same size), or
    removed.

It also reports, over the slopcc build's objects, what decision D-141 and D-142 left
open between slopas and slopld (relocation types, alignments, section names and flags),
and how many of the instruction forms 14f emits that the assembler had not been
compared on (docs/slopcc/README.md §14) the assembly holds.
"""

import collections
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
import as_elf  # noqa: E402
import elfread  # noqa: E402
import linkmap  # noqa: E402

BUILD = os.path.abspath(os.environ.get("BUILD", os.path.join(ROOT, "build")))
SLOPB = os.environ.get("SLOPB", os.path.join(BUILD, "slop"))  # build/slop-O1 with SLOPB_OPT=-O1
SOURCE_ROOT = os.environ.get("SOURCE_ROOT", ROOT)  # the negative test names another
AS = os.environ.get("AS", "as")
OBJDUMP = os.environ.get("OBJDUMP", "objdump")
WORK = os.path.join(BUILD, "test", "slopcc", "libc-compare")
GNU_LD_OWN = {"__bss_start", "_edata", "_end"}
# slopcc's read-only block-scope statics that GCC folds away, by object, size and count:
# `static const char *const fmt` in libc-test-time.c (default and debug-allocator build).
# Since 14j also: `static const char *const rwx` (slopbox/common.c), `static const unsigned
# long four_p[5]` (fe25519.c), `static const char *const base_r` (slopcrypto's Ed25519
# test) and an 8-byte constant pointer of slopgfx's test. And `form` and `usage`, two constant pointers in
# slopbox/system.c.
FOLDED = {("tests/sloplibc/libc-test-time.o", 8): 1,
          ("tests-debug/sloplibc/libc-test-time.o", 8): 1,
          ("slopbox/common.o", 8): 1,
          ("slopbox/system.o", 8): 2,
          ("slopcrypto/src/fe25519.o", 40): 1,
          ("tests/slopcrypto/slopcrypto-test-ed25519.o", 8): 1,
          ("tests/slopgfx/gfx-test.o", 8): 1}
# GCC -O2 effects of the components (14j, D-149 choice 8), each by object; filled from
# the comparison of 2026-12-13 and checked both ways (an entry that no longer applies
# fails too).
# slopsh's header defines a static inline function that reads sh_options; every slopsh
# object that does not call it keeps it in slopcc's object (with the reference) and not
# in GCC's. The same for slopuser's chown in the two test builds of db.c.
DROPPED_REFS = {
    ("slopsh/arena.o", "sh_options"): 1,
    ("slopsh/builtins.o", "sh_options"): 1,
    ("slopsh/command.o", "sh_options"): 1,
    ("slopsh/complete-hook.o", "sh_options"): 1,
    ("slopsh/complete.o", "sh_options"): 1,
    ("slopsh/compound.o", "sh_options"): 1,
    ("slopsh/editor-config.o", "sh_options"): 1,
    ("slopsh/exec.o", "sh_options"): 1,
    ("slopsh/functions.o", "sh_options"): 1,
    ("slopsh/glob.o", "sh_options"): 1,
    ("slopsh/highlight.o", "sh_options"): 1,
    ("slopsh/main.o", "sh_options"): 1,
    ("slopsh/parse.o", "sh_options"): 1,
    ("slopsh/pipeline.o", "sh_options"): 1,
    ("slopsh/process.o", "sh_options"): 1,
    ("slopsh/prompt.o", "sh_options"): 1,
    ("slopsh/signals.o", "sh_options"): 1,
    ("slopsh/subst.o", "sh_options"): 1,
    ("slopsh/terminal.o", "sh_options"): 1,
    ("slopsh/test.o", "sh_options"): 1,
    ("slopsh/tilde.o", "sh_options"): 1,
    ("slopsh/trace.o", "sh_options"): 1,
    ("slopsh/utilities.o", "sh_options"): 1,
}
# File-scope statics only in slopcc's object, with their (section kind, size) there:
# `static const char *program` of the account tools (never written; GCC folds the pointer
# into its uses), passwd's `static int standard_fd_guard[3]` and slopbox's `stderr_guard`
# (written, never read; GCC removes them), both builds; the RFC 5903 test keys of
# slopcrypto's EC test (`static const` structures GCC reads at compile time and does
# not keep).
FOLDED_GLOBAL = {("slopuser/main.o", "program"): ("data", 8),
                 ("slopuser/login.o", "program"): ("data", 8),
                 ("slopuser/passwd.o", "program"): ("data", 8),
                 ("slopuser/passwd.o", "standard_fd_guard"): ("data", 12),
                 ("slopbox/main.o", "stderr_guard"): ("data", 4),
                 ("slopuser-test/main.o", "program"): ("data", 8),
                 ("passwd-test/passwd.o", "program"): ("data", 8),
                 ("passwd-test/passwd.o", "standard_fd_guard"): ("data", 12),
                 ("tests/slopcrypto/slopcrypto-test-pubkey-ec.o", "rfc5903_p256"):
                     ("rodata", 56),
                 ("tests/slopcrypto/slopcrypto-test-pubkey-ec.o", "rfc5903_p384"):
                     ("rodata", 56)}
# slopuser's auth test: `static const char *unusable[]` (9 pointers nothing writes, read-only
# data in GCC's object) and `static const char *system_part` (removed by GCC).
MOVED_STATICS = {("tests/slopuser/auth-test.o", 72): 1}
REMOVED_STATICS = {("tests/slopuser/auth-test.o", 8): 1}
# Functions GCC's object calls although its source does not, by object: memset for
# `struct slop_addr addresses[MAX_ADDRS] = {0}` in getaddrinfo(). Since 14j (D-149 choice
# 8) also memset for the structures slopsh's line editor, input, parser and scripts, and
# slopgfx and its lifecycle test, initialise or assign; and memcpy for the assignments of
# whole structures (`changed = base`) in slopinit's service test, which calls memset itself.
GCC_CALLS = {"sloplibc/src/netdb.o": {"memset"},
             "slopsh/complete.o": {"memset"},
             "slopsh/input.o": {"memset"},
             "slopsh/main.o": {"memset"},
             "slopsh/parse.o": {"memset"},
             "slopsh/script.o": {"memset"},
             "slopgfx/channel.o": {"memset"},
             "slopgfx/desktop.o": {"memset"},
             "slopgfx/files.o": {"memset"},
             "slopgfx/greeter.o": {"memset"},
             "slopgfx/peer.o": {"memset"},
             "slopgfx/pty.o": {"memset"},
             "slopgfx/seat.o": {"memset"},
             "tests/slopgfx/files-test.o": {"memset"},  # it includes files.c
             "tests/slopgfx/lifecycle.o": {"memset"},
             "tests/slopinit/service-test.o": {"memcpy"}}
OBJECT, FUNC, SECTION, FILE, TLS = 1, 2, 3, 4, 6  # STT_*
# A block-scope static: GCC's NAME.N, slopcc's `.LsN` (a local label the assembler keeps in
# the symbol table only when thread-local, D-140 item 24). block_statics() reads slopcc's.
BLOCK_STATIC = re.compile(r"^(?:[A-Za-z_]\w*\.\d+|\.Ls\d+)$")
ZERO_FILLED = ("bss", "tbss")
STATIC_DATA = ("data", "rodata", "tdata") + ZERO_FILLED
# 14k (D-150): the GCC build's UBSan objects (ubsan/PATH) show the same effects as its
# objects of the same sources, each listed again under its own path, except those GCC's
# instrumented code does not have: it keeps fe25519.c's `four_p` and passwd's
# `standard_fd_guard` in both builds of passwd.c (found 2026-12-13), and it keeps the
# function of slopauth/src/db.c that calls `chown` in the two test builds (2026-12-20). The
# slopuser auth test and slopinit's service test have no UBSan build.
NOT_IN_UBSAN = {("slopcrypto/src/fe25519.o", 40),
                ("slopuser/passwd.o", "standard_fd_guard"),
                ("passwd-test/passwd.o", "standard_fd_guard"),
                ("passwd-test/slopauth/db.o", "chown"), ("slopuser-test/slopauth/db.o", "chown"),
                "tests/slopinit/service-test.o"}
for _table in (FOLDED, DROPPED_REFS, FOLDED_GLOBAL):
    _table.update({("ubsan/" + k[0], k[1]): v for k, v in list(_table.items())
                   if k not in NOT_IN_UBSAN})
GCC_CALLS.update({"ubsan/" + k: v for k, v in list(GCC_CALLS.items())
                  if k not in NOT_IN_UBSAN})
FORMS_14F = [("leaq N(%rsp)", r"\bleaq\s+-?\d+\(%rsp\)"), ("mulq", r"\bmulq\b"),
             ("bsrl/bsfl", r"\bbs[rf]l\b"), ("bsrq/bsfq", r"\bbs[rf]q\b"),
             ("bswapl", r"\bbswapl\b"), ("bswapq", r"\bbswapq\b"), ("fsqrt", r"\bfsqrt\b"),
             ("sqrtsd", r"\bsqrtsd\b"), ("fnstcw", r"\bfnstcw\b"),
             ("syscall", r"^\s*syscall\b"), ("ucomiss", r"\bucomiss\b"),
             ("ucomisd", r"\bucomisd\b"), ("fucomip", r"\bfucomip\b")]

failures = []


def fail(msg):
    failures.append(msg)
    print("slopcc-libc-compare: FAIL: %s" % msg)


def load(path):
    with open(path, "rb") as f:
        return as_elf.Obj(f.read())


def kind(secname):
    if secname in ("UNDEF", "ABS", "COMMON"):
        return secname
    for k in ("text",) + STATIC_DATA:
        if secname == "." + k or secname.startswith("." + k + "."):
            return k
    return secname


def summary(o):
    s = {"def": {}, "undef": set(), "gobj": {}, "lobj": {}, "lfunc": set(),
         "statics": collections.Counter()}
    for sym in o.symbols[1:]:
        if sym["type"] in (SECTION, FILE):
            continue
        sec = o.secname(sym["shndx"])
        if sym["bind"] != 0:
            if sec == "UNDEF":
                s["undef"].add(sym["name"])
                continue
            s["def"][sym["name"]] = (sym["bind"], sym["type"], kind(sec))
            if sym["type"] in (OBJECT, TLS):
                s["gobj"][sym["name"]] = sym["size"]
        elif sym["type"] in (OBJECT, TLS):
            if sym["name"].startswith(".Ls") and BLOCK_STATIC.match(sym["name"]):
                continue
            s["lobj"][sym["name"]] = (kind(sec), sym["size"])
            if re.match(r"^[A-Za-z_]\w*\.\d+$", sym["name"]) and \
                    not sym["name"].startswith("CSWTCH."):
                s["statics"][(kind(sec), sym["size"])] += 1
        elif sym["type"] == FUNC:
            s["lfunc"].add(sym["name"])
    return s


def asm_literals(asm_path):
    """{section name: [(start, end), ...]} of the `.LstrN` objects slopcc's assembly
    declares, with offsets in the section. slopcc emits literals in `.rodata` (and other
    data sections) and the assembler drops their local labels, so read their exact extents
    from the assembly (strings are accounted data bytes, `.zero` and `.quad` here; labels
    end before alignment padding)."""
    tracked = {".data", ".rodata", ".bss", ".tdata", ".tbss"}
    offsets = collections.defaultdict(int)
    out = collections.defaultdict(list)
    sec, open_label = None, None

    def close():
        nonlocal open_label
        if open_label is not None:
            name, label_sec, start = open_label
            end = offsets[label_sec]
            if name.startswith(".Lstr") and end > start:
                out[label_sec].append((start, end))
            open_label = None

    with open(asm_path, encoding="utf-8", errors="replace") as f:
        for line in f:
            t = line.strip()
            if not t:
                continue
            if t.endswith(":"):
                close()
                name = t[:-1]
                if sec in tracked:
                    open_label = (name, sec, offsets[sec])
                continue
            w = t.split(None, 1)
            op = w[0]
            if op in (".text", ".data", ".bss") or op == ".section":
                close()
                if op == ".section":
                    sec = w[1].split(",")[0].strip() if len(w) > 1 else None
                else:
                    sec = op
                continue
            if sec not in tracked:
                continue
            if op == ".balign":
                close()
                n = int(w[1])
                offsets[sec] = (offsets[sec] + n - 1) // n * n
            elif op == ".byte":
                offsets[sec] += len(w[1].split(","))
            elif op == ".zero":
                offsets[sec] += int(w[1])
            elif op == ".quad":
                offsets[sec] += 8 * len(w[1].split(","))
    return out


def section_bounds(o, shndx, size):
    """Section and symbol boundaries, symbol starts and possible interior pointers.
    A section-relative relocation is not evidence that a new object starts there."""
    bounds, starts = {0, size}, set()
    for sym in o.symbols[1:]:
        if sym["shndx"] != shndx or sym["type"] in (SECTION, FILE):
            continue
        v = sym["value"]
        if 0 <= v <= size:
            bounds.add(v)
            starts.add(v)
        if sym["type"] in (OBJECT, TLS) and sym["size"]:
            e = v + sym["size"]
            if 0 <= e <= size:
                bounds.add(e)
    references = set()
    for rels in o.relocs.values():
        for _off, _type, symidx, addend in rels:
            if symidx < len(o.symbols):
                sym = o.symbols[symidx]
                if sym["type"] == SECTION and sym["shndx"] == shndx and \
                        0 <= addend <= size:
                    references.add(addend)
    return sorted(bounds), starts, references


def unnamed_constant(o, shndx, addend):
    """The complete value of an unnamed constant at ADDEND of section SHNDX (or
    ("ambiguous", reason) when its extent cannot be established). A string section's
    NUL-terminated entry ends at its NUL; elsewhere the next symbol/constant boundary ends
    it, with no truncation at an embedded NUL. Trailing zeros before a symbol may be
    alignment padding rather than part of the constant, so that case is ambiguous."""
    if shndx >= len(o.sections):
        return ("ambiguous", "section %d does not exist" % shndx)
    sec = o.sections[shndx]
    data = sec.data
    if addend < 0 or addend >= len(data):
        return ("ambiguous", "offset %#x is outside section %s" % (addend, sec.name))
    if sec.flags & elfread.SHF_STRINGS:
        if sec.entsize not in (0, 1):
            return ("ambiguous", "section %s is SHF_STRINGS with entry size %d" %
                    (sec.name, sec.entsize))
        end = data.find(b"\0", addend)
        if end < 0:
            return ("ambiguous", "string in section %s is not NUL-terminated" % sec.name)
        return ("constant", bytes(data[addend:end]))
    bounds, starts, references = section_bounds(o, shndx, len(data))
    end = next((b for b in bounds if b > addend), None)
    if end is None:
        return ("ambiguous", "no end boundary after %#x in section %s" % (addend, sec.name))
    # With retained GCC literal labels, the next label bounds the entire
    # literal even when another relocation addresses a suffix of it.
    start = max(b for b in bounds if b <= addend)
    labelled = any(sym["shndx"] == shndx and sym["value"] == start and
                   re.fullmatch(r"\.LC\d+", sym["name"]) for sym in o.symbols[1:])
    if not labelled and any(addend < r < end for r in references):
        return ("ambiguous", "another reference before %#x in section %s could be "
                "an interior pointer or a separate constant" % (end, sec.name))
    if data[end - 1] != 0:
        if end == len(data):
            return ("constant", bytes(data[addend:end]))
        return ("ambiguous", "bytes before boundary %#x in section %s do not end in NUL" %
                (end, sec.name))
    trailing = 0
    i = end
    while i > addend and data[i - 1] == 0:
        trailing += 1
        i -= 1
    if end < len(data) and end in starts and trailing > 1:
        return ("ambiguous", "trailing zeros before symbol at %#x in section %s could be "
                "padding" % (end, sec.name))
    return ("constant", bytes(data[addend:end - 1]))


def literal_constant(literals, sec, addend):
    """The value of the `.Lstr` literal of slopcc's SEC at ADDEND, or None if no literal
    interval in LITERALS (from asm_literals()) contains it."""
    for start, end in literals.get(sec.name, ()):
        if start <= addend < end:
            if end > len(sec.data) or sec.data[end - 1] != 0:
                return ("ambiguous", "literal %#x..%#x in section %s does not end in NUL "
                        "inside the object" % (start, end, sec.name))
            return ("constant", bytes(sec.data[addend:end - 1]))
    return None


def reloc_target(o, symidx, addend, literals=None):
    """A relocation's target, independent of how each compiler names it."""
    s = o.symbols[symidx]
    if s["type"] != 3:  # a named symbol
        return ("symbol", s["name"], addend)
    for t in o.symbols[1:]:
        if t["shndx"] == s["shndx"] and t["type"] in (1, 2) and t["name"] and \
                not re.match(r"^[A-Za-z_]\w*\.\d+$", t["name"]) and \
                t["value"] <= addend < t["value"] + max(t["size"], 1):
            return ("symbol", t["name"], addend - t["value"])
    sec = o.sections[s["shndx"]] if s["shndx"] < len(o.sections) else None
    if sec is not None and sec.data:
        if literals is not None:
            target = literal_constant(literals, sec, addend)
            if target is not None:
                return target
        return unnamed_constant(o, s["shndx"], addend)
    return ("section", kind(sec.name if sec is not None else "?"), addend)


def named_contents(o, label, literals=None):
    """name -> (bytes with relocated fields zeroed, relocations) of every named object in
    data, read-only data, .tdata, .bss or .tbss, block-scope statics and switch tables
    apart. An object in .bss or .tbss is that many zero bytes without relocations, so `static int x = 0;` compares
    equal whichever section a compiler puts it in, and a lost or gained initialiser
    shows as different bytes. LITERALS are slopcc's `.Lstr` extents for object LABEL."""
    out = {}
    for sym in o.symbols[1:]:
        if sym["type"] not in (OBJECT, TLS) or not sym["name"] or \
                BLOCK_STATIC.match(sym["name"]) or \
                sym["shndx"] == 0 or sym["shndx"] >= len(o.sections):
            continue
        sec = o.sections[sym["shndx"]]
        k = kind(sec.name)
        if k in ZERO_FILLED:
            out[sym["name"]] = (bytes(sym["size"]), [])
            continue
        if k not in STATIC_DATA:
            continue
        lo, hi = sym["value"], sym["value"] + sym["size"]
        data = bytearray(sec.data[lo:hi])
        rels = []
        for off, rtype, symidx, addend in o.relocs.get(".rela" + sec.name, []):
            if lo <= off < hi:
                width = 8 if rtype in (1, 24) else 4  # R_X86_64_64, R_X86_64_PC64
                data[off - lo:off - lo + width] = bytes(width)
                target = reloc_target(o, symidx, addend, literals)
                if target[0] == "ambiguous":
                    fail("%s: relocation target at offset %#x has no established extent: %s" %
                         (label, addend, target[1]))
                rels.append((off - lo, rtype, target))
        out[sym["name"]] = (bytes(data), sorted(rels))
    return out


def referenced(asm_text, name):
    """Whether slopcc's assembly uses a function other than by defining it."""
    rx = re.compile(r"(?<![\w.$])%s(?![\w.$])" % re.escape(name))
    for line in asm_text.splitlines():
        t = line.strip()
        if not rx.search(t) or t == name + ":" or \
                re.match(r"^\.(type|globl|local|size)\s+%s\b" % re.escape(name), t):
            continue
        return True
    return False


def block_statics(asm):
    """(section kind, size) of each block-scope static (.LsN label) of slopcc's assembly.

    slopcc writes static data with .byte, .zero and .quad only (README §10, "What slopcc
    emits"); an object ends at the next label, alignment, symbol directive or section."""
    out = collections.Counter()
    sec, cur, size = None, False, 0

    def end():
        nonlocal cur, size
        if cur and sec in STATIC_DATA:
            out[(sec, size)] += 1
        cur, size = False, 0

    with open(asm, encoding="utf-8", errors="replace") as f:
        for line in f:
            t = line.strip()
            if not t:
                continue
            if t.endswith(":"):
                end()
                cur = re.match(r"^\.Ls\d+:$", t) is not None
                continue
            w = t.split(None, 1)
            if w[0] in (".text", ".data", ".bss"):
                end()
                sec = w[0][1:]
            elif w[0] == ".section":
                end()
                sec = kind(w[1].split(",")[0].strip())
            elif w[0] in (".balign", ".globl", ".type", ".size"):
                end()
            elif cur and w[0] == ".byte":
                size += len(w[1].split(","))
            elif cur and w[0] == ".zero":
                size += int(w[1])
            elif cur and w[0] == ".quad":
                size += 8 * len(w[1].split(","))
            elif cur:
                fail("%s: unexpected directive in static data: %s" % (asm, t))
    end()
    return out


def text_users(o, name):
    """Names of the functions of o's .text whose code refers to the symbol NAME (through
    a relocation), or None if something other than code in .text refers to it. slopcc
    writes no function sizes, so a function runs to the next function symbol."""
    text = [k for k, sec in enumerate(o.sections) if sec.name == ".text"]
    funcs = sorted((sym["value"], sym["name"]) for sym in o.symbols[1:]
                   if sym["type"] == 2 and text and sym["shndx"] == text[0])
    idx = {k for k, sym in enumerate(o.symbols) if sym["name"] == name}
    users = set()
    for secname, rels in o.relocs.items():
        for off, _type, symidx, _addend in rels:
            if symidx not in idx:
                continue
            if secname != ".rela.text":
                return None
            owner = [f for v, f in funcs if v <= off]
            if not owner:
                return None
            users.add(owner[-1])
    return users


USED = collections.Counter()
COMPARED = set()


def allowed(table, key, n, what, counts, count=None):
    """Whether TABLE (one of the named lists of GCC -O2 effects) expects N of KEY (for
    FOLDED_GLOBAL: N is the static's section kind and size; COUNT is how many to count,
    N if not given)."""
    if table.get(key, 0) != n:
        return False
    USED[(id(table), key)] += 1
    counts[what] += n if count is None else count
    return True


def o2_effects(label, a, b, slop, slop_statics, counts):
    """Take the GCC -O2 effects the named lists expect for LABEL out of the summaries
    a (GCC) and b (slopcc) and of slop_statics, so that the checks after see none.
    Returns the names of the file-scope statics FOLDED_GLOBAL took out."""
    folded = set()
    dropped = {n for n in b["lfunc"] if n not in a["lfunc"]}
    for n in sorted(b["undef"] - a["undef"]):
        users = text_users(slop, n)
        if users and users <= dropped and \
                allowed(DROPPED_REFS, (label, n), 1,
                        "references only from functions GCC dropped", counts):
            b["undef"].discard(n)
    for n in sorted(set(b["lobj"]) - set(a["lobj"])):
        if allowed(FOLDED_GLOBAL, (label, n), b["lobj"][n],
                   "file-scope statics GCC folded or removed", counts, 1):
            del b["lobj"][n]
            folded.add(n)
    for (k, size), n in sorted(a["statics"].items()):
        if k == "rodata" and slop_statics[("data", size)] >= n and \
                allowed(MOVED_STATICS, (label, size), n,
                        "never-written statics GCC moved to read-only data", counts):
            a["statics"][("data", size)] += n
            del a["statics"][(k, size)]
    extra = slop_statics - a["statics"]
    for (k, size), n in sorted(extra.items()):
        if k == "data" and allowed(REMOVED_STATICS, (label, size), n,
                                   "unread or constant statics GCC removed", counts):
            slop_statics[(k, size)] -= n
    slop_statics += collections.Counter()
    return folded


def unused_entries():
    """Entries of the named lists that no object used, of the objects compared."""
    for name, table in (("DROPPED_REFS", DROPPED_REFS),
                        ("FOLDED_GLOBAL", FOLDED_GLOBAL), ("MOVED_STATICS", MOVED_STATICS),
                        ("REMOVED_STATICS", REMOVED_STATICS)):
        for key in sorted(table):
            if key[0] in COMPARED and not USED[(id(table), key)]:
                fail("%s expects %r, which no longer applies" % (name, key))


def source_of(label):
    """The C source of the object LABEL names; a UBSan object's is the plain one's."""
    return (label[6:] if label.startswith("ubsan/") else label)[:-2] + ".c"


def compare_with_gcc(label, gcc, slop, slop_asm, counts):
    COMPARED.add(label)
    a, b = summary(gcc), summary(slop)
    slop_statics = block_statics(slop_asm)
    folded = o2_effects(label, a, b, slop, slop_statics, counts)
    if a["def"] != b["def"]:
        ka, kb = set(a["def"]), set(b["def"])
        fail("%s: defined symbols differ: only GCC %s, only slopcc %s, different %s" %
             (label, sorted(ka - kb)[:8], sorted(kb - ka)[:8],
              [(k, a["def"][k], b["def"][k]) for k in sorted(ka & kb)
               if a["def"][k] != b["def"][k]][:8]))
    calls = GCC_CALLS.get(label, set())
    if calls - a["undef"] or calls & b["undef"]:
        fail("%s: GCC_CALLS expects %s undefined in GCC's object only" %
             (label, sorted(calls)))
    elif calls:
        with open(os.path.join(SOURCE_ROOT, source_of(label)), encoding="utf-8") as f:
            text = f.read()
        for n in sorted(calls):
            if re.search(r"\b%s\b" % re.escape(n), text):
                fail("%s: its source names %s itself, so GCC_CALLS must not allow the "
                     "missing call" % (label, n))
        a["undef"] -= calls
        counts["functions only GCC calls"] += len(calls)
    if a["undef"] != b["undef"]:
        fail("%s: undefined symbols differ: only GCC %s, only slopcc %s" %
             (label, sorted(a["undef"] - b["undef"]), sorted(b["undef"] - a["undef"])))
    if a["gobj"] != b["gobj"]:
        fail("%s: sizes of global objects differ: %s" %
             (label, [(k, a["gobj"].get(k), b["gobj"].get(k))
                      for k in sorted(set(a["gobj"]) | set(b["gobj"]))
                      if a["gobj"].get(k) != b["gobj"].get(k)][:8]))
    missing = a["statics"] - slop_statics
    extra = slop_statics - a["statics"]
    if missing or any(k != "rodata" for k, _size in extra):
        fail("%s: block-scope statics (section kind, size) only in GCC's object %s, only "
             "in slopcc's %s" % (label, sorted(missing.elements())[:8],
                                 sorted(extra.elements())[:8]))
    else:
        for (_k, size), n in sorted(extra.items()):
            if FOLDED.get((label, size), 0) != n:
                fail("%s: slopcc's read-only block-scope static of %d bytes (%d of them) is "
                     "not in the list of constant statics GCC folds away (FOLDED)" %
                     (label, size, n))
        for (rel, size), n in FOLDED.items():
            if rel == label and extra.get(("rodata", size), 0) != n:
                fail("%s: FOLDED expects %d read-only block-scope statics of %d bytes "
                     "only in slopcc's object, found %d" %
                     (label, n, size, extra.get(("rodata", size), 0)))
    counts["block-scope statics matched"] += sum((a["statics"] & slop_statics).values())
    counts["constant statics GCC folded away"] += sum(extra.values())
    ca, cb = (named_contents(gcc, "GCC"),
              named_contents(slop, "slopcc", asm_literals(slop_asm)))
    # A static FOLDED_GLOBAL took out is in slopcc's object only: nothing to compare.
    for n in sorted(folded):
        if n in cb and n not in ca:
            del cb[n]
            counts["file-scope statics only in slopcc's object"] += 1
    differ = [n for n in sorted(set(ca) | set(cb)) if ca.get(n) != cb.get(n)]
    if differ:
        fail("%s: initial contents of named objects differ (or the object is on one side "
             "only): %s" % (label, differ[:8]))
    counts["named objects with the same initial contents"] += len(set(ca) | set(cb)) - \
        len(differ)
    gl = {}
    for n, size in a["lobj"].items():
        if re.match(r"^CSWTCH\.\d+$", n):
            counts["GCC switch tables"] += 1
        elif not re.match(r"^[A-Za-z_]\w*\.\d+$", n):
            gl[n] = size
    if gl != b["lobj"]:
        fail("%s: local objects differ (name: section kind, size): %s" %
             (label, [(k, gl.get(k), b["lobj"].get(k)) for k in sorted(set(gl) | set(b["lobj"]))
                      if gl.get(k) != b["lobj"].get(k)][:8]))
    for n in a["lfunc"]:
        if "." in n:
            counts["GCC clones of local functions"] += 1
        elif n not in b["lfunc"]:
            fail("%s: GCC's local function %s is not in slopcc's object" % (label, n))
    only_slop = sorted(n for n in b["lfunc"] if n not in a["lfunc"])
    if only_slop:
        with open(slop_asm, encoding="utf-8", errors="replace") as f:
            text = f.read()
        for n in only_slop:
            if referenced(text, n):
                counts["local functions GCC inlined"] += 1
            else:
                counts["unused static functions slopcc emits"] += 1
    counts["objects"] += 1
    counts["global symbols defined"] += len(b["def"])
    counts["undefined symbols"] += len(b["undef"])
    counts["global objects"] += len(b["gobj"])


def check_traps(rel, gcc_obj, slop_asm, counts):
    p = subprocess.run([OBJDUMP, "-d", gcc_obj], stdout=subprocess.PIPE,
                       stderr=subprocess.PIPE)
    if p.returncode != 0:
        fail("%s: objdump cannot disassemble GCC's object: %s" %
             (rel, p.stderr.decode("utf-8", "replace").strip()[:200]))
        return
    if re.search(rb"\bud2\b", p.stdout) is None:
        counts["UBSan objects GCC does not instrument"] += 1
        return
    with open(slop_asm, encoding="utf-8", errors="replace") as f:
        # in slopcc's own layout, or as a .S file writes it
        if re.search(r"^\s*ud2\s*$", f.read(), re.M) is None:
            fail("%s: GCC's UBSan object has trap instructions, slopcc's has none "
                 "(compiled without UBSAN_FLAGS?)" % rel)
            return
    counts["UBSan objects with traps in both builds"] += 1


def check_assembler(rel, slop_obj, counts):
    asm = slop_obj[:-2] + ".s"
    out = os.path.join(WORK, rel[:-2].replace("/", "_") + ".gas.o")
    p = subprocess.run([AS, "--64", "-o", out, asm], stdout=subprocess.PIPE,
                       stderr=subprocess.PIPE)
    if p.returncode != 0:
        fail("%s: GNU as refuses %s: %s" % (rel, asm, p.stderr.decode("utf-8", "replace")[:300]))
        return
    d = as_elf.compare_files(out, slop_obj)
    if d:
        fail("%s: slopas's object differs from GNU as's: %s" % (rel, "; ".join(d[:4])))
    else:
        counts["objects equal to GNU as's"] += 1
    with open(asm, encoding="utf-8", errors="replace") as f:
        text = f.read()
    for name, rx in FORMS_14F:
        n = len(re.findall(rx, text, re.M))
        if n:
            counts["14f form " + name] += n


def open_points(o, stats):
    for sec in o.sections:
        stats["max alignment"] = max(stats["max alignment"], sec.align)
        if sec.type not in (as_elf.SHT_SYMTAB, as_elf.SHT_STRTAB, as_elf.SHT_RELA) and sec.name:
            stats["sections"].add("%s(%s)" % (re.sub(r"\.str1\.\d+$", ".str1.N", sec.name),
                                              as_elf._flags(sec.flags)))
    for rels in o.relocs.values():
        for r in rels:
            stats["relocs"][as_elf.RELOC_NAMES.get(r[1], str(r[1]))] += 1


def read(path, what):
    """The bytes of a file the comparison needs, or None after a FAIL line."""
    try:
        with open(path, "rb") as f:
            return f.read()
    except OSError as e:
        fail("no %s %s (%s)" % (what, path, e.strerror))
        return None


def index_groups(index):
    """[(member, set of symbols)] in the index's order of members."""
    out = []
    for sym, member in index:
        if not out or out[-1][0] != member:
            out.append((member, set()))
        out[-1][1].add(sym)
    return out


def compare_archives(counts):
    for lib in sorted(os.listdir(os.path.join(SLOPB, "lib"))):
        g = read(os.path.join(BUILD, "lib", lib), "GCC-built archive")
        sl = read(os.path.join(SLOPB, "lib", lib), "slopcc-built archive")
        if g is None or sl is None:
            continue
        try:
            gm, gi = elfread.read_archive(g, lib)
            sm, si = elfread.read_archive(sl, lib)
        except ValueError as e:
            fail("%s: %s" % (lib, e))
            continue
        if [m[0] for m in gm] != [m[0] for m in sm]:
            fail("%s: members differ: GCC %s, slopcc %s" % (lib, [m[0] for m in gm],
                                                             [m[0] for m in sm]))
        if index_groups(gi) != index_groups(si):
            fail("%s: symbol indexes differ: only GCC %s, only slopcc %s" %
                 (lib, sorted(set(gi) - set(si))[:8], sorted(set(si) - set(gi))[:8]))
        counts["archive members"] += len(sm)
        counts["archive index entries"] += len(si)


def compare_programs(counts):
    progs = sorted(n for n in os.listdir(os.path.join(SLOPB, "bin")) if not n.endswith(".map"))
    for prog in progs:
        maps, syms, loads = [], [], []
        for d, who, top in ((os.path.join(BUILD, "bin"), "GCC-built", BUILD),
                            (os.path.join(SLOPB, "bin"), "slopcc-built", SLOPB)):
            m = read(os.path.join(d, prog + ".map"), who + " link map")
            e = read(os.path.join(d, prog), who + " program")
            if m is None or e is None:
                return
            try:
                pulled = linkmap.LinkMap(m.decode("utf-8", "replace")).pulled
                o = as_elf.Obj(e)
            except (ValueError, as_elf.ElfError) as err:
                fail("%s: cannot read the %s program or its map: %s" % (prog, who, err))
                return
            maps.append(sorted(re.sub(r"^.*/", "", p[0]) for p in pulled))
            loads.append(sorted(os.path.relpath(f, top) for f in
                                re.findall(r"^LOAD (\S+\.o)$",
                                           m.decode("utf-8", "replace"), re.M)))
            syms.append({(s["name"], s["type"]) for s in o.symbols[1:]
                         if s["bind"] != 0 and s["shndx"] != 0 and s["name"] not in GNU_LD_OWN})
        if maps[0] != maps[1]:
            fail("%s: linked archive members differ: only GNU ld %s, only slopld %s" %
                 (prog, sorted(set(maps[0]) - set(maps[1])), sorted(set(maps[1]) - set(maps[0]))))
        if loads[0] != loads[1]:
            fail("%s: linked objects differ: only GNU ld %s, only slopld %s" %
                 (prog, sorted(set(loads[0]) - set(loads[1])),
                  sorted(set(loads[1]) - set(loads[0]))))
        if syms[0] != syms[1]:
            fail("%s: global symbols differ: only GCC build %s, only slopcc build %s" %
                 (prog, sorted(syms[0] - syms[1])[:8], sorted(syms[1] - syms[0])[:8]))
        counts["programs"] += 1
        counts["members linked"] += len(maps[1])
        counts["objects linked"] += len(loads[1])
        counts["global symbols in programs"] += len(syms[1])


def main():
    os.makedirs(WORK, exist_ok=True)
    objs = []
    for top, _dirs, files in os.walk(os.path.join(SLOPB, "obj")):
        objs += [os.path.join(top, f) for f in files if f.endswith(".o")]
    if not objs:
        print("slopcc-libc-compare: FAIL: no objects under %s (run make slopcc-libc)" % SLOPB)
        return 1
    counts = collections.Counter()
    stats = {"max alignment": 0, "sections": set(), "relocs": collections.Counter()}
    for slop_obj in sorted(objs):
        rel = os.path.relpath(slop_obj, os.path.join(SLOPB, "obj"))
        gcc_obj = os.path.join(BUILD, "obj", rel)
        if rel.startswith("ubsan/"):
            counts["objects compared with GCC's UBSan object"] += 1
        check_assembler(rel, slop_obj, counts)
        try:
            o = load(slop_obj)
        except as_elf.ElfError as e:
            fail("%s: %s" % (rel, e))
            continue
        open_points(o, stats)
        g = read(gcc_obj, "GCC-built object")
        if g is None:
            continue
        try:
            gcc = as_elf.Obj(g)
        except as_elf.ElfError as e:
            fail("%s: %s" % (gcc_obj, e))
            continue
        compare_with_gcc(rel, gcc, o, slop_obj[:-2] + ".s", counts)
        if rel.startswith("ubsan/"):
            check_traps(rel, gcc_obj, slop_obj[:-2] + ".s", counts)
    compare_archives(counts)
    compare_programs(counts)
    unused_entries()

    print("slopcc-libc-compare: %d objects: %d equal to GNU as's from the same assembly "
          "(as_elf.py: sections, contents, symbols, relocations); against GCC's objects "
          "the same %d global symbols defined, %d undefined, %d global objects of the same "
          "sizes, %d named objects of the same initial contents (%d more only in slopcc's "
          "object, by FOLDED_GLOBAL), %d block-scope statics of the same sizes" %
          (len(objs), counts["objects equal to GNU as's"],
           counts["global symbols defined"], counts["undefined symbols"],
           counts["global objects"], counts["named objects with the same initial contents"],
           counts["file-scope statics only in slopcc's object"],
           counts["block-scope statics matched"]))
    print("slopcc-libc-compare: expected differences: %d constant statics GCC folded "
          "away (FOLDED), %d functions only GCC calls (GCC_CALLS), %d GCC switch tables, %d GCC clones of local functions, %d local "
          "functions GCC inlined (called in slopcc's code), %d unused static functions "
          "slopcc emits (from headers, never referenced in the file)" %
          (counts["constant statics GCC folded away"], counts["functions only GCC calls"],
           counts["GCC switch tables"],
           counts["GCC clones of local functions"], counts["local functions GCC inlined"],
           counts["unused static functions slopcc emits"]))
    print("slopcc-libc-compare: %d archives: the same %d members in the same order, %d "
          "index entries listing the members in the same order with the same symbols "
          "each; %d programs: the same %d objects and %d archive members linked and %d "
          "global symbols" %
          (len(os.listdir(os.path.join(SLOPB, "lib"))), counts["archive members"], counts["archive index entries"],
           counts["programs"], counts["objects linked"], counts["members linked"],
           counts["global symbols in programs"]))
    print("slopcc-libc-compare: UBSan objects (14k): %d with trap instructions in both "
          "builds, %d that GCC does not instrument" %
          (counts["UBSan objects with traps in both builds"],
           counts["UBSan objects GCC does not instrument"]))
    effects = sorted((k, v) for k, v in counts.items()
                     if k.startswith(("references only from",
                                      "never-written statics", "unread or constant",
                                      "file-scope statics GCC", "objects compared with")))
    print("slopcc-libc-compare: GCC -O2 effects of the components (14j, named lists): %s" %
          ("; ".join("%s %d" % kv for kv in effects) or "none"))
    print("slopcc-libc-compare: open points of D-141/D-142 in these objects: relocations "
          "%s; largest alignment %d; sections %s" %
          (", ".join("%s %d" % kv for kv in sorted(stats["relocs"].items())),
           stats["max alignment"], " ".join(sorted(stats["sections"]))))
    print("slopcc-libc-compare: 14f's forms new to the assembler, in this assembly: %s" %
          (", ".join("%s %d" % (k[9:], v) for k, v in sorted(counts.items())
                     if k.startswith("14f form ")) or "none"))
    if stats["relocs"].get("R_X86_64_8") or stats["relocs"].get("R_X86_64_16"):
        fail("an object has R_X86_64_8 or R_X86_64_16 relocations, which slopld refuses")
    if stats["max alignment"] > 65536:
        fail("an object has an alignment above 65,536, which slopld refuses")
    if failures:
        print("slopcc-libc-compare: FAIL (%d problems)" % len(failures))
        return 1
    print("slopcc-libc-compare: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
