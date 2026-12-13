#!/usr/bin/env python3
"""Check of the slopcc build (make slopcc-libc; Stage 8 #14i and #14j, D-145, D-147,
docs/slopcc/README.md §15 and §17): that sloplibc, libc-test and every other C
component were built with slopcc's tools alone, as the owners' decision asks (D-095
item 24, batch 8 answer 292.a).

Usage: slopcc_build_check.py DIR, where DIR is the build's directory as
scripts/slopcc-build.sh made it (DIR/toolbin, DIR/commands.rec, the outputs).
Environment: BUILD (where bin/slopcc and the other tools are), SLOPB_SRCS (the sources
the build must compile).

1. The environment. DIR/toolbin, the only PATH of the build, holds exactly the build
   tools slopcc-build.sh lists and no name of a compiler, preprocessor, assembler,
   linker or archiver. In that environment `command -v` finds none of gcc, cc, c89,
   c99, cpp, as, ld, ar (and the other names of FORBIDDEN) nor any program of this
   host's PATH whose name is one of those with a prefix or a version (for example
   x86_64-linux-gnu-gcc-15), while it does find make, so the probe means something.
2. The record. Every command make ran (DIR/commands.rec: every recipe line and every
   $(shell ...) of the Makefile, NUL-terminated) is split into words; no word, nor any
   part of one between `=`, `,` or `:` signs, has a forbidden name as its file name.
   Every command starts with one of ALLOWED_FIRST; every command run through
   scripts/build-step.sh runs slopcc, slopas, sloparc or slopld from BUILD/bin, the
   ELF audit, or scripts/check-no-test-hooks.sh on a program under DIR (the account
   tools' check the GCC build also runs; it uses grep and tr).
3. Completeness. Every object under DIR/obj was written by `slopas -o OBJ OBJ.s` and its
   assembly by `slopcc -S` (or `slopcc -E -P` for a .S file) from one of SLOPB_SRCS;
   every source of SLOPB_SRCS was compiled; every archive under DIR/lib was made by
   `sloparc rcs` from objects under DIR/obj; every program under DIR/bin was linked by
   slopld from inputs under DIR only, and its link map (LOAD lines) names inputs under
   DIR only.
"""

import os
import re
import shlex
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
BUILD = os.path.abspath(os.environ.get("BUILD", os.path.join(ROOT, "build")))
BIN = os.path.join(BUILD, "bin")
TOOLS = {"slopcc": os.path.join(BIN, "slopcc"), "slopas": os.path.join(BIN, "slopas"),
         "sloparc": os.path.join(BIN, "sloparc"), "slopld": os.path.join(BIN, "slopld")}
BUILD_TOOLS = {"sh", "make", "python3", "readelf", "mkdir", "rm", "touch", "sed",
               "dirname", "find", "sort", "grep", "tr"}
# Names whose use would mean a tool other than slopcc's compiled, preprocessed,
# assembled, linked or archived: the owners' list (gcc, cc, cpp, as, ld, ar) and the
# other spellings of the same tools.
FORBIDDEN = ["gcc", "cc", "c89", "c99", "cpp", "as", "gas", "ld", "ar", "ranlib",
             "ld.bfd", "ld.gold", "ld.lld", "lld", "gold", "gcc-ar", "gcc-ranlib",
             "clang", "clang-cpp", "tcc", "g++", "c++", "cc1", "collect2"]
FORBIDDEN_RE = re.compile(r"^(?:[A-Za-z0-9_.+]+-)*(?:%s)(?:-[0-9][0-9.]*)?$" %
                          "|".join(re.escape(n) for n in FORBIDDEN))
BUILD_STEP = os.path.join(ROOT, "scripts", "build-step.sh")
NO_TEST_HOOKS = os.path.join(ROOT, "scripts", "check-no-test-hooks.sh")
ALLOWED_FIRST = {"mkdir", "rm", "touch", "echo", BUILD_STEP, "find", "rustc"}

failures = []


def fail(msg):
    failures.append(msg)
    print("slopcc-libc: FAIL: %s" % msg)


def forbidden_word(word):
    for part in re.split(r"[=,:]", word):
        name = part.rstrip("/").rsplit("/", 1)[-1]
        if name and FORBIDDEN_RE.match(name):
            return name
    return None


def self_test():
    """The matcher on words it must and must not take for a forbidden tool."""
    bad = ["gcc", "cc", "cpp", "as", "ld", "ar", "/usr/bin/gcc", "x86_64-linux-gnu-gcc-15",
           "x86_64-pc-linux-gnu-as", "ld.bfd", "CC=gcc", "-Wl,ld", "llvm-ar", "gcc-ar",
           "/usr/libexec/gcc/x86_64-linux-gnu/15/cc1", "c99"]
    good = ["slopcc", "slopas", "sloparc", "slopld", "-c", "-o", "python3", "sh", "make",
            "readelf", "slopcc/asinsn.c", "libsloplibc.a", "-static", "-Map=x.map", "rcs",
            "class", "alias", "ldd.c"]
    for w in bad:
        if not forbidden_word(w):
            fail("self-test: the matcher misses %s" % w)
    for w in good:
        if forbidden_word(w):
            fail("self-test: the matcher takes %s for a forbidden tool" % w)


def probe(toolbin, name):
    p = subprocess.run(["/bin/sh", "-c", 'command -v "$1"', "sh", name],
                       env={"PATH": toolbin}, stdout=subprocess.PIPE,
                       stderr=subprocess.DEVNULL)
    return p.returncode == 0, p.stdout.decode("utf-8", "replace").strip()


def check_environment(d):
    toolbin = os.path.join(d, "toolbin")
    names = set(os.listdir(toolbin))
    if names != BUILD_TOOLS:
        fail("toolbin holds %s, expected %s" % (sorted(names), sorted(BUILD_TOOLS)))
    for n in sorted(names):
        if forbidden_word(n):
            fail("toolbin holds a forbidden name: %s" % n)
    candidates = set(FORBIDDEN)
    for p in os.environ.get("PATH", "").split(":"):
        if p and os.path.isdir(p):
            candidates.update(n for n in os.listdir(p) if FORBIDDEN_RE.match(n))
    found_on_host = [n for n in sorted(candidates)
                     if subprocess.run(["/bin/sh", "-c", 'command -v "$1"', "sh", n],
                                       stdout=subprocess.DEVNULL,
                                       stderr=subprocess.DEVNULL).returncode == 0]
    for n in sorted(candidates):
        ok, where = probe(toolbin, n)
        if ok:
            fail("the build's PATH finds %s (%s)" % (n, where))
    if not probe(toolbin, "make")[0]:
        fail("the build's PATH does not find make: the probe means nothing")
    print("slopcc-libc: environment: PATH holds only %s; %d forbidden names probed, none "
          "found there (%d of them exist on this host's PATH: %s)" %
          (" ".join(sorted(names)), len(candidates), len(found_on_host),
           " ".join(found_on_host)))


def read_record(d):
    with open(os.path.join(d, "commands.rec"), "rb") as f:
        data = f.read()
    if data and not data.endswith(b"\0"):
        fail("commands.rec does not end with a NUL byte")
    return [c.decode("utf-8", "replace") for c in data.split(b"\0")[:-1]]


def words_of(cmd):
    try:
        # make passes a recipe's backslash-new-lines to the shell, which removes them
        return shlex.split(cmd.replace("\\\n", ""), comments=False, posix=True)
    except ValueError as e:
        fail("cannot split recorded command (%s): %s" % (e, cmd[:300]))
        return []


def main():
    if len(sys.argv) != 2:
        print("usage: slopcc_build_check.py DIR")
        return 2
    d = os.path.abspath(sys.argv[1])
    srcs = os.environ.get("SLOPB_SRCS", "").split()
    if not srcs:
        print("slopcc-libc: FAIL: SLOPB_SRCS is empty (run through make)")
        return 1
    self_test()
    check_environment(d)

    cmds = read_record(d)
    if not cmds:
        fail("no command was recorded")
    def under(p):
        return os.path.abspath(p).startswith(d + os.sep)

    asm_from = {}      # X.s -> source
    obj_from = {}      # X.o -> X.s
    archives = {}      # archive -> members
    links = {}         # program -> inputs
    counts = {"slopcc -S": 0, "slopcc -E -P": 0, "slopas": 0, "sloparc": 0, "slopld": 0,
              "audit": 0, "test-hook checks": 0, "other": 0}
    for cmd in cmds:
        w = words_of(cmd)
        if not w:
            continue
        for word in w:
            bad = forbidden_word(word)
            if bad:
                fail("a recorded command names %s: %s" % (bad, cmd[:300]))
        if w[0] not in ALLOWED_FIRST:
            fail("a recorded command starts with %s: %s" % (w[0], cmd[:300]))
            continue
        if w[0] != BUILD_STEP:
            counts["other"] += 1
            continue
        prog, args = w[2], w[3:]
        if "/" in prog:
            prog = os.path.abspath(prog)
        if prog == TOOLS["slopcc"]:
            if args[:1] == ["-S"] or args[:2] == ["-E", "-P"]:
                mode = "slopcc -S" if args[0] == "-S" else "slopcc -E -P"
                counts[mode] += 1
                if "-o" in args and args.index("-o") + 3 == len(args):
                    asm_from[args[-2]] = args[-1]
                else:
                    fail("slopcc command without -o OUT SOURCE at its end: %s" % cmd)
            else:
                fail("slopcc run neither with -S nor with -E -P: %s" % cmd)
        elif prog == TOOLS["slopas"]:
            counts["slopas"] += 1
            if len(args) == 3 and args[0] == "-o":
                obj_from[args[1]] = args[2]
            else:
                fail("slopas command not of the form -o OBJ ASM: %s" % cmd)
        elif prog == TOOLS["sloparc"]:
            counts["sloparc"] += 1
            if len(args) >= 3 and args[0] == "rcs":
                archives[args[1]] = args[2:]
            else:
                fail("sloparc command not of the form rcs ARCHIVE OBJECTS: %s" % cmd)
        elif prog == TOOLS["slopld"]:
            counts["slopld"] += 1
            if "-o" in args and args.index("-o") + 1 < len(args):
                k = args.index("-o")
                links[args[k + 1]] = args[k + 2:]
            else:
                fail("slopld command without -o: %s" % cmd)
        elif prog == "python3" and args[:1] == ["scripts/elf-audit.py"]:
            counts["audit"] += 1
        elif prog == NO_TEST_HOOKS and len(args) == 1 and under(args[0]):
            counts["test-hook checks"] += 1
        else:
            fail("build-step runs %s, which is none of slopcc's tools: %s" % (prog, cmd))

    objs = []
    for top, _dirs, files in os.walk(os.path.join(d, "obj")):
        objs += [os.path.join(top, f) for f in files if f.endswith(".o")]
    compiled = set()
    for o in sorted(objs):
        s = obj_from.get(o)
        if s is None:
            fail("%s was not written by a recorded slopas command" % o)
            continue
        if s != o[:-2] + ".s":
            fail("%s was assembled from %s" % (o, s))
        src = asm_from.get(s)
        if src is None:
            fail("%s was not written by a recorded slopcc command" % s)
        elif src not in srcs:
            fail("%s was compiled from %s, which is not a source of the build" % (s, src))
        else:
            compiled.add(src)
    for src in srcs:
        if src not in compiled:
            fail("%s was not compiled into an object of the build" % src)
    for name in sorted(os.listdir(os.path.join(d, "lib"))):
        a = os.path.join(d, "lib", name)
        members = archives.get(a)
        if members is None:
            fail("%s was not made by a recorded sloparc command" % a)
        elif not all(under(m) and m in obj_from for m in members):
            fail("%s has members that are not objects of the build" % a)
    progs = [os.path.join(d, "bin", n) for n in sorted(os.listdir(os.path.join(d, "bin")))
             if not n.endswith(".map")]
    for p in progs:
        inputs = links.get(p)
        if inputs is None:
            fail("%s was not linked by a recorded slopld command" % p)
            continue
        if not all(under(i) for i in inputs):
            fail("%s was linked from inputs outside %s: %s" % (p, d, inputs))
        with open(p + ".map", encoding="utf-8", errors="replace") as f:
            loads = [l.split(None, 1)[1].strip() for l in f if l.startswith("LOAD ")]
        if not loads or not all(under(os.path.join(ROOT, l)) for l in loads):
            fail("%s.map loads inputs outside %s: %s" % (p, d, loads))
    print("slopcc-libc: %d recorded commands: %d slopcc -S, %d slopcc -E -P, %d slopas, "
          "%d sloparc, %d slopld, %d ELF audits, %d test-hook checks, %d others (mkdir, "
          "rm, touch, echo, and the Makefile's $(shell) calls); %d objects, %d archives, "
          "%d programs" %
          (len(cmds), counts["slopcc -S"], counts["slopcc -E -P"], counts["slopas"],
           counts["sloparc"], counts["slopld"], counts["audit"], counts["test-hook checks"],
           counts["other"], len(objs), len(archives), len(progs)))
    if failures:
        print("slopcc-libc: FAIL (%d problems)" % len(failures))
        return 1
    print("slopcc-libc: PASS (built by slopcc, slopas, sloparc and slopld only; no "
          "recorded command names a compiler, assembler, linker or archiver)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
