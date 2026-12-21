#!/usr/bin/env python3
"""slopcc optimisation tests (make slopcc-opt-test; 14l, docs/slopcc/README.md §18).

The three transformations of -O1 (constant folding and propagation, dead-code
elimination, register allocation), each shown on the IR and on the emitted code, the
cases they must leave alone, and the options.

tests/slopcc/opt/NAME.c.in holds a program and lines starting with `//! `:

  //! flags: OPTIONS        added to every compile of the case (e.g. the sanitizer)
  //! golden: OPTIONS       `--dump-ir OPTIONS` must give exactly the section
                            `### OPTIONS` of NAME.ir (checked by hand); OPTIONS -O0 is
                            the unoptimised IR, so the sections show before and after
  //! ir FUNC [OPTIONS] has|lacks REGEX
  //! asm FUNC [OPTIONS] has|lacks REGEX
                            the IR dump of function FUNC (`--dump-ir`) or its assembly
                            (`-S`), compiled with OPTIONS (default -O1), must contain
                            or must not contain a match of REGEX (Python, multi-line)
  //! status: N             the program's exit status (negative: killed by signal -N)

Every program is built by slopcc without optimisation, with -O1 and with -O1 and each
transformation alone (--opt-passes=fold, dce, regalloc, fold,dce), assembled by GNU as
and by slopas (whose object must match GNU as's, compared like slopas-diff does, through
as_elf.py; GNU as takes some operands slopas rejects, e.g. $300 for movb), linked like the project's programs (sloplibc's start.o and libsloplibc.a) and run: each
build must exit with the stated status and write exactly NAME.out. slopcc-ubsan -O1
must give the same assembly as slopcc -O1. RUNNER (e.g. `qemu-x86_64`) runs every
program through an emulator, for hosts that cannot run them directly.

Besides: the options (-O0 is the default, -O and -O1 the same, the last level counts,
every other level refused, --opt-passes only with -O1), and a generated table of
integer and floating expressions on constants, every one of which the folder must
reduce to a constant (none of its operations is left in the -O1 IR) and whose value
must be the unoptimised build's; and floating expressions it must not fold (inexact
or flag-raising ones, D-143's rules), which must stay operations.

The accesses -O1 may not touch (README §14 "Atomic builtins", §18): kept() compares the
IR dumps and the assembly of every case program of slopcc's suites, unoptimised and with
each set of transformations, through optkeep.py; atomics() compiles every __atomic_*
builtin and every read and `=` of an _Atomic object, at every width, with every memory
order, through a pointer, on a global, a volatile and a thread-local object, the result
used and unused, and wants one access of the right width by the right instruction.

Inputs are NAME.c.in, never NAME.c: `make analyze` compiles every *.c in the tree.
"""

import os
import re
import shlex
import subprocess
import sys

import as_elf
import limits
import optkeep

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
BUILD = os.environ.get("BUILD", os.path.join(ROOT, "build"))
# The slopcc, slopas, slopld and sloparc under test: build/bin's, or stage 2's with
# SLOPCC_TOOLS (14m, make slopcc-stage2-suites); their UBSan builds stay build/bin's.
TOOLS_DIR = os.environ.get("SLOPCC_TOOLS") or os.path.join(BUILD, "bin")
SLOPCC = os.path.join(TOOLS_DIR, "slopcc")
SLOPCC_UBSAN = os.path.join(BUILD, "bin", "slopcc-ubsan")
SLOPAS = os.path.join(TOOLS_DIR, "slopas")
CC = os.environ.get("CC", "gcc")
LDFLAGS = shlex.split(os.environ.get("LDFLAGS", "-static -no-pie -nostdlib -nostartfiles "
                                     "-nodefaultlibs"))
START = os.environ.get("SLOPLIBC_START", os.path.join(BUILD, "obj", "sloplibc", "arch",
                                                      "x86_64", "start.o"))
LIBC = os.environ.get("SLOPLIBC_LIB", os.path.join(BUILD, "lib", "libsloplibc.a"))
AS = os.environ.get("AS", "as")
RUNNER = shlex.split(os.environ.get("RUNNER", ""))
CASES = os.path.join("tests", "slopcc", "opt")
SCRATCH = os.path.join(BUILD, "test", "slopcc", "opt")
INCLUDES = ["-I", "sloplibc/include", "-I", "sloplibc/arch/x86_64"]
TIMEOUT = limits.limit("slopcc-opt-test")
VARIANTS = [["-O0"], ["-O1"], ["-O1", "--opt-passes=fold"], ["-O1", "--opt-passes=dce"],
            ["-O1", "--opt-passes=regalloc"], ["-O1", "--opt-passes=fold,dce"]]

checks = 0
failures = 0


def check(ok, what, detail=""):
    global checks, failures
    checks += 1
    if not ok:
        failures += 1
        print("slopcc-opt-test: FAIL: %s" % what)
        if detail:
            print("    " + detail[:4000].replace("\n", "\n    "))
    return ok


def run(argv, cwd=ROOT, stdin=None):
    try:
        p = subprocess.run(argv, cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                           stdin=subprocess.DEVNULL if stdin is None else stdin,
                           timeout=TIMEOUT)
    except subprocess.TimeoutExpired:
        return -999, "", "timeout"
    return (p.returncode, p.stdout.decode("utf-8", "replace"),
            p.stderr.decode("utf-8", "replace"))


def read(path):
    with open(os.path.join(ROOT, path), encoding="utf-8") as f:
        return f.read()


def write(path, text):
    with open(os.path.join(ROOT, path), "w", encoding="utf-8") as f:
        f.write(text)


def ir_function(dump, name):
    m = re.search(r"^function %s .*?(?=^function |\Z)" % re.escape(name), dump, re.M | re.S)
    return m.group(0) if m else ""


def asm_function(text, name):
    m = re.search(r"^%s:\n((?:(?!\t\.(?:globl|type|text|data|bss|section)\b).*\n)*)"
                  % re.escape(name), text, re.M)
    return m.group(1) if m else ""


def directives(text):
    out = []
    for line in text.split("\n"):
        if line.startswith("//! "):
            out.append(line[4:])
    return out


def compile_asm(binary, opts, src, out):
    return run([binary, "-S"] + opts + INCLUDES + ["-o", out, src])


def build_and_run(name, src, opts, tag, d):
    """Compiles, links and runs one build; (status, stdout) or None after a failure."""
    base = os.path.join(d, tag)
    rc, o, e = compile_asm(SLOPCC, opts, src, base + ".s")
    if not check(rc == 0 and e == "", "%s %s: compiled" % (name, " ".join(opts)),
                 "status %d\n%s" % (rc, e)):
        return None
    rc, o, e = run([AS, "--64", "-o", base + ".o", base + ".s"])
    if not check(rc == 0 and e == "", "%s %s: assembled" % (name, " ".join(opts)), e):
        return None
    rc, o, e = run([SLOPAS, "--64", "-o", base + ".slopas.o", base + ".s"])
    if check(rc == 0 and e == "", "%s %s: assembled by slopas" % (name, " ".join(opts)),
             "status %d\n%s" % (rc, e)):
        diffs = as_elf.compare_files(os.path.join(ROOT, base + ".o"),
                                     os.path.join(ROOT, base + ".slopas.o"))
        check(not diffs, "%s %s: slopas's object is GNU as's" % (name, " ".join(opts)),
              "\n".join(diffs))
    rc, o, e = run([CC] + LDFLAGS + ["-o", base, START, base + ".o", LIBC])
    if not check(rc == 0, "%s %s: linked" % (name, " ".join(opts)), e):
        return None
    rc, o, e = run(RUNNER + [os.path.join(ROOT, base)], cwd=os.path.join(ROOT, d))
    return rc, o


def case(name, d):
    src = os.path.join(CASES, name + ".c.in")
    text = read(src)
    flags = []
    goldens = []
    asserts = []
    status = 0
    for line in directives(text):
        kind, _, rest = line.partition(" ")
        if line.startswith("flags: "):
            flags += shlex.split(line[len("flags: "):])
        elif line.startswith("golden: "):
            goldens.append(shlex.split(line[len("golden: "):]))
        elif line.startswith("status: "):
            status = int(line[len("status: "):])
        elif kind in ("ir", "asm"):
            words = rest.split(" ")
            func, words = words[0], words[1:]
            opts = []
            while words and words[0].startswith("-"):
                opts.append(words.pop(0))
            if not words or words[0] not in ("has", "lacks"):
                raise SystemExit("slopcc-opt-test: %s: bad directive: %s" % (src, line))
            asserts.append((kind, func, opts or ["-O1"], words[0], " ".join(words[1:])))
        else:
            raise SystemExit("slopcc-opt-test: %s: unknown directive: %s" % (src, line))
    # the IR before and after
    if goldens:
        want = read(os.path.join(CASES, name + ".ir"))
        got = ""
        for opts in goldens:
            rc, o, e = run([SLOPCC, "--dump-ir"] + flags + opts + INCLUDES + [src])
            check(rc == 0 and e == "", "%s --dump-ir %s" % (name, " ".join(opts)), e)
            got += "### %s\n%s" % (" ".join(opts), o)
        check(got == want, "%s: the IR dumps are %s.ir" % (name, name),
              "--- got:\n%s--- expected:\n%s" % (got, want))
    # the assertions on IR and assembly
    cache = {}
    for kind, func, opts, verb, regex in asserts:
        key = (kind, tuple(opts))
        if key not in cache:
            if kind == "ir":
                rc, o, e = run([SLOPCC, "--dump-ir"] + flags + opts + INCLUDES + [src])
            else:
                out = os.path.join(d, "assert.s")
                rc, o, e = compile_asm(SLOPCC, flags + opts, src, out)
                o = read(out) if rc == 0 else ""
            check(rc == 0, "%s %s %s: compiled" % (name, kind, " ".join(opts)), e)
            cache[key] = o
        body = (ir_function if kind == "ir" else asm_function)(cache[key], func)
        found = re.search(regex, body, re.M) is not None
        check(body != "" and found == (verb == "has"),
              "%s: %s of %s with %s %s /%s/" % (name, kind, func, " ".join(opts), verb, regex),
              body)
    # every build runs alike
    want_out = read(os.path.join(CASES, name + ".out"))
    for k, opts in enumerate(VARIANTS):
        r = build_and_run(name, src, flags + opts, "v%d" % k, d)
        if r is not None:
            check(r == (status, want_out), "%s %s: status %d and %s.out" %
                  (name, " ".join(opts), status, name),
                  "status %d\n--- stdout:\n%s" % (r[0], r[1]))
    # slopcc-ubsan gives slopcc's text with -O1
    a, b = os.path.join(d, "same.s"), os.path.join(d, "same.u.s")
    r1 = compile_asm(SLOPCC, flags + ["-O1"], src, a)
    r2 = compile_asm(SLOPCC_UBSAN, flags + ["-O1"], src, b)
    check(r1[0] == 0 and r2[0] == 0 and read(a) == read(b),
          "%s: slopcc-ubsan -O1 gives slopcc -O1's assembly" % name)


def options(d):
    src = os.path.join(d, "opts.c")
    write(src, "int f(int a) { int b = a * 2; return b + 1; }\n")

    def asm(opts):
        out = os.path.join(d, "opts.s")
        rc, o, e = run([SLOPCC, "-S"] + opts + ["-o", out, src])
        return (rc, e, read(out) if rc == 0 else "")

    plain, o0, o1 = asm([]), asm(["-O0"]), asm(["-O1"])
    check(plain[0] == 0 and plain == o0, "options: no -O option is -O0")
    check(o1[0] == 0 and o1[2] != o0[2], "options: -O1 changes the output")
    check(asm(["-O"]) == o1, "options: -O is -O1")
    check(asm(["-O1", "-O0"]) == o0 and asm(["-O0", "-O1"]) == o1,
          "options: the last -O option counts")
    check(asm(["-O1", "--opt-passes=fold,dce,regalloc"]) == o1 and
          asm(["-O1", "--opt-passes=regalloc,dce,fold"]) == o1,
          "options: --opt-passes with every transformation is -O1")
    usage = ("slopcc: optimisation level not supported: slopcc has -O0 (the default) and "
             "-O1 (or -O; docs/slopcc/README.md §18): %s\n")
    for level in ("-O2", "-O3", "-Os", "-Oz", "-Ofast", "-Og", "-O01", "-O1x"):
        rc, e, _ = asm([level])
        check(rc == 2 and e.startswith(usage % level), "options: %s refused" % level, e)
    for bad in ("--opt-passes=", "--opt-passes=fold,", "--opt-passes=inline",
                "--opt-passes=fold,fold", "--opt-passes=,dce"):
        rc, e, _ = asm(["-O1", bad])
        check(rc == 2 and "--opt-passes takes a comma-separated list" in e,
              "options: %s refused" % bad, e)
    rc, e, _ = asm(["--opt-passes=fold"])
    check(rc == 2 and "--opt-passes selects the transformations of -O1" in e,
          "options: --opt-passes without -O1 refused", e)
    rc, e, _ = asm(["-O0", "--opt-passes=fold"])
    check(rc == 2 and "--opt-passes selects the transformations of -O1" in e,
          "options: --opt-passes with -O0 refused", e)
    rc, o, e = run([SLOPCC, "-E", "-O1", src])
    check(rc == 0 and e == "", "options: -O1 is accepted with -E", e)


# The folding table: integer expressions on constants (held in promoted variables, so
# that only -O1's folding sees them) without undefined behaviour, each with its own
# function; every value is printed. The values at the edges of each type.
INT_TYPES = [("int", 32, True), ("unsigned", 32, False), ("long", 64, True),
             ("unsigned long", 64, False)]
NARROW = [("signed char", 8, True), ("unsigned char", 8, False), ("short", 16, True),
          ("unsigned short", 16, False), ("_Bool", 1, False)]


def edges(bits, signed):
    if signed:
        lo, hi = -(1 << (bits - 1)), (1 << (bits - 1)) - 1
        return [lo, lo + 1, -7, -1, 0, 1, 3, 31, hi - 1, hi]
    hi = (1 << bits) - 1
    return [0, 1, 2, 7, 31, 32, 63, 1 << (bits - 1), hi - 1, hi]


def lit(v, t):
    if t.startswith("unsigned"):
        return "%dU%s" % (v, "L" if "long" in t else "")
    if t == "long":
        return "(-%dL - 1)" % ((1 << 63) - 1) if v == -(1 << 63) else "%dL" % v
    return "(-%d - 1)" % ((1 << 31) - 1) if v == -(1 << 31) else "%d" % v


def wraps(v, bits, signed):
    v &= (1 << bits) - 1
    if signed and v >> (bits - 1):
        v -= 1 << bits
    return v


def fold_table():
    """(C source, number of functions) of the folding table."""
    funcs = []
    n = 0
    for t, bits, signed in INT_TYPES:
        vals = edges(bits, signed)
        lo, hi = (-(1 << (bits - 1)), (1 << (bits - 1)) - 1) if signed else (0, (1 << bits) - 1)
        for a in vals:
            for b in vals:
                exprs = []
                for op in ("+", "-", "*"):
                    r = a + b if op == "+" else a - b if op == "-" else a * b
                    if not signed or lo <= r <= hi:
                        exprs.append("x %s y" % op)
                if b != 0 and not (signed and a == lo and b == -1):
                    exprs += ["x / y", "x % y"]
                exprs += ["x & y", "x | y", "x ^ y", "x == y", "x != y", "x < y", "x <= y",
                          "x > y", "x >= y"]
                if 0 <= b < bits:
                    if not signed or (a >= 0 and (a << b) <= hi):
                        exprs.append("x << y")
                    exprs.append("x >> y")
                for e in exprs:
                    n += 1
                    funcs.append("static long long f%d(void) { %s x = %s, y = %s; "
                                 "return %s; }\n" % (n, t, lit(a, t), lit(b, t), e))
            for e in ("-x", "~x", "!x", "(long)x", "(unsigned)x", "(int)x", "(unsigned long)x",
                      "(signed char)x", "(unsigned char)x", "(short)x", "(unsigned short)x",
                      "(_Bool)x"):
                if e == "-x" and signed and a == lo:
                    continue
                n += 1
                funcs.append("static long long f%d(void) { %s x = %s; return %s; }\n"
                             % (n, t, lit(a, t), e))
    for t, bits, signed in NARROW:
        for a in edges(bits, signed) if bits > 1 else [0, 1]:
            for e in ("x + 1", "x - 1", "-x", "~x", "x * 3", "x >> 1", "x << 1", "(int)x",
                      "(unsigned char)(x + 200)"):
                if e == "x << 1" and a < 0:
                    continue
                n += 1
                funcs.append("static long long f%d(void) { %s x = %d; return %s; }\n"
                             % (n, t, a, e))
    calls = "".join("    printf(\"%%d %%lld\\n\", %d, (long long)f%d());\n" % (k, k)
                    for k in range(1, n + 1))
    return ("#include <stdio.h>\n" + "".join(funcs) +
            "int main(void)\n{\n" + calls + "    return 0;\n}\n"), n


# Floating expressions on constants: those of FLOAT_FOLD are exact and raise no flag (a
# negation, which flips the sign bit of any value, NaNs and subnormals too, as the
# unoptimised xorps/fchs do; a widening conversion of a normal value; an exact
# conversion from an integer; a comparison of ordered values) and must fold; those of FLOAT_KEEP must not
# (an inexact conversion, NaN or subnormal operands, arithmetic, narrowing, conversions
# to integers): the operation the second item names must stay. Each is a function
# returning long double (a pair: the return type), whose widening of a float or
# double result folds.
FLOAT_FOLD = ["double x = 1.5; return -x;", "float x = 0.0f; return -x;",
              "double x = -0.0; return -x;", "double x = 2.5; return -(long double)x;",
              ("double x = __builtin_nan(\"\"); return -x;", "double"),
              ("double x = 4.9e-324; return -x;", "double"),
              "float x = 1.75f; return (double)x;", "double x = 3.25; return (long double)x;",
              "float x = __builtin_inff(); return (double)x;",
              "int i = 16777216; return (double)i;", "int i = -16777216; return (float)i;",
              "long i = -9007199254740992L; return (double)i;",
              "double x = 1.0; return x < 2.0;", "double x = 1.0; return x == 1.0;",
              "float x = 1.0f; return x >= 1.0f;", "double x = 2.0; return (long double)x > 1.0L;",
              "double x = -0.0; return x != 0.0;", "double x = -0.0; return x == 0.0;",
              "double x = -__builtin_inf(); return x < -1e308;"]
FLOAT_KEEP = [("double x = 1.0; return x + 1.0;", "add"),
              ("double x = 0.1; return x * 3.0;", "mul"),
              ("double x = 1.0; return x / 3.0;", "fdiv"),
              ("double x = 2.0; return x - 1.0;", "sub"),
              ("int i = 16777217; return (float)i;", "itof"),
              ("long i = 9007199254740993L; return (double)i;", "itof"),
              ("unsigned long i = 18446744073709551615UL; return (double)i;", "itof"),
              ("unsigned long i = 18446744073709549568UL; return (double)i;", "add"),
              ("double x = __builtin_nan(\"\"); return x < 1.0;", "brcmp|setcc"),
              ("double x = __builtin_nan(\"\"); return x == x;", "brcmp|setcc"),
              ("double x = 4.9e-324; return x < 1.0;", "brcmp|setcc"),
              ("float x = 1e-45f; return (double)x;", "fconv"),
              ("double x = 0.1; return (float)x;", "fconv"),
              ("double x = 2.0; return (int)x;", "ftoi"),
              ("long double x = 2.0L; return (long)x;", "ftoi")]


def float_table():
    funcs = []
    keep = []
    for n, body in enumerate(FLOAT_FOLD + [k[0] for k in FLOAT_KEEP], 1):
        body, ret = body if isinstance(body, tuple) else (body, "long double")
        funcs.append("static %s g%d(void) { %s }\n" % (ret, n, body))
        if n > len(FLOAT_FOLD):
            keep.append((n, FLOAT_KEEP[n - len(FLOAT_FOLD) - 1][1]))
    n = len(funcs)
    calls = "".join("    printf(\"%%d %%a\\n\", %d, (double)g%d());\n" % (k, k)
                    for k in range(1, n + 1))
    return ("#include <stdio.h>\n" + "".join(funcs) + "int main(void)\n{\n" + calls +
            "    return 0;\n}\n"), n, keep


ARITH = re.compile(r"= (add|sub|mul|sdiv|udiv|srem|urem|and|or|xor|shl|shr|sar|neg|not|"
                   r"ext|trunc|setcc|fdiv|itof|ftoi|fconv|load)\b|^\s*(brcmp|br) ", re.M)


def table(name, src_text, d, nfuncs, prefix, keep=()):
    src = os.path.join(d, name + ".c")
    write(src, src_text)
    rc, dump, e = run([SLOPCC, "--dump-ir", "-O1"] + INCLUDES + [src])
    if not check(rc == 0 and e == "", "%s: --dump-ir -O1" % name, e):
        return
    keep = dict(keep)
    left = []
    kept = []
    for k in range(1, nfuncs + 1):
        body = ir_function(dump, "%s%d" % (prefix, k))
        if not body:
            left.append("%s%d: not in the dump" % (prefix, k))
            continue
        ops = [l for l in body.split("\n")[1:] if ARITH.search(l + "\n") and
               not l.startswith("  locations")]
        if k in keep:
            if not re.search(r"\b(%s)\b" % keep[k], body):
                kept.append("%s%d:\n%s" % (prefix, k, body))
        elif ops:
            left.append("%s%d:\n%s" % (prefix, k, body))
    check(not left, "%s: every expression is folded to a constant (%d functions)" %
          (name, nfuncs - len(keep)), "\n".join(left[:5]))
    if keep:
        check(not kept, "%s: the %d inexact or flag-raising expressions are not folded" %
              (name, len(keep)), "\n".join(kept[:5]))
    outs = []
    for opts in (["-O0"], ["-O1"]):
        r = build_and_run(name, src, opts, name + opts[0], d)
        if r is None:
            return
        outs.append(r)
    check(outs[0][0] == 0 and outs[0] == outs[1],
          "%s: -O1 prints the unoptimised build's %d values" % (name, nfuncs),
          "\n".join("-O0 %s / -O1 %s" % (x, y) for x, y in
                    zip(outs[0][1].split("\n"), outs[1][1].split("\n")) if x != y)[:3000])


SANITIZE = ["-fsanitize=undefined,float-cast-overflow", "-fsanitize-trap=all"]


def kept():
    """Every case program of the suites: what -O1 may not touch is the same (optkeep.py)."""
    sources = []
    for sub, flags in (("opt", []), ("run", []), ("codegen", []), ("ubsan", SANITIZE)):
        for n in sorted(os.listdir(os.path.join(ROOT, "tests", "slopcc", sub))):
            if n.endswith(".c.in") and not n.endswith(".gcc.c.in"):
                sources.append((os.path.join("tests", "slopcc", sub, n), flags))
    bad = []
    n = 0
    for src, flags in sources:
        inc = INCLUDES + ["-I", "tests/slopcc/run"] + flags
        text = {}
        for mode in ("--dump-ir", "-S"):
            for opts in VARIANTS:
                rc, o, e = run([SLOPCC, mode] + opts + inc + ["-o", "/dev/stdout", src])
                if rc != 0:
                    bad.append("%s %s: status %d\n%s" % (src, " ".join(opts), rc, e))
                    break
                text[mode, tuple(opts)] = o
        if len(text) != 2 * len(VARIANTS):
            continue
        for mode, compare in (("--dump-ir", optkeep.ir), ("-S", optkeep.asm)):
            for opts in VARIANTS[1:]:
                n += 1
                for p in compare(text[mode, ("-O0",)], text[mode, tuple(opts)]):
                    bad.append("%s %s %s: %s" % (src, mode, " ".join(opts), p))
    check(not bad, "kept: the operations -O1 may not touch, in %d comparisons of %d sources" %
          (n, len(sources)), "\n".join(bad[:10]) + "\n(%d problems)" % len(bad))
    selftest, cases = optkeep.selftest()
    check(not selftest, "optkeep.py: self-test (%d cases)" % cases, "\n".join(selftest))
    return len(sources)


# C type, instruction suffix, the mov that reads an object of it into a 32- or 64-bit register
ATOMIC_TYPES = [("signed char", "b", "movsbl"), ("unsigned char", "b", "movzbl"),
                ("short", "w", "movswl"), ("unsigned short", "w", "movzwl"),
                ("int", "l", "movl"), ("unsigned", "l", "movl"), ("long", "q", "movq"),
                ("unsigned long", "q", "movq"), ("int *", "q", "movq")]
# an operand that is the object: through a register that holds its address, or by name
OBJECT = r"(?:-?\d*\((?!%rbp|%rip)%\w+\)|g\d+\(%rip\)|%fs:g\d+@tpoff)"


def atomics(d):
    src, want = [], []

    def case(text, pattern, accesses=1):
        """One function and the instruction that must be its only access to the object
        (cmpxchg: the expected value is read before and written back after a failure)."""
        src.append(text.replace("@", str(len(want))))
        want.append((pattern, accesses))

    for t, s, mov in ATOMIC_TYPES:
        sep = "" if t.endswith("*") else " "
        for storage in ("", "volatile", "_Thread_local"):
            # the object, declared per function, and the two ways to name it
            vt = t + " volatile" if t.endswith("*") else "volatile " + t
            ot = vt if storage == "volatile" else t
            tls = "_Thread_local " if storage == "_Thread_local" else ""
            forms = [("extern %s%s g@; " % (tls, ot), "&g@", "void")]
            if storage != "_Thread_local":
                forms.append(("", "p", "%s *p" % ot))
            for decl, ptr, params in forms:
                with_v = "%s v" % t if params == "void" else "%s, %s v" % (params, t)
                for o in ("RELAXED", "ACQUIRE"):
                    for body in ("return __atomic_load_n(%s, __ATOMIC_%s);",
                                 "(void)__atomic_load_n(%s, __ATOMIC_%s); return 0;"):
                        case("%s%s%sf@(%s) { %s }" % (decl, t, sep, params, body % (ptr, o)),
                             r"\t%s\t%s, %%\w+" % (mov, OBJECT))
                for o in ("RELAXED", "RELEASE"):
                    values = ["v", "0"]
                    if s == "q" and not t.endswith("*"):
                        values.append("0x123456789abcL")
                    for v in values:
                        case("%svoid f@(%s) { __atomic_store_n(%s, %s, __ATOMIC_%s); }" %
                             (decl, with_v, ptr, v, o),
                             r"\tmov%s\t(?:%%\w+|\$0), %s" % (s, OBJECT))
                ops = [("exchange_n", "xchg")]
                if not t.endswith("*"):
                    ops += [("add_fetch", "lock xadd"), ("sub_fetch", "lock xadd")]
                for o in ("RELAXED", "ACQUIRE", "RELEASE", "ACQ_REL"):
                    for name, ins in ops:
                        call = "__atomic_%s(%s, %s, __ATOMIC_%s)" % (name, ptr, "v", o)
                        for body in ("return %s;" % call, "%s; return 0;" % call):
                            case("%s%s%sf@(%s) { %s }" % (decl, t, sep, with_v, body),
                                 r"\t%s%s\t%%\w+, %s" % (ins, s, OBJECT))
                for o, f in (("RELAXED", "RELAXED"), ("ACQUIRE", "ACQUIRE"),
                             ("RELEASE", "RELAXED"), ("ACQ_REL", "ACQUIRE")):
                    call = "__atomic_compare_exchange_n(%s, e, v, 0, __ATOMIC_%s, " \
                           "__ATOMIC_%s)" % (ptr, o, f)
                    for body in ("return %s;" % call, "(void)%s; return 0;" % call):
                        case("%s_Bool f@(%s, %s *e) { %s }" % (decl, with_v, t, body),
                             r"\tlock cmpxchg%s\t%%\w+, %s" % (s, OBJECT), 3)
            if t.endswith("*") or storage == "volatile":
                continue
            # an _Atomic object: a read is one mov, an `=` one xchg, the constant included
            decl = "extern %s_Atomic %s g@; " % (tls, t)
            for body in ("return g@;", "g@; return 0;"):
                case("%s%s f@(void) { %s }" % (decl, t, body),
                     r"\t%s\t%s, %%\w+" % (mov, OBJECT))
            for v in ("v", "7", "0"):
                case("%svoid f@(%s v) { g@ = %s; }" % (decl, t, v),
                     r"\txchg%s\t%%\w+, %s" % (s, OBJECT))
    path = os.path.join(d, "atomics.c")
    write(path, "\n".join(src) + "\n")
    for opts in VARIANTS:
        rc, o, e = compile_asm(SLOPCC, opts, path, path + ".s")
        text = read(path + ".s") if rc == 0 else ""
        rc2, o2, e2 = run([SLOPCC, "--dump-ir"] + opts + [path])
        wrong = []
        bodies = dict(re.findall(r"^(f\d+):\n(.*?)(?=^\t\.|\Z)", text, re.M | re.S))
        for k, (pattern, accesses) in enumerate(want):
            body = bodies.get("f%d" % k, "")
            body = re.sub(r"^\tleaq\t.*\n", "", body, flags=re.M)  # an address, no access
            locked = len(re.findall(r"^\t(?:lock |xchg)", body, re.M))
            if len(re.findall("^" + pattern + "$", body, re.M)) != 1 or \
                    len(re.findall(OBJECT, body)) != accesses or \
                    locked != ("lock" in pattern or "xchg" in pattern) or "fence" in body:
                wrong.append("%s\nwants /%s/:\n%s" % (src[k], pattern, body))
        check(rc == 0 and rc2 == 0 and not wrong,
              "atomics %s: the one access of each of %d functions" % (" ".join(opts), len(want)),
              "%d wrong\n%s" % (len(wrong), e + e2 + "\n".join(wrong[:4])))
        for tool, out in ((AS, ".o"), (SLOPAS, ".slopas.o")):
            rc, o, e = run([tool, "--64", "-o", path + out, path + ".s"])
            check(rc == 0, "atomics %s: %s accepts them" % (" ".join(opts),
                                                            os.path.basename(tool)), e)
        diffs = as_elf.compare_files(os.path.join(ROOT, path + ".o"),
                                     os.path.join(ROOT, path + ".slopas.o"))
        check(not diffs, "atomics %s: slopas's object is GNU as's" % " ".join(opts),
              "\n".join(diffs[:10]))
    return len(want)


def main():
    for b in (SLOPCC, SLOPCC_UBSAN, SLOPAS):
        if not os.access(b, os.X_OK):
            print("slopcc-opt-test: FAIL: %s is missing; run make slopcc" % b)
            return 1
    os.makedirs(os.path.join(ROOT, SCRATCH), exist_ok=True)
    names = sorted(n[:-len(".c.in")] for n in os.listdir(os.path.join(ROOT, CASES))
                   if n.endswith(".c.in"))
    for name in names:
        d = os.path.join(SCRATCH, name)
        os.makedirs(os.path.join(ROOT, d), exist_ok=True)
        case(name, d)
    options(SCRATCH)
    nkept = kept()
    natomic = atomics(SCRATCH)
    text, n = fold_table()
    table("fold-int", text, SCRATCH, n, "f")
    ftext, fn, keep = float_table()
    table("fold-float", ftext, SCRATCH, fn, "g", keep)
    if failures:
        print("slopcc-opt-test: FAIL (%d of %d checks)" % (failures, checks))
        return 1
    print("slopcc-opt-test: PASS (%d checks: %d case programs, each built 6 ways; the "
          "options; what -O1 may not touch in %d sources; %d atomic accesses; %d integer "
          "and %d floating expressions folded, %d not)" %
          (checks, len(names), nkept, natomic, n, fn - len(keep), len(keep)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
