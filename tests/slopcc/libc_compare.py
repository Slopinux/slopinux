#!/usr/bin/env python3
"""The slopcc build of sloplibc and libc-test against the GCC build (make
slopcc-libc-compare; Stage 8 #14i, D-145, docs/slopcc/README.md §15).

Run after `make slopcc-libc` (the objects under BUILD/slop) and the GCC build of the same
files (BUILD/obj, BUILD/lib, BUILD/bin). For every object of the slopcc build:

  1. the assembler: its assembly (X.s, written by slopcc) assembled again by GNU as must
     give the same object as slopas gave (tests/slopcc/as_elf.py's comparison);
  2. the GCC-compiled object of the same source with the same options must have
       - the same global and weak symbols defined, each with the same binding, type
         (function, object, untyped) and kind of section (text, data, bss, rodata,
         common),
       - the same undefined symbols,
       - the same sizes of the global objects,
       - the same local objects with the same sizes, except GCC's names for
         block-scope statics (NAME.N) and GCC's switch tables (CSWTCH.N, an
         optimisation slopcc does not make, counted);
       - for the block-scope statics, which slopcc names `.LsN` (local labels, not in
         the symbol table; D-140): each of GCC's NAME.N objects has one in slopcc's
         assembly (X.s) of the same size in the same kind of section (data, bss,
         rodata); slopcc may have more only in read-only data (GCC folds a constant
         static it never needs in memory, such as a `static const char *const`), and
         those are counted. The totals of .data and .bss are not compared: the padding
         differs (both meet the ABI's 16-byte alignment of arrays of 16 bytes or more;
         GCC -O2 aligns larger arrays to 32);
       - every local function GCC keeps under its own name is one slopcc has too (GCC
         inlines some and drops them; its clones NAME.isra.N, NAME.part.N and the like
         are counted).
     Not compared, with the reason: function sizes (slopcc writes no `.size` for
     functions; the owners' decision keeps them as they are), code and read-only data
     (no optimisation yet, 14l; GCC merges strings and constants), the STT_FILE symbol
     (slopcc writes no `.file`).
  3. each archive must have the same members in the same order as GCC's, and the same
     symbol index (symbol and member);
  4. each libc-test program must have linked the same archive members (the link maps)
     and define the same global symbols (name and type; GNU ld's own __bss_start,
     _edata and _end apart).

Since 14j (D-147, README §17) the build holds every other C component and the C test
programs, and all of it is compared: every archive under BUILD/slop/lib and every
program under BUILD/slop/bin (but the two test programs the GCC build makes only with
UBSan traps, whose objects are compared with the UBSan objects). GCC -O2 effects the
other components show are counted by name, not failed: GCC's own calls to memset and
memcpy; an undefined symbol slopcc's object has only because a local function GCC does
not keep refers to it (an unused static inline function of a header; checked through
the relocations); a file-scope static GCC folded or removed; a never-written static
GCC put in read-only data, and one it removed.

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
SLOPB = os.path.join(BUILD, "slop")
AS = os.environ.get("AS", "as")
WORK = os.path.join(BUILD, "test", "slopcc", "libc-compare")
# The C test programs the GCC build builds only with UBSan traps (14j, D-147 choice 3):
# their objects are compared with the GCC build's UBSan objects of the same sources,
# their programs not at all (the GCC program links the UBSan library).
UBSAN_ONLY = ["slopnet-parser-test", "resolv-test"]
GNU_LD_OWN = {"__bss_start", "_edata", "_end"}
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
    for k in ("text", "data", "bss", "rodata"):
        if secname == "." + k or secname.startswith("." + k + "."):
            return k
    return secname


def summary(o):
    s = {"def": {}, "undef": set(), "gobj": {}, "lobj": {}, "lfunc": set(),
         "statics": collections.Counter()}
    for sym in o.symbols[1:]:
        if sym["type"] in (3, 4):  # section, file
            continue
        sec = o.secname(sym["shndx"])
        if sym["bind"] != 0:
            if sec == "UNDEF":
                s["undef"].add(sym["name"])
                continue
            s["def"][sym["name"]] = (sym["bind"], sym["type"], kind(sec))
            if sym["type"] == 1:
                s["gobj"][sym["name"]] = sym["size"]
        elif sym["type"] == 1:
            s["lobj"][sym["name"]] = sym["size"]
            if re.match(r"^[A-Za-z_]\w*\.\d+$", sym["name"]) and \
                    not sym["name"].startswith("CSWTCH."):
                s["statics"][(kind(sec), sym["size"])] += 1
        elif sym["type"] == 2:
            s["lfunc"].add(sym["name"])
    return s


def block_statics(asm):
    """(section kind, size) of each block-scope static (.LsN label) of slopcc's assembly.

    slopcc writes static data with .byte, .zero and .quad only (README §10, "What slopcc
    emits"); an object ends at the next label, alignment, symbol directive or section."""
    out = collections.Counter()
    sec, cur, size = None, False, 0

    def end():
        nonlocal cur, size
        if cur and sec in ("data", "bss", "rodata"):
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


def compare_with_gcc(label, gcc, slop, slop_asm, counts):
    a, b = summary(gcc), summary(slop)
    dropped = {n for n in b["lfunc"] if n not in a["lfunc"]}
    # The GCC build's own calls (slopcc never calls memset or memcpy by itself, D-140
    # choice 3), and slopcc's references from local functions GCC does not keep
    # (unused static inline functions of a header, functions inlined away, which take
    # dead code with them): both counted, by name, not failed (14j, D-147).
    for n in sorted(a["undef"] - b["undef"]):
        if n in ("memset", "memcpy", "memmove"):
            a["undef"].discard(n)
            counts["GCC's own calls to " + n] += 1
    for n in sorted(b["undef"] - a["undef"]):
        users = text_users(slop, n)
        if users and users <= dropped:
            b["undef"].discard(n)
            counts["references only from functions GCC dropped: " + n] += 1
    if a["def"] != b["def"]:
        ka, kb = set(a["def"]), set(b["def"])
        fail("%s: defined symbols differ: only GCC %s, only slopcc %s, different %s" %
             (label, sorted(ka - kb)[:8], sorted(kb - ka)[:8],
              [(k, a["def"][k], b["def"][k]) for k in sorted(ka & kb)
               if a["def"][k] != b["def"][k]][:8]))
    if a["undef"] != b["undef"]:
        fail("%s: undefined symbols differ: only GCC %s, only slopcc %s" %
             (label, sorted(a["undef"] - b["undef"]), sorted(b["undef"] - a["undef"])))
    if a["gobj"] != b["gobj"]:
        fail("%s: sizes of global objects differ: %s" %
             (label, [(k, a["gobj"].get(k), b["gobj"].get(k))
                      for k in sorted(set(a["gobj"]) | set(b["gobj"]))
                      if a["gobj"].get(k) != b["gobj"].get(k)][:8]))
    slop_statics = block_statics(slop_asm)
    missing = a["statics"] - slop_statics
    extra = slop_statics - a["statics"]
    # GCC -O2 places a static that is never written in read-only data, and removes one
    # it can fold or that is never read (14j, D-147): a GCC rodata static matched by a
    # slopcc data static of the same size, and slopcc's extra data statics, counted.
    for (k, size), n in list(missing.items()):
        if k == "rodata" and extra[("data", size)]:
            m = min(n, extra[("data", size)])
            missing[(k, size)] -= m
            extra[("data", size)] -= m
            counts["never-written statics GCC moved to read-only data"] += m
    missing += collections.Counter()
    extra += collections.Counter()
    for (k, _size), n in list(extra.items()):
        if k == "data":
            counts["unread or constant statics GCC removed"] += n
            del extra[(k, _size)]
    if missing or any(k != "rodata" for k, _size in extra):
        fail("%s: block-scope statics (section kind, size) only in GCC's object %s, only "
             "in slopcc's %s" % (label, sorted(missing.elements())[:8],
                                 sorted(extra.elements())[:8]))
    counts["block-scope statics matched"] += sum((a["statics"] & slop_statics).values())
    counts["constant statics GCC folded away"] += sum(extra.values())
    gl = {}
    for n, size in a["lobj"].items():
        if re.match(r"^CSWTCH\.\d+$", n):
            counts["GCC switch tables"] += 1
        elif not re.match(r"^[A-Za-z_]\w*\.\d+$", n):
            gl[n] = size
    for n in sorted(set(b["lobj"]) - set(gl)):
        # A file-scope static GCC folded into its uses or removed as never read
        # (`static const char *program = "login";`); slopcc keeps every object (14j).
        counts["file-scope statics GCC folded or removed: " + n] += 1
        del b["lobj"][n]
    if gl != b["lobj"]:
        fail("%s: local objects differ: %s" %
             (label, [(k, gl.get(k), b["lobj"].get(k)) for k in sorted(set(gl) | set(b["lobj"]))
                      if gl.get(k) != b["lobj"].get(k)][:8]))
    for n in a["lfunc"]:
        if "." in n:
            counts["GCC clones of local functions"] += 1
        elif n not in b["lfunc"]:
            fail("%s: GCC's local function %s is not in slopcc's object" % (label, n))
    counts["local functions GCC inlined away"] += len(
        {n for n in b["lfunc"] if n not in a["lfunc"]})
    counts["objects"] += 1
    counts["global symbols defined"] += len(b["def"])
    counts["undefined symbols"] += len(b["undef"])
    counts["global objects"] += len(b["gobj"])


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
        check_assembler(rel, slop_obj, counts)
        o = load(slop_obj)
        open_points(o, stats)
        if not os.path.exists(gcc_obj) and \
                rel in ("tests/slopnet/parser-test.o", "tests/sloplibc/resolv-test.o"):
            gcc_obj = os.path.join(BUILD, "obj", "ubsan", rel)
            counts["objects compared with GCC's UBSan object"] += 1
        if not os.path.exists(gcc_obj):
            fail("%s: no GCC-built object %s" % (rel, gcc_obj))
            continue
        compare_with_gcc(rel, load(gcc_obj), o, slop_obj[:-2] + ".s", counts)

    libs = sorted(os.listdir(os.path.join(SLOPB, "lib")))
    progs = sorted(n for n in os.listdir(os.path.join(SLOPB, "bin"))
                   if not n.endswith(".map") and n not in UBSAN_ONLY)
    for lib in libs:
        with open(os.path.join(BUILD, "lib", lib), "rb") as f:
            gm, gi = elfread.read_archive(f.read(), lib)
        with open(os.path.join(SLOPB, "lib", lib), "rb") as f:
            sm, si = elfread.read_archive(f.read(), lib)
        if [m[0] for m in gm] != [m[0] for m in sm]:
            fail("%s: members differ: GCC %s, slopcc %s" % (lib, [m[0] for m in gm],
                                                             [m[0] for m in sm]))
        if sorted(gi) != sorted(si):
            fail("%s: symbol indexes differ: only GCC %s, only slopcc %s" %
                 (lib, sorted(set(gi) - set(si))[:8], sorted(set(si) - set(gi))[:8]))
        counts["archive members"] += len(sm)
        counts["archive index entries"] += len(si)

    for prog in progs:
        maps = []
        for d in (os.path.join(BUILD, "bin"), os.path.join(SLOPB, "bin")):
            with open(os.path.join(d, prog + ".map"), encoding="utf-8", errors="replace") as f:
                m = linkmap.LinkMap(f.read())
            maps.append(sorted(re.sub(r"^.*/", "", p[0]) for p in m.pulled))
        if maps[0] != maps[1]:
            fail("%s: linked archive members differ: only GNU ld %s, only slopld %s" %
                 (prog, sorted(set(maps[0]) - set(maps[1])), sorted(set(maps[1]) - set(maps[0]))))
        syms = []
        for d in (os.path.join(BUILD, "bin"), os.path.join(SLOPB, "bin")):
            o = load(os.path.join(d, prog))
            syms.append({(s["name"], s["type"]) for s in o.symbols[1:]
                         if s["bind"] != 0 and s["shndx"] != 0 and s["name"] not in GNU_LD_OWN})
        if syms[0] != syms[1]:
            fail("%s: global symbols differ: only GCC build %s, only slopcc build %s" %
                 (prog, sorted(syms[0] - syms[1])[:8], sorted(syms[1] - syms[0])[:8]))
        counts["programs"] += 1
        counts["members linked"] += len(maps[1])
        counts["global symbols in programs"] += len(syms[1])

    print("slopcc-libc-compare: %d objects: %d equal to GNU as's from the same assembly; "
          "against GCC's objects the same %d global symbols defined, %d undefined, %d "
          "global objects of the same sizes, %d block-scope statics of the same sizes" %
          (counts["objects"], counts["objects equal to GNU as's"],
           counts["global symbols defined"], counts["undefined symbols"],
           counts["global objects"], counts["block-scope statics matched"]))
    print("slopcc-libc-compare: expected differences: %d constant statics GCC folded "
          "away, %d GCC switch tables, %d GCC clones of local functions, %d local "
          "functions GCC inlined away" %
          (counts["constant statics GCC folded away"], counts["GCC switch tables"],
           counts["GCC clones of local functions"],
           counts["local functions GCC inlined away"]))
    print("slopcc-libc-compare: %d archives: the same %d members and %d index entries as "
          "GCC's; %d programs: the same %d archive members linked and %d global symbols" %
          (len(libs), counts["archive members"], counts["archive index entries"],
           counts["programs"], counts["members linked"], counts["global symbols in programs"]))
    print("slopcc-libc-compare: open points of D-141/D-142 in these objects: relocations "
          "%s; largest alignment %d; sections %s" %
          (", ".join("%s %d" % kv for kv in sorted(stats["relocs"].items())),
           stats["max alignment"], " ".join(sorted(stats["sections"]))))
    explained = sorted((k, v) for k, v in counts.items()
                       if k.startswith(("GCC's own calls", "references only from",
                                        "never-written statics", "unread or constant",
                                        "file-scope statics GCC", "objects compared with")))
    print("slopcc-libc-compare: GCC -O2 effects (14j): %s" %
          ("; ".join("%s %d" % kv for kv in explained) or "none"))
    print("slopcc-libc-compare: programs not compared (built by GCC only with UBSan "
          "traps): %s" % " ".join(UBSAN_ONLY))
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
