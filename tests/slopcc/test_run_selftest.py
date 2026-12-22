#!/usr/bin/env python3
"""Self-test of how test_run.py, abi_matrix.py and libc_math.py run programs
(docs/slopcc/README.md §10 "Tests"), and that libc_math.py resolves relative and
absolute BUILD paths to the same absolute paths and runs the same checks in both.
Also check both compiler paths used by test_codegen.py from a different directory.

A program that crashes must leave no core file, and one that hangs must be reported as
timed out, not as a crash or an exit status. Both are checked on small Python programs,
with the core-size limit of this process raised as far as it may be, so that a runner
without its own limit does leave a core file (if the kernel's core_pattern is a name;
the limit the program sees is checked in any case).

Usage: test_run_selftest.py
"""

import importlib
import os
import resource
import runpy
import signal
import sys
import tempfile
from unittest.mock import patch

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
import abi_matrix  # noqa: E402
import libc_math  # noqa: E402
import test_run as T  # noqa: E402

LIBC_MATH_ENV = ("SLOPCC_TOOLS", "SLOPLIBC_START", "SLOPLIBC_LIB", "LIBC_TEST_OBJS")
PROBLEMS = []


def expect(ok, what, detail):
    if not ok:
        PROBLEMS.append(what)
        print("slopcc-run-selftest: FAIL: %s: %s" % (what, detail))


def reported(code, timeout):
    """What test_run.py reports of a program that prints nothing and exits with 0 when
    it behaves: the failed checks with their details."""
    found = []
    saved = T.check
    T.check = lambda ok, what, detail="": ok or found.append(what + ": " + detail)
    try:
        T.run_built([sys.executable, "-c", code], b"", 0, "case", timeout=timeout)
    finally:
        T.check = saved
    return "\n".join(found)


def load_libc_math(build, env):
    saved = {k: os.environ.get(k) for k in ("BUILD",) + LIBC_MATH_ENV}
    try:
        for key in ("BUILD",) + LIBC_MATH_ENV:
            os.environ.pop(key, None)
        os.environ["BUILD"] = build
        os.environ.update(env)
        sys.modules.pop("libc_math", None)
        return importlib.import_module("libc_math")
    finally:
        for key, value in saved.items():
            if value is None:
                os.environ.pop(key, None)
            else:
                os.environ[key] = value


def write_libc_math_exe(path, cwd, expected):
    with open(path, "w", encoding="utf-8") as f:
        f.write("#!%s\n" % sys.executable)
        f.write("import os, sys\n")
        f.write("if os.getcwd() != %r:\n" % cwd)
        f.write("    sys.stderr.write('wrong cwd: ' + os.getcwd() + '\\n')\n")
        f.write("    sys.exit(2)\n")
        f.write("sys.stdout.buffer.write(%r)\n" % expected)
    os.chmod(path, 0o755)


def run_libc_math_case(module, tag, work):
    calls = []
    original = module.check

    def recording(ok, what, detail=""):
        calls.append((ok, what))
        return original(ok, what, detail)

    module.check = recording
    module.checks = 0
    module.failures = 0
    exe = os.path.join(work, tag)
    write_libc_math_exe(exe, os.path.join(work, tag + ".d"), module.EXPECTED)
    module.run_libc_test(os.path.join(module.WORK, tag), tag)
    return calls, module.checks, module.failures


def codegen_paths_selftest():
    build = "build/codegen-relative"
    for tools in ("", build + "/stage2"):
        with patch.dict(os.environ, BUILD=build, SLOPCC_TOOLS=tools):
            paths = runpy.run_path(os.path.join(HERE, "test_codegen.py"))["BINARIES"]
        expected = [os.path.join(ROOT, tools or build + "/bin", "slopcc"),
                    os.path.join(ROOT, build, "bin", "slopcc-ubsan")]
        expect(paths == expected, "codegen compiler paths with SLOPCC_TOOLS=%r" % tools,
               (paths, expected))


def libc_math_selftest():
    saved_cwd = os.getcwd()
    original = sys.modules.get("libc_math")
    try:
        os.chdir(ROOT)
        base = os.path.join(ROOT, "build", "test", "slopcc")
        os.makedirs(base, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="libc-math-selftest-", dir=base) as tmp:
            abs_build = os.path.abspath(tmp)
            rel_build = os.path.relpath(abs_build, ROOT)
            work = os.path.join(abs_build, "test", "slopcc", "libc-math")
            os.makedirs(work)
            rels = {"SLOPLIBC_START": os.path.join("obj", "sloplibc", "arch", "x86_64",
                                                   "start.o"),
                    "SLOPLIBC_LIB": os.path.join("lib", "libsloplibc.a"),
                    "LIBC_TEST_OBJS": os.path.join("obj", "tests", "sloplibc",
                                                   "libc-test.o")}
            env_rel = {k: os.path.join(rel_build, v) for k, v in rels.items()}
            env_abs = {k: os.path.join(abs_build, v) for k, v in rels.items()}
            try:
                rel = load_libc_math(rel_build, env_rel)
                absolute = load_libc_math(abs_build, env_abs)
                for attr in ("BUILD", "TOOLS_DIR", "SLOPCC", "SLOPCC_UBSAN", "START",
                             "LIBC", "TEST_OBJS", "WORK"):
                    rv, av = getattr(rel, attr), getattr(absolute, attr)
                    all_abs = (all(os.path.isabs(p) for p in rv) if isinstance(rv, list)
                               else os.path.isabs(rv))
                    expect(rv == av and all_abs,
                           "libc_math resolves %s for relative and absolute BUILD" % attr,
                           "%r vs %r" % (rv, av))
                tag = "libc-test-slopcc-math"
                rel_calls, rel_checks, rel_failures = run_libc_math_case(rel, tag, work)
                abs_calls, abs_checks, abs_failures = run_libc_math_case(absolute, tag, work)
                wanted = [(True, "%s: exit status 0" % tag),
                          (True, "%s: nothing on standard error" % tag),
                          (True, "%s: standard output" % tag)]
                expect(rel_calls == abs_calls == wanted,
                       "libc_math runs the same checks for relative and absolute BUILD",
                       "%r vs %r" % (rel_calls, abs_calls))
                expect((rel_checks, rel_failures) == (3, 0) and
                       (abs_checks, abs_failures) == (3, 0),
                       "libc_math passes the same checks for relative and absolute BUILD",
                       "%r/%r vs %r/%r" % (rel_checks, rel_failures,
                                           abs_checks, abs_failures))
            except Exception as exc:
                expect(False, "libc_math runs with relative and absolute BUILD paths",
                       "%s: %s" % (type(exc).__name__, exc))
    finally:
        os.chdir(saved_cwd)
        if original is not None:
            sys.modules["libc_math"] = original
        else:
            sys.modules.pop("libc_math", None)


def main():
    soft, hard = resource.getrlimit(resource.RLIMIT_CORE)
    resource.setrlimit(resource.RLIMIT_CORE, (hard, hard))
    abort = "import os; os.abort()"
    hang = "import time; time.sleep(60)"
    for m in (T, abi_matrix, libc_math):
        by = m.__name__ + ": "
        with tempfile.TemporaryDirectory() as d:
            rc, so, _ = m.run([sys.executable, "-c", "import resource as r;"
                               "print(r.getrlimit(r.RLIMIT_CORE))"], cwd=d)
            expect(so == b"(0, 0)\n", by + "a program runs with core-size limit 0", so)
            rc, _, _ = m.run([sys.executable, "-c", abort], cwd=d)
            expect(rc == -signal.SIGABRT, by + "a crash is reported by its signal", rc)
            expect(os.listdir(d) == [], by + "a crash leaves no core file", os.listdir(d))
            rc, _, se = m.run([sys.executable, "-c", hang], cwd=d, timeout=1)
            expect(rc < -signal.SIGRTMAX and b"timed out" in se,
                   by + "a program that hangs is no crash and no exit status", (rc, se))
    text = reported(hang, 1)
    expect("timed out after" in text and "status" not in text,
           "a program that hangs is reported as timed out", repr(text))
    text = reported(abort, 60)
    expect("-%d" % signal.SIGABRT in text and "timed out" not in text,
           "a program that crashes is reported by its signal", repr(text))
    expect(reported("", 60) == "", "a program that behaves has no failure", "")
    codegen_paths_selftest()
    libc_math_selftest()
    if PROBLEMS:
        print("slopcc-run-selftest: FAIL (%d problems)" % len(PROBLEMS))
        return 1
    print("slopcc-run-selftest: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
