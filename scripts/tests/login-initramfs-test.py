#!/usr/bin/env python3
"""Inspect the Stage 6 #5b console-login initramfs: accounts, units and passwd mode."""

import os
import shutil
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
MKCPIO = ROOT / "scripts" / "mkcpio.py"
BUILD = Path(os.environ.get("BUILD", ROOT / "build"))
failures = 0
checks = 0


def check(name, condition, detail=""):
    global failures, checks
    checks += 1
    if condition:
        print(f"login-initramfs-test: PASS: {name}")
    else:
        failures += 1
        print(f"login-initramfs-test: FAIL: {name}{': ' + detail if detail else ''}",
              file=sys.stderr)


def list_archive(archive):
    result = subprocess.run([sys.executable, str(MKCPIO), "--list", str(archive)],
                            capture_output=True, cwd=ROOT)
    if result.returncode != 0:
        raise RuntimeError(result.stderr.decode(errors="replace"))
    entries = {}
    for line in result.stdout.decode().splitlines():
        fields = line.split("\t")
        if len(fields) != 9:
            raise RuntimeError(f"bad list line: {line!r}")
        entries[fields[0]] = {
            "mode": fields[1],
            "uid": fields[2],
            "gid": fields[3],
            "mtime": fields[4],
            "size": fields[5],
            "rdev_major": fields[6],
            "rdev_minor": fields[7],
            "target": fields[8],
        }
    return entries


def work_directory(archive):
    """One for each archive: make check tests several of them at the same time."""
    return BUILD / "test" / archive.stem


def main():
    if len(sys.argv) < 4:
        print("usage: login-initramfs-test.py ARCHIVE CONFIG_DIR OVERLAY_DIR [PROGRAM...]",
              file=sys.stderr)
        return 2
    archive = Path(sys.argv[1])
    config = Path(sys.argv[2])
    overlay = Path(sys.argv[3])
    if not archive.is_file():
        print(f"login-initramfs-test: FAIL: missing {archive}", file=sys.stderr)
        return 1
    entries = list_archive(archive)

    expected = {
        ".", "init", "bin", "dev", "etc", "home", "proc", "run", "sys", "tmp",
        "bin/slopctl", "bin/sloplogd", "bin/sloplog", "bin/slopbox", "bin/slopsh",
        "bin/getty", "bin/login", "bin/passwd",
        "bin/slopinit-selftest", "bin/slopinit-test-service",
        "bin/slopsh-smoke", "bin/slopsh-posix",
        "etc/passwd", "etc/group", "etc/shadow", "dev/console",
        "etc/slop", "etc/slop/services", "etc/slop/root-only",
        "etc/slop/sloplog.conf",
        "etc/slop/services/available", "etc/slop/services/enabled",
    }
    commands = {
        "base64", "cat", "chmod", "chown", "clear", "cp", "cut", "date", "df", "dmesg",
        "echo", "env", "find", "grep", "head", "hexdump", "id", "kill", "ln",
        "ls", "mkdir", "mount", "mv", "printf", "ps", "pwd", "readlink", "rm",
        "rmdir", "seq", "sleep", "sort", "stat", "strings", "sync", "tail", "tee",
        "touch", "umount", "uname", "uniq", "wc", "whoami", "xxd",
    }
    expected.update(f"bin/{command}" for command in commands)
    extra = [f"bin/{name}" for name in sys.argv[4:]]
    expected.update(extra)
    for path in (config / "available").glob("*.conf"):
        expected.add(f"etc/slop/services/available/{path.name}")
    for path in (config / "enabled").iterdir():
        if path.name.endswith(".conf"):
            expected.add(f"etc/slop/services/enabled/{path.name}")
    for path in overlay.rglob("*"):
        if path.is_file():
            expected.add(str(path.relative_to(overlay)))
        elif path.is_dir() and path != overlay:
            expected.add(str(path.relative_to(overlay)))

    check("archive has no unexpected entries", set(entries) <= expected,
          str(sorted(set(entries) - expected)))
    check("archive has every expected entry", expected <= set(entries),
          str(sorted(expected - set(entries))))

    check("init is executable", entries.get("init", {}).get("mode") == "100755")
    for name in ("bin/getty", "bin/login", *extra):
        check(f"{name} is executable", entries.get(name, {}).get("mode") == "100755")
    check("bin/passwd is setuid root mode 4755",
          entries.get("bin/passwd", {}).get("mode") == "104755",
          str(entries.get("bin/passwd")))
    check("etc/shadow is mode 0600",
          entries.get("etc/shadow", {}).get("mode") == "100600",
          str(entries.get("etc/shadow")))
    for name in ("etc/passwd", "etc/group"):
        check(f"{name} is mode 0644",
              entries.get(name, {}).get("mode") == "100644",
              str(entries.get(name)))
    overlay_homes = sorted(
        f"home/{path.name}" for path in (overlay / "home").iterdir()
        if path.is_dir()) if (overlay / "home").is_dir() else []
    expected_homes = {
        "home/alice": ("1000", "1000"),
        "home/locked": ("1001", "1001"),
    }
    if (overlay / "home" / "expired").is_dir():
        expected_homes["home/expired"] = ("1002", "1002")
    check("all overlay homes have expected owners",
          set(overlay_homes) <= set(expected_homes),
          str(sorted(set(overlay_homes) - set(expected_homes))))
    home = entries.get("home", {})
    check("home is owned 0:0 mode 0755",
          home.get("mode") == "40755" and home.get("uid") == "0" and
          home.get("gid") == "0", str(home))
    for name, (uid, gid) in expected_homes.items():
        entry = entries.get(name, {})
        check(f"{name} is owned {uid}:{gid} mode 0700",
              entry.get("mode") == "40700" and entry.get("uid") == uid and
              entry.get("gid") == gid, str(entry))
    for name in sorted(expected_homes):
        profile = entries.get(f"{name}/.profile", {})
        check(f"{name}/.profile is owned 0:0 mode 0644",
              profile.get("mode") == "100644" and profile.get("uid") == "0" and
              profile.get("gid") == "0", str(profile))
    for command in commands:
        name = f"bin/{command}"
        check(f"{name} is a slopbox symlink",
              entries.get(name, {}).get("mode") == "120777" and
              entries.get(name, {}).get("target") == "slopbox")

    console = entries.get("dev/console", {})
    check("dev/console is a 5:1 character device",
          console.get("mode") == "20600" and console.get("rdev_major") == "5" and
          console.get("rdev_minor") == "1", str(console))
    for path in (config / "enabled").iterdir():
        if not path.name.endswith(".conf"):
            continue
        name = f"etc/slop/services/enabled/{path.name}"
        check(f"{name} is a symlink", entries.get(name, {}).get("mode") == "120777")
        check(f"{name} target", entries.get(name, {}).get("target") ==
              f"../available/{path.name}", str(entries.get(name)))
    check("all other entries have uid/gid 0",
          all(e["uid"] == "0" and e["gid"] == "0"
              for name, e in entries.items() if name not in expected_homes))
    check("all entries have a fixed mtime",
          all(e["mtime"] == "0" for e in entries.values()))

    work = work_directory(archive)
    check("another archive has another work directory",
          work != work_directory(archive.with_name(f"other-{archive.name}")))
    shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True)
    result = subprocess.run([sys.executable, str(MKCPIO), "--extract", str(archive),
                             str(work)], capture_output=True, cwd=ROOT)
    check("archive extracts", result.returncode == 0,
          result.stderr.decode(errors="replace"))
    if result.returncode == 0:
        check("extracted /bin/passwd exists", (work / "bin/passwd").is_file())
        check("extracted /etc/shadow exists", (work / "etc/shadow").is_file())
        check("device node is not created on the host",
              not os.path.lexists(work / "dev/console"))

    reports = BUILD / "reports"
    reports.mkdir(parents=True, exist_ok=True)
    report = reports / (
        f"login-initramfs-{time.strftime('%Y%m%dT%H%M%SZ', time.gmtime())}-"
        f"{os.getpid()}.txt")
    report.write_text(
        "test: console-login initramfs contents\n"
        f"when: {time.strftime('%Y-%m-%dT%H:%M:%SZ', time.gmtime())}\n"
        f"checks: {checks}\n"
        f"result: {'FAIL' if failures else 'PASS'}\n")
    if failures:
        print(f"login-initramfs-test: FAIL ({failures} of {checks} checks); "
              f"report: {report}", file=sys.stderr)
        return 1
    print(f"login-initramfs-test: PASS ({checks} checks); report: {report}")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Exception as exc:
        print(f"login-initramfs-test: FAIL: {exc}", file=sys.stderr)
        sys.exit(1)
