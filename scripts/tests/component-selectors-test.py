#!/usr/bin/env python3
"""Check the component suites' build/archive selectors (issue #392).

scripts/tests/journal-fuzz-test.sh, slopcrypto-test.sh and slopuser-auth-test.sh take
environment variables naming the builds (and archives) to check. A whitespace-only
value must fail with a clear diagnostic instead of word-splitting to an empty list and
skipping the checks. Unset variables still select their defaults, and explicit subsets
(as the slopcc targets pass them) run only the named entries.

Each script runs in an isolated fake build tree with stand-ins for objdump and nm (and
for the test programs), so nothing is compiled or booted.

Usage: component-selectors-test.py
"""

import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BUILD = Path(os.environ.get("BUILD", "build"))
WORK = (BUILD if BUILD.is_absolute() else ROOT / BUILD) / "test" / "component-selectors"
TEMPLATE = WORK / "template"
STUBS = WORK / "stubs"
BRANCH_LIST = WORK / "branches.txt"

JOURNAL_BINS = ["journal-fuzz-debug", "journal-fuzz-ubsan", "journal-fuzz"]
CRYPTO_BINS = ["slopcrypto-test", "slopcrypto-test-ubsan"]
CRYPTO_ARCHIVES = ["libslopcrypto.a", "libslopcrypto-ubsan.a"]
AUTH_BINARIES = ["login", "login-verify", "passwd", "slopuser",
                 "login-ubsan", "login-verify-ubsan", "passwd-ubsan", "slopuser-ubsan"]
SELECTORS = ("JOURNAL_FUZZ_BINS", "SLOPCRYPTO_TEST_BINS",
             "SLOPCRYPTO_TEST_ARCHIVES", "SLOPUSER_AUTH_TEST_BUILDS")

failures = 0
checks = 0


def check(name, good, detail=""):
    global failures, checks
    checks += 1
    if not good:
        failures += 1
        print(f"component-selectors-test: FAIL: {name}"
              + (f": {detail}" if detail else ""), file=sys.stderr)


def write_exec(path, text):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text)
    path.chmod(0o755)


def make_template():
    shutil.rmtree(TEMPLATE, ignore_errors=True)
    build = TEMPLATE
    for name in JOURNAL_BINS:
        write_exec(build / "bin" / name, """#!/bin/sh
echo "bin $(basename "$0")" >>"$SELECTED_LOG"
echo "journal-fuzz: parsed ${JOURNAL_FUZZ_COUNT:-0} files, ${JOURNAL_FUZZ_COUNT:-0} records" >&2
exit 0
""")
    for name in CRYPTO_BINS:
        write_exec(build / "bin" / name, """#!/bin/sh
echo "bin $(basename "$0")" >>"$SELECTED_LOG"
echo "slopcrypto-test: PASS"
exit 0
""")
    write_exec(build / "bin" / "slopuser-auth-test", """#!/bin/sh
if [ "${1:-}" = verify ]; then
    [ "${3:-}" = secret ] && exit 0
    exit 1
fi
exit 0
""")
    for name in ("getty-test", "login-verify-test"):
        write_exec(build / "bin" / name, "#!/bin/sh\nexit 0\n")
    for name in AUTH_BINARIES:
        # login-verify refuses to run without root.
        status = 2 if name.startswith("login-verify") else 0
        write_exec(build / "bin" / name, f"#!/bin/sh\nexit {status}\n")
    for name in ("slopuser-test", "passwd-test",
                 "slopuser-test-ubsan", "passwd-test-ubsan"):
        write_exec(build / "bin" / name, "#!/bin/sh\n# SLOPUSER_TEST_KILL_AT\n")
    for objects in (build / "obj", build / "obj" / "ubsan"):
        for name in ("slopuser-test/slopauth/db.o", "slopuser-test/slopauth/attempts.o",
                     "passwd-test/slopauth/auth.o"):
            path = objects / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text("SLOPUSER_TEST_KILL_AT\n")
    for name in CRYPTO_ARCHIVES + ["libslopauth.a", "libslopauth-ubsan.a"]:
        path = build / "lib" / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text("!<arch>\n")
    dummy = build / "obj" / "slopcrypto" / "src" / "dummy.o"
    dummy.parent.mkdir(parents=True, exist_ok=True)
    dummy.write_text("")
    BRANCH_LIST.write_text("dummy.o dummy 0 main -\n")

    write_exec(STUBS / "objdump", """#!/bin/sh
for arg in "$@"; do
    last=$arg
done
name=$(basename "$last")
echo "objdump $name" >>"$SELECTED_LOG"
if [ "$name" = dummy.o ]; then
    echo '0000000000000000 <dummy>:'
else
    for func in auth_verify_password auth_waste_time auth_hash_password \
            auth_read_line auth_read_new_password login_verify login_read_request \
            main; do
        echo "0000000000000000 <$func>:"
        n=0
        while [ "$n" -lt 5 ]; do
            echo "   0: call 0 <slop_wipe>"
            n=$((n + 1))
        done
        echo
    done
fi
""")
    write_exec(STUBS / "nm", """#!/bin/sh
for arg in "$@"; do
    last=$arg
done
echo "nm $(basename "$last")" >>"$SELECTED_LOG"
echo "0000000000000000 T rsa_verify"
""")


def run_script(script, settings):
    build = WORK / "build"
    shutil.rmtree(build, ignore_errors=True)
    shutil.copytree(TEMPLATE, build)
    selected_path = WORK / "selected.log"
    selected_path.write_text("")
    env = {name: value for name, value in os.environ.items()
           if not re.match(r"(JOURNAL_FUZZ|SLOPCRYPTO|SLOPUSER)_", name)
           and name not in SELECTORS + ("BUILD", "PYTHON")}
    env.update({
        "BUILD": str(build),
        "PATH": f"{STUBS}:{env.get('PATH', '')}",
        "PYTHON": "true",
        "SELECTED_LOG": str(selected_path),
        "JOURNAL_FUZZ_COUNT": "4",
        "SLOPCRYPTO_BRANCH_LIST": str(BRANCH_LIST),
    })
    env.update(settings)
    result = subprocess.run(["sh", str(ROOT / "scripts/tests" / script)], cwd=ROOT,
                            env=env, text=True, stdin=subprocess.DEVNULL,
                            capture_output=True, timeout=30, check=False)
    lines = selected_path.read_text().splitlines()
    return result.returncode, result.stdout + result.stderr, lines


def chosen(lines, kind):
    return [line.split(" ", 1)[1] for line in lines if line.startswith(kind + " ")]


def check_refused(label, script, variable, settings, kind):
    status, output, lines = run_script(script, settings)
    ran = chosen(lines, kind)
    good = (status == 1 and variable in output and "at least one" in output
            and not ran)
    check(f"{label} rejects whitespace-only {variable}", good,
          f"status {status}, ran {ran}, output {output.strip()[:500]!r}")


def check_runs(label, script, settings, bins=None, archives=None, objdump=None):
    status, output, lines = run_script(script, settings)
    got_bins = chosen(lines, "bin")
    got_archives = chosen(lines, "nm")
    got_objdump = chosen(lines, "objdump")
    good = status == 0
    if bins is not None:
        good = good and got_bins == bins
    if archives is not None:
        good = good and got_archives == archives
    if objdump is not None:
        good = good and got_objdump == objdump
    check(label, good, f"status {status}, bins {got_bins}, archives {got_archives}, "
          f"objdump {got_objdump}, output {output.strip()[:500]!r}")


def main():
    shutil.rmtree(WORK, ignore_errors=True)
    make_template()

    for variable, script, kind in (
            ("JOURNAL_FUZZ_BINS", "journal-fuzz-test.sh", "bin"),
            ("SLOPCRYPTO_TEST_BINS", "slopcrypto-test.sh", "bin"),
            ("SLOPCRYPTO_TEST_ARCHIVES", "slopcrypto-test.sh", "nm"),
            ("SLOPUSER_AUTH_TEST_BUILDS", "slopuser-auth-test.sh", "objdump")):
        for value in ("   ", "\t\n "):
            check_refused(f"{script} with {value!r}", script, variable,
                          {variable: value}, kind)

    check_runs("journal-fuzz defaults", "journal-fuzz-test.sh", {},
               bins=JOURNAL_BINS)
    check_runs("journal-fuzz explicit slopcc subset", "journal-fuzz-test.sh",
               {"JOURNAL_FUZZ_BINS": "journal-fuzz-debug journal-fuzz"},
               bins=["journal-fuzz-debug", "journal-fuzz"])
    check_runs("journal-fuzz explicit single build", "journal-fuzz-test.sh",
               {"JOURNAL_FUZZ_BINS": "journal-fuzz-ubsan"},
               bins=["journal-fuzz-ubsan"])

    check_runs("slopcrypto defaults", "slopcrypto-test.sh", {},
               bins=CRYPTO_BINS, archives=CRYPTO_ARCHIVES)
    check_runs("slopcrypto explicit slopcc subset", "slopcrypto-test.sh",
               {"SLOPCRYPTO_TEST_BINS": "slopcrypto-test",
                "SLOPCRYPTO_TEST_ARCHIVES": "libslopcrypto.a"},
               bins=["slopcrypto-test"], archives=["libslopcrypto.a"])
    check_runs("slopcrypto explicit slopcc UBSan subset", "slopcrypto-test.sh",
               {"SLOPCRYPTO_TEST_BINS": "slopcrypto-test-ubsan",
                "SLOPCRYPTO_TEST_ARCHIVES": "libslopcrypto-ubsan.a"},
               bins=["slopcrypto-test-ubsan"],
               archives=["libslopcrypto-ubsan.a"])

    check_runs("slopuser-auth defaults", "slopuser-auth-test.sh", {},
               objdump=AUTH_BINARIES)
    check_runs("slopuser-auth explicit slopcc regular subset",
               "slopuser-auth-test.sh",
               {"SLOPUSER_AUTH_TEST_BUILDS": "regular"},
               objdump=["login", "login-verify", "passwd", "slopuser"])
    check_runs("slopuser-auth explicit slopcc UBSan subset",
               "slopuser-auth-test.sh",
               {"SLOPUSER_AUTH_TEST_BUILDS": "ubsan"},
               objdump=["login-ubsan", "login-verify-ubsan", "passwd-ubsan",
                        "slopuser-ubsan"])

    shutil.rmtree(WORK, ignore_errors=True)
    if failures:
        print(f"component-selectors-test: FAIL ({failures} of {checks} checks)",
              file=sys.stderr)
        return 1
    print(f"component-selectors-test: PASS ({checks} checks)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
