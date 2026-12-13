#!/usr/bin/env python3
"""Host tests for slopfetch: flags, bounded output, labels, color and package count."""

import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
BUILD = Path(os.environ.get("BUILD", ROOT / "build")).resolve()
BINARY = BUILD / "bin" / "slopfetch"
WORK = BUILD / "test" / "slopfetch"
failures = 0
checks = 0


def check(name, condition, detail=""):
    global failures, checks
    checks += 1
    if condition:
        print(f"slopfetch-test: PASS: {name}")
    else:
        failures += 1
        print(f"slopfetch-test: FAIL: {name}{': ' + detail if detail else ''}",
              file=sys.stderr)


def run(args, env=None):
    return subprocess.run([str(BINARY), *args], capture_output=True, timeout=20,
                          env=dict(os.environ, **(env or {})))


def main() -> int:
    if not BINARY.exists():
        print(f"slopfetch-test: missing {BINARY}", file=sys.stderr)
        return 1
    if WORK.exists():
        shutil.rmtree(WORK)
    WORK.mkdir(parents=True, mode=0o700)
    home = WORK / "home"
    store = WORK / "store"
    home.mkdir(mode=0o700)
    store.mkdir(mode=0o700)
    for name in ["0" * 64, "a" * 64, "f" * 64, "not-a-store", "."]:
        if name == ".":
            continue
        (store / name).mkdir()
    # A non-store name must not be counted.
    (store / "not-a-store").mkdir(exist_ok=True)

    result = run(["--version"])
    check("--version exits 0", result.returncode == 0, result.stderr.decode())
    check("--version text", result.stdout == b"slopfetch 0.1.2\n", result.stdout)

    result = run(["--help"])
    text = result.stdout.decode(errors="replace")
    check("--help exits 0", result.returncode == 0)
    for option in ("--color", "--no-color", "--no-logo", "--help", "--version"):
        check(f"--help names {option}", option in text, text)

    result = run(["--not-an-option"])
    check("unknown option exits 2", result.returncode == 2, result.stderr.decode())
    check("unknown option is named", b"--not-an-option" in result.stderr,
          result.stderr.decode())

    env = {
        "HOME": str(home),
        "SHELL": "/bin/test-shell",
        "TERM": "slop-test-term",
        "SLOPFETCH_SPAM_STORE": str(store),
        "NO_COLOR": "",
    }
    result = run(["--no-color"], env)
    out = result.stdout.decode(errors="replace")
    check("plain output exits 0", result.returncode == 0, result.stderr.decode())
    check("plain output has no escape byte", "\x1b" not in out, repr(out[:200]))
    for label in ("OS", "Host", "Kernel", "Uptime", "Packages", "Shell",
                  "User", "Memory", "CPU", "Disk", "Terminal"):
        check(f"plain output has {label}", label + ":" in out, out)
    check("logo is printed", "SLOPINUX" in out and "o o" in out, out)
    check("shell comes from the environment", "Shell: /bin/test-shell" in out, out)
    check("terminal comes from the environment", "Terminal: slop-test-term" in out, out)
    check("store objects are counted", "Packages: 3" in out, out)
    check("kernel is non-empty", not any(line == "Kernel: " for line in out.splitlines()), out)
    check("user is non-empty", not any(line == "User: " for line in out.splitlines()), out)
    check("cpu is non-empty", not any(line == "CPU: " for line in out.splitlines()), out)
    check("memory is MiB or n/a", "Memory: " in out and (
        "MiB" in out or "Memory: n/a" in out), out)
    check("disk is GiB/MiB or n/a", "Disk: " in out and (
        "GiB" in out or "MiB" in out or "Disk: n/a" in out), out)
    check("lines are bounded", all(len(line) < 400 for line in out.splitlines()), out)

    result = run(["--no-color"], dict(env, TERM="slop\x1bterm", SHELL="/bin/\x1bshell"))
    text = result.stdout.decode(errors="replace")
    check("control bytes from the environment are sanitized",
          "\x1b" not in text and "slop?term" in text and "/bin/?shell" in text,
          repr(text[:200]))

    result = run(["--no-color", "--no-logo"], env)
    text = result.stdout.decode(errors="replace")
    check("--no-logo exits 0", result.returncode == 0, result.stderr.decode())
    check("--no-logo drops the logo", "SLOPINUX" not in text and text.startswith("OS:"), text)

    result = run(["--color"], env)
    text = result.stdout.decode(errors="replace")
    check("--color exits 0", result.returncode == 0, result.stderr.decode())
    check("--color emits ANSI", "\x1b[" in text and "SLOPINUX" in text, repr(text[:200]))

    result = run([], env)
    text = result.stdout.decode(errors="replace")
    check("a pipe defaults to no color", "\x1b" not in text, repr(text[:200]))

    result = run([], dict(env, NO_COLOR="1"))
    text = result.stdout.decode(errors="replace")
    check("NO_COLOR disables color", "\x1b" not in text, repr(text[:200]))

    result = run(["--color", "--no-color"], env)
    text = result.stdout.decode(errors="replace")
    check("the last color flag wins", "\x1b" not in text, repr(text[:200]))

    # A missing store must not be an error: it prints n/a instead.
    result = run(["--no-color"], dict(env, SLOPFETCH_SPAM_STORE=str(WORK / "absent")))
    check("a missing store is n/a", result.returncode == 0 and "Packages: n/a" in
          result.stdout.decode(errors="replace"), result.stdout.decode(errors="replace"))

    print(f"slopfetch-test: {checks - failures} of {checks} checks passed")
    return 0 if failures == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
