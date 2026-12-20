#!/usr/bin/env python3
"""slopcc -S with the project's UBSAN_FLAGS over every real C source (make
slopcc-ubsan-sources; 14k, docs/slopcc/README.md §16).

The runs of `make slopcc-codegen-sources` (every C source of every component and C
test program, with the -I, -D and -U options of its real compile command), each
compiled by slopcc twice, without and with UBSAN_FLAGS; slopcc-ubsan must give the
same instrumented assembly, and GNU as must accept both. The cost of the checks is
printed: lines of assembly and bytes of .text of the instrumented build against the
plain one, in total and for the five runs where it is largest.
"""

import os
import shlex
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
import diff_gcc  # noqa: E402
import parse_sources  # noqa: E402
import childrun  # noqa: E402

BUILD = os.environ.get("BUILD", os.path.join(ROOT, "build"))
# The slopcc, slopas, slopld and sloparc under test: build/bin's, or stage 2's with
# SLOPCC_TOOLS (14m, make slopcc-stage2-suites); their UBSan builds stay build/bin's.
TOOLS_DIR = os.environ.get("SLOPCC_TOOLS") or os.path.join(BUILD, "bin")
SLOPCC = os.path.join(TOOLS_DIR, "slopcc")
# The optimisation options of every slopcc compile (14l, README §18): `make slopcc-opt-suites`
# runs the suites again with SLOPCC_OPT=-O1.
S_OPT = ["-S"] + shlex.split(os.environ.get("SLOPCC_OPT", ""))
SLOPCC_UBSAN = os.path.join(BUILD, "bin", "slopcc-ubsan")
AS = os.environ.get("AS", "as")
READELF = os.environ.get("READELF", "readelf")
UBSAN_FLAGS = shlex.split(os.environ.get("UBSAN_FLAGS", "-fsanitize=undefined,float-cast-overflow "
                                         "-fsanitize-trap=all"))
OUT = os.path.join(BUILD, "test", "slopcc", "ubsan-sources")
TIMEOUT = 300


def run(argv):
    """(status, stdout bytes, stderr); a timeout is a failed status with its time."""
    start = time.monotonic()
    try:
        p = subprocess.run(argv, cwd=ROOT, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                           stderr=subprocess.PIPE, timeout=TIMEOUT)
    except subprocess.TimeoutExpired:
        return childrun.TIMED_OUT, b"", "timed out after %.1f s (limit %d s)" % (
            time.monotonic() - start, TIMEOUT)
    return p.returncode, p.stdout, p.stderr.decode("utf-8", "replace")


def text_bytes(obj):
    """The size of the object's .text section, from readelf -S -W."""
    rc, so, err = run([READELF, "-S", "-W", obj])
    if rc != 0:
        return None
    for line in so.decode("utf-8", "replace").splitlines():
        f = line.replace("[ ", "[").split()
        if len(f) > 5 and f[1] == ".text":
            return int(f[5], 16)
    return 0


def build(binary, flags, src, pp, out):
    """slopcc -S then GNU as; returns (lines, text bytes) or an error string."""
    rc, so, err = run([binary, *S_OPT, "-o", out] + flags + pp + [src])
    if rc != 0 or err or so:
        return "%s -S %s: status %d\n%s" % (os.path.basename(binary), " ".join(flags), rc, err[:3000])
    rc, so, err = run([AS, "--64", "-o", out + ".o", out])
    if rc != 0:
        return "GNU as rejects the assembly of %s %s\n%s" % (os.path.basename(binary),
                                                             " ".join(flags), err[:3000])
    size = text_bytes(out + ".o")
    os.unlink(out + ".o")
    if size is None:
        return "readelf failed on the object"
    return sum(1 for _ in open(out, "rb")), size


def main():
    for b in (SLOPCC, SLOPCC_UBSAN):
        if not os.access(b, os.X_OK):
            print("slopcc-ubsan-sources: FAIL: %s is missing; run make slopcc" % b)
            return 1
    # .S files are only preprocessed, without UBSAN_FLAGS (D-150 choice 13)
    runs = [(label, src, pp) for label, src, opts, pp in diff_gcc.jobs() if src.endswith(".c")]
    for src in sorted(parse_sources.NOT_BUILT_OPTIONS):
        runs.append((src + " (not built by an audited binary)", src,
                     parse_sources.NOT_BUILT_OPTIONS[src]))
    os.makedirs(OUT, exist_ok=True)
    failures = 0
    totals = [0, 0, 0, 0]     # plain lines, instrumented lines, plain bytes, instrumented bytes
    growth = []
    for n, (label, src, pp) in enumerate(runs):
        base = os.path.join(OUT, "%03d-%s" % (n, src.replace("/", "_")))
        plain = build(SLOPCC, [], src, pp, base + ".s")
        inst = build(SLOPCC, UBSAN_FLAGS, src, pp, base + ".ubsan.s")
        for r in (plain, inst):
            if isinstance(r, str):
                print("slopcc-ubsan-sources: FAIL %s: %s" % (label, r))
                failures += 1
        if isinstance(plain, str) or isinstance(inst, str):
            continue
        rc, so, err = run([SLOPCC_UBSAN, *S_OPT, "-o", base + ".ubsan2.s"] + UBSAN_FLAGS + pp + [src])
        if rc != 0 or err or open(base + ".ubsan.s", "rb").read() != open(base + ".ubsan2.s", "rb").read():
            print("slopcc-ubsan-sources: FAIL %s: slopcc-ubsan differs (status %d)\n%s" %
                  (label, rc, err[:3000]))
            failures += 1
            continue
        for p in (base + ".s", base + ".ubsan.s", base + ".ubsan2.s"):
            os.unlink(p)
        totals[0] += plain[0]
        totals[1] += inst[0]
        totals[2] += plain[1]
        totals[3] += inst[1]
        if plain[1]:
            growth.append((inst[1] / plain[1], label, plain[1], inst[1]))
    compiled = len(runs) - failures

    def pct(a, b):
        return 100.0 * (b - a) / a if a else 0.0

    print("slopcc-ubsan-sources: %d runs: %d compiled with and without UBSAN_FLAGS and "
          "assembled, %d failed" % (len(runs), compiled, failures))
    print("    assembly lines: %d plain, %d instrumented (+%.1f%%)" %
          (totals[0], totals[1], pct(totals[0], totals[1])))
    print("    .text bytes:    %d plain, %d instrumented (+%.1f%%)" %
          (totals[2], totals[3], pct(totals[2], totals[3])))
    for ratio, label, a, b in sorted(growth, reverse=True)[:5]:
        print("    largest: %-60s .text %d -> %d (+%.1f%%)" % (label[:60], a, b, pct(a, b)))
    if failures:
        print("slopcc-ubsan-sources: FAIL")
        return 1
    print("slopcc-ubsan-sources: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
