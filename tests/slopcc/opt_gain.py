#!/usr/bin/env python3
"""The measured gain of -O1 (make slopcc-opt-gain; Stage 8 criterion 12.6, 14l, D-151,
docs/slopcc/README.md §18).

The owners' workload: the stage-2 compiler (slopcc compiled by slopcc, make
slopcc-stage2) compiles every C source of libsloplibc.a to objects: `slopcc -S` with the
slopcc build's options (SLOPB_CPPFLAGS, no -O option: the default), then the stage-2
slopas on the assembly. Two stage-2 builds of the same sources, with -O0 and with -O1:

  speed  the user-space instructions they execute, counted under qemu-x86_64 by
         scripts/count-insns.sh (the qemu-insn-count plugin), each compiler run and
         each assembler run counted on its own and the counts added; the owners'
         threshold: the -O0 build executes at least 2 times as many as the -O1 build;
  size   the .text section of the stage-2 slopcc binary; threshold: the -O1 build's at
         least 25% smaller.

Before the numbers count, both trees must still be the checked ones (slopcc-build.py
verify) and every assembly file and object the four runs of a source write must be the
same, and the same as the GCC-built slopcc and slopas make of it: the optimised compiler
does what the unoptimised one does. Every run gets the same environment and a fresh
output path, so the counts are deterministic (scripts/count-insns.sh).

Prints the totals and writes every count to build/reports/slopcc-opt-gain.txt. Exit
status 1 if a check fails or a threshold is not met.

Environment: BUILD, SLOPCC2 (the stage-2 trees' prefix: SLOPCC2-O0, SLOPCC2-O1),
LIBC_C_SRCS, SLOPB_CPPFLAGS, QEMU_USER, QEMU_INSN_COUNT, JOBS.
"""

import concurrent.futures
import os
import re
import shlex
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
BUILD = os.path.abspath(os.environ.get("BUILD", os.path.join(ROOT, "build")))
SLOPCC2 = os.environ.get("SLOPCC2", os.path.join(BUILD, "slop-stage2"))
SRCS = shlex.split(os.environ.get("LIBC_C_SRCS", ""))
CPPFLAGS = shlex.split(os.environ.get("SLOPB_CPPFLAGS", ""))
PLUGIN = os.environ.get("QEMU_INSN_COUNT", os.path.join(BUILD, "tools", "qemu-insn-count.so"))
QEMU_USER = os.environ.get("QEMU_USER", "qemu-x86_64")
# Resolve host-only wrappers before restricting PATH for the counted guest.
QEMU_USER = shutil.which(QEMU_USER) or QEMU_USER
JOBS = int(os.environ.get("JOBS", str(os.cpu_count() or 1)))
WORK = os.path.join(BUILD, "test", "slopcc", "opt-gain")
REPORT = os.path.join(BUILD, "reports", "slopcc-opt-gain.txt")
SCRIPT = os.path.join(ROOT, "scripts", "count-insns.sh")
LEVELS = ("O0", "O1")
SPEED_THRESHOLD = 2.0
SIZE_THRESHOLD = 0.25
# The environment of every counted run (the guest also sees what the shell running
# count-insns.sh adds: PWD, SHLVL and _; QEMU_USER selects the emulator and
# count-insns.sh removes it before the guest starts).
ENV = {"PATH": "/usr/bin:/bin", "LC_ALL": "C", "BUILD": BUILD,
       "QEMU_USER": QEMU_USER, "QEMU_INSN_COUNT": PLUGIN}

errors = []


def run(argv, env=None):
    p = subprocess.run(argv, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                       stdin=subprocess.DEVNULL, env=env)
    return p.returncode, p.stdout.decode("utf-8", "replace"), p.stderr.decode("utf-8", "replace")


def counted(argv, count_file):
    """Runs argv under count-insns.sh; (status, stderr, count or None)."""
    rc, o, e = run([SCRIPT, "-o", count_file] + argv, ENV)
    n = None
    if os.path.exists(count_file):
        with open(count_file) as f:
            t = f.read()
        if re.fullmatch(r"[0-9]+\n", t):
            n = int(t)
    return rc, e, n


def stem(src):
    return src[:-2].replace("/", "_")


def one(level, src):
    """Compiles and assembles one source with one stage-2 build; (cc count, as count)."""
    d = os.path.join(WORK, level)
    base = os.path.join(d, stem(src))
    tools = os.path.join(SLOPCC2 + "-" + level, "bin")
    rc, e, ncc = counted([os.path.join(tools, "slopcc"), "-S"] + CPPFLAGS +
                         ["-o", base + ".s", src], base + ".cc.count")
    if rc != 0 or ncc is None:
        errors.append("%s: stage-2 slopcc -%s: status %d, count %r\n%s" % (src, level, rc, ncc, e))
        return None
    rc, e, nas = counted([os.path.join(tools, "slopas"), "-o", base + ".o", base + ".s"],
                         base + ".as.count")
    if rc != 0 or nas is None:
        errors.append("%s: stage-2 slopas -%s: status %d, count %r\n%s" % (src, level, rc, nas, e))
        return None
    return ncc, nas


def reference(src):
    """The GCC-built slopcc and slopas on one source (run directly)."""
    base = os.path.join(WORK, "gcc", stem(src))
    rc, o, e = run([os.path.join(BUILD, "bin", "slopcc"), "-S"] + CPPFLAGS +
                   ["-o", base + ".s", src])
    if rc == 0:
        rc, o, e = run([os.path.join(BUILD, "bin", "slopas"), "-o", base + ".o", base + ".s"])
    if rc != 0:
        errors.append("%s: the GCC-built slopcc or slopas: status %d\n%s" % (src, rc, e))


def read(path):
    with open(path, "rb") as f:
        return f.read()


def text_size(binary):
    rc, o, e = run(["readelf", "-SW", binary])
    m = re.search(r"\]\s+\.text\s+PROGBITS\s+\S+\s+\S+\s+([0-9a-f]+)", o)
    if rc != 0 or not m:
        errors.append("readelf -SW %s: no .text\n%s" % (binary, e))
        return None
    return int(m.group(1), 16)


def main():
    if not SRCS:
        print("slopcc-opt-gain: FAIL: LIBC_C_SRCS is empty (run through make)")
        return 1
    for level in LEVELS:
        rc, o, e = run([sys.executable, os.environ.get("SLOPCC_DRIVER", "scripts/slopcc-build.py"), "verify", SLOPCC2 + "-" + level,
                        "--name", "slopcc-stage2-" + level])
        if rc != 0:
            print("slopcc-opt-gain: FAIL: the stage-2 tree -%s is not the checked one\n%s%s" %
                  (level, o, e))
            return 1
    shutil.rmtree(WORK, ignore_errors=True)
    for d in LEVELS + ("gcc",):
        os.makedirs(os.path.join(WORK, d))
    jobs = [(level, src) for level in LEVELS for src in SRCS]
    with concurrent.futures.ThreadPoolExecutor(max_workers=JOBS) as pool:
        counts = dict(zip(jobs, pool.map(lambda j: one(*j), jobs)))
        list(pool.map(reference, SRCS))
    if not errors:
        for src in SRCS:
            files = {d: os.path.join(WORK, d, stem(src)) for d in LEVELS + ("gcc",)}
            for ext in (".s", ".o"):
                got = {d: read(f + ext) for d, f in files.items()}
                if len(set(got.values())) != 1:
                    errors.append("%s: the %s files of the -O0 and -O1 stage-2 builds and of "
                                  "the GCC build differ" % (src, ext))
    sizes = {level: text_size(os.path.join(SLOPCC2 + "-" + level, "bin", "slopcc"))
             for level in LEVELS}
    as_sizes = {level: text_size(os.path.join(SLOPCC2 + "-" + level, "bin", "slopas"))
                for level in LEVELS}
    gcc_size = text_size(os.path.join(BUILD, "bin", "slopcc"))
    if errors:
        for e in errors[:20]:
            print("slopcc-opt-gain: FAIL: " + e.replace("\n", "\n    "))
        return 1
    tot = {(level, k): sum(counts[(level, s)][k] for s in SRCS) for level in LEVELS
           for k in (0, 1)}
    all0 = tot[("O0", 0)] + tot[("O0", 1)]
    all1 = tot[("O1", 0)] + tot[("O1", 1)]
    speed = all0 / all1
    size = 1 - sizes["O1"] / sizes["O0"]
    lines = ["slopcc-opt-gain: %d C sources of libsloplibc.a, compiled by the stage-2 slopcc "
             "and assembled by the stage-2 slopas" % len(SRCS)]
    for level in LEVELS:
        lines.append("  -%s build: slopcc %d instructions, slopas %d, together %d" %
                     (level, tot[(level, 0)], tot[(level, 1)], tot[(level, 0)] + tot[(level, 1)]))
    lines.append("  speed: %.3f times fewer instructions with -O1 (slopcc %.3f, slopas %.3f); "
                 "threshold %.1f: %s" %
                 (speed, tot[("O0", 0)] / tot[("O1", 0)], tot[("O0", 1)] / tot[("O1", 1)],
                  SPEED_THRESHOLD, "met" if speed >= SPEED_THRESHOLD else "NOT met"))
    lines.append("  size: .text of slopcc %d bytes with -O0, %d with -O1 (%.1f%% smaller); "
                 "threshold %d%%: %s" %
                 (sizes["O0"], sizes["O1"], 100 * size, 100 * SIZE_THRESHOLD,
                  "met" if size >= SIZE_THRESHOLD else "NOT met"))
    lines.append("  context: .text of slopas %d and %d bytes; of the GCC -O2 build of slopcc "
                 "%d bytes" % (as_sizes["O0"], as_sizes["O1"], gcc_size))
    lines.append("  every assembly file and object is the same from both stage-2 builds and "
                 "from the GCC-built slopcc and slopas")
    os.makedirs(os.path.dirname(REPORT), exist_ok=True)
    with open(REPORT, "w") as f:
        f.write("\n".join(lines) + "\n\nsource slopcc-O0 slopas-O0 slopcc-O1 slopas-O1\n")
        for src in SRCS:
            f.write("%s %d %d %d %d\n" % ((src,) + counts[("O0", src)] + counts[("O1", src)]))
    print("\n".join(lines))
    if speed < SPEED_THRESHOLD or size < SIZE_THRESHOLD:
        print("slopcc-opt-gain: FAIL (a threshold is not met; every count in %s)" % REPORT)
        return 1
    print("slopcc-opt-gain: PASS (both thresholds met; every count in %s)" % REPORT)
    return 0


if __name__ == "__main__":
    sys.exit(main())
