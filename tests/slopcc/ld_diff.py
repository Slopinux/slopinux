#!/usr/bin/env python3
"""Differential test of slopld against GNU ld on the project's real links (make slopld-diff).

The links are taken from the real build, not from a hand-kept list: `make -n -B` (a dry
run that executes nothing) of every ELF-audit stamp and of the toolchain probe prints
the link command of every C program -- every component, every test program, every
UBSan build. Each is linked twice from the same objects and archives:

  - by GNU ld, through the recorded command (`$CC -static -no-pie -nostdlib ...
    -Wl,-Map=... -o ...`), into build/test/slopld/diff/NAME/gnu;
  - by slopld with the same inputs in the same order and the same --wrap options.

Checked for every link (docs/slopcc/README.md §12, "Tests"):

 1. both binaries pass the ELF audit (scripts/elf-audit.py) with their own maps;
 2. both linkers linked the same archive members (the maps' "Archive member included"
    lists, as sets) and the same input sections (file, section name and size);
 3. the output symbol tables define the same global symbols (name, type, binding, size)
    apart from the three GNU ld defines itself (__bss_start, _edata, _end), and the same
    local symbols (name, type, size) apart from those GNU ld drops (local symbols of
    mergeable sections, which it may merge);
 4. the relocation model, on each binary with that binary's own layout (input section
    addresses from its map, symbol addresses from its symbol table): every byte of every
    input section that no relocation touches is the input's byte, and every relocated
    field holds the x86-64 psABI value (S + A, S + A - P) for that layout. GNU ld merges
    mergeable sections, so there a field pointing into one is checked by content
    instead (the string or constant at the address the field gives equals the one the
    input symbol names) and references through a section symbol of a merged section are
    only counted; slopld merges nothing, so its output is checked exactly everywhere;
 5. the thread-local storage: both linkers give the same PT_TLS sizes and alignment and
    the same value (offset in the segment) for every thread-local symbol, so every
    variable has the same offset from the thread pointer. In the model of 4 the thread
    pointer is the end of the segment rounded up to its alignment (x86-64 TLS variant
    II, sloplibc/src/static-tls.c); R_X86_64_TPOFF32 holds S + A - TP, and the
    instruction with a R_X86_64_GOTTPOFF is the local-exec form with S - TP;
 6. slopld's layout: no segment both writable and executable, every LOAD segment
    page-aligned and disjoint from the others, every allocated section inside a LOAD
    segment with its permissions (.tbss, which takes no memory there, apart), the entry
    point in .text, PT_GNU_STACK not executable, and PT_TLS as static-tls.c requires it;
 7. the programs in RUNS (harmless ones that only compute and print) run from both
    binaries with the same arguments, standard input and environment and give the same
    output and exit status.

What this proves: slopld copies, places and relocates every byte as the psABI demands
for the layout it chose, resolves symbols and pulls archive members as GNU ld does on
every real link, and produces binaries the audit accepts and that behave the same in the
runs. What it does not prove: that every program behaves the same in every run (the
whole-component suites with slopld-linked binaries are sub-items 14i and 14j), nor
anything about inputs the build does not contain (slopld-test and slopld-fuzz cover
those).

At least MIN_LINKS links must be found, so the test cannot shrink silently.
"""

import os
import re
import shlex
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
import elfread  # noqa: E402
import limits  # noqa: E402
import linkmap  # noqa: E402

BUILD = os.environ.get("BUILD", os.path.join(ROOT, "build"))
# The slopcc, slopas, slopld and sloparc under test: build/bin's, or stage 2's with
# SLOPCC_TOOLS (14m, make slopcc-stage2-suites); their UBSan builds stay build/bin's.
TOOLS_DIR = os.environ.get("SLOPCC_TOOLS") or os.path.join(BUILD, "bin")
CC = os.environ.get("CC", "gcc")
MAKE = os.environ.get("MAKE", "make")
PYTHON = sys.executable
SLOPLD = os.path.join(TOOLS_DIR, "slopld")
WORK = os.path.join(BUILD, "test", "slopld", "diff")
TIMEOUT = 300
RUN_TIMEOUT = limits.limit("slopld-diff run")
MIN_LINKS = 79
LDFLAGS = {"-static", "-no-pie", "-nostdlib", "-nostartfiles", "-nodefaultlibs"}
GNU_DEFINED = {"__bss_start", "_edata", "_end"}
PAGE = 0x1000

# Programs run from both binaries: (binary, arguments, stdin). They only compute and
# print (AGENTS.md section 7): no init, mount, reboot, network or process control.
SOURCES = ["slophello/slophello.c", "sloplibc/src/printf.c", "slopcc/sexpr.c",
           "slopcc/ldwrite.c", "slopsh/parse.c"]
CC_INCLUDES = ["-Isloplibc/include", "-Isloplibc/arch/x86_64", "-Islopinit", "-Isloplogd"]
# Output that legitimately differs between runs is normalised: slopcrypto-test prints
# its throughput.
NORMALISE = [(re.compile(rb"in \d+ us: [0-9.]+ MB/s"), b"in N us: N MB/s")]
# The x86-64 emulation of an arm64 Mac (Rosetta, docs/DEPENDENCIES.md D-070) refuses
# some GNU ld layouts (a bss-only segment that does not start on a page); such a run of
# the GNU binary is a counted SKIP line naming the run. CI runs on x86-64, where it is
# compared like every other run.
EMULATOR_REFUSAL = b"rosetta error:"
RUNS = [("slophello", [], b""),
        ("toolchain-probe", [], b""),
        ("slopcrypto-test", [], b""),
        ("slopcrypto-test-ubsan", [], b""),
        ("ratelimit-test", [], b""),
        ("ratelimit-test-ubsan", [], b""),
        ("slopnet-parser-test", ["unit"], b""),
        ("slopnet-parser-test", ["fuzz", "3000"], b""),
        ("resolv-test", ["unit"], b""),
        ("resolv-test", ["fuzz", "3000"], b""),
        ("slopcc", ["-fsyntax-only", "-Iinclude-missing", "missing.c"], b"")]
for _src in SOURCES:
    RUNS.append(("slopcc", ["-E"] + CC_INCLUDES + [_src], b""))
    RUNS.append(("slopcc", ["--dump-types"] + CC_INCLUDES + [_src], b""))
    RUNS.append(("slopcc-ubsan", ["--dump-types"] + CC_INCLUDES + [_src], b""))


def make_env():
    env = dict(os.environ)
    for k in ("MAKEFLAGS", "MFLAGS", "MAKELEVEL", "MAKEOVERRIDES"):
        env.pop(k, None)
    return env


def fail(msg):
    raise SystemExit("slopld-diff: FAIL: " + msg)


def link_commands():
    """(name, inputs, wraps, words) of every C link of an audited binary."""
    db = subprocess.run([MAKE, "-pq"], cwd=ROOT, env=make_env(), stdout=subprocess.PIPE,
                        stderr=subprocess.DEVNULL, timeout=TIMEOUT)
    stamp = re.compile(r"^(%s/\.audit-[^:\s$]+):" % re.escape(BUILD), re.M)
    targets = sorted(set(stamp.findall(db.stdout.decode("utf-8", "replace"))))
    if not targets:
        fail("make -pq lists no ELF-audit stamps under %s" % BUILD)
    targets.append(os.path.join(BUILD, "bin", "toolchain-probe"))
    # They are built already, as prerequisites of slopld-diff: building them here would race
    # with the make that runs this test beside other suites.
    rules = re.findall(r"^(?:slopld-diff|all): (.*)$", db.stdout.decode("utf-8", "replace"),
                       re.M)
    missing = set(targets) - {w for r in rules for w in r.split()}
    if missing:
        fail("not prerequisites of the Makefile's slopld-diff: %s" % " ".join(sorted(missing)))
    dry = subprocess.run([MAKE, "-n", "-B"] + targets, cwd=ROOT, env=make_env(),
                         stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=TIMEOUT)
    if dry.returncode != 0:
        fail("make -n -B of the audit stamps failed:\n" + dry.stderr.decode("utf-8", "replace"))
    text = dry.stdout.decode("utf-8", "replace").replace("\\\n", " ")
    links = {}
    for line in text.splitlines():
        if "-nodefaultlibs" not in line:
            continue
        words = shlex.split(line)
        if CC not in words:
            fail("link command without %s: %s" % (CC, line))
        words = words[words.index(CC):]
        out, inputs, wraps, i = None, [], [], 1
        while i < len(words):
            w = words[i]
            if w == "-o":
                out = words[i + 1]
                i += 2
                continue
            if w.startswith("-Wl,"):
                for item in w[4:].split(","):
                    if item.startswith("--wrap="):
                        wraps.append(item[7:])
                    elif not item.startswith("-Map="):
                        fail("unknown linker option %s in: %s" % (item, line))
            elif w in LDFLAGS:
                pass
            elif w.startswith("-"):
                fail("unknown option %s in: %s" % (w, line))
            else:
                inputs.append(w)
            i += 1
        if out is None or not inputs:
            fail("cannot parse link command: %s" % line)
        links[os.path.basename(out)] = (inputs, wraps, words)
    return [(name,) + links[name] for name in sorted(links)]


def run(cmd, **kw):
    return subprocess.run(cmd, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                          timeout=TIMEOUT, **kw)


def audit(binary, mapfile):
    p = run([PYTHON, os.environ.get("ELF_AUDIT", "scripts/elf-audit.py"), "--map", mapfile, binary])
    if p.returncode != 0:
        return "ELF audit failed:\n" + p.stdout.decode("utf-8", "replace")
    return None


class Objects:
    """Input objects by the name a map gives them: FILE or ARCHIVE(MEMBER)."""

    def __init__(self, base=ROOT):
        self.base = base
        self.cache = {}
        self.archives = {}

    def get(self, where):
        if where in self.cache:
            return self.cache[where]
        m = re.match(r"^(.*)\(([^()/]*)\)$", where)
        if m:
            arch = m.group(1)
            if arch not in self.archives:
                with open(os.path.join(self.base, arch), "rb") as f:
                    members, _ = elfread.read_archive(f.read(), arch)
                self.archives[arch] = dict(members)
            data = self.archives[arch][m.group(2)]
        else:
            with open(os.path.join(self.base, where), "rb") as f:
                data = f.read()
        obj = elfread.Elf(data, where)
        self.cache[where] = obj
        return obj


ALLOC_OUT = (".text", ".rodata", ".data", ".bss", ".tdata", ".tbss")
TLS_RELOCS = (elfread.R_X86_64_GOTTPOFF, elfread.R_X86_64_TPOFF32)


def layout_of(lmap):
    """{(where, section name, occurrence): address} of the allocated input sections."""
    seen, out = {}, {}
    for osec, name, addr, size, where in lmap.sections:
        if osec not in ALLOC_OUT or where.startswith("COMMON") or name == "COMMON":
            continue
        k = (where, name)
        n = seen.get(k, 0)
        seen[k] = n + 1
        out[(where, name, n)] = (addr, size)
    return out


def sec_key(obj, sec):
    n = sum(1 for s in obj.sections[:sec.index] if s.name == sec.name)
    return (obj.name, sec.name, n)


def thread_pointer(b):
    """Where the thread pointer lies relative to the initial image in binary `b`: at the
    end of the PT_TLS segment, its size rounded up to its alignment."""
    p = b.tls()
    if p is None:
        return None
    align = max(p.align, 1)
    return p.vaddr + (p.memsz + align - 1) // align * align


def local_exec(code):
    """The three bytes before the field of `mov x@gottpoff(%rip), %reg` or `add ...` after
    the rewrite to local-exec: `mov $x@tpoff, %reg`; `lea x@tpoff(%reg), %reg`, or `add
    $x@tpoff, %reg` for %rsp and %r12. None for any other instruction."""
    rex, op, modrm = code
    if rex not in (0x48, 0x4C) or modrm & 0xC7 != 0x05:
        return None
    reg = (rex & 4) * 2 + (modrm >> 3 & 7)
    if op == 0x8B:
        return bytes([0x48 + reg // 8, 0xC7, 0xC0 + reg % 8])
    if op == 0x03 and reg % 8 == 4:
        return bytes([0x48 + reg // 8, 0x81, 0xC0 + reg % 8])
    if op == 0x03:
        return bytes([0x48 + 5 * (reg // 8), 0x8D, 0x80 + 9 * (reg % 8)])
    return None


def expected_value(rtype, S, A, P, TP=None):
    """(value as the field holds it, fits) for one relocation: the psABI calculation
    modulo 2^64, the result read as unsigned (R_X86_64_32) or signed (32S, PC32,
    PLT32) 64-bit number for the range check, as GNU ld and lld do."""
    M = 2**64
    if rtype == elfread.R_X86_64_64:
        return (S + A) % M, True
    if rtype == elfread.R_X86_64_32:
        v = (S + A) % M
        return v & 0xFFFFFFFF, v < 2**32
    if rtype in (elfread.R_X86_64_32S, elfread.R_X86_64_PC32, elfread.R_X86_64_PLT32):
        v = (S + A - (0 if rtype == elfread.R_X86_64_32S else P)) % M
        sv = v - M if v >= 2**63 else v
        return v & 0xFFFFFFFF, -2**31 <= sv < 2**31
    if rtype in TLS_RELOCS:
        # A R_X86_64_GOTTPOFF's addend (-4) places the field in the instruction.
        v = S - TP + (A if rtype == elfread.R_X86_64_TPOFF32 else A + 4)
        return v % 2**32, -2**31 <= v < 2**31
    raise ValueError("relocation type %d" % rtype)


def field_target(rtype, field, A, P):
    """The S that a field's value implies (inverse of expected_value)."""
    if rtype == elfread.R_X86_64_64:
        return (field - A) & (2**64 - 1)
    if rtype == elfread.R_X86_64_32:
        return field - A
    v = field - 2**32 if field >= 2**31 else field
    if rtype == elfread.R_X86_64_32S:
        return v - A
    return v - A + P


def entity(sec, off):
    """Bytes of a mergeable input section from offset `off` to the end of the string or
    constant it is in (a merged copy keeps at least that much)."""
    width = max(1, sec.entsize)
    if sec.flags & elfread.SHF_STRINGS:
        end = off
        while end + width <= len(sec.data) and sec.data[end:end + width] != b"\0" * width:
            end += width
        return sec.data[off:end + width]
    return sec.data[off:(off // width + 1) * width]


def merged(obj, sec, gnu):
    """True if GNU ld may have merged input section `sec` (mergeable and without
    relocations of its own: GNU ld does not merge a section that has relocations)."""
    return gnu and bool(sec.flags & elfread.SHF_MERGE) and not obj.relas(sec.index)


def check_model(binary, lmap, objects, wraps, gnu, stats):
    """Check 4 on one binary; returns a list of problems."""
    problems = []
    layout = layout_of(lmap)
    out_syms = {}
    for y in binary.symbols:
        if y.name and y.type != elfread.STT_FILE and y.shndx != elfread.SHN_UNDEF:
            if y.bind != elfread.STB_LOCAL or y.name not in out_syms:
                out_syms[y.name] = binary.address(y)
    TP = thread_pointer(binary)
    wrapped = {"__real_" + w: w for w in wraps}
    wrapped.update({w: "__wrap_" + w for w in wraps})
    for (where, name, n), (addr, size) in layout.items():
        obj = objects.get(where)
        secs = [s for s in obj.sections if s.name == name]
        if n >= len(secs):
            problems.append("%s: no input section %s" % (where, name))
            continue
        sec = secs[n]
        if sec.size != size and not merged(obj, sec, gnu):
            problems.append("%s: section %s has size %#x in the map, %#x in the input"
                            % (where, name, size, sec.size))
            continue
        relas = obj.relas(sec.index)
        if sec.type != elfread.SHT_NOBITS and not merged(obj, sec, gnu):
            got = bytearray(binary.read(addr, sec.size))
            want = bytearray(sec.data)
            for r in relas:
                width = 8 if r.type == elfread.R_X86_64_64 else 4
                if r.type == elfread.R_X86_64_GOTTPOFF:
                    if not sec.flags & elfread.SHF_EXECINSTR:
                        problems.append("%s: %s+%#x: R_X86_64_GOTTPOFF outside code"
                                        % (where, name, r.offset))
                    at = slice(max(r.offset - 3, 0), r.offset)
                    if bytes(got[at]) != local_exec(bytes(want[at])):
                        problems.append("%s: %s+%#x: %s became %s, not its local-exec form"
                                        % (where, name, r.offset, want[at].hex(),
                                           got[at].hex()))
                    got[at] = want[at] = b"\0" * 3
                got[r.offset:r.offset + width] = b"\0" * width
                want[r.offset:r.offset + width] = b"\0" * width
            if got != want:
                at = next(i for i in range(len(got)) if got[i] != want[i])
                problems.append("%s: section %s: byte %#x differs from the input"
                                % (where, name, at))
                continue
            stats["bytes"] += sec.size
        for r in relas:
            P = addr + r.offset
            width = 8 if r.type == elfread.R_X86_64_64 else 4
            field = int.from_bytes(binary.read(P, width), "little")
            sym = obj.symbols[r.sym]
            A = r.addend
            if sym.bind != elfread.STB_LOCAL:
                target = wrapped.get(sym.name, sym.name) if sym.shndx == 0 else sym.name
                if target not in out_syms:
                    problems.append("%s: %s: symbol %s missing from the output"
                                    % (where, name, target))
                    continue
                S = out_syms[target]
            elif sym.shndx == elfread.SHN_ABS:
                S = sym.value
            else:
                tsec = obj.sections[sym.shndx]
                if merged(obj, tsec, gnu):
                    if sym.type == elfread.STT_SECTION:
                        # Through the section symbol: the addend is the offset in the
                        # input section, which GNU ld maps; checkable for absolute
                        # relocations only (a PC-relative addend also holds the
                        # distance from the field to the end of the instruction).
                        if r.type == elfread.R_X86_64_PC32 or r.type == elfread.R_X86_64_PLT32:
                            stats["unverifiable"] += 1
                            continue
                        S = field_target(r.type, field, 0, P)
                        want = entity(tsec, A)
                    else:
                        S = field_target(r.type, field, A, P)
                        want = entity(tsec, sym.value)
                    if binary.read(S, len(want)) != want:
                        problems.append("%s: %s+%#x: the merged constant differs"
                                        % (where, name, r.offset))
                    stats["by_content"] += 1
                    continue
                key = sec_key(obj, tsec)
                if key not in layout:
                    problems.append("%s: %s+%#x: target section %s not in the map"
                                    % (where, name, r.offset, tsec.name))
                    continue
                S = layout[key][0] + sym.value
            if r.type in TLS_RELOCS and TP is None:
                problems.append("%s: %s+%#x: no PT_TLS segment" % (where, name, r.offset))
                continue
            value, fits = expected_value(r.type, S, A, P, TP)
            if not fits:
                problems.append("%s: %s+%#x: the psABI value does not fit" % (where, name, r.offset))
            elif value != field:
                problems.append("%s: %s+%#x: %s holds %#x, the psABI value is %#x"
                                % (where, name, r.offset, elfread.RELOC_NAMES.get(r.type),
                                   field, value))
            else:
                stats["exact"] += 1
        if len(problems) > 20:
            break
    return problems


def compare_tls(a, b):
    """Check 5: the same thread-local storage in two links of the same inputs."""
    def what(e):
        p = e.tls()
        return (p and (p.filesz, p.memsz, p.align),
                sorted((y.name, y.value, y.size) for y in e.symbols
                       if y.type == elfread.STT_TLS))
    (pa, sa), (pb, sb) = what(a), what(b)
    problems = []
    if pa != pb:
        problems.append("PT_TLS (file size, size, alignment) differs: GNU ld %s, slopld %s"
                        % (pa, pb))
    if sa != sb:
        problems.append("thread-local symbols differ: GNU ld %s, slopld %s"
                        % ([x for x in sa if x not in sb][:5], [x for x in sb if x not in sa][:5]))
    return problems


def check_tls(b):
    """What sloplibc/src/static-tls.c needs of PT_TLS, and that the segment is exactly the
    two thread-local sections."""
    problems = []
    secs = [s for s in b.sections if s.flags & elfread.SHF_TLS]
    p = b.tls()
    if p is None:
        return ["thread-local sections without PT_TLS"] if secs else []
    if not secs:
        return ["PT_TLS without a thread-local section"]
    if p.flags != 4 or p.align == 0 or p.align & (p.align - 1) or p.vaddr % p.align:
        problems.append("PT_TLS flags, alignment or address: %d, %#x, %#x"
                        % (p.flags, p.align, p.vaddr))
    if p.filesz > p.memsz:
        problems.append("PT_TLS file size larger than its size")
    if p.filesz and not any(q.type == elfread.PT_LOAD and q.flags & 4 and
                            q.vaddr <= p.vaddr and
                            p.vaddr + p.filesz <= q.vaddr + q.filesz and
                            p.offset - q.offset == p.vaddr - q.vaddr for q in b.phdrs):
        problems.append("the initial image of PT_TLS is not in a LOAD segment's file bytes")
    if secs[0].addr != p.vaddr or p.memsz != secs[-1].addr + secs[-1].size - p.vaddr or \
            p.filesz != sum(s.size for s in secs if s.type != elfread.SHT_NOBITS) or \
            p.align != max(s.align for s in secs) or \
            [s.name for s in secs] not in ([".tdata"], [".tbss"], [".tdata", ".tbss"]):
        problems.append("PT_TLS is not its sections .tdata and .tbss")
    return problems


def check_layout(b):
    """Check 6 on a slopld binary."""
    problems = check_tls(b)
    loads = [p for p in b.phdrs if p.type == elfread.PT_LOAD]
    stack = [p for p in b.phdrs if p.type == elfread.PT_GNU_STACK]
    if len(stack) != 1 or stack[0].flags & 1:
        problems.append("PT_GNU_STACK missing or executable")
    for p in loads:
        if p.flags & 2 and p.flags & 1:
            problems.append("a writable and executable segment at %#x" % p.vaddr)
        if p.vaddr % PAGE or p.offset % PAGE or p.align < PAGE:
            problems.append("segment at %#x not page-aligned" % p.vaddr)
    spans = sorted((p.vaddr, p.vaddr + (p.memsz + PAGE - 1) // PAGE * PAGE) for p in loads)
    for (a0, a1), (b0, _) in zip(spans, spans[1:]):
        if b0 < a1:
            problems.append("segments overlap at %#x" % b0)
    for s in b.sections:
        if not s.flags & elfread.SHF_ALLOC or s.size == 0:
            continue
        if s.flags & elfread.SHF_TLS and s.type == elfread.SHT_NOBITS:
            continue
        holder = [p for p in loads if p.vaddr <= s.addr and s.addr + s.size <= p.vaddr + p.memsz]
        if len(holder) != 1:
            problems.append("section %s is not in exactly one segment" % s.name)
            continue
        p = holder[0]
        want = 4 | (2 if s.flags & elfread.SHF_WRITE else 0) | (1 if s.flags & elfread.SHF_EXECINSTR else 0)
        if p.flags != want:
            problems.append("section %s in a segment with flags %d" % (s.name, p.flags))
    text = b.section(".text")
    if text is None or not text.addr <= b.entry < text.addr + text.size:
        problems.append("entry point not in .text")
    return problems


def symbol_sets(b, gnu):
    glob, loc = set(), []
    for y in b.symbols[1:]:
        if y.type == elfread.STT_SECTION:
            continue
        if y.bind == elfread.STB_LOCAL and y.type != elfread.STT_FILE:
            loc.append((y.name, y.type, y.size))
        elif y.bind != elfread.STB_LOCAL:
            if gnu and y.name in GNU_DEFINED:
                continue
            glob.add((y.name, y.type, y.bind, y.size))
        else:
            loc.append((y.name, y.type, y.size))
    return glob, sorted(loc)


def merge_locals(objects, lmap):
    """Local symbols of mergeable sections (GNU ld drops them from its output)."""
    names = []
    for where in {w for _, _, _, _, w in lmap.sections}:
        try:
            obj = objects.get(where)
        except (OSError, KeyError, ValueError):
            continue
        for y in obj.symbols[1:obj.first_global]:
            if (y.type != elfread.STT_SECTION and y.shndx < 0xFF00 and y.shndx != 0
                    and obj.sections[y.shndx].flags & elfread.SHF_MERGE):
                names.append((y.name, y.type, y.size))
    return names


def run_program(binary, args, stdin, tag):
    d = os.path.join(WORK, "run", tag)
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(d)
    args = [os.path.join(ROOT, a) if a in SOURCES else
            "-I" + os.path.join(ROOT, a[2:]) if a.startswith("-I") else a for a in args]
    try:
        p = subprocess.run([binary] + args, cwd=d, input=stdin, stdout=subprocess.PIPE,
                           stderr=subprocess.PIPE, timeout=RUN_TIMEOUT,
                           env={"PATH": "/nonexistent", "SLOP_TEST": "1"})
    except subprocess.TimeoutExpired:
        return ("timeout", b"", b"")
    out, err = p.stdout, p.stderr
    for pattern, repl in NORMALISE:
        out, err = pattern.sub(repl, out), pattern.sub(repl, err)
    return (p.returncode, out, err)


def main():
    if not os.access(SLOPLD, os.X_OK):
        fail("%s is not built" % SLOPLD)
    links = link_commands()
    if len(links) < MIN_LINKS:
        fail("only %d link commands found, expected at least %d" % (len(links), MIN_LINKS))
    os.makedirs(WORK, exist_ok=True)
    objects = Objects()
    failures = tls_links = 0
    totals = {"exact": 0, "by_content": 0, "unverifiable": 0, "bytes": 0}
    gnu_totals = {"exact": 0, "by_content": 0, "unverifiable": 0, "bytes": 0}
    built = {}
    for name, inputs, wraps, words in links:
        d = os.path.join(WORK, name)
        shutil.rmtree(d, ignore_errors=True)
        os.makedirs(d)
        gnu, slop = os.path.join(d, "gnu"), os.path.join(d, "slopld")
        # Rebuild the GNU command: the recorded one with our output and map.
        gcmd, i = [CC], 1
        while i < len(words):
            w = words[i]
            if w == "-o":
                gcmd += ["-o", gnu]
                i += 2
                continue
            if w.startswith("-Wl,"):
                items = ["-Map=" + gnu + ".map" if x.startswith("-Map=") else x
                         for x in w[4:].split(",")]
                w = "-Wl," + ",".join(items)
            gcmd.append(w)
            i += 1
        problems = []
        p = run(gcmd)
        if p.returncode != 0:
            problems.append("GNU link failed: " + p.stderr.decode("utf-8", "replace"))
        scmd = [SLOPLD, "-static"] + ["--wrap=" + w for w in wraps] + \
               ["-Map=" + slop + ".map", "-o", slop] + inputs
        p = run(scmd)
        if p.returncode != 0:
            problems.append("slopld failed: " + p.stderr.decode("utf-8", "replace"))
        if not problems:
            for b in (gnu, slop):
                a = audit(b, b + ".map")
                if a:
                    problems.append("%s: %s" % (os.path.basename(b), a))
        if not problems:
            gmap, smap = linkmap.parse(gnu + ".map"), linkmap.parse(slop + ".map")
            gb = elfread.Elf(open(gnu, "rb").read(), gnu)
            sb = elfread.Elf(open(slop, "rb").read(), slop)
            if {m for m, _, _ in gmap.pulled} != {m for m, _, _ in smap.pulled}:
                problems.append("different archive members linked")
            if gmap.loads != smap.loads:
                problems.append("different LOAD lines")

            def secset(lm, b_is_gnu):
                out = set()
                for o, n, _, size, w in lm.sections:
                    if o in ALLOC_OUT and n != "COMMON":
                        obj = objects.get(w)
                        sec = [s for s in obj.sections if s.name == n][0]
                        out.add((w, n, sec.size if merged(obj, sec, b_is_gnu) else size))
                return out
            if secset(gmap, True) != secset(smap, False):
                problems.append("different input sections linked: %s"
                                % sorted(secset(gmap, True) ^ secset(smap, False))[:5])
            gg, gl = symbol_sets(gb, True)
            sg, sl = symbol_sets(sb, False)
            if gg != sg:
                problems.append("different global symbols: %s" % sorted(gg ^ sg)[:5])
            dropped = set(merge_locals(objects, smap))
            sl2 = [x for x in sl if x not in dropped]
            gl2 = [x for x in gl if x not in dropped]
            if sl2 != gl2:
                diff = sorted(set(sl2) ^ set(gl2))[:5]
                problems.append("different local symbols: %s" % diff)
            problems += compare_tls(gb, sb)
            tls_links += sb.tls() is not None
            problems += ["gnu: " + x for x in check_model(gb, gmap, objects, wraps, True, gnu_totals)]
            problems += ["slopld: " + x for x in check_model(sb, smap, objects, wraps, False, totals)]
            problems += ["slopld layout: " + x for x in check_layout(sb)]
            built[name] = (gnu, slop)
        if problems:
            failures += 1
            print("slopld-diff: %s: FAIL" % name)
            for x in problems[:10]:
                print("    " + x)
        else:
            print("slopld-diff: %s: ok (%d inputs)" % (name, len(inputs)))
    runs_ok = emulator = 0
    for n, (prog, args, stdin) in enumerate(RUNS):
        if prog not in built:
            failures += 1
            print("slopld-diff: run %s: FAIL: %s is not in the link corpus" % (prog, prog))
            continue
        gnu, slop = built[prog]
        rg = run_program(gnu, args, stdin, "%d-gnu" % n)
        rs = run_program(slop, args, stdin, "%d-slopld" % n)
        if rg[2].startswith(EMULATOR_REFUSAL) and not rs[2].startswith(EMULATOR_REFUSAL):
            emulator += 1
            print("slopld-diff: run %s %s: SKIP: the GNU-linked program cannot run here "
                  "(%s), only CI compares this run; slopld's: status %s"
                  % (prog, " ".join(args), rg[2].strip().decode("utf-8", "replace"), rs[0]))
            continue
        if rg != rs:
            failures += 1
            print("slopld-diff: run %s %s: FAIL: status %s/%s, output differs: %s"
                  % (prog, " ".join(args), rg[0], rs[0], rg[1:] != rs[1:]))
        else:
            runs_ok += 1
    if emulator:
        print("slopld-diff: %d run(s) skipped: the GNU-linked program cannot run here" % emulator)
    print("slopld-diff: %d links have a PT_TLS segment" % tls_links)
    print("slopld-diff: %d links, %d runs identical; slopld: %d relocations exact, %d bytes "
          "compared; GNU ld (checks the model): %d exact, %d by content, %d through a "
          "merged section symbol (not checkable)"
          % (len(links), runs_ok, totals["exact"], totals["bytes"], gnu_totals["exact"],
             gnu_totals["by_content"], gnu_totals["unverifiable"]))
    if totals["by_content"] or totals["unverifiable"]:
        fail("slopld output was not checked exactly everywhere")
    if failures:
        fail("%d problem(s)" % failures)
    print("slopld-diff: PASS")


if __name__ == "__main__":
    main()
