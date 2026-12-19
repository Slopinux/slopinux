#!/usr/bin/env python3
"""Differential test of slopas against GNU as (make slopas-diff; docs/slopcc/README.md §11).

Inputs, all taken from the real build rather than a hand-kept list:

  1. every C source of every audited binary, compiled to assembly by `$CC -S` with the
     options of its real compile command (from `make -n -B` of the ELF-audit stamps,
     tests/slopcc/diff_gcc.py); runs that give the same assembly text are assembled
     once;
  2. the .S files of the same build (S_FILES), preprocessed by `slopcc -E -P` with the
     -I/-D/-U options of their compile commands (slopas reads preprocessed input only).
     Those in DOLLAR_FILES write `$MACRO`, which slopcc -E refuses (docs/slopcc/README.md
     §1 item 14): while that is its only complaint they are preprocessed by `$CC -E -P`
     instead, which the report names;
  3. the code generator's run-test programs (tests/slopcc/run/*.c.in, sub-item 14d)
     compiled by `slopcc -S`, when that directory exists. SLOPAS_RUN_SLOPCC and
     SLOPAS_RUN_DIR name another compiler and directory (used to run the corpus of the
     14d branch before it is merged).

Each input is assembled by `as --64` (GNU as of this machine) and by `slopas --64`; the
objects must match under the comparison of tests/slopcc/as_elf.py. EXCEPTIONS lists
inputs that may not match, with the reason; it is empty. The number of distinct inputs
of part 1 must be at least MIN_RUNS, so the test cannot shrink silently.

The report gives the number of files, instructions and bytes of section contents
compared, and the GNU as version.
"""

import hashlib
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
import as_elf  # noqa: E402
import as_run  # noqa: E402
import diff_gcc  # noqa: E402

BUILD = os.environ.get("BUILD", os.path.join(ROOT, "build"))
CC = os.environ.get("CC", "gcc")
AS = os.environ.get("AS", "as")
SLOPAS = os.path.join(BUILD, "bin", "slopas")
SLOPCC = os.path.join(BUILD, "bin", "slopcc")
RUN_SLOPCC = os.environ.get("SLOPAS_RUN_SLOPCC", SLOPCC)
RUN_DIR = os.environ.get("SLOPAS_RUN_DIR", os.path.join(ROOT, "tests", "slopcc", "run"))
SCRATCH = os.path.join(BUILD, "test", "slopas", "diff")
S_FILES = ["sloplibc/arch/x86_64/sigreturn.S", "sloplibc/arch/x86_64/start.S",
           "sloplibc/arch/x86_64/syscall.S", "sloplibc/arch/x86_64/thread-start.S"]
DOLLAR_FILES = ["sloplibc/arch/x86_64/sigreturn.S", "sloplibc/arch/x86_64/thread-start.S"]
DOLLAR_ERROR = ": error: '$' in an identifier is not supported"
MIN_RUNS = 500
EXCEPTIONS = {}

failures = []


def fail(msg):
    failures.append(msg)
    print("slopas-diff: FAIL: %s" % msg)


def label(src, opts):
    h = hashlib.sha256(("%s\0%s" % (src, "\0".join(opts))).encode()).hexdigest()[:10]
    return re.sub(r"[^A-Za-z0-9_.-]", "_", src.replace("/", "_"))[:80] + "-" + h


def count_insns(path):
    n = 0
    with open(path, "rb") as f:
        for line in f:
            s = line.strip()
            if not s or s.startswith((b".", b"#")) or s.endswith(b":"):
                continue
            if b":" in s.split(b"\t")[0] and not s.startswith(b"\t"):
                s = s.split(b":", 1)[1].strip()
                if not s or s.startswith(b"."):
                    continue
            n += 1
    return n


def section_bytes(path):
    with open(path, "rb") as f:
        o = as_elf.Obj(f.read())
    return sum(len(s.data) for s in o.sections
               if s.type not in (as_elf.SHT_RELA, as_elf.SHT_SYMTAB, as_elf.SHT_STRTAB))


def main():
    os.makedirs(SCRATCH, exist_ok=True)
    for f in os.listdir(SCRATCH):
        os.unlink(os.path.join(SCRATCH, f))
    ver = subprocess.run([AS, "--version"], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    print("slopas-diff: reference: %s" % ver.stdout.decode().splitlines()[0])

    # 1. $CC -S of every compile command
    seen, gcc_jobs, s_opts = set(), [], {}
    for src, opts in diff_gcc.compile_commands((".c", ".S")):
        if src.endswith(".S"):
            s_opts.setdefault(src, diff_gcc.preprocessor_options(opts)[0])
            continue
        key = (src, tuple(opts))
        if key in seen:
            continue
        seen.add(key)
        out = os.path.join(SCRATCH, label(src, opts) + ".s")
        gcc_jobs.append((src, out, [CC] + opts + ["-S", "-o", out, src]))
    res = as_run.run_all([j[2] for j in gcc_jobs], timeout=600)
    inputs, texts = [], {}
    for (src, out, cmd), (rc, so, se) in zip(gcc_jobs, res):
        if rc != 0:
            fail("%s -S %s: %s" % (CC, src, se.decode("utf-8", "replace")[:500]))
            continue
        with open(out, "rb") as f:
            h = hashlib.sha256(f.read()).hexdigest()
        if h in texts:
            os.unlink(out)
            continue
        texts[h] = out
        inputs.append(("gcc", src, out))
    ngcc = len(inputs)
    if ngcc < MIN_RUNS:
        fail("only %d distinct assembler inputs from %s -S (MIN_RUNS %d)" % (ngcc, CC, MIN_RUNS))

    # 2. the .S files through slopcc -E
    for f in sorted(set(s_opts) - set(S_FILES)):
        fail("%s is built but not listed in S_FILES" % f)
    for f in S_FILES:
        if f not in s_opts:
            fail("no compile command found for %s" % f)
            continue
        out = os.path.join(SCRATCH, label(f, []) + ".s")
        p = subprocess.run([SLOPCC, "-E", "-P"] + s_opts[f] + ["-o", out, f], cwd=ROOT,
                           stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=120)
        errors = p.stderr.decode("utf-8", "replace").splitlines()
        if p.returncode == 1 and f in DOLLAR_FILES and errors and \
                all(e.endswith(DOLLAR_ERROR) for e in errors):
            print("slopas-diff: NOTE: slopcc -E refuses '$' before a macro name in %s: "
                  "preprocessed by %s -E" % (f, CC))
            p = subprocess.run([CC, "-E", "-P"] + s_opts[f] + ["-o", out, f], cwd=ROOT,
                               stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=120)
            if p.returncode != 0:
                fail("%s -E %s: %s" % (CC, f, p.stderr.decode("utf-8", "replace")[:500]))
                continue
        elif p.returncode != 0:
            fail("slopcc -E %s: %s" % (f, p.stderr.decode("utf-8", "replace")[:500]))
            continue
        inputs.append(("S", f, out))

    # 3. the code generator's run-test programs
    nrun = 0
    if os.path.isdir(RUN_DIR):
        progs = sorted(f for f in os.listdir(RUN_DIR)
                       if f.endswith(".c.in") and ".gcc." not in f)
        jobs = []
        for f in progs:
            out = os.path.join(SCRATCH, "run-" + f[:-5] + ".s")
            jobs.append((f, out, [RUN_SLOPCC, "-S", "-I", "sloplibc/include", "-I",
                                  "sloplibc/arch/x86_64", os.path.join(RUN_DIR, f), "-o", out]))
        for (f, out, cmd), (rc, so, se) in zip(jobs, as_run.run_all([j[2] for j in jobs])):
            if rc != 0:
                fail("slopcc -S %s: %s" % (f, se.decode("utf-8", "replace")[:500]))
                continue
            inputs.append(("run", f, out))
            nrun += 1
    else:
        print("slopas-diff: %s does not exist: no code generator corpus" % RUN_DIR)

    # assemble everything twice
    cmds = []
    for kind, src, s in inputs:
        cmds.append([AS, "--64", "-o", s[:-2] + ".gas.o", s])
        cmds.append([SLOPAS, "--64", "-o", s[:-2] + ".slop.o", s])
    res = as_run.run_all(cmds, timeout=300)
    nfiles = ninsn = nbytes = 0
    for k, (kind, src, s) in enumerate(inputs):
        g, sl = res[2 * k], res[2 * k + 1]
        name = "%s (%s)" % (src, os.path.basename(s))
        if g[0] != 0:
            fail("%s: GNU as failed: %s" % (name, g[2].decode("utf-8", "replace")[:300]))
            continue
        if sl[0] != 0:
            if src in EXCEPTIONS:
                continue
            fail("%s: slopas failed (status %s): %s" %
                 (name, sl[0], sl[2].decode("utf-8", "replace")[:600]))
            continue
        if sl[2]:
            fail("%s: slopas wrote to standard error: %s" % (name, sl[2][:300]))
        d = as_elf.compare_files(s[:-2] + ".gas.o", s[:-2] + ".slop.o")
        if d and src not in EXCEPTIONS:
            fail("%s: objects differ:\n  %s" % (name, "\n  ".join(d)))
            continue
        nfiles += 1
        ninsn += count_insns(s)
        nbytes += section_bytes(s[:-2] + ".gas.o")
    print("slopas-diff: %d inputs (%d from %s -S, %d .S files, %d code generator programs): "
          "%d objects the same, %d instructions, %d bytes of section contents" %
          (len(inputs), ngcc, CC, len(inputs) - ngcc - nrun, nrun, nfiles, ninsn, nbytes))
    if failures:
        print("slopas-diff: FAIL (%d)" % len(failures))
        return 1
    print("slopas-diff: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
