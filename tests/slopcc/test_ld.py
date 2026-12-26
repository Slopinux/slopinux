#!/usr/bin/env python3
"""slopld-test: hand-written slopld cases with exact expected results (14h, D-141).

1. Every case of tests/slopcc/ld/*.cases. A case gives source files (`NAME.s`, made
   into `NAME.o` by `as`; `NAME.c.in`, compiled by $(CC) with the project's flags into
   `NAME.o`), archives (`=== lib.a: sloparc a.o b.o` or `: ar FLAGS a.o ...` for GNU ar),
   one slopld command line, and after `>>>` the exact expected result:
     - a failed link: "status N" and the diagnostics, exactly;
     - a link that succeeds: "status 0", the exit status when the case says `--- run`,
       the entry point, every program header, every section header, with `--- symbols`
       every symbol, with `--- show LABEL SIZE` the little-endian value at LABEL, with
       `--- map` the whole link map.
   Every case runs on slopld and on its UBSan trap build slopld-ubsan, which must give
   the same bytes, the same map and the same diagnostics. A successful link is also
   checked without the expected text: the ELF audit passes on the output (the runner
   adds -Map=OUTPUT.map when the case has no -Map), every relocation of every input
   section holds the psABI value computed from the output's symbols (the model of
   slopld-diff), every segment is page-aligned and none is writable and executable,
   readelf reads the output without a warning, and a second link gives the same bytes. With `--- run` the output runs (a program
   that only computes and exits), and so does the same link made by GNU ld, with the
   same exit status and output; the two layouts differ, so a case's result must not
   depend on an address. Without running, the GNU link must also have linked the same
   archive members and defined the same global symbols (name, type, binding, size,
   whether undefined, absolute or in a section). Where the GNU-linked program cannot run (Rosetta refuses GNU ld's
   writable segment when it holds only .bss), its run is a counted SKIP naming the case,
   and only CI compares it. A failed link must leave no output and no map.
2. Generated cases: malformed objects and archives made by tests/slopcc/elfwrite.py,
   one per structural diagnostic of slopld's readers (exact diagnostics), every
   command-line error, input and output file errors, and the limits.
3. The map reader linkmap.py on a GNU ld map with members linked for -u SYMBOL.
"""

import os
import re
import shlex
import shutil
import stat
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
import elfread  # noqa: E402
import elfwrite as ew  # noqa: E402
import ld_diff  # noqa: E402
import limits  # noqa: E402
import linkmap  # noqa: E402

BUILD = os.path.abspath(os.environ.get("BUILD", os.path.join(ROOT, "build")))
# The slopcc, slopas, slopld and sloparc under test: build/bin's, or stage 2's with
# SLOPCC_TOOLS (14m, make slopcc-stage2-suites); their UBSan builds stay build/bin's.
TOOLS_DIR = os.environ.get("SLOPCC_TOOLS") or os.path.join(BUILD, "bin")
CC = os.environ.get("CC", "gcc")
PYTHON = sys.executable
SLOPLD = os.path.join(TOOLS_DIR, "slopld")
SLOPLD_UBSAN = os.path.join(BUILD, "bin", "slopld-ubsan")
RESCAN_TIMEOUT = limits.limit("slopld-test rescan")
SLOPARC = os.path.join(TOOLS_DIR, "sloparc")
CASES = os.path.join(HERE, "ld")
WORK = os.path.join(BUILD, "test", "slopld", "cases")
# Scratch for files whose modes matter, or that are large: not on a bind mount.
SCRATCH = os.path.join(os.environ.get("TMPDIR", "/tmp"), "slopld-test-%d" % os.getpid())
CFLAGS = ["-std=c17", "-O2", "-ffreestanding", "-fno-builtin", "-nostdinc",
          "-I" + os.path.join(ROOT, "sloplibc/include"),
          "-I" + os.path.join(ROOT, "sloplibc/arch/x86_64"),
          "-fno-stack-protector", "-fno-pie", "-fno-asynchronous-unwind-tables",
          "-U_FORTIFY_SOURCE", "-Wall", "-Wextra", "-Werror"]
# Build artifacts a case may name on its command line.
SUBST = {"$LIBC_START": os.environ.get("SLOPLIBC_START", os.path.join(
             BUILD, "obj/sloplibc/arch/x86_64/start.o")),
         "$LIBC": os.environ.get("SLOPLIBC_LIB", os.path.join(BUILD, "lib/libsloplibc.a"))}
USAGE = "usage: slopld [-static] [--wrap=SYMBOL]... [-Map=FILE] -o OUTPUT INPUT...\n"

# SLOPLD_TEST_CASES="a b": run only these cases from the .cases files (and the
# generated cases); for working on a case, never in `make check`.
ONLY = os.environ.get("SLOPLD_TEST_CASES", "").split()

checks = 0
failures = []
skipped = []


def fail(name, msg):
    failures.append("%s: %s" % (name, msg))
    print("slopld-test: %s: FAIL: %s" % (name, msg.rstrip()[:20000]))


def skip(name, reason):
    """A check that cannot be made here: named and counted, never a silent pass."""
    skipped.append(name)
    print("slopld-test: %s: SKIP: %s" % (name, reason))


def run(cmd, cwd, timeout=120, **kw):
    return subprocess.run(cmd, cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                          timeout=timeout, **kw)


# ---------------------------------------------------------------------------- cases

class Case:
    def __init__(self, name, origin):
        self.name, self.origin = name, origin
        self.files = []        # (name, text) of sources
        self.archives = []     # (name, tool words, members)
        self.command = None
        self.shows = []
        self.run = self.symbols = self.map = self.brief = False
        self.expected = ""


def parse_cases(path):
    cases, case, cur, mode = [], None, None, None
    with open(path, encoding="utf-8") as f:
        lines = f.read().split("\n")
    if lines and lines[-1] == "":
        lines.pop()
    for line in lines:
        if line.startswith("### "):
            case = Case(line[4:].strip(), path)
            cases.append(case)
            mode = None
            continue
        if case is None:
            if line.strip() and not line.startswith("#"):
                raise SystemExit("%s: text before the first case: %r" % (path, line))
            continue
        if mode == "expect":
            case.expected += line + "\n"
            continue
        if line.startswith("=== "):
            spec = line[4:]
            if ":" in spec:
                name, rest = spec.split(":", 1)
                words = rest.split()
                if words[0] == "sloparc":
                    case.archives.append((name.strip(), ["sloparc"], words[1:]))
                elif words[0] == "ar":
                    case.archives.append((name.strip(), ["ar", words[1]], words[2:]))
                else:
                    raise SystemExit("%s: %s: unknown archive tool" % (path, case.name))
                mode = None
            else:
                cur = [spec.strip(), ""]
                case.files.append(cur)
                mode = "file"
            continue
        if line.startswith("--- "):
            mode = None
            words = line[4:].split()
            if words[0] == "slopld":
                case.command = shlex.split(line[4:])[1:]
            elif words[0] == "show":
                case.shows.append((words[1], int(words[2])))
            elif words[0] in ("run", "symbols", "map", "brief"):
                setattr(case, words[0], True)
            else:
                raise SystemExit("%s: %s: unknown directive %s" % (path, case.name, words[0]))
            continue
        if line == ">>>":
            mode = "expect"
            continue
        if mode == "file":
            cur[1] += line + "\n"
        elif line.strip() and not line.startswith("#"):
            raise SystemExit("%s: %s: stray line %r" % (path, case.name, line))
    for c in cases:
        c.expected = c.expected.rstrip("\n") + "\n"
        if c.command is None or not c.expected.strip():
            raise SystemExit("%s: %s: no command or no expected result" % (path, c.name))
    return cases


def prepare(case, d):
    """Writes and builds the case's inputs in directory d; returns an error or None."""
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(d)
    for name, text in case.files:
        with open(os.path.join(d, name), "w", encoding="utf-8") as f:
            f.write(text)
        if name.endswith(".s"):
            p = run(["as", "--64", "-o", name[:-2] + ".o", name], d)
        elif name.endswith(".c.in"):
            p = run([CC] + CFLAGS + ["-c", "-x", "c", "-o", name[:-5] + ".o", name], d)
        else:
            continue
        if p.returncode != 0:
            return "cannot build %s:\n%s" % (name, p.stderr.decode("utf-8", "replace"))
    for name, tool, members in case.archives:
        if tool[0] == "sloparc":
            cmd = [SLOPARC, "rcs", name] + members
        else:
            cmd = ["ar", tool[1], name] + members
        p = run(cmd, d)
        if p.returncode != 0:
            return "cannot build %s:\n%s" % (name, p.stderr.decode("utf-8", "replace"))
    return None


FLAG_NAMES = ((elfread.SHF_ALLOC, "A"), (elfread.SHF_WRITE, "W"),
              (elfread.SHF_EXECINSTR, "X"), (elfread.SHF_MERGE, "M"),
              (elfread.SHF_STRINGS, "S"), (elfread.SHF_TLS, "T"))
SHT_NAMES = {1: "PROGBITS", 2: "SYMTAB", 3: "STRTAB", 8: "NOBITS"}
BIND_NAMES = {0: "LOCAL", 1: "GLOBAL", 2: "WEAK"}
TYPE_NAMES = {0: "NOTYPE", 1: "OBJECT", 2: "FUNC", 3: "SECTION", 4: "FILE", 6: "TLS"}
VIS_NAMES = {0: "", 1: " internal", 2: " hidden", 3: " protected"}


def pflags(f):
    return ("R" if f & 4 else "-") + ("W" if f & 2 else "-") + ("X" if f & 1 else "-")


def describe(b, case, exit_line, mapfile):
    if case.brief:
        return "\n".join(["status 0"] + exit_line) + "\n"
    out = ["entry %#x" % b.entry]
    for p in b.phdrs:
        kind = {elfread.PT_LOAD: "LOAD", elfread.PT_TLS: "TLS",
                elfread.PT_GNU_STACK: "GNU_STACK"}.get(p.type, "type %#x" % p.type)
        out.append("%s %s offset %#x vaddr %#x filesz %#x memsz %#x align %#x"
                   % (kind, pflags(p.flags), p.offset, p.vaddr, p.filesz, p.memsz, p.align))
    for s in b.sections[1:]:
        flags = "".join(c for bit, c in FLAG_NAMES if s.flags & bit) or "-"
        line = "%s %s %s addr %#x offset %#x size %#x align %d" % (
            s.name, SHT_NAMES.get(s.type, s.type), flags, s.addr, s.offset, s.size, s.align)
        if s.type == elfread.SHT_SYMTAB:
            line += " link %d info %d entsize %d" % (s.link, s.info, s.entsize)
        out.append(line)
    if case.symbols:
        for y in b.symbols[1:]:
            if y.shndx == elfread.SHN_ABS:
                where = "ABS"
            elif y.shndx < len(b.sections):
                where = b.sections[y.shndx].name
            else:
                where = "shndx %d" % y.shndx
            out.append("symbol %s %s %s %s %#x size %d%s" % (
                BIND_NAMES.get(y.bind, y.bind), TYPE_NAMES.get(y.type, y.type), y.name or "-",
                where, y.value, y.size, VIS_NAMES[y.vis]))
    for label, size in case.shows:
        y = b.symbol(label)
        if y is None:
            out.append("show %s: no such symbol" % label)
        else:
            out.append("show %s %#x" % (label, int.from_bytes(b.read(b.address(y), size), "little")))
    if case.map:
        with open(mapfile, encoding="utf-8") as f:
            out.append("map:")
            out += f.read().rstrip("\n").split("\n")
    return "\n".join(["status 0"] + exit_line + out) + "\n"


def output_of(args):
    """The output and map paths a slopld command line names."""
    out, mp, i = None, None, 0
    while i < len(args):
        a = args[i]
        if a == "-o":
            out = args[i + 1]
            i += 1
        elif a == "-Map":
            mp = args[i + 1]
            i += 1
        elif a.startswith("-Map="):
            mp = a[5:]
        i += 1
    return out, mp


def run_program(path, d):
    try:
        p = subprocess.run([path], cwd=d, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                           timeout=20, env={"PATH": "/nonexistent"})
    except subprocess.TimeoutExpired:
        return ("timeout", b"", b"")
    return (p.returncode, p.stdout, p.stderr)


def gnu_link(args, d, gnu):
    """The same link made by GNU ld, with its map in `gnu`.map."""
    cmd, i = ["ld", "-static", "-Map=" + gnu + ".map", "-o", gnu], 0
    while i < len(args):
        a = args[i]
        if a in ("-o", "-Map"):
            i += 2
            continue
        if not a.startswith("-Map="):
            cmd.append(a)
        i += 1
    return run(cmd, d)


def compare_with_gnu(b, smap, gnu, d):
    """What a run's outcome rests on, compared from the outputs' bytes without running
    either: the same archive members linked (the maps' "Archive member included" lists)
    and the same global symbols (name, type, binding, size, and whether undefined,
    absolute or defined in a section: GNU ld moves a symbol of an empty section into
    another one; GNU ld's own __bss_start, _edata and _end apart, and the type and size
    of a common symbol replaced by an untyped definition of size 0, D-141 #32). With
    thread-local storage also: the same PT_TLS and symbol offsets, and GNU ld's output
    follows the relocation model too, so the rewritten instructions are its bytes."""
    problems = []
    gmap, lmap = linkmap.parse(gnu + ".map"), linkmap.parse(smap)
    gm, sm = sorted({m for m, _, _ in gmap.pulled}), sorted({m for m, _, _ in lmap.pulled})
    if gm != sm:
        problems.append("GNU ld linked other archive members: GNU %s, slopld's %s" % (gm, sm))
    with open(gnu, "rb") as f:
        gb = elfread.Elf(f.read(), gnu)

    def globals_of(e, is_gnu):
        res = set()
        for y in e.symbols[1:]:
            if y.bind == elfread.STB_LOCAL or (is_gnu and y.name in ld_diff.GNU_DEFINED):
                continue
            where = {0: "undefined", elfread.SHN_ABS: "absolute"}.get(y.shndx, "defined")
            res.add((y.name, y.type, y.bind, y.size, where))
        return res
    gg, sg = globals_of(gb, True), globals_of(b, False)
    # D-141 #32 (the agent's choice): a definition without a type and size that replaces
    # a common symbol keeps them in slopld's output; GNU ld gives the symbol the common's.
    commons = set()
    objects = ld_diff.Objects(os.path.dirname(gnu))
    for where in sorted({w for _, _, _, _, w in lmap.sections}):
        commons |= {y.name for y in objects.get(where).symbols[1:]
                    if y.shndx == elfread.SHN_COMMON}
    for y in [y for y in sg if y[0] in commons and y[1] == elfread.STT_NOTYPE and y[3] == 0]:
        g = [x for x in gg if x[0] == y[0] and x[2] == y[2] and x[4] == y[4]]
        if len(g) == 1 and g[0][1] == elfread.STT_OBJECT:
            gg.discard(g[0])
            sg.discard(y)
    if b.tls() is not None:
        stats = {"exact": 0, "by_content": 0, "unverifiable": 0, "bytes": 0}
        problems += ld_diff.compare_tls(gb, b)
        problems += ["GNU ld: " + x for x in
                     ld_diff.check_model(gb, gmap, ld_diff.Objects(d), [], True, stats)]
    if gg != sg:
        problems.append("GNU ld's output has other global symbols: GNU only %s, slopld only %s"
                        % (sorted(gg - sg), sorted(sg - gg)))
    return problems


def absolute_args(args, d, out):
    """`args` with the inputs named by absolute paths, writing `out` and `out`.map."""
    res, i = [], 0
    while i < len(args):
        a = args[i]
        if a in ("-o", "-Map", "--wrap"):
            res += [a, args[i + 1]] if a == "--wrap" else []
            i += 2
            continue
        if a.startswith("-"):
            if not a.startswith("-Map="):
                res.append(a)
        else:
            res.append(a if a.startswith("/") else os.path.join(d, a))
        i += 1
    return res + ["-o", out, "-Map=" + out + ".map"]


def run_case(case):
    global checks
    name = "%s:%s" % (os.path.basename(case.origin), case.name)
    d = os.path.join(WORK, case.name)
    err = prepare(case, d)
    if err:
        fail(name, err)
        return
    args = [SUBST.get(a, a) for a in case.command]
    out, mp = output_of(args)
    added_map = mp is None and out is not None
    if added_map:
        mp = out + ".map"
        args = args + ["-Map=" + mp]
    results = []
    for tool in (SLOPLD, SLOPLD_UBSAN):
        for f in (out, mp):
            if f and os.path.lexists(os.path.join(d, f)):
                os.unlink(os.path.join(d, f))
        p = run([tool] + args, d)
        files = []
        for f in (out, mp):
            path = os.path.join(d, f) if f else None
            if path and os.path.exists(path):
                with open(path, "rb") as fh:
                    files.append(fh.read())
            else:
                files.append(None)
        results.append((p.returncode, p.stdout, p.stderr, files))
    (status, sout, serr, files), ubsan = results[0], results[1]
    checks += 1
    if ubsan[:3] != results[0][:3] or ubsan[3] != files:
        fail(name, "slopld-ubsan differs from slopld: status %s/%s\n%s\n%s"
             % (status, ubsan[0], serr.decode("utf-8", "replace"),
                ubsan[2].decode("utf-8", "replace")))
        return
    if sout:
        fail(name, "slopld wrote to standard output")
        return
    if status != 0:
        got = "status %d\n" % status + serr.decode("utf-8", "replace")
        if any(f is not None for f in files):
            fail(name, "a failed link left an output or a map")
        elif got != case.expected:
            fail(name, "diagnostics differ:\n--- expected\n%s--- got\n%s" % (case.expected, got))
        return
    if serr:
        fail(name, "a successful link printed:\n" + serr.decode("utf-8", "replace"))
        return
    # The output is the one slopld-ubsan left; it is byte-identical to slopld's.
    binary = os.path.join(d, out)
    try:
        b = elfread.Elf(files[0], out)
    except ValueError as e:
        fail(name, "the output is not a readable ELF file: %s" % e)
        return
    exit_line, problems = [], []
    if case.run:
        r = run_program(binary, d)
        exit_line = ["exit %s" % r[0]] + (["stdout " + repr(r[1])] if r[1] else [])
        g = os.path.join(d, "gnu.out")
        gp = gnu_link(args, d, g)
        if gp.returncode != 0:
            problems.append("GNU ld refused the link: " + gp.stderr.decode("utf-8", "replace"))
        else:
            problems += compare_with_gnu(b, os.path.join(d, mp), g, d)
            rg = run_program(g, d)
            if rg[2].startswith(ld_diff.EMULATOR_REFUSAL):
                skip(name + " (GNU-linked run)",
                     "the GNU-linked program cannot run here (%s); its run is compared only "
                     "where it can run (CI); the members and symbols were compared"
                     % rg[2].strip().decode("utf-8", "replace"))
            elif rg != r:
                problems.append("GNU-linked run differs: %r, slopld's %r" % (rg, r))
    got = describe(b, case, exit_line, os.path.join(d, mp))
    if got != case.expected:
        problems.append("result differs:\n--- expected\n%s--- got\n%s" % (case.expected, got))
    # The ELF audit resolves relative map paths from the repository root: it checks a
    # second link of the same inputs named by absolute paths, which must give the same
    # bytes.
    again = absolute_args(args, d, out + ".again")
    p = run([SLOPLD] + again, d)
    with open(os.path.join(d, out + ".again"), "rb") as fh:
        if p.returncode != 0 or fh.read() != files[0]:
            problems.append("a second link (inputs by absolute path) gives different bytes")
    a = ld_diff.audit(os.path.join(d, out + ".again"), os.path.join(d, out + ".again.map"))
    if a:
        problems.append(a)
    # readelf reads every header and symbol without a warning.
    r = subprocess.run(["readelf", "-lSsW", binary], stdout=subprocess.DEVNULL,
                       stderr=subprocess.PIPE)
    if r.returncode != 0 or r.stderr:
        problems.append("readelf: " + r.stderr.decode("utf-8", "replace"))
    stats = {"exact": 0, "by_content": 0, "unverifiable": 0, "bytes": 0}
    wraps = [a[7:] for a in args if a.startswith("--wrap=")]
    wraps += [args[i + 1] for i, a in enumerate(args) if a == "--wrap"]
    lmap = linkmap.parse(os.path.join(d, mp))
    problems += ld_diff.check_model(b, lmap, ld_diff.Objects(d), wraps, False, stats)
    problems += ld_diff.check_layout(b)
    if problems:
        fail(name, "\n".join(problems))
    else:
        stats_total["exact"] += stats["exact"]


stats_total = {"exact": 0}


# ------------------------------------------------------------------ generated cases

def slopld(args, cwd, tool=SLOPLD, timeout=120):
    p = run([tool] + args, cwd, timeout=timeout)
    return p.returncode, p.stdout.decode("utf-8", "replace") + p.stderr.decode("utf-8", "replace")


def expect(name, args, cwd, status, text, both=True, timeout=120):
    """Runs slopld (and slopld-ubsan) and compares status and output exactly."""
    global checks
    for tool in (SLOPLD, SLOPLD_UBSAN) if both else (SLOPLD,):
        checks += 1
        got = slopld(args, cwd, tool, timeout)
        if got != (status, text):
            fail("%s (%s)" % (name, os.path.basename(tool)),
                 "expected status %d:\n%s--- got status %d:\n%s" % (status, text, got[0], got[1]))
            return False
    return True


def write(d, name, data):
    path = os.path.join(d, name)
    with open(path, "wb") as f:
        f.write(data)
    return path


def err(*lines):
    return "".join("slopld: error: %s\n" % x for x in lines)


def good():
    return ew.exit_object().build()


def good_tls():
    """good() with a .tdata and a .tbss section."""
    o = ew.exit_object()
    o.sec(".tdata", ew.SHT_PROGBITS, 0x403, b"\1\2\3\4", align=4)
    o.sec(".tbss", ew.SHT_NOBITS, 0x403, size=8, align=8)
    return o.build()


def malformed_objects(d):
    """One malformed object per structural diagnostic of elfobj.c and ldinput.c."""
    R = []

    def case(name, built, *diag):
        R.append((name, built.bytes() if isinstance(built, ew.Built) else built, diag))

    # ELF header (elfobj.c, check_header)
    case("not-elf", b"hello\n", "x.o: not an ELF object or an archive")
    case("truncated", good().bytes()[:40], "x.o: truncated ELF header")
    case("class32", good().bytes()[:4] + b"\x01" + good().bytes()[5:], "x.o: not a 64-bit ELF file")
    case("big-endian", good().bytes()[:5] + b"\x02" + good().bytes()[6:],
         "x.o: not a little-endian ELF file")
    case("ident-version", good().bytes()[:6] + b"\x02" + good().bytes()[7:],
         "x.o: ELF version is not 1")
    case("version", good().ehdr("version", 2), "x.o: ELF version is not 1")
    case("osabi", good().bytes()[:7] + b"\x03" + good().bytes()[8:],
         "x.o: OS/ABI 3 version 0 is not supported (only 0, System V)")
    case("abiversion", good().bytes()[:8] + b"\x01" + good().bytes()[9:],
         "x.o: OS/ABI 0 version 1 is not supported (only 0, System V)")
    case("exec", good().ehdr("type", 2), "x.o: not a relocatable object (ELF type 2)")
    case("machine", good().ehdr("machine", 3), "x.o: machine 3 is not x86-64")
    case("flags", good().ehdr("flags", 1), "x.o: nonzero ELF header flags")
    case("ehsize", good().ehdr("ehsize", 52), "x.o: ELF header size is not 64")
    case("phnum", good().ehdr("phnum", 1), "x.o: a relocatable object with program headers")
    case("shentsize", good().ehdr("shentsize", 40), "x.o: section header size is not 64")
    # Section headers (read_sections)
    case("shnum-0", good().ehdr("shnum", 0),
         "x.o: no section headers (or extended section numbering, which is not supported)")
    b = good()
    case("shoff", b.ehdr("shoff", len(b.data) - 64), "x.o: section headers outside the file")
    b = good()
    case("shoff-huge", b.ehdr("shoff", 2**64 - 64), "x.o: section headers outside the file")
    case("shstrndx-0", good().ehdr("shstrndx", 0), "x.o: invalid section name table index")
    b = good()
    case("shstrndx-big", b.ehdr("shstrndx", len(b.index) + 1),
         "x.o: invalid section name table index")
    case("shdr0", good().shdr(0, "info", 1), "x.o: section header 0 is not empty")
    b = good()
    case("contents", b.shdr(".text", "size", len(b.data)),
         "x.o: section 1: contents outside the file")
    b = good()
    case("contents-wrap", b.shdr(".text", "offset", 2**64 - 4),
         "x.o: section 1: contents outside the file")
    case("align-3", good().shdr(".text", "align", 3),
         "x.o: section .text: alignment 3 is not a power of two")
    case("align-big", good().shdr(".text", "align", 1 << 17),
         "x.o: section .text: alignment 131072 is larger than 65536")
    case("align-huge", good().shdr(".text", "align", 1 << 63),
         "x.o: section .text: alignment 9223372036854775808 is larger than 65536")
    case("shstrtab-type", good().shdr(".shstrtab", "type", 1),
         "x.o: the section name table is not a string table")
    b = good()
    o = b.index[".shstrtab"]
    size = struct_unpack_q(b.data, b.shoff + 64 * o + 32)
    case("shstrtab-nul", b.shdr(o, "size", size - 1),
         "x.o: the section name table does not end in a NUL byte")
    case("shstrtab-empty", good().shdr(".shstrtab", "size", 0),
         "x.o: the section name table does not end in a NUL byte")
    case("secname", good().shdr(".text", "name", 10000),
         "x.o: section 1: name outside the section name table")
    b = good()
    size = struct_unpack_q(b.data, b.shoff + 64 * b.index[".shstrtab"] + 32)
    case("secname-at-end", b.shdr(".text", "name", size),
         "x.o: section 1: name outside the section name table")
    # Symbol table (read_symbols)
    b = good()
    b.shdr(".strtab", "type", 2)
    case("two-symtabs", b, "x.o: more than one symbol table")
    case("sym-entsize", good().shdr(".symtab", "entsize", 16),
         "x.o: symbol table entry size is not 24")
    case("sym-size", good().shdr(".symtab", "size", 40),
         "x.o: symbol table size is not a multiple of 24")
    for link, nm in ((0, "0"), (99, "big"), (None, "self"), (1, "not-strtab")):
        b = good()
        b.shdr(".symtab", "link", b.index[".symtab"] if link is None else link)
        case("strtab-link-" + nm, b, "x.o: the symbol table's string table is invalid")
    case("first-global-big", good().shdr(".symtab", "info", 3),
         "x.o: invalid index of the first global symbol")
    case("first-global-0", good().shdr(".symtab", "info", 0),
         "x.o: invalid index of the first global symbol")
    b = good()
    size = struct_unpack_q(b.data, b.shoff + 64 * b.index[".strtab"] + 32)
    case("strtab-nul", b.shdr(".strtab", "size", size - 1),
         "x.o: the symbol string table does not end in a NUL byte")
    case("null-symbol", good().sym(0, "value", 1), "x.o: symbol 0 is not the null symbol")
    case("symname", good().sym(1, "name", 1000), "x.o: symbol 1: name outside the string table")
    b = good()
    size = struct_unpack_q(b.data, b.shoff + 64 * b.index[".strtab"] + 32)
    case("symname-at-end", b.sym(1, "name", size),
         "x.o: symbol 1: name outside the string table")
    case("st-other", good().sym(1, "other", 4), "x.o: symbol _start: unknown st_other bits 0x4")
    case("shndx-big", good().sym(1, "shndx", 99), "x.o: symbol _start: invalid section index 99")
    case("shndx-reserved", good().sym(1, "shndx", 0xFF00),
         "x.o: symbol _start: invalid section index 65280")
    case("shndx-xindex", good().sym(1, "shndx", 0xFFFF),
         "x.o: symbol _start: invalid section index 65535")
    case("local-in-global", good().sym(1, "info", 0x02),
         "x.o: symbol _start: a local symbol in the global part of the symbol table")
    # Control bytes of a name are escaped (the fuzz driver found a raw newline).
    case("control-bytes", ew.exit_object(name="r\n\x1b[1m\x7f\\x").build().sym(1, "info", 0x02),
         "x.o: symbol r\\x0a\\x1b[1m\\x7f\\x: a local symbol in the global part of the "
         "symbol table")
    # The last control byte is escaped, the first printable one (space) is not.
    case("control-bytes-boundary",
         ew.exit_object(name="a\x1fb c").build().sym(1, "info", 0x02),
         "x.o: symbol a\\x1fb c: a local symbol in the global part of the symbol table")
    o = ew.exit_object()
    o.sym("loc", 0, 0, ew.STB_LOCAL, ew.STT_NOTYPE, shndx=1)
    o.symbols = [o.symbols[0], o.symbols[2], o.symbols[1]]
    b = o.build()
    case("global-in-local", b.shdr(".symtab", "info", 3),
         "x.o: symbol _start: a global symbol in the local part of the symbol table")
    # Relocation sections (check_relas)
    def with_rela():
        o = ew.exit_object()
        o.rela(".text", 1, 10, 1, 0)
        return o.build()
    case("rela-entsize", with_rela().shdr(".rela.text", "entsize", 16),
         "x.o: section .rela.text: relocation entry size is not 24")
    case("rela-size", with_rela().shdr(".rela.text", "size", 20),
         "x.o: section .rela.text: relocation entry size is not 24")
    case("rela-link", with_rela().shdr(".rela.text", "link", 1),
         "x.o: section .rela.text: relocations not linked to the symbol table")
    for info in (0, 99):
        case("rela-info-%d" % info, with_rela().shdr(".rela.text", "info", info),
             "x.o: section .rela.text: invalid target section index %d" % info)
    b = with_rela()
    case("rela-info-self", b.shdr(".rela.text", "info", b.index[".rela.text"]),
         "x.o: section .rela.text: invalid target section index %d" % b.index[".rela.text"])
    # Section policy (ldinput.c, classify)
    def extra(name, type, flags, data=b"\0" * 8, **kw):
        o = ew.exit_object()
        o.sec(name, type, flags, data, **kw)
        return o.build()
    case("group-type", extra(".group", 17, 0, b"\1\0\0\0"),
         "x.o: section .group: section groups (COMDAT) are not supported")
    case("group-flag", extra(".text.f", 1, 0x206),
         "x.o: section .text.f: section groups (COMDAT) are not supported")
    # Thread-local sections: exactly .tdata (PROGBITS) and .tbss (NOBITS), alloc+write+tls.
    tdata = ("x.o: section .tdata.x: a .tdata section must be SHT_PROGBITS with exactly the "
             "flags alloc+write+tls")
    tbss = ("x.o: section .tbss: a .tbss section must be SHT_NOBITS with exactly the flags "
            "alloc+write+tls")
    for t, f in ((8, 0x403), (1, 3), (1, 0x402), (1, 0x407), (1, 0x413)):
        case("tdata-%d-%#x" % (t, f), extra(".tdata.x", t, f), tdata)
    for t, f in ((1, 0x403), (8, 3), (8, 0x402), (8, 0x407)):
        case("tbss-%d-%#x" % (t, f), extra(".tbss", t, f), tbss)
    case("tls-data", extra(".data", 1, 0x403), "x.o: section .data: only .tdata, .tbss and "
         "their .NAME.* forms may be thread-local")
    case("tls-bss", extra(".bss", 8, 0x403), "x.o: section .bss: only .tdata, .tbss and "
         "their .NAME.* forms may be thread-local")
    for nm, t, f in ((".tdata", 1, 0x401), (".tdata", 7, 0x403), (".mystr", 3, 0x400)):
        case("tls-type-%s-%d-%#x" % (nm, t, f), extra(nm, t, f),
             "x.o: section %s: the tls flag on a section that is not allocated data is not "
             "supported" % nm)
    case("tdata-name", extra(".tdatax", 1, 0x403), "x.o: section .tdatax: only .tdata, "
         ".tbss and their .NAME.* forms may be thread-local")
    case("tdata-contents", good_tls().shdr(".tdata", "size", 1 << 40),
         "x.o: section 2: contents outside the file")
    case("tdata-align-3", good_tls().shdr(".tdata", "align", 3),
         "x.o: section .tdata: alignment 3 is not a power of two")
    case("tls-align-max", good_tls().shdr(".tdata", "align", 65536), None)
    case("tls-align-big", good_tls().shdr(".tbss", "align", 1 << 17),
         "x.o: section .tbss: alignment 131072 is larger than 65536")
    case("tbss-size-huge", good_tls().shdr(".tbss", "size", 2**64 - 1),
         "the output does not fit below address 0x80000000")
    case("tbss-size-limit", good_tls().shdr(".tbss", "size", 0x80000000),
         "the output does not fit below address 0x80000000")
    case("compressed", extra(".rodata", 1, 0x802),
         "x.o: section .rodata: compressed sections are not supported")
    case("flags-unknown", extra(".rodata", 1, 0x100002),
         "x.o: section .rodata: flags 0x100002 are not supported")
    case("flags-link-order", extra(".rodata", 1, 0x82),
         "x.o: section .rodata: flags 0x82 are not supported")
    case("info-link", extra(".rodata", 1, 0x42),
         "x.o: section .rodata: the info-link flag outside a relocation section is not "
         "supported")
    case("debug", extra(".debug_info", 1, 0),
         "x.o: section .debug_info: debug sections are not supported")
    case("zdebug", extra(".zdebug", 1, 0),
         "x.o: section .zdebug: debug sections are not supported")
    case("alloc-strtab", extra(".mystr", 3, 2, b"\0"),
         "x.o: section .mystr: an allocated symbol or string table is not supported")
    case("alloc-symtab", good().shdr(".symtab", "flags", 2),
         "x.o: section .symtab: an allocated symbol or string table is not supported")
    case("alloc-rela", with_rela().shdr(".rela.text", "flags", 0x42),
         "x.o: section .rela.text: an allocated relocation section is not supported")
    o = ew.exit_object()
    o.rela(".text", 1, 10, 1, 0)
    case("second-rela", second_rela(o.build()),
         "x.o: section .rela.text: a second relocation section for the same section")
    case("rel", extra(".rel.text", 9, 0, b"", entsize=16, info=1),
         "x.o: section .rel.text: SHT_REL relocations are not supported (only SHT_RELA)")
    for t, nm in ((14, ".init_array"), (15, ".fini_array"), (16, ".preinit_array")):
        case("type-%d" % t, extra(nm, t, 3),
             "x.o: section %s: constructors and destructors are not supported" % nm)
    case("unwind-type", extra(".x", 0x70000001, 2),
         "x.o: section .x: unwind tables are not supported")
    case("type-unknown", extra(".x", 0x60000000, 0),
         "x.o: section .x: section type 0x60000000 is not supported")
    case("dynamic", extra(".dynamic", 6, 3),
         "x.o: section .dynamic: section type 0x6 is not supported")
    case("note-other", extra(".note.foo", 7, 2),
         "x.o: section .note.foo: notes other than .note.gnu.property are not supported")
    case("note-property-nonalloc", extra(".note.gnu.property", 7, 0),
         "x.o: section .note.gnu.property: notes other than .note.gnu.property are not "
         "supported")
    case("stack-exec", extra(".note.GNU-stack", 1, 4, b""),
         "x.o: section .note.GNU-stack: an executable stack is not supported")
    case("stack-exec-write", extra(".note.GNU-stack", 1, 5, b""),
         "x.o: section .note.GNU-stack: an executable stack is not supported")
    # Other flags do not ask for an executable stack; they are refused as what they are.
    case("stack-write", extra(".note.GNU-stack", 1, 1, b""),
         "x.o: section .note.GNU-stack: flags 0x1 are not supported (only none: a "
         "non-executable stack)")
    case("stack-merge", extra(".note.GNU-stack", 1, 0x10, b""),
         "x.o: section .note.GNU-stack: flags 0x10 are not supported (only none: a "
         "non-executable stack)")
    case("nonalloc", extra(".mine", 1, 0),
         "x.o: section .mine: this non-allocated section is not supported")
    case("nonalloc-comment-nobits", extra(".comment", 8, 0),
         "x.o: section .comment: this non-allocated section is not supported")
    case("nobits-data", extra(".data", 8, 3),
         "x.o: section .data: only .bss and .bss.* may be SHT_NOBITS, with flags alloc+write")
    case("nobits-bss-flags", extra(".bss", 8, 2),
         "x.o: section .bss: only .bss and .bss.* may be SHT_NOBITS, with flags alloc+write")
    case("text-flags", extra(".text.x", 1, 2),
         "x.o: section .text.x: a .text section must have exactly the flags alloc+exec")
    case("rodata-flags", extra(".rodata.x", 1, 3),
         "x.o: section .rodata.x: a .rodata section must have the flags alloc, alloc+merge "
         "or alloc+merge+strings")
    case("rodata-strings", extra(".rodata", 1, 0x22),
         "x.o: section .rodata: a .rodata section must have the flags alloc, alloc+merge or "
         "alloc+merge+strings")
    case("data-flags", extra(".data.x", 1, 2),
         "x.o: section .data.x: a .data section must have exactly the flags alloc+write")
    case("wx", extra(".x", 1, 7),
         "x.o: section .x: writable and executable sections are not supported")
    for nm in (".init", ".fini", ".ctors", ".dtors.x"):
        case("ctor-%s" % nm, extra(nm, 1, 6 if nm in (".init", ".fini") else 3),
             "x.o: section %s: constructors and destructors are not supported" % nm)
    for nm in (".eh_frame", ".gcc_except_table"):
        case("unwind-%s" % nm, extra(nm, 1, 2),
             "x.o: section %s: unwind tables are not supported" % nm)
    case("alloc-other", extra(".texts", 1, 6),
         "x.o: section .texts: this allocated section is not supported (only .text, "
         ".rodata, .data, .bss, .tdata, .tbss and their .NAME.* forms)")
    o = ew.exit_object()
    o.sec(".comment", 1, 0x30, b"GCC\0", entsize=1)
    o.rela(".comment", 0, 1, 1, 0)
    case("rela-dropped", o.build(),
         "x.o: section .rela.comment: relocations for a section that slopld does not keep")
    o = ew.exit_object()
    o.sec(".bss", 8, 3, size=8, align=8)
    o.rela(".bss", 0, 1, 1, 0)
    case("rela-bss", o.build(),
         "x.o: section .rela.bss: relocations for a SHT_NOBITS section")
    # Symbol policy (check_symbols)
    def sym(name, value=0, size=0, bind=ew.STB_GLOBAL, type=ew.STT_NOTYPE, other=0, shndx=1,
            prefix=None):
        o = ew.exit_object()
        if prefix:
            prefix(o)
        if bind == ew.STB_LOCAL:
            o.symbols.insert(1, ew.Sym(name, value, size, bind, type, other, shndx))
        else:
            o.sym(name, value, size, bind, type, other, shndx)
        return o.build()
    # STT_TLS exactly for the symbols of a thread-local section, not absolute or common.
    outside = "x.o: symbol t: a thread-local symbol in a section that is not thread-local"
    case("sym-tls", sym("t", type=6), outside)
    case("sym-tls-local", sym("t", bind=0, type=6), outside)
    inside = "x.o: symbol t: a symbol of a thread-local section that is not thread-local"
    tls_sec = lambda o: o.sec(".tbss", 8, 0x403, size=8)  # noqa: E731
    for bind, t in ((1, 1), (1, 0), (0, 1), (0, 0), (2, 2)):
        case("sym-not-tls-%d-%d" % (bind, t), sym("t", bind=bind, type=t, prefix=tls_sec,
                                                  shndx=2), inside)
    for shndx, nm in ((ew.SHN_ABS, "abs"), (ew.SHN_COMMON, "common")):
        case("sym-tls-" + nm, sym("t", type=6, shndx=shndx, value=8, size=8),
             "x.o: symbol t: an absolute or common thread-local symbol is not supported")
    case("sym-tls-end", sym("t", type=6, prefix=tls_sec, shndx=2, value=8), None)
    case("sym-tls-outside", sym("t", type=6, prefix=tls_sec, shndx=2, value=9),
         "x.o: symbol t: value outside its section")
    case("sym-tls-undefined", sym("t", type=6, shndx=0), "x.o: undefined symbol t")
    case("sym-tls-undefined-local", sym("t", bind=0, type=6, shndx=0),
         "x.o: symbol t: an undefined local symbol")
    case("sym-ifunc", sym("f", type=10),
         "x.o: symbol f: indirect functions (STT_GNU_IFUNC) are not supported")
    case("local-common-type", sym("c", bind=0, type=5),
         "x.o: symbol c: unsupported symbol type")
    case("local-undefined", sym("u", bind=0, shndx=0),
         "x.o: symbol u: an undefined local symbol")
    case("local-common", sym("c", bind=0, shndx=ew.SHN_COMMON, value=8),
         "x.o: symbol c: a local common symbol")
    case("file-not-abs", sym("a.c", bind=0, type=4),
         "x.o: symbol a.c: a file symbol that is not absolute")
    case("bind-unique", sym("u", bind=10), "x.o: symbol u: unsupported symbol binding")
    case("bind-3", sym("u", bind=3), "x.o: symbol u: unsupported symbol binding")
    case("global-section", sym("s", type=3), "x.o: symbol s: unsupported type for a global symbol")
    case("global-file", sym("f", type=4, shndx=ew.SHN_ABS),
         "x.o: symbol f: unsupported type for a global symbol")
    case("global-common-type", sym("c", type=5, shndx=ew.SHN_COMMON, value=8),
         "x.o: symbol c: unsupported type for a global symbol")
    case("global-unnamed", sym(""), "x.o: symbol (unnamed): a global symbol without a name")
    case("common-weak", sym("c", bind=2, shndx=ew.SHN_COMMON, value=8, size=8),
         "x.o: symbol c: a weak common symbol")
    for v in (0, 3, 1 << 17):
        case("common-align-%d" % v, sym("c", shndx=ew.SHN_COMMON, value=v, size=8),
             "x.o: symbol c: invalid alignment of a common symbol")
    case("common-size", sym("c", shndx=ew.SHN_COMMON, value=8, size=0x80000001),
         "x.o: symbol c: common symbol too large")
    case("common-size-ok-limit", sym("c", shndx=ew.SHN_COMMON, value=8, size=0x80000000),
         "the output does not fit below address 0x80000000")
    case("defined-in-dropped",
         sym("c", prefix=lambda o: o.sec(".comment", 1, 0x30, b"GCC\0", entsize=1), shndx=2),
         "x.o: symbol c: defined in a section that slopld does not keep")
    case("value-outside", sym("v", value=10), "x.o: symbol v: value outside its section")
    case("value-outside-local", sym("v", bind=0, value=10),
         "x.o: symbol v: value outside its section")
    case("value-at-end", sym("v", value=9, bind=0), None)
    o = ew.exit_object()
    o.sec(".tbss", 8, 0x403, size=8, align=8)
    o.rela(".tbss", 0, 1, 1, 0)
    case("rela-tbss", o.build(),
         "x.o: section .rela.tbss: relocations for a SHT_NOBITS section")
    # Thread-local relocations: the symbol, the instruction, the addend, the field
    # (ldreloc.c). What the assembler can write is in tls.cases.
    MOV = bytes.fromhex("488b0500000000")     # mov 0(%rip), %rax

    def tls_rela(type, sym="t", offset=3, addend=-4, code=MOV):
        o = ew.exit_object(code=ew.EXIT0 + code)
        o.sec(".tbss", 8, 0x403, size=8, align=8)
        o.symbols.insert(1, ew.Sym("", 0, 0, ew.STB_LOCAL, ew.STT_SECTION, 0, 2))
        o.sym("t", 0, 8, ew.STB_GLOBAL, ew.STT_TLS, shndx=2)
        i = {"section": 1, "_start": 2, "t": 3}[sym]
        o.rela(".text", len(ew.EXIT0) + offset if offset >= 0 else -offset - 1, type, i, addend)
        return o.build()

    def rerr(type, sym, what, offset=3):
        return "x.o: section .text, offset %#x: %s against %s: %s" % (
            len(ew.EXIT0) + offset if offset >= 0 else -offset - 1,
            elfread.RELOC_NAMES[type], sym, what)
    for t in (22, 23):
        case("tls-good-%d" % t, tls_rela(t), None)
        case("tls-not-%d" % t, tls_rela(t, "_start"), rerr(
            t, "_start", "a thread-local relocation, but the symbol is not thread-local"))
        case("tls-section-%d" % t, tls_rela(t, "section"), rerr(
            t, ".tbss", "a thread-local relocation against a section symbol is not supported"))
        case("tls-field-%d" % t, tls_rela(t, offset=4), rerr(
            t, "t", "field outside the section", 4))
    for t in (1, 2, 4, 10, 11):
        code = MOV + b"\0" * 8
        for s, nm in (("t", "t"), ("section", ".tbss")):
            case("tls-address-%d-%s" % (t, s), tls_rela(t, s, code=code), rerr(
                t, nm, "the symbol is thread-local, the relocation is not"))
    for a in (-5, -3, 0, 4, 2**63 - 1, -2**63):
        case("gottpoff-addend-%d" % a, tls_rela(22, addend=a), rerr(
            22, "t", "an addend other than -4 is not supported"))
    rewrite = "only a 64-bit mov or add from %rip-relative memory to a register can be rewritten"
    # No REX prefix, REX without W, with B or X, another opcode, other ModRM forms.
    for code in ("408b05", "498b05", "4a8b05", "668b05", "488a05", "488905", "483b05",
                 "488b04", "488b45", "488b85", "488bc5", "4d8b05"):
        case("gottpoff-" + code, tls_rela(22, code=bytes.fromhex(code) + b"\0" * 4),
             rerr(22, "t", rewrite))
    for off in (0, 1, 2):    # too near the section's start for the instruction
        case("gottpoff-start-%d" % off, tls_rela(22, offset=-off - 1),
             rerr(22, "t", rewrite, -off - 1))
    # The instruction may not begin before its section: here the byte before it, the end
    # of .rodata in the file, would complete a mov.
    o = ew.exit_object()
    o.sec(".rodata", 1, 2, b"\x48")
    o.sec(".text.x", 1, 6, MOV[1:])
    o.sec(".tbss", 8, 0x403, size=8, align=8)
    i = o.sym("t", 0, 8, ew.STB_GLOBAL, ew.STT_TLS, shndx=4)
    o.rela(".text.x", 2, 22, i, -4)
    case("gottpoff-before-section", o.build(), "x.o: section .text.x, offset 0x2: "
         "R_X86_64_GOTTPOFF against t: " + rewrite)
    # The bytes of a mov outside code are data, which is not rewritten.
    for sec, flags in ((".data", 3), (".rodata", 2)):
        o = ew.exit_object()
        o.sec(sec, 1, flags, MOV)
        o.sec(".tbss", 8, 0x403, size=8, align=8)
        i = o.sym("t", 0, 8, ew.STB_GLOBAL, ew.STT_TLS, shndx=3)
        o.rela(sec, 3, 22, i, -4)
        case("gottpoff-in" + sec, o.build(), "x.o: section %s, offset 0x3: "
             "R_X86_64_GOTTPOFF against t: an instruction to rewrite must be in an executable "
             "section" % sec)
    # Relocations that the readers accept and slopld refuses (ldreloc.c)
    for t, nm in ((0, "R_X86_64_NONE"), (9, "R_X86_64_GOTPCREL"), (24, "R_X86_64_PC64"),
                  (16, "R_X86_64_DTPMOD64"), (17, "R_X86_64_DTPOFF64"),
                  (18, "R_X86_64_TPOFF64"), (19, "R_X86_64_TLSGD"), (20, "R_X86_64_TLSLD"),
                  (21, "R_X86_64_DTPOFF32"), (34, "R_X86_64_GOTPC32_TLSDESC"),
                  (35, "R_X86_64_TLSDESC_CALL"), (36, "R_X86_64_TLSDESC"),
                  (39, "type 39"), (44, "type 44"), (42, "R_X86_64_REX_GOTPCRELX"), (43, "type 43"),
                  (0xFFFFFFFF, "type 4294967295")):
        o = ew.exit_object()
        o.rela(".text", 1, t, 1, 0)
        case("rtype-%d" % t, o.build(),
             "x.o: section .text, offset 0x1: %s against _start: relocation type not "
             "supported" % nm)
    for s, nm in ((0, "(unnamed)"), (2, "(unnamed)"), (0xFFFFFFFF, "(unnamed)")):
        o = ew.exit_object()
        o.rela(".text", 1, 10, s, 0)
        case("rsym-%d" % s, o.build(),
             "x.o: section .text, offset 0x1: R_X86_64_32 against %s: invalid symbol index" % nm)
    for off, t in ((6, 10), (5, 10), (2, 1), (2**64 - 1, 10), (9, 2)):
        o = ew.exit_object()
        o.rela(".text", off, t, 1, 0)
        tn = elfread.RELOC_NAMES[t]
        case("rfield-%d-%d" % (off, t), o.build(),
             "x.o: section .text, offset %#x: %s against _start: field outside the section"
             % (off, tn) if off != 5 else None)
    o = ew.exit_object()
    o.sec(".comment", 1, 0x30, b"GCC\0", entsize=1)
    o.symbols.insert(1, ew.Sym("", 0, 0, ew.STB_LOCAL, ew.STT_SECTION, 0, 2))
    o.rela(".text", 1, 10, 1, 0)
    case("rsym-dropped-section", o.build(),
         "x.o: symbol .comment refers to section .comment, which slopld does not keep")
    o = ew.exit_object()
    o.symbols.insert(1, ew.Sym("abs", 0x1234, 0, ew.STB_LOCAL, ew.STT_NOTYPE, 0, ew.SHN_ABS))
    o.rela(".text", 1, 10, 1, 4)
    case("rsym-local-abs", o.build(), None)
    # GNU as writes an undefined _GLOBAL_OFFSET_TABLE_ that nothing uses; it is ignored
    # until a relocation uses it.
    for use in (False, True):
        o = ew.exit_object()
        i = o.sym("_GLOBAL_OFFSET_TABLE_", bind=ew.STB_GLOBAL)
        if use:
            o.rela(".text", 1, 10, i, 0)
        case("got-symbol-%s" % ("used" if use else "unused"), o.build(),
             "x.o: section .text, offset 0x1: R_X86_64_32 against _GLOBAL_OFFSET_TABLE_: a "
             "global offset table is not supported" if use else None)
    return R


def struct_unpack_q(data, off):
    return int.from_bytes(data[off:off + 8], "little")


def second_rela(b):
    """`b` (an object with .rela.text) with its .note.GNU-stack section header turned
    into a copy of the .rela.text header, renamed .rela2."""
    i = b.index[".note.GNU-stack"]
    rela = b.index[".rela.text"]
    for field in ("type", "flags", "offset", "size", "link", "info", "align", "entsize"):
        off, size = ew.SH[field]
        val = int.from_bytes(b.data[b.shoff + 64 * rela + off:b.shoff + 64 * rela + off + size],
                             "little")
        b.shdr(i, field, val)
    noff = int.from_bytes(b.data[b.shoff + 64 * i:b.shoff + 64 * i + 4], "little")
    sh = b.index[".shstrtab"]
    base = struct_unpack_q(b.data, b.shoff + 64 * sh + 24)
    new = b".rela2\0"
    b.data[base + noff:base + noff + len(new)] = new
    return b


def run_malformed():
    d = os.path.join(WORK, "malformed")
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(d)
    n = 0
    for name, data, diag in malformed_objects(d):
        write(d, "x.o", data)
        args = ["-o", "out", "x.o"]
        if diag == (None,):
            n += expect("malformed " + name, args, d, 0, "")
        else:
            n += expect("malformed " + name, args, d, 1, err(*diag))
        if os.path.exists(os.path.join(d, "out")):
            os.unlink(os.path.join(d, "out"))
    print("slopld-test: %d malformed-object cases" % n)


def run_archives():
    """One malformed archive per diagnostic of arread.c and of slopld's archive rule."""
    d = os.path.join(WORK, "archives")
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(d)
    write(d, "main.o", main_calling("f").bytes())
    member = f_object().build().bytes()
    odd = member + b"x"
    idx = [("f", 0)]
    base = ew.archive([("f.o", member)], idx)
    hdr0 = 8 + 60 + 10           # the member after the index (count, offset, "f\0")
    R = []

    def case(name, data, *diag):
        R.append((name, data, diag))

    def at(off, msg):
        return "lib.a: archive member at offset %d: %s" % (off, msg)

    case("ok", base, None)
    case("thin", b"!<thin>\n" + base[8:], "lib.a: thin archives are not supported")
    case("truncated-header", base + b"x" * 30, at(len(base), "truncated header"))
    b = bytearray(base)
    b[hdr0 + 58:hdr0 + 60] = b"``"
    case("header-end", bytes(b), at(hdr0, 'header does not end in "`\\n"'))
    for nm, field in (("size-letters", b"12x       "), ("size-empty", b"          "),
                      ("size-sign", b"-1        "), ("size-inner-space", b"1 2       ")):
        b = bytearray(base)
        b[hdr0 + 48:hdr0 + 58] = field
        case(nm, bytes(b), at(hdr0, "size is not a decimal number"))
    b = bytearray(base)
    b[hdr0 + 48:hdr0 + 58] = b"%-10d" % (len(member) + 1)
    case("size-past-end", bytes(b), at(hdr0, "member runs past the end of the archive"))
    b = bytearray(base)
    b[hdr0 + 48:hdr0 + 58] = b"9999999999"
    case("size-huge", bytes(b), at(hdr0, "member runs past the end of the archive"))
    a = ew.archive([("f.o", odd)], idx)
    case("odd-ok", a, None)
    case("padding-missing", a[:-1], at(hdr0, "missing padding byte after an odd-sized member"))
    case("padding-wrong", a[:-1] + b"\0", at(hdr0, "missing padding byte after an odd-sized "
                                                 "member"))
    # Index after a member: a member, then an index member.
    tail = ew.ar_header("/", "0", "0", "0", "0", 4) + b"\0\0\0\0"
    a = ew.archive([("f.o", member)], False) + tail
    case("index-not-first", a, at(8 + 60 + len(member), "the symbol index is not the first "
                                                         "member"))
    table = ew.ar_header("//", "", "", "", "", 2) + b"x\n"
    a = b"!<arch>\n" + table + table
    case("second-long-table", a, at(8 + 62, "a second long-name table"))
    a = ew.archive([("f.o", member)], False) + table
    case("long-table-after-member", a, at(8 + 60 + len(member),
                                         "the long-name table comes after a member"))
    a = b"!<arch>\n" + ew.ar_header("/SYM64/", "0", "0", "0", "0", 8) + bytes(8)
    case("sym64", a, at(8, "64-bit symbol indexes are not supported"))
    a = b"!<arch>\n" + ew.ar_header("/0", "0", "0", "0", "644", 2) + b"xx"
    case("long-without-table", a, at(8, "long name without a long-name table before it"))
    lt = b"a-long-member-name.o/\n"
    pre = b"!<arch>\n" + ew.ar_header("//", "", "", "", "", len(lt)) + lt
    moff = 8 + 60 + len(lt)
    for nm, name, msg in (("long-digits", "/1x", "unrecognised member name"),
                          ("long-outside", "/22", "long name outside the long-name table"),
                          ("long-end", "/21", 'long name does not end in "/\\n"')):
        case(nm, pre + ew.ar_header(name, "0", "0", "0", "644", 2) + b"xx", at(moff, msg))
    lt3 = b"a/b/\n\n"
    a = b"!<arch>\n" + ew.ar_header("//", "", "", "", "", len(lt3)) + lt3
    case("long-slash-inside", a + ew.ar_header("/0", "0", "0", "0", "644", 2) + b"xx",
         at(8 + 60 + len(lt3), 'long name does not end in "/\\n"'))
    lt2 = b"/\nok/\n"
    a = b"!<arch>\n" + ew.ar_header("//", "", "", "", "", len(lt2)) + lt2
    case("long-empty-name", a + ew.ar_header("/0", "0", "0", "0", "644", 2) + b"xx",
         at(8 + 60 + len(lt2), "invalid member name"))
    for nm, name in (("short-no-slash", "abc"), ("short-nul", "a\0/"),
                     ("short-inner-slash", "a/b/"), ("short-empty", "")):
        a = b"!<arch>\n" + ew.ar_header(name, "0", "0", "0", "644", 2) + b"xx"
        case(nm, a, at(8, "unrecognised member name"))
    a = b"!<arch>\n" + ew.ar_header("/", "0", "0", "0", "0", 2) + b"\0\0"
    case("index-small", a, at(8, "symbol index too small"))
    a = b"!<arch>\n" + ew.ar_header("/", "0", "0", "0", "0", 8) + b"\0\0\0\2" + bytes(4)
    case("index-count", a, at(8, "symbol index count does not fit its size"))
    a = b"!<arch>\n" + ew.ar_header("/", "0", "0", "0", "0", 10) + b"\0\0\0\1" + bytes(4) + b"ab"
    case("index-names", a, at(8, "symbol index names run past its end"))
    b = bytearray(base)
    b[8 + 60 + 4:8 + 60 + 8] = (hdr0 + 2).to_bytes(4, "big")
    case("index-offset", bytes(b), at(8, "symbol index entry f names offset %d, which is no "
                                         "member" % (hdr0 + 2)))
    # An offset inside the first of two members names no member either.
    two = ew.archive([("f.o", member), ("g.o", member)], idx)
    b = bytearray(two)
    b[8 + 60 + 4:8 + 60 + 8] = (hdr0 + 2).to_bytes(4, "big")
    case("index-offset-inside", bytes(b), at(8, "symbol index entry f names offset %d, "
                                                "which is no member" % (hdr0 + 2)))
    case("member-not-elf", ew.archive([("f.o", b"text\n")], idx), "lib.a(f.o): not an ELF file")
    case("member-bad", ew.archive([("f.o", f_object().build().ehdr("machine", 3).bytes())],
                                  idx), "lib.a(f.o): machine 3 is not x86-64")
    case("empty", b"!<arch>\n",
         "lib.a: archive without a symbol index (create it with sloparc rcs)")
    case("index-empty", ew.archive([("f.o", member)], True), "main.o: undefined symbol f")
    case("index-lies", ew.archive([("f.o", ew.exit_object("other").build().bytes())], idx),
         "main.o: undefined symbol f")
    n = 0
    for name, data, diag in R:
        write(d, "lib.a", data)
        if os.path.exists(os.path.join(d, "out")):
            os.unlink(os.path.join(d, "out"))
        args = ["-o", "out", "main.o", "lib.a"]
        if diag == (None,):
            n += expect("archive " + name, args, d, 0, "")
        else:
            n += expect("archive " + name, args, d, 1, err(*diag))
    print("slopld-test: %d malformed-archive cases" % n)


def main_calling(sym):
    """_start calling `sym`, then exiting with status 0."""
    o = ew.Obj()
    code = b"\xe8\0\0\0\0" + ew.EXIT0
    t = o.sec(".text", ew.SHT_PROGBITS, ew.SHF_ALLOC | ew.SHF_EXECINSTR, code, align=16)
    s = o.sym("_start", 0, len(code), ew.STB_GLOBAL, ew.STT_FUNC, shndx=t)
    u = o.sym(sym, bind=ew.STB_GLOBAL)
    o.rela(".text", 1, 4, u, -4)
    del s
    return o.build()


def f_object():
    o = ew.Obj()
    t = o.sec(".text", ew.SHT_PROGBITS, ew.SHF_ALLOC | ew.SHF_EXECINSTR, b"\xc3")
    o.sym("f", 0, 1, ew.STB_GLOBAL, ew.STT_FUNC, shndx=t)
    return o


def usage(why, what=None):
    return "slopld: %s%s\n" % (why, ": " + what if what else "") + USAGE


def run_options():
    """The command line: every usage error, and the forms that are accepted."""
    d = os.path.join(WORK, "options")
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(d)
    write(d, "a.o", good().bytes())
    n = 0
    bad = [([], usage("no output file (-o) given")),
           (["a.o"], usage("no output file (-o) given")),
           (["-o", "", "a.o"], usage("no output file (-o) given")),
           (["-o", "out"], usage("no input files")),
           (["-o"], usage("missing value after", "-o")),
           (["a.o", "-Map"], usage("missing value after", "-Map")),
           (["a.o", "--wrap"], usage("missing value after", "--wrap")),
           (["-o", "x", "-o", "y", "a.o"], usage("-o given twice")),
           (["-Map=m", "-Map", "n", "-o", "x", "a.o"], usage("-Map given twice")),
           (["-Map=", "-o", "x", "a.o"], usage("empty file name for", "-Map")),
           (["-Map", "", "-o", "x", "a.o"], usage("empty file name for", "-Map")),
           (["--wrap=", "-o", "x", "a.o"], usage("empty symbol name for", "--wrap")),
           (["--wrap", "", "-o", "x", "a.o"], usage("empty symbol name for", "--wrap"))]
    for opt in ("-x", "-", "--", "-Mapx", "-Map:x", "--wrapper", "--wrap-x", "-static=1",
                "--static", "-pie", "-no-pie", "-shared", "-r", "-s", "-e", "-T", "-L.",
                "-lc", "-m", "-z", "--gc-sections", "--build-id", "--hash-style=gnu",
                "-plugin", "-nostdlib", "--start-group", "-O2", "-Wl,-Map=x", "--entry=_start",
                "-M", "--Map=x", "-map=x", "-o=out", "-u", "-uf", "--undefined=f"):
        bad.append((["-o", "x", opt, "a.o"], usage("unknown option", opt)))
    # Control bytes of an argument are escaped in a usage message too.
    bad.append((["-o", "x", "-\x1b[2J\n\x7f", "a.o"],
                usage("unknown option", "-\\x1b[2J\\x0a\\x7f")))
    for args, text in bad:
        n += expect("options %r" % args, args, d, 2, text)
        if os.path.exists(os.path.join(d, "x")):
            fail("options %r" % args, "a usage error wrote the output")
    good_forms = [["-o", "x", "a.o"],
                  ["a.o", "-o", "x"],
                  ["-static", "-static", "-o", "x", "a.o"],
                  ["-Map=x.map", "-o", "x", "a.o"],
                  ["-Map", "x.map", "-o", "x", "a.o"],
                  ["--wrap=f", "--wrap", "g", "-o", "x", "a.o"],
                  ["-o", "x", "a.o", "-static", "-Map=x.map", "--wrap=h"]]
    for args in good_forms:
        n += expect("options %r" % args, args, d, 0, "")
        if not os.path.exists(os.path.join(d, "x")):
            fail("options %r" % args, "no output")
        if ("-Map=x.map" in args or "x.map" in args) != os.path.exists(os.path.join(d, "x.map")):
            fail("options %r" % args, "map written or missing")
        for f in ("x", "x.map"):
            if os.path.exists(os.path.join(d, f)):
                os.unlink(os.path.join(d, f))
    print("slopld-test: %d command-line cases" % n)


def run_map_reader():
    """linkmap.py on GNU ld's map of a link with -u SYMBOL: a member linked for it is
    listed with the symbol alone, without a referring file, on the member's line or, for
    a name of 30 characters or more, on the next one. (slopld has no -u: run_options.)"""
    global checks
    checks += 1
    d = os.path.join(WORK, "map-reader")
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(d)
    # GNU ld discards .gnu_debuglink. (A map without any discarded section has another
    # heading there, which linkmap.py does not read; no link of the build gives one.)
    o = ew.exit_object()
    o.sec(".gnu_debuglink", ew.SHT_PROGBITS, 0, b"x")
    write(d, "a.o", o.build().bytes())
    for name, refers in (("f", "h"), ("g", None), ("h", None)):
        o = ew.Obj()
        t = o.sec(".text", ew.SHT_PROGBITS, ew.SHF_ALLOC | ew.SHF_EXECINSTR, b"\xc3")
        o.sym(name, 0, 1, ew.STB_GLOBAL, ew.STT_FUNC, shndx=t)
        if refers:
            o.sym(refers, bind=ew.STB_GLOBAL)
        write(d, name + ".o", o.build().bytes())
    long_name = "an-archive-with-a-long-name.a"
    for cmd in (["ar", "rcs", "s.a", "f.o"], ["ar", "rcs", long_name, "g.o", "h.o"],
                ["ld", "-static", "-u", "f", "-u", "g", "-Map=x.map", "-o", "x", "a.o", "s.a",
                 long_name]):
        p = run(cmd, d)
        if p.returncode != 0:
            fail("map reader", "%s failed:\n%s" % (cmd[0], p.stderr.decode("utf-8", "replace")))
            return
    want = [("s.a(f.o)", None, "f"), (long_name + "(g.o)", None, "g"),
            (long_name + "(h.o)", "s.a(f.o)", "h")]
    try:
        got = linkmap.parse(os.path.join(d, "x.map")).pulled
    except ValueError as e:
        fail("map reader", str(e))
        return
    if got != want:
        fail("map reader", "members read: %s, expected %s" % (got, want))


def run_write_limit(d):
    """A write that fails part-way (here the file-size limit, as a full disk would):
    a diagnostic, status 1, and the partly written output removed. SIGXFSZ is ignored,
    as a shell's ulimit -f with the signal ignored leaves it, so write() returns EFBIG."""
    import resource
    import signal

    def limit():
        signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
        resource.setrlimit(resource.RLIMIT_FSIZE, (2048, 2048))

    n = 0
    for tool in (SLOPLD, SLOPLD_UBSAN):
        global checks
        checks += 1
        name = "files write limit (%s)" % os.path.basename(tool)
        p = subprocess.run([tool, "-o", "out", "a.o"], cwd=d, stdout=subprocess.PIPE,
                           stderr=subprocess.PIPE, timeout=120, preexec_fn=limit)
        got = (p.returncode, (p.stdout + p.stderr).decode("utf-8", "replace"))
        if got != (1, err("cannot write out: File too large")):
            fail(name, "expected status 1 and the EFBIG diagnostic, got status %d:\n%s" % got)
        elif os.path.lexists(os.path.join(d, "out")):
            fail(name, "the partly written output was left")
        else:
            n += 1
    return int(n == 2)


def run_files():
    """Input and output files: unreadable inputs, outputs that cannot be written, an
    existing output replaced (not followed when it is a symbolic link)."""
    d = os.path.join(SCRATCH, "files")
    os.makedirs(d)
    write(d, "a.o", good().bytes())
    os.mkdir(os.path.join(d, "dir"))
    os.mkfifo(os.path.join(d, "fifo"))
    with open(os.path.join(d, "big.o"), "wb") as f:
        f.truncate(64 * 1024 * 1024 + 1)
    with open(os.path.join(d, "max.o"), "wb") as f:
        f.truncate(64 * 1024 * 1024)
    write(d, "secret.o", good().bytes())
    os.chmod(os.path.join(d, "secret.o"), 0)
    n = 0
    n += expect("files missing", ["-o", "out", "a.o", "nope.o", "nope2.o"], d, 1,
                err("cannot read nope.o: No such file or directory",
                    "cannot read nope2.o: No such file or directory"))
    n += expect("files directory", ["-o", "out", "dir"], d, 1,
                err("cannot read dir: not a regular file"))
    n += expect("files fifo", ["-o", "out", "fifo"], d, 1,
                err("cannot read fifo: not a regular file"))
    n += expect("files too large", ["-o", "out", "big.o"], d, 1,
                err("cannot read big.o: larger than 67108864 bytes"))
    n += expect("files largest", ["-o", "out", "max.o"], d, 1,
                err("max.o: not an ELF object or an archive"))
    if os.geteuid() != 0:
        n += expect("files unreadable", ["-o", "out", "secret.o"], d, 1,
                    err("cannot read secret.o: Permission denied"))
    else:
        for tool in (SLOPLD, SLOPLD_UBSAN):
            skip("files unreadable (%s)" % os.path.basename(tool),
                 "running as root, which can read a file of mode 0")
    # A diagnostic longer than 1023 bytes is cut, and the cut is marked.
    long_path = "missing/" + "a/" * 550 + "x.o"
    full = "cannot read %s: No such file or directory" % long_path
    n += expect("files long diagnostic", ["-o", "out", long_path], d, 1,
                "slopld: error: %s... [cut at 1023 of %d bytes]\n" % (full[:1023], len(full)))
    n += run_write_limit(d)
    n += expect("files output dir missing", ["-o", "no/out", "a.o"], d, 1,
                err("cannot write no/out: No such file or directory"))
    n += expect("files output is a directory", ["-o", "dir", "a.o"], d, 1,
                err("cannot write dir: Is a directory"))
    n += expect("files map dir missing", ["-o", "out", "-Map=no/m", "a.o"], d, 1,
                err("cannot write no/m: No such file or directory"))
    if os.path.exists(os.path.join(d, "out")):
        fail("files map dir missing", "the output stayed after the map failed")
    # The output or the map naming an input, or each other: refused before anything is
    # written or removed (by name, through "./" or "sub/..", a hard link or a symbolic
    # link to the input).
    write(d, "c.o", good().bytes())
    os.link(os.path.join(d, "c.o"), os.path.join(d, "hard.o"))
    os.symlink("c.o", os.path.join(d, "soft.o"))
    os.mkdir(os.path.join(d, "sub"))
    write(d, "lib.a", ew.archive([("f.o", f_object().build().bytes())], [("f", 0)]))
    same = [
        (["-Map=b.out", "-o", "b.out", "a.o"], "cannot write b.out: it is also the output b.out"),
        (["-Map=./b.out", "-o", "b.out", "a.o"],
         "cannot write ./b.out: it is also the output b.out"),
        (["-Map=sub/../b.out", "-o", "b.out", "a.o"],
         "cannot write sub/../b.out: it is also the output b.out"),
        (["-o", "c.o", "c.o"], "cannot write c.o: it is the input c.o"),
        (["-o", "./c.o", "c.o"], "cannot write ./c.o: it is the input c.o"),
        (["-o", "sub/../c.o", "c.o"], "cannot write sub/../c.o: it is the input c.o"),
        (["-o", "hard.o", "c.o"], "cannot write hard.o: it is the input c.o"),
        (["-o", "soft.o", "c.o"], "cannot write soft.o: it is the input c.o"),
        (["-o", "c.o", "soft.o"], "cannot write c.o: it is the input soft.o"),
        (["-Map=c.o", "-o", "out", "c.o"], "cannot write c.o: it is the input c.o"),
        (["-o", "lib.a", "a.o", "lib.a"], "cannot write lib.a: it is the input lib.a"),
    ]
    keep = {f: open(os.path.join(d, f), "rb").read() for f in ("a.o", "c.o", "lib.a")}
    for args, msg in same:
        n += expect("files same %r" % args, args, d, 1, err(msg))
        for f, data in keep.items():
            with open(os.path.join(d, f), "rb") as fh:
                if fh.read() != data:
                    fail("files same %r" % args, "%s was changed" % f)
        if os.path.lexists(os.path.join(d, "b.out")) or \
                os.path.lexists(os.path.join(d, "out")):
            fail("files same %r" % args, "an output was written")
        if not os.path.islink(os.path.join(d, "soft.o")) or \
                os.stat(os.path.join(d, "hard.o")).st_ino != os.stat(os.path.join(d, "c.o")).st_ino:
            fail("files same %r" % args, "a link to the input was replaced")
    # The same with an existing map file: it stays as it is.
    write(d, "b.out", b"old")
    n += expect("files same existing", ["-Map=b.out", "-o", "./b.out", "a.o"], d, 1,
                err("cannot write b.out: it is also the output ./b.out"))
    with open(os.path.join(d, "b.out"), "rb") as fh:
        if fh.read() != b"old":
            fail("files same existing", "b.out was changed")
    os.unlink(os.path.join(d, "b.out"))
    # An existing output is replaced: also a read-only one, and a symbolic link is
    # replaced, not followed.
    write(d, "out", b"old")
    os.chmod(os.path.join(d, "out"), 0o444)
    write(d, "target", b"keep")
    os.symlink("target", os.path.join(d, "link"))
    n += expect("files replace", ["-o", "out", "a.o"], d, 0, "")
    n += expect("files replace link", ["-o", "link", "a.o"], d, 0, "")
    with open(os.path.join(d, "target"), "rb") as f:
        if f.read() != b"keep" or os.path.islink(os.path.join(d, "link")):
            fail("files replace link", "the link was followed")
    with open(os.path.join(d, "out"), "rb") as f:
        if f.read(4) != b"\x7fELF":
            fail("files replace", "the output was not replaced")
    # The output is made with mode 0777 less the umask.
    old = os.umask(0o022)
    os.unlink(os.path.join(d, "out"))
    n += expect("files mode", ["-o", "out", "-Map=out.map", "a.o"], d, 0, "", both=False)
    os.umask(old)
    if stat.S_IMODE(os.stat(os.path.join(d, "out")).st_mode) != 0o755 or \
            stat.S_IMODE(os.stat(os.path.join(d, "out.map")).st_mode) != 0o644:
        fail("files mode", "output or map mode is not 0755/0644 under umask 022")
    # The memory limit: a 60 MiB object read five times exceeds the 256 MiB arena.
    write(d, "huge.o", huge_object(60 * 1024 * 1024))
    n += expect("files memory limit", ["-o", "out"] + ["huge.o"] * 5, d, 1,
                err("memory limit of 268435456 bytes exceeded"))
    print("slopld-test: %d file cases" % n)


def huge_object(size):
    """A valid object with an exit-0 _start and a .rodata of `size` zero bytes."""
    o = ew.exit_object()
    o.sec(".rodata", ew.SHT_PROGBITS, ew.SHF_ALLOC, bytes(size))
    return o.build().bytes()


def run_limits():
    """The limits of ld.h and elfobj.h: the largest accepted, the next refused."""
    d = os.path.join(SCRATCH, "limits")
    os.makedirs(d)
    write(d, "a.o", good().bytes())
    o = ew.Obj()
    o.sec(".text", ew.SHT_PROGBITS, ew.SHF_ALLOC | ew.SHF_EXECINSTR, b"\x90")
    write(d, "e.o", o.build().bytes())
    n = 0
    n += expect("limits 4096 inputs", ["-o", "out", "a.o"] + ["e.o"] * 4095, d, 0, "")
    n += expect("limits 4097 inputs", ["-o", "out", "a.o"] + ["e.o"] * 4096, d, 1,
                err("more than 4096 input files"))
    wraps = ["--wrap=w%d" % i for i in range(257)]
    n += expect("limits 256 wraps", wraps[:256] + ["-o", "out", "a.o"], d, 0, "")
    n += expect("limits 257 wraps", wraps + ["-o", "out", "a.o"], d, 1,
                err("more than 256 --wrap options"))
    n += expect("limits wrap twice", ["--wrap=f", "--wrap=g", "--wrap", "f", "-o", "out",
                                      "a.o"], d, 1, err("--wrap=f given twice"))
    # Symbols per object: 1,000,000 accepted (all local, all in the output), one more
    # refused before any of them is read.
    for count, ok in ((1000000, True), (1000001, False)):
        o = ew.exit_object()
        glob = o.symbols.pop()
        o.symbols += [ew.Sym("", 0, 0, ew.STB_LOCAL, ew.STT_NOTYPE, 0, 1)] * (count - 2)
        o.symbols.append(glob)
        write(d, "syms.o", o.build().bytes())
        if ok:
            n += expect("limits %d symbols" % count, ["-o", "out", "syms.o"], d, 0, "",
                        timeout=600)
        else:
            n += expect("limits %d symbols" % count, ["-o", "out", "syms.o"], d, 1,
                        err("syms.o: more than 1000000 symbols"))
    os.unlink(os.path.join(d, "syms.o"))
    # Objects: main.o and a chain of archive members, each needing the next.
    for count, ok in ((65535, True), (65536, False)):
        members, idx = [], []
        for i in range(count):
            o = ew.Obj()
            code = b"\xe9\0\0\0\0" if i + 1 < count else b"\xc3"
            t = o.sec(".text", ew.SHT_PROGBITS, ew.SHF_ALLOC | ew.SHF_EXECINSTR, code)
            o.sym("s%d" % i, 0, 0, ew.STB_GLOBAL, ew.STT_FUNC, shndx=t)
            if i + 1 < count:
                u = o.sym("s%d" % (i + 1), bind=ew.STB_GLOBAL)
                o.rela(".text", 1, 4, u, -4)
            members.append(("m%d.o" % i, o.build().bytes()))
            idx.append(("s%d" % i, i))
        write(d, "chain.a", ew.archive(members, idx))
        write(d, "main.o", main_calling("s0").bytes())
        if ok:
            n += expect("limits %d objects" % (count + 1), ["-o", "out", "main.o", "chain.a"],
                        d, 0, "", timeout=600)
        else:
            n += expect("limits %d objects" % (count + 1), ["-o", "out", "main.o", "chain.a"],
                        d, 1, err("chain.a(m65535.o): more than 65536 objects"), timeout=600)
    os.unlink(os.path.join(d, "chain.a"))
    n += run_rescan_bound(d)
    print("slopld-test: %d limit cases" % n)


def run_rescan_bound(d):
    """Archive rescans are bounded (README §12): a chain of 30,000 members whose index
    lists each member before the one that needs it takes one pass per member, and the
    3,000,000 index entries of a symbol nobody wants must not be visited again in each
    pass. Visiting every entry in every pass (9e10 visits) takes about 5 minutes (4e9
    took 14.9 s in the dev container); the bounded rescans take seconds. RESCAN_TIMEOUT,
    the limit per link, leaves room for a slow host."""
    count, junk = 30000, 3000000
    members, idx = [], []
    for i in range(count):
        o = ew.Obj()
        t = o.sec(".text", ew.SHT_PROGBITS, ew.SHF_ALLOC | ew.SHF_EXECINSTR, b"\xc3")
        o.sym("s%d" % i, 0, 1, ew.STB_GLOBAL, ew.STT_FUNC, shndx=t)
        if i > 0:
            o.sym("s%d" % (i - 1), bind=ew.STB_GLOBAL)
        members.append(("m%d.o" % i, o.build().bytes()))
        idx.append(("s%d" % i, i))
    o = ew.Obj()
    t = o.sec(".text", ew.SHT_PROGBITS, ew.SHF_ALLOC | ew.SHF_EXECINSTR, b"\xc3")
    o.sym("unwanted", 0, 1, ew.STB_GLOBAL, ew.STT_FUNC, shndx=t)
    members.append(("junk.o", o.build().bytes()))
    idx += [("unwanted", count)] * junk
    write(d, "rescan.a", ew.archive(members, idx))
    root = ew.exit_object()
    root.sym("s%d" % (count - 1), bind=ew.STB_GLOBAL)
    write(d, "root.o", root.build().bytes())
    global checks
    n = 0
    for tool in (SLOPLD, SLOPLD_UBSAN):
        checks += 1
        name = "limits bounded rescans (%s)" % os.path.basename(tool)
        try:
            got = slopld(["-o", "out", "root.o", "rescan.a"], d, tool, RESCAN_TIMEOUT)
        except subprocess.TimeoutExpired:
            fail(name, "the link took longer than %d seconds" % RESCAN_TIMEOUT)
            continue
        if got != (0, ""):
            fail(name, "expected status 0 and no output, got status %d:\n%s" % got)
            continue
        n += 1
    os.unlink(os.path.join(d, "rescan.a"))
    return int(n == 2)


# ----------------------------------------------------------------------------- main

def main():
    for tool in (SLOPLD, SLOPLD_UBSAN, SLOPARC):
        if not os.access(tool, os.X_OK):
            raise SystemExit("slopld-test: FAIL: %s is not built" % tool)
    os.makedirs(WORK, exist_ok=True)
    names = sorted(f for f in os.listdir(CASES) if f.endswith(".cases"))
    ncases = 0
    for f in names:
        for case in parse_cases(os.path.join(CASES, f)):
            if ONLY and case.name not in ONLY:
                continue
            run_case(case)
            ncases += 1
    print("slopld-test: %d cases from %d files (%d relocations checked against the model)"
          % (ncases, len(names), stats_total["exact"]))
    run_malformed()
    run_archives()
    run_options()
    run_map_reader()
    shutil.rmtree(SCRATCH, ignore_errors=True)
    os.makedirs(SCRATCH)
    try:
        run_files()
        run_limits()
    finally:
        shutil.rmtree(SCRATCH, ignore_errors=True)
    if failures:
        raise SystemExit("slopld-test: FAIL: %d of %d checks (%d skipped)"
                         % (len(failures), checks, len(skipped)))
    print("slopld-test: PASS (%d checks on slopld and slopld-ubsan, %d skipped%s)"
          % (checks, len(skipped), ": " + ", ".join(skipped) if skipped else ""))


if __name__ == "__main__":
    main()
