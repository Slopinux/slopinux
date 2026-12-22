#!/usr/bin/env python3
"""slopcc's trap-on-undefined-behaviour instrumentation (make slopcc-ubsan-test; 14k,
docs/slopcc/README.md §16, D-150).

1. The options: slopcc accepts the project's UBSAN_FLAGS exactly as the Makefile passes
   them (`-fsanitize=undefined,float-cast-overflow -fsanitize-trap=all`), and refuses
   every sanitizer option it does not implement with a usage error (status 2) that
   names it; a check is never silently left out.

2. The IR dump cases tests/slopcc/ubsan/ir-*.c.in: `--dump-ir` with the flags must
   give exactly NAME.ir (checked by hand), and `-S` with the flags assembly that GNU as
   accepts; on slopcc and slopcc-ubsan.

3. The case programs tests/slopcc/ubsan/NAME.c.in (one per check, the negative cases
   next to the positive ones). Each case is a function introduced by

       CASE(name, slopcc, gcc, plain)

   where `slopcc` is the outcome with the instrumentation (`trap`: stopped by the
   check's ud2, SIGILL; `ok`: runs to completion, status 0; `sigsegv`, `sigfpe`: the
   processor stops it, the check rightly does not fire), `gcc` the outcome of the same
   source built by GCC with the project's CFLAGS and UBSAN_FLAGS (`same`, or the
   differing outcome with the reason in a comment beside it; `skip` where GCC cannot
   build it into a Slopinux program, e.g. it calls libgcc: such a case is inside
   `#ifdef RUNTEST_SLOPCC` and left out of GCC's build), and `plain` the outcome of
   slopcc's build without the instrumentation (a check must make a difference only
   where it traps). Every case runs in its own process. The program is built three
   ways, each linked like the project's programs against sloplibc:
       slopcc -S with UBSAN_FLAGS (slopcc-ubsan must give the same text), GNU as;
       slopcc -S without them;
       GCC with CFLAGS (without -Werror: some cases are constant expressions GCC
       warns about) and UBSAN_FLAGS: the oracle.
   slopcc compiles with RUNTEST_SLOPCC defined, GCC without.

Case inputs are NAME.c.in, never NAME.c: `make analyze` compiles every *.c in the tree.
"""

import os
import re
import shlex
import shutil
import sys

import childrun
import limits

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
BUILD = os.environ.get("BUILD", os.path.join(ROOT, "build"))
# The slopcc, slopas, slopld and sloparc under test: build/bin's, or stage 2's with
# SLOPCC_TOOLS (14m, make slopcc-stage2-suites); their UBSan builds stay build/bin's.
TOOLS_DIR = os.environ.get("SLOPCC_TOOLS") or os.path.join(BUILD, "bin")
SLOPCC = os.path.join(TOOLS_DIR, "slopcc")
# The optimisation options of every slopcc compile (14l, README §18): `make slopcc-opt-suites`
# runs the suites again with SLOPCC_OPT=-O1.
S_OPT = ["-S"] + shlex.split(os.environ.get("SLOPCC_OPT", ""))
SLOPCC_UBSAN = os.path.join(BUILD, "bin", "slopcc-ubsan")
BINARIES = [SLOPCC, SLOPCC_UBSAN]
CC = os.environ.get("CC", "gcc")
CFLAGS = [f for f in shlex.split(os.environ.get("CFLAGS", "")) if f not in ("-MMD", "-MP", "-Werror")]
UBSAN_FLAGS = shlex.split(os.environ.get("UBSAN_FLAGS", "-fsanitize=undefined,float-cast-overflow "
                                         "-fsanitize-trap=all"))
LDFLAGS = shlex.split(os.environ.get("LDFLAGS", "-static -no-pie -nostdlib -nostartfiles "
                                     "-nodefaultlibs"))
START = os.environ.get("SLOPLIBC_START", os.path.join(BUILD, "obj", "sloplibc", "arch",
                                                      "x86_64", "start.o"))
LIBC = os.environ.get("SLOPLIBC_LIB", os.path.join(BUILD, "lib", "libsloplibc.a"))
AS = os.environ.get("AS", "as")
CASES = os.path.join("tests", "slopcc", "ubsan")
SCRATCH = os.path.join(BUILD, "test", "slopcc", "ubsan")
INCLUDES = ["-I", "sloplibc/include", "-I", "sloplibc/arch/x86_64", "-I", CASES]
TIMEOUT = limits.limit("slopcc-ubsan-test")
CASE_RE = re.compile(r"^CASE\((\w+), (trap|ok|sigsegv|sigfpe), (same|trap|ok|sigsegv|sigfpe|skip), "
                     r"(ok|sigsegv|sigfpe|trap)\)", re.M)
CASE_TIMEOUT = 30

checks = 0
failures = 0
timing = childrun.Timing()


def check(ok, what, detail=""):
    global checks, failures
    checks += 1
    if not ok:
        failures += 1
        print("slopcc-ubsan-test: FAIL: %s" % what)
        if detail:
            print("    " + detail.replace("\n", "\n    "))
    return ok


def run(args, timeout=TIMEOUT, cwd=ROOT):
    """A build command: (status, stdout, stderr); childrun.TIMED_OUT on a timeout."""
    rc, out, err, secs = childrun.run_program(args, timeout, cwd=cwd)
    if rc is None:
        return childrun.TIMED_OUT, "", "timed out after %.1f s (limit %d s)" % (secs, timeout)
    return rc, out, err


def read(path):
    with open(os.path.join(ROOT, path), encoding="utf-8", newline="") as f:
        return f.read()


def write(path, data):
    with open(os.path.join(ROOT, path), "w", encoding="utf-8", newline="") as f:
        f.write(data)


# ------------------------------------------------------------------ 1. options

def options(binary, d):
    b = os.path.basename(binary)
    src = os.path.join(d, "opt.c")
    write(src, "int f(int a, int b) { return a + b; }\n")
    plain = os.path.join(d, "opt-plain.s")
    inst = os.path.join(d, "opt-ubsan.s")
    rc, out, err = run([binary, *S_OPT, "-o", plain, src])
    check(rc == 0 and err == "", "%s plain -S" % b, err)
    rc, out, err = run([binary, *S_OPT] + UBSAN_FLAGS + ["-o", inst, src])
    check(rc == 0 and err == "", "%s -S with the project's UBSAN_FLAGS" % b, err)
    if rc == 0:
        text = read(inst)
        check("\tud2\n" in text and "\tjo\t" in text and text != read(plain),
              "%s the flags instrument the addition (jo to a ud2)" % b, text)
    rc, out, err = run([binary, "--dump-ir"] + UBSAN_FLAGS + [src])
    check(rc == 0 and err == "" and "trap" in out, "%s --dump-ir with the flags" % b, err + out)
    # the two items given separately, in the other order, and the trap option first
    sep = os.path.join(d, "opt-sep.s")
    rc, out, err = run([binary, "-fsanitize-trap=all", "-fsanitize=float-cast-overflow",
                        "-fsanitize=undefined", *S_OPT, "-o", sep, src])
    check(rc == 0 and err == "" and read(sep) == read(inst),
          "%s the items as two options give the same text" % b, err)
    # the other modes accept the options (they generate no code)
    rc, out, err = run([binary, "-fsyntax-only"] + UBSAN_FLAGS + [src])
    check(rc == 0 and err == "", "%s -fsyntax-only with the flags" % b, err)
    rc, out, err = run([binary, "-fsanitize-trap=all", *S_OPT, "-o", sep, src])
    check(rc == 0 and err == "" and read(sep) == read(plain),
          "%s -fsanitize-trap=all alone selects no check" % b, err)
    refused = [
        (["-fsanitize=undefined"], "slopcc: -fsanitize needs -fsanitize-trap=all: slopcc has no "
         "sanitizer runtime library, its checks trap (docs/slopcc/README.md §16)\n"),
        (["-fsanitize=float-cast-overflow"], "slopcc: -fsanitize needs -fsanitize-trap=all"),
        (["-fsanitize=address", "-fsanitize-trap=all"],
         "slopcc: sanitizer not supported: slopcc implements only -fsanitize=undefined and "
         "-fsanitize=float-cast-overflow, with -fsanitize-trap=all (docs/slopcc/README.md §16): "
         "-fsanitize=address\n"),
        (["-fsanitize=undefined,shift", "-fsanitize-trap=all"],
         "slopcc: sanitizer not supported: slopcc implements only -fsanitize=undefined and "
         "-fsanitize=float-cast-overflow, with -fsanitize-trap=all (docs/slopcc/README.md §16): "
         "-fsanitize=undefined,shift\n"),
        (["-fsanitize=", "-fsanitize-trap=all"], "slopcc: sanitizer not supported: "),
        (["-fsanitize=undefined,", "-fsanitize-trap=all"], "slopcc: sanitizer not supported: "),
        (["-fsanitize=float-divide-by-zero", "-fsanitize-trap=all"], "slopcc: sanitizer not supported: "),
        (["-fsanitize=bounds-strict", "-fsanitize-trap=all"], "slopcc: sanitizer not supported: "),
        (["-fsanitize=undefined", "-fsanitize-trap=undefined"],
         "slopcc: sanitizer option not supported: slopcc implements only -fsanitize=undefined "
         "and -fsanitize=float-cast-overflow, with -fsanitize-trap=all (docs/slopcc/README.md "
         "§16): -fsanitize-trap=undefined\n"),
        (["-fsanitize=undefined", "-fsanitize-trap"], "slopcc: sanitizer option not supported: "),
        (["-fsanitize=undefined", "-fsanitize-undefined-trap-on-error"],
         "slopcc: sanitizer option not supported: "),
        (["-fsanitize=undefined", "-fsanitize-trap=all", "-fno-sanitize=shift"],
         "slopcc: sanitizer option not supported: "),
        (["-fsanitize=undefined", "-fsanitize-trap=all", "-fsanitize-recover=all"],
         "slopcc: sanitizer option not supported: "),
        (["-fsanitize=undefined", "-fsanitize-trap=all", "-fno-sanitize-recover"],
         "slopcc: sanitizer option not supported: "),
        (["-fsanitize=undefined", "-fsanitize-trap=all", "-fsanitize-coverage=trace-pc"],
         "slopcc: sanitizer option not supported: "),
    ]
    for opts, want in refused:
        out_path = os.path.join(d, "refused.s")
        if os.path.lexists(os.path.join(ROOT, out_path)):
            os.unlink(os.path.join(ROOT, out_path))
        rc, out, err = run([binary, *S_OPT, "-o", out_path] + opts + [src])
        check(rc == 2 and err.startswith(want) and "usage: slopcc" in err and
              not os.path.lexists(os.path.join(ROOT, out_path)),
              "%s refuses %s" % (b, " ".join(opts)),
              "status %d\n--- stderr:\n%s--- expected to start with:\n%s" % (rc, err, want))


# ---------------------------------------------------------------- 2. IR dumps

def ir_cases(binary, d):
    names = sorted(n[:-len(".c.in")] for n in os.listdir(os.path.join(ROOT, CASES))
                   if n.endswith(".c.in") and n.startswith("ir-"))
    for name in names:
        src = os.path.join(CASES, name + ".c.in")
        tag = "%s %s" % (os.path.basename(binary), name)
        want_path = os.path.join(CASES, name + ".ir")
        if not check(os.path.exists(os.path.join(ROOT, want_path)), tag, "no .ir file"):
            continue
        want = read(want_path)
        rc, out, err = run([binary, "--dump-ir"] + UBSAN_FLAGS + [src])
        check(rc == 0 and err == "" and out == want, tag + " --dump-ir",
              "status %d\n--- stderr:\n%s--- stdout:\n%s--- expected:\n%s" % (rc, err, out, want))
        asm = os.path.join(d, name + ".s")
        rc, out, err = run([binary, *S_OPT] + UBSAN_FLAGS + ["-o", asm, src])
        if check(rc == 0 and out == "" and err == "", tag + " -S", "status %d\n%s%s" % (rc, out, err)):
            rc, out, err = run([AS, "--64", "-o", asm + ".o", asm])
            check(rc == 0 and err == "", tag + ": GNU as accepts the assembly", err)
    return len(names)


# ----------------------------------------------------------- 3. case programs

# The floating formats: (name, type, the ubcase.h reader, literal suffix, precision).
FORMATS = (("f", "float", "vf", "f", 24), ("d", "double", "vd", "", 53),
           ("ld", "long double", "vld", "L", 64))


def hexlit(m, e, suffix):
    """The literal of the exact value m * 2^e (m an integer, possibly negative)."""
    if m == 0:
        return "0.0" + suffix
    while m % 2 == 0:
        m //= 2
        e += 1
    return "%s0x%xp%d%s" % ("-" if m < 0 else "", abs(m), e, suffix)


def bound_values(n, signed, p):
    """The values next to the bounds of an n-bit integer in a format of precision p, as
    (m, e, outcome): for a signed type -2^(n-1) - 1 < v < 2^(n-1), for an unsigned one
    -1 < v < 2^n (C17 6.3.1.4p1); each bound itself where it is representable, else the
    nearest representable value beyond it, traps, and the nearest value inside does not."""
    out = []
    if signed:
        top = n - 1
        if n <= p:                  # -(2^(n-1) + 1) is exact
            lm = (1 << top) + 1
            ulp_e = lm.bit_length() - p
            out.append((-lm, 0, "trap"))
            out.append((-(lm << max(0, -ulp_e)) + (1 << max(0, ulp_e)), min(0, ulp_e), "ok"))
        else:                       # no value between -(2^(n-1) + 1) and -2^(n-1)
            out.append((-1, top, "ok"))
            out.append((-((1 << (p - 1)) + 1), top - p + 1, "trap"))
    else:
        top = n
        out.append((-1, 0, "trap"))
        out.append((-(1 << p) + 1, -p, "ok"))
    out.append((1, top, "trap"))
    out.append(((1 << p) - 1, top - p, "ok"))
    return out


def bounds_program():
    """A case program of the exact float-to-integer bounds: every bit-field width 1 to 31,
    signed and unsigned, and int, unsigned, long and unsigned long (and slopcc only, as
    GCC calls libgcc: __int128), from float, double and long double, on both sides of
    both bounds. Its cases are generated, not read from a .c.in file."""
    lines = ['#include "ubcase.h"', "/* generated by tests/slopcc/test_ubsan.py bounds_program() */"]
    late = []
    for fn, ftype, reader, suffix, p in FORMATS:
        targets = [("s%d" % n, n, True, "int") for n in range(1, 32)]
        targets += [("u%d" % n, n, False, "unsigned") for n in range(1, 32)]
        targets += [("int", 32, True, None), ("uint", 32, False, None),
                    ("long", 64, True, None), ("ulong", 64, False, None),
                    ("i128", 128, True, None), ("u128", 128, False, None)]
        for tname, n, signed, base in targets:
            for k, (m, e, want) in enumerate(bound_values(n, signed, p)):
                if ftype == "float" and m == 1 and e >= 128:
                    continue        # 2^128 is beyond float: every float is below it
                name = "%s_%s_%d_%s" % (fn, tname, k, want)
                lit = hexlit(m, e, suffix)
                if base is not None:
                    body = ("{ struct { %s f : %d; } s; s.f = %s(%s); return s.f; }" %
                            (base, n, reader, lit))
                else:
                    ctype = {"int": "int", "uint": "unsigned", "long": "long",
                             "ulong": "unsigned long", "i128": "__int128",
                             "u128": "unsigned __int128"}[tname]
                    body = "{ return (long)(%s)%s(%s); }" % (ctype, reader, lit)
                gcc = "skip" if n == 128 else "same"
                text = "CASE(%s, %s, %s, ok) %s" % (name, want, gcc, body)
                (late if n == 128 else lines).append(text)
    return "\n".join(lines + ["#ifdef RUNTEST_SLOPCC"] + late + ["#endif", ""])


def program_text(src_text, names):
    table = "\n".join('    { "%s", c_%s },' % (n, n) for n in names)
    return (src_text + "\n/* generated by tests/slopcc/test_ubsan.py */\n"
            "struct ubcase_entry { const char *name; long (*fn)(void); };\n"
            "static const struct ubcase_entry ubcase_table[] = {\n" + table + "\n};\n"
            "int main(int argc, char **argv)\n{\n    unsigned long i;\n\n"
            "    if (argc != 2 || ubcase_no_core() != 0)\n        return 2;\n"
            "    for (i = 0; i < sizeof ubcase_table / sizeof ubcase_table[0]; i++)\n"
            "        if (strcmp(ubcase_table[i].name, argv[1]) == 0)\n"
            "            return ubcase_sink(ubcase_table[i].fn());\n"
            "    return 3;\n}\n")


def link(objs, exe):
    return run([CC] + LDFLAGS + ["-o", exe, START] + objs + [LIBC])


def build_slopcc(src, base, flags):
    asm = base + ".s"
    rc, out, err = run([SLOPCC, *S_OPT, "-DRUNTEST_SLOPCC"] + INCLUDES + flags + ["-o", asm, src])
    if rc != 0 or err:
        return "slopcc -S %s: status %d\n%s" % (" ".join(flags), rc, err)
    rc, out, err = run([SLOPCC_UBSAN, *S_OPT, "-DRUNTEST_SLOPCC"] + INCLUDES + flags +
                       ["-o", base + ".ubsan.s", src])
    if rc != 0 or err or read(asm) != read(base + ".ubsan.s"):
        return "slopcc-ubsan -S %s differs from slopcc (status %d)\n%s" % (" ".join(flags), rc, err)
    rc, out, err = run([AS, "--64", "-o", base + ".o", asm])
    if rc != 0:
        return "GNU as rejects slopcc's assembly\n" + err
    rc, out, err = link([base + ".o"], base)
    return None if rc == 0 else "link failed\n" + err


def build_gcc(src, base):
    rc, out, err = run([CC] + CFLAGS + UBSAN_FLAGS + ["-I", CASES, "-c", "-x", "c", "-o",
                                                      base + ".o", src])
    if rc != 0:
        return "gcc failed\n" + err
    rc, out, err = link([base + ".o"], base)
    return None if rc == 0 else "link failed\n" + err


def outcome(exe, name):
    """Run one case in its own process (childrun: no core dump); its outcome."""
    rc, out, err, secs = childrun.run_program([exe, name], CASE_TIMEOUT, cwd=ROOT)
    timing.add(secs)
    return childrun.outcome(rc, secs)


def case_program(name, d, counts, src_text=None):
    if src_text is None:
        src_text = read(os.path.join(CASES, name + ".c.in"))
    cases = CASE_RE.findall(src_text)
    names = [c[0] for c in cases]
    lines = len(re.findall(r"^CASE\(", src_text, re.M))
    if not check(cases and len(cases) == lines and len(set(names)) == len(names),
                 "%s: every CASE line has the form CASE(name, slopcc, gcc, plain), names unique" % name):
        return
    src = os.path.join(d, name + ".c")
    write(src, program_text(src_text, names))
    gsrc = os.path.join(d, name + "-gcc.c")
    write(gsrc, program_text(src_text, [c[0] for c in cases if c[2] != "skip"]))
    base = os.path.join(d, name)
    builds = {}
    for kind, why in (("inst", build_slopcc(src, base + "-inst", UBSAN_FLAGS)),
                      ("plain", build_slopcc(src, base + "-plain", [])),
                      ("gcc", build_gcc(gsrc, base + "-gcc"))):
        if check(why is None, "%s: the %s build" % (name, kind), why or ""):
            builds[kind] = base + "-" + kind
    for case, want, gcc, plain in cases:
        if "inst" in builds:
            got = outcome(builds["inst"], case)
            check(got == want, "%s %s: slopcc with the instrumentation: %s, expected %s" %
                  (name, case, got, want))
            counts[want] = counts.get(want, 0) + 1
        if "plain" in builds:
            got = outcome(builds["plain"], case)
            check(got == plain, "%s %s: slopcc without the instrumentation: %s, expected %s" %
                  (name, case, got, plain))
        if "gcc" in builds and gcc != "skip":
            g = want if gcc == "same" else gcc
            got = outcome(builds["gcc"], case)
            check(got == g, "%s %s: GCC with UBSAN_FLAGS: %s, expected %s" % (name, case, got, g))
            if gcc != "same":
                counts["gcc differs"] = counts.get("gcc differs", 0) + 1
        else:
            counts["gcc skipped"] = counts.get("gcc skipped", 0) + 1
    return len(cases)


def main():
    for b in BINARIES:
        if not os.access(b, os.X_OK):
            print("slopcc-ubsan-test: FAIL: %s is missing; run make slopcc" % b)
            return 1
    for n in os.listdir(os.path.join(ROOT, CASES)):
        if n.endswith(".c"):
            print("slopcc-ubsan-test: FAIL: %s/%s: test inputs are NAME.c.in" % (CASES, n))
            return 1
    shutil.rmtree(os.path.join(ROOT, SCRATCH), ignore_errors=True)
    nir = 0
    for b in BINARIES:
        d = os.path.join(SCRATCH, os.path.basename(b))
        os.makedirs(os.path.join(ROOT, d))
        options(b, d)
        nir = ir_cases(b, d)
    d = os.path.join(SCRATCH, "cases")
    os.makedirs(os.path.join(ROOT, d))
    programs = sorted(n[:-len(".c.in")] for n in os.listdir(os.path.join(ROOT, CASES))
                      if n.endswith(".c.in") and not n.startswith("ir-"))
    only = sys.argv[1:]
    counts = {}
    ncases = 0
    for p in programs:
        if only and p not in only:
            continue
        ncases += case_program(p, d, counts) or 0
    if not only or "float-bounds" in only:
        ncases += case_program("float-bounds", d, counts, bounds_program()) or 0
        programs.append("float-bounds")
    summary = ", ".join("%d %s" % (counts[k], k) for k in sorted(counts))
    print("slopcc-ubsan-test: case runs: %s; %s" % (timing.summary(), childrun.core_note()))
    if failures:
        print("slopcc-ubsan-test: FAIL (%d of %d checks)" % (failures, checks))
        return 1
    print("slopcc-ubsan-test: PASS (%d checks: the options and %d IR dump cases on slopcc and "
          "slopcc-ubsan; %d case programs with %d cases: %s)" %
          (checks, nir, len(programs) if not only else len(only), ncases, summary))
    return 0


if __name__ == "__main__":
    sys.exit(main())
