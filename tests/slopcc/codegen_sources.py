#!/usr/bin/env python3
"""slopcc -S over every real C source (make slopcc-codegen-sources; README §10).

Every C source of every component and C test program is compiled by `slopcc -S` with
the -I, -D and -U options of its real compile command (the runs of `make slopcc-diff`,
tests/slopcc/diff_gcc.py, without those of assembly sources, which -S refuses (D-214),
plus the C sources no audited binary compiles), by slopcc and by slopcc-ubsan. Each run is one of:

  compiled   status 0, nothing on standard error; the assembly is the same from both
             builds and GNU as accepts it; `slopcc -c` with the same options writes the
             object, byte for byte, that slopas makes of that assembly (D-145 choice 2);
             with SLOPCC_OPT=-O1 (14l, README §18) also the IR dump without and with it:
             what -O1 may not touch is the same (optkeep.py);
  refused    status 1 and only "not supported yet" diagnostics (what 14d leaves to 14e,
             14f, ...): counted by reason (a source can have several, one per function
             or object that needs something not supported);
  failed     anything else: the test fails.

The table of runs per reason is printed at the end (README §10 "Real sources").
"""

import os
import shlex
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
import diff_gcc  # noqa: E402
import optkeep  # noqa: E402
import parse_sources  # noqa: E402

BUILD = os.environ.get("BUILD", os.path.join(ROOT, "build"))
# The slopcc, slopas, slopld and sloparc under test: build/bin's, or stage 2's with
# SLOPCC_TOOLS (14m, make slopcc-stage2-suites); their UBSan builds stay build/bin's.
TOOLS_DIR = os.environ.get("SLOPCC_TOOLS") or os.path.join(BUILD, "bin")
SLOPCC = os.path.join(TOOLS_DIR, "slopcc")
# The optimisation options of every slopcc compile (14l, README §18): `make slopcc-opt-suites`
# runs the suites again with SLOPCC_OPT=-O1.
OPTS = shlex.split(os.environ.get("SLOPCC_OPT", ""))
S_OPT = ["-S"] + OPTS
SLOPCC_UBSAN = os.path.join(BUILD, "bin", "slopcc-ubsan")
SLOPAS = os.path.join(BUILD, "bin", "slopas")
AS = os.environ.get("AS", "as")
OUT = os.path.join(BUILD, "test", "slopcc", "codegen-sources")
TIMEOUT = 300
REFUSAL = re.compile(r"^.*:[0-9]+: error: not supported yet: (.*)$")


def run(argv):
    p = subprocess.run(argv, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                       timeout=TIMEOUT)
    return p.returncode, p.stdout, p.stderr.decode("utf-8", "replace")


def main():
    for b in (SLOPCC, SLOPCC_UBSAN, SLOPAS):
        if not os.access(b, os.X_OK):
            print("slopcc-codegen-sources: FAIL: %s is missing; run make slopcc" % b)
            return 1
    jobs = diff_gcc.jobs()
    runs = [(label, src, pp) for label, src, opts, pp in jobs if src.endswith(".c")]
    failures = 0
    for problem in diff_gcc.coverage(jobs):
        print("slopcc-codegen-sources: FAIL: " + problem)
        failures += 1
    for src in sorted(parse_sources.NOT_BUILT_OPTIONS):
        runs.append((src + " (not built by an audited binary)", src,
                     parse_sources.NOT_BUILT_OPTIONS[src]))
    os.makedirs(OUT, exist_ok=True)
    compiled = 0
    refused_runs = 0
    reasons = {}        # reason -> [runs, items]
    lines = 0
    for n, (label, src, pp) in enumerate(runs):
        out = os.path.join(OUT, "%03d-%s.s" % (n, src.replace("/", "_")))
        rc, so, err = run([SLOPCC, *S_OPT, "-o", out] + pp + [src])
        rc2, so2, err2 = run([SLOPCC_UBSAN, *S_OPT, "-o", out + ".ubsan.s"] + pp + [src])
        if rc == 0 and err == "" and so == b"":
            same = rc2 == 0 and err2 == "" and open(out, "rb").read() == open(out + ".ubsan.s", "rb").read()
            if not same:
                print("slopcc-codegen-sources: FAIL %s: slopcc-ubsan differs (status %d)\n%s" %
                      (label, rc2, err2))
                failures += 1
                continue
            rc3, so3, err3 = run([AS, "--64", "-o", out + ".o", out])
            if rc3 != 0:
                print("slopcc-codegen-sources: FAIL %s: GNU as rejects the assembly\n%s" % (label, err3))
                failures += 1
                continue
            rc4, _, err4 = run([SLOPAS, "-o", out + ".slop.o", out])
            rc5, so5, err5 = run([SLOPCC, "-c", *OPTS, "-o", out + ".c.o"] + pp + [src])
            if rc4 != 0 or rc5 != 0 or so5 != b"" or err5 != "" or \
                    open(out + ".slop.o", "rb").read() != open(out + ".c.o", "rb").read():
                print("slopcc-codegen-sources: FAIL %s: slopcc -c (status %d) does not give "
                      "the object slopas (status %d) makes of the -S output\n%s%s" %
                      (label, rc5, rc4, err4[:1000], err5[:1000]))
                failures += 1
                continue
            if OPTS:
                _, plain, _ = run([SLOPCC, "--dump-ir"] + pp + [src])
                rc6, opt, err6 = run([SLOPCC, "--dump-ir", *OPTS] + pp + [src])
                touched = optkeep.ir(plain.decode(), opt.decode())
                if rc6 != 0 or touched:
                    print("slopcc-codegen-sources: FAIL %s: %s changes what it may not "
                          "(optkeep.py)\n%s" % (label, " ".join(OPTS),
                                                err6 + "\n".join(touched[:5])))
                    failures += 1
                    continue
            lines += sum(1 for _ in open(out))
            compiled += 1
            for p in (out + ".ubsan.s", out + ".o", out + ".slop.o", out + ".c.o"):
                os.unlink(p)
            continue
        found = [REFUSAL.match(l) for l in err.splitlines()]
        if rc == 1 and so == b"" and found and all(found) and rc2 == rc and err2 == err:
            refused_runs += 1
            seen = set()
            for m in found:
                r = reasons.setdefault(m.group(1), [0, 0])
                r[1] += 1
                if m.group(1) not in seen:
                    r[0] += 1
                    seen.add(m.group(1))
            continue
        print("slopcc-codegen-sources: FAIL %s: status %d (slopcc-ubsan %d)\n%s" %
              (label, rc, rc2, err[:3000]))
        failures += 1
    print("slopcc-codegen-sources: %d runs: %d compiled and assembled (%d lines of assembly; "
          "slopcc -c writes slopas's object for each), %d refused, %d failed" %
          (len(runs), compiled, lines, refused_runs, failures))
    for reason in sorted(reasons, key=lambda k: (-reasons[k][0], k)):
        print("    %5d runs %6d items  %s" % (reasons[reason][0], reasons[reason][1], reason))
    if failures:
        print("slopcc-codegen-sources: FAIL")
        return 1
    print("slopcc-codegen-sources: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
