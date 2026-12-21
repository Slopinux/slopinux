#!/usr/bin/env python3
"""The instruction-counting plugin and its script (make qemu-insn-count-test; 14l,
docs/slopcc/README.md §18).

  - tests/slopcc/insn-count/probe.s, a static program whose executed instructions are
    known, counts exactly 2006 without arguments and 2010 with one (a rep movsb is one
    instruction);
  - scripts/count-insns.sh passes the command's output and exit status through, writes
    the count to -o FILE or standard error, and exits 125 without a plugin or a command;
    a program that cannot start gives the emulator's status 1 and the count 0;
  - the count is deterministic: slopcc compiling one of its own sources, in a fixed
    environment and with its output file removed first, gives the same count on three
    runs;
  - liveness (slopcc/ra.c) does not take a pass per block: on a function whose 2000
    blocks jump backwards in the layout, each to the one before it, with 1500
    variables live along the chain, slopcc -S -O1 executes fewer than 4 times the
    instructions of -O0 (2.45 times with the postorder; 19 times when the passes ran
    in reverse layout order and one pass carried liveness one block back);
  - a wrapper emulator (QEMU_USER) that logs its arguments and execs the real
    emulator runs every counted phase of this test and of tests/slopcc/opt_gain.py's
    counted compile and assemble runs, while count-insns.sh keeps QEMU_USER out of
    the guest environment.

Needs qemu-x86_64 (QEMU_USER) with plugin support.
"""

import importlib
import os
import re
import shlex
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
BUILD = os.environ.get("BUILD", os.path.join(ROOT, "build"))
# The slopcc, slopas, slopld and sloparc under test: build/bin's, or stage 2's with
# SLOPCC_TOOLS (14m, make slopcc-stage2-suites); their UBSan builds stay build/bin's.
TOOLS_DIR = os.environ.get("SLOPCC_TOOLS") or os.path.join(BUILD, "bin")
AS = os.environ.get("AS", "as")
LD = os.environ.get("LD", "ld")
PLUGIN = os.environ.get("QEMU_INSN_COUNT", os.path.join(BUILD, "tools", "qemu-insn-count.so"))
SLOPCC = os.path.join(TOOLS_DIR, "slopcc")
SCRIPT = os.path.join(ROOT, "scripts", "count-insns.sh")
SCRATCH = os.path.join(BUILD, "test", "insn-count")
TIMEOUT = 600

checks = 0
failures = 0


def check(ok, what, detail=""):
    global checks, failures
    checks += 1
    if not ok:
        failures += 1
        print("qemu-insn-count-test: FAIL: %s" % what)
        if detail:
            print("    " + detail[:3000].replace("\n", "\n    "))
    return ok


def run(argv, env=None):
    e = dict(os.environ) if env is None else env
    e.setdefault("BUILD", BUILD)
    e.setdefault("QEMU_INSN_COUNT", PLUGIN)
    e.setdefault("QEMU_USER", os.environ.get("QEMU_USER", "qemu-x86_64"))
    p = subprocess.run(argv, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                       stdin=subprocess.DEVNULL, timeout=TIMEOUT, env=e)
    return p.returncode, p.stdout.decode("utf-8", "replace"), p.stderr.decode("utf-8", "replace")


def fixed_env():
    """The fixed environment of the deterministic and jump-chain runs."""
    return {"PATH": "/usr/bin:/bin", "BUILD": BUILD, "QEMU_INSN_COUNT": PLUGIN,
            "QEMU_USER": os.environ.get("QEMU_USER", "qemu-x86_64")}


def make_wrapper(path, log, real):
    with open(path, "w") as f:
        # count-insns.sh passes -plugin FILE -d plugin -D LOG before the guest.
        f.write("#!/bin/sh\n"
                'if [ "${QEMU_USER+x}" = x ]; then state=leak; else state=clean; fi\n'
                "printf '%s\\t%s\\t%s\\n' \"$state\" \"${7##*/}\" \"$*\" >> " + shlex.quote(log) + "\n"
                "exec " + shlex.quote(real) + " \"$@\"\n")
    os.chmod(path, 0o755)


def wrapper_calls(log):
    calls = []
    if os.path.exists(log):
        with open(log) as f:
            for line in f:
                calls.append(tuple(line.rstrip("\n").split("\t", 2)))
    return calls


def counted(argv, env=None):
    """(status, stdout, count or None, stderr) of argv under count-insns.sh -o."""
    out = os.path.join(SCRATCH, "count.txt")
    if os.path.exists(out):
        os.remove(out)
    rc, o, e = run([SCRIPT, "-o", out] + argv, env)
    n = None
    if os.path.exists(out):
        with open(out) as f:
            text = f.read()
        if re.fullmatch(r"[0-9]+\n", text):
            n = int(text)
    return rc, o, n, e


def chain_source(blocks, nvars):
    """A function whose blocks jump backwards in the layout, each to the one before it,
    with every variable live along the whole chain."""
    out = ["long id(long);", "long f(void)", "{", "    long s = 0;"]
    out += ["    long v%d = id(%d);" % (k, k) for k in range(nvars)]
    out += ["    goto L%d;" % (blocks - 1), "L0:"]
    out += ["    s += v%d;" % k for k in range(nvars)]
    out.append("    return s;")
    for k in range(1, blocks):
        out += ["L%d:" % k, "    v%d += v%d;" % (k % nvars, k * 7 % nvars),
                "    goto L%d;" % (k - 1)]
    return "\n".join(out + ["}", ""])


def main():
    os.makedirs(SCRATCH, exist_ok=True)
    saved_qemu_user = os.environ.get("QEMU_USER")
    qemu = saved_qemu_user or "qemu-x86_64"
    real_qemu = os.path.abspath(qemu) if os.sep in qemu else (shutil.which(qemu) or qemu)
    wrapper = os.path.join(SCRATCH, "qemu-wrapper")
    wlog = os.path.join(SCRATCH, "qemu-wrapper.log")
    if os.path.exists(wlog):
        os.remove(wlog)
    make_wrapper(wrapper, wlog, real_qemu)
    os.environ["QEMU_USER"] = wrapper
    probe = os.path.join(SCRATCH, "probe")
    rc, o, e = run([AS, "--64", "-o", probe + ".o",
                    os.path.join(ROOT, "tests", "slopcc", "insn-count", "probe.s")])
    if not check(rc == 0, "probe: assembled", e):
        return 1
    rc, o, e = run([LD, "-static", "-o", probe, probe + ".o"])
    if not check(rc == 0, "probe: linked", e):
        return 1
    rc, o, n, e = counted([probe])
    check(rc == 0 and n == 2006 and e == "", "probe: 2006 instructions",
          "status %d, count %r\n%s" % (rc, n, e))
    rc, o, n, e = counted([probe, "rep"])
    check(rc == 0 and n == 2010 and e == "", "probe with rep movsb: 2010 instructions",
          "status %d, count %r\n%s" % (rc, n, e))
    rc, o, e = run([SCRIPT, probe])
    check(rc == 0 and o == "" and e == "count-insns: 2006 instructions\n",
          "without -o the count goes to standard error", "status %d\n%s" % (rc, e))
    # the command's output and status pass through
    rc, o, n, e = counted([SLOPCC, "-O9", "x.c"])
    check(rc == 2 and "optimisation level not supported" in e and n is not None and n > 0,
          "the command's status and standard error pass through, and are counted",
          "status %d, count %r\n%s" % (rc, n, e))
    csrc = os.path.join(SCRATCH, "one.c")
    with open(csrc, "w") as f:
        f.write("int counted_object;\n")
    rc, o, n, e = counted([SLOPCC, "-E", "-P", csrc])
    check(rc == 0 and "int counted_object;" in o and n is not None,
          "the command's standard output passes through", "status %d\n%s" % (rc, e))
    # failures of the tool itself
    env = dict(os.environ, QEMU_INSN_COUNT=os.path.join(SCRATCH, "no-such-plugin.so"))
    rc, o, e = run([SCRIPT, probe], env)
    check(rc == 125 and "no plugin" in e, "a missing plugin: status 125", e)
    rc, o, n, e = counted([os.path.join(SCRATCH, "no-such-program")])
    check(rc == 1 and n == 0, "a program that does not start: the emulator's status 1 and "
          "the count 0", "status %d, count %r\n%s" % (rc, n, e))
    rc, o, e = run([SCRIPT])
    check(rc == 125 and "usage" in e, "no command: status 125", e)
    # deterministic: three runs of slopcc on one of its own sources
    src = os.path.join("slopcc", "ofold.c")
    env = fixed_env()
    counts = []
    for k in range(3):
        asm = os.path.join(SCRATCH, "ofold.s")
        if os.path.exists(asm):
            os.remove(asm)  # the same state each time: slopcc creates its output
        rc, o, n, e = counted([SLOPCC, "-S", "-O1", "-I", "slopcc", "-I", "sloplibc/include",
                               "-I", "sloplibc/arch/x86_64", "-o", asm, src], env)
        check(rc == 0 and n is not None, "slopcc -S -O1 %s: run %d counted" % (src, k + 1), e)
        counts.append(n)
    check(len(set(counts)) == 1 and counts[0] is not None,
          "the count is the same on every run", repr(counts))
    # the liveness of a chain of backward jumps: a bounded number of passes
    chain = os.path.join(SCRATCH, "chain.c")
    with open(chain, "w") as f:
        f.write(chain_source(2000, 1500))
    work = []
    for level in ("-O0", "-O1"):
        asm = os.path.join(SCRATCH, "chain.s")
        if os.path.exists(asm):
            os.remove(asm)
        rc, o, n, e = counted([SLOPCC, "-S", level, "-o", asm, chain], env)
        check(rc == 0 and n is not None, "slopcc -S %s on the jump chain: counted" % level, e)
        work.append(n or 0)
    check(work[0] > 0 and work[1] < 4 * work[0],
          "liveness of 2000 blocks jumping backwards: -O1 under 4 times -O0's instructions",
          "-O0 %d, -O1 %d" % tuple(work))
    calls = wrapper_calls(wlog)

    def called(text):
        return sum(text in args for _, _, args in calls)

    check(len(calls) == 11 and called(probe) == 3 and called("-O9") == 1 and
          called("-E -P") == 1 and called("no-such-program") == 1 and
          called("ofold.c") == 3 and called("chain.c") == 2,
          "the wrapper emulator runs every counted phase",
          "%d calls:\n%s" % (len(calls), "\n".join(args for _, _, args in calls)))
    check(all(state == "clean" for state, _, _ in calls),
          "count-insns.sh keeps QEMU_USER out of the guest environment",
          repr([call for call in calls if call[0] != "clean"]))
    # opt_gain.py's counted phases (the benchmark), with the probe as a stand-in for
    # both stage-2 tools: the wrapper must see both compiles and both assemblies.
    fake = os.path.join(SCRATCH, "slopcc-review-opt-gain-fake")
    fake_work = os.path.join(SCRATCH, "opt-gain-work")
    shutil.rmtree(fake_work, ignore_errors=True)
    for level in ("O0", "O1"):
        root = fake + "-" + level
        shutil.rmtree(root, ignore_errors=True)
        bindir = os.path.join(root, "bin")
        os.makedirs(bindir)
        os.makedirs(os.path.join(fake_work, level))
        for tool in ("slopcc", "slopas"):
            os.symlink(os.path.abspath(probe), os.path.join(bindir, tool))
    saved_env = {k: os.environ.get(k) for k in ("QEMU_USER", "QEMU_INSN_COUNT", "BUILD", "PATH")}
    os.environ["PATH"] = os.path.abspath(SCRATCH) + os.pathsep + os.defpath
    os.environ["QEMU_USER"] = os.path.basename(wrapper)
    os.environ["QEMU_INSN_COUNT"] = PLUGIN
    os.environ["BUILD"] = BUILD
    sys.modules.pop("opt_gain", None)
    if HERE not in sys.path:
        sys.path.insert(0, HERE)
    opt = importlib.import_module("opt_gain")
    opt.SLOPCC2 = fake
    opt.WORK = fake_work
    before = len(calls)
    try:
        results = [opt.one(level, "wrapper.c") for level in ("O0", "O1")]
    finally:
        for key, value in saved_env.items():
            if value is None:
                os.environ.pop(key, None)
            else:
                os.environ[key] = value
        sys.modules.pop("opt_gain", None)
    new = wrapper_calls(wlog)[before:]
    check(all(r is not None and r[0] > 0 and r[1] > 0 for r in results) and
          len(new) == 4 and
          sorted(tool for _, tool, _ in new) == ["slopas", "slopas", "slopcc", "slopcc"] and
          all(state == "clean" for state, _, _ in new),
          "opt_gain.py: the wrapper emulator runs both counted phases of both builds",
          "results %r, calls %r" % (results, new))
    if saved_qemu_user is None:
        os.environ.pop("QEMU_USER", None)
    else:
        os.environ["QEMU_USER"] = saved_qemu_user
    if failures:
        print("qemu-insn-count-test: FAIL (%d of %d checks)" % (failures, checks))
        return 1
    print("qemu-insn-count-test: PASS (%d checks; the probe counts 2006 and 2010 "
          "instructions; slopcc -S -O1 %s: %d instructions on each of 3 runs; the jump "
          "chain: %d at -O0, %d at -O1; the wrapper emulator caught all %d calls)" %
          (checks, src, counts[0], work[0], work[1], len(wrapper_calls(wlog))))
    return 0


if __name__ == "__main__":
    sys.exit(main())
