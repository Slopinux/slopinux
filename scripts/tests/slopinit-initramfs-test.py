#!/usr/bin/env python3
"""Inspect the Stage 3 initramfs (Stage 3 #2/#6): entries, modes, device, symlinks."""

import os
import shutil
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
MKCPIO = ROOT / "scripts" / "mkcpio.py"
BUILD = Path(os.environ.get("BUILD", ROOT / "build"))
WORK = BUILD / "test" / "slopinit-initramfs"
failures = 0
checks = 0


def check(name, condition, detail=""):
    global failures, checks
    checks += 1
    if condition:
        print(f"slopinit-initramfs-test: PASS: {name}")
    else:
        failures += 1
        print(f"slopinit-initramfs-test: FAIL: {name}{': ' + detail if detail else ''}",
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


def main():
    if len(sys.argv) != 4:
        print("usage: slopinit-initramfs-test.py ARCHIVE INIT_BINARY CONFIG_DIR",
              file=sys.stderr)
        return 2
    archive = Path(sys.argv[1])
    init_binary = Path(sys.argv[2])
    config = Path(sys.argv[3])
    if not archive.is_file():
        print(f"slopinit-initramfs-test: FAIL: missing {archive}", file=sys.stderr)
        return 1
    entries = list_archive(archive)

    commands = {
        "base64", "cat", "chmod", "chown", "clear", "cp", "cut", "date", "df", "dmesg",
        "echo", "env", "find", "grep", "head", "hexdump", "id", "kill", "ln",
        "ls", "mkdir", "mount", "mv", "printf", "ps", "pwd", "readlink", "rm",
        "rmdir", "seq", "sleep", "sort", "stat", "strings", "sync", "tail", "tee",
        "touch", "umount", "uname", "uniq", "wc", "whoami", "xxd",
    }
    expected = {
        ".", "init", "bin", "dev", "etc", "proc", "run", "sys", "tmp",
        "bin/slopctl", "bin/sloplogd", "bin/sloplog", "bin/slopbox",
        "bin/getty", "bin/login", "bin/passwd",
        "bin/slopinit-selftest", "bin/slopinit-test-service", "bin/slopsh", "bin/slopsh-smoke",
        "bin/slopsh-posix",
        "etc/passwd", "etc/group", "etc/slop", "etc/slop/services",
        "etc/slop/sloplog.conf",
        "etc/slop/services/available", "etc/slop/services/enabled",
        "etc/slop/root-only", "dev/console",
    }
    for path in (config / "available").glob("*.conf"):
        expected.add(f"etc/slop/services/available/{path.name}")
    for path in (config / "enabled").iterdir():
        if path.name.endswith(".conf"):
            expected.add(f"etc/slop/services/enabled/{path.name}")
    expected.update(f"bin/{command}" for command in commands)

    check("archive has no unexpected entries", set(entries) <= expected,
          str(sorted(set(entries) - expected)))
    check("archive has every expected entry", expected <= set(entries),
          str(sorted(expected - set(entries))))

    check("root directory entry", entries.get(".", {}).get("mode") == "40755")
    check("init is executable", entries.get("init", {}).get("mode") == "100755")
    check("tmp is world-writable", entries.get("tmp", {}).get("mode") == "41777")
    check("etc/passwd is mode 0644", entries.get("etc/passwd", {}).get("mode") ==
          "100644")
    check("etc/group is mode 0644", entries.get("etc/group", {}).get("mode") ==
          "100644")
    check("etc/slop/root-only is mode 0600",
          entries.get("etc/slop/root-only", {}).get("mode") == "100600")
    for name in ("bin/slopctl", "bin/sloplogd", "bin/sloplog", "bin/slopbox",
                 "bin/getty", "bin/login",
                 "bin/slopinit-selftest", "bin/slopinit-test-service", "bin/slopsh",
                 "bin/slopsh-smoke", "bin/slopsh-posix"):
        check(f"{name} is executable", entries.get(name, {}).get("mode") == "100755")
    check("bin/passwd is setuid root mode 4755",
          entries.get("bin/passwd", {}).get("mode") == "104755")
    for command in commands:
        name = f"bin/{command}"
        check(f"{name} is a slopbox symlink",
              entries.get(name, {}).get("mode") == "120777" and
              entries.get(name, {}).get("target") == "slopbox")
    check("all entries have uid/gid 0",
          all(e["uid"] == "0" and e["gid"] == "0" for e in entries.values()))
    check("all entries have a fixed mtime",
          all(e["mtime"] == "0" for e in entries.values()))

    check("etc/slop/sloplog.conf is mode 0644",
          entries.get("etc/slop/sloplog.conf", {}).get("mode") == "100644",
          str(entries.get("etc/slop/sloplog.conf")))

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

    shutil.rmtree(WORK, ignore_errors=True)
    WORK.mkdir(parents=True)
    result = subprocess.run([sys.executable, str(MKCPIO), "--extract", str(archive),
                             str(WORK)], capture_output=True, cwd=ROOT)
    check("archive extracts", result.returncode == 0,
          result.stderr.decode(errors="replace"))
    if result.returncode == 0:
        check("extracted /init matches slopinit",
              (WORK / "init").read_bytes() == init_binary.read_bytes())
        check("extracted /bin/slopctl exists", (WORK / "bin/slopctl").is_file())
        passwd = (WORK / "etc/passwd").read_text() if (WORK / "etc/passwd").is_file() else ""
        group = (WORK / "etc/group").read_text() if (WORK / "etc/group").is_file() else ""
        check("the test user is in /etc/passwd", "sloptest:x:1000:1000:" in passwd)
        check("the failed-drop user is in /etc/passwd",
              "slopfail:x:1001:1100:" in passwd)
        check("the test supplementary group is in /etc/group",
              "sloppriv:x:1001:sloptest" in group)
        check("the failed-drop user has 256 supplementary groups",
              sum(1 for line in group.splitlines()
                  if line.endswith(":slopfail")) == 256)
        check("the root-only probe file has its contents",
              (WORK / "etc/slop/root-only").is_file() and
              (WORK / "etc/slop/root-only").stat().st_size > 0)
        check("device node is not created on the host",
              not os.path.lexists(WORK / "dev/console"))

    reports = BUILD / "reports"
    reports.mkdir(parents=True, exist_ok=True)
    report = reports / f"slopinit-initramfs-{time.strftime('%Y%m%dT%H%M%SZ', time.gmtime())}-{os.getpid()}.txt"
    report.write_text(
        "test: slopinit initramfs contents\n"
        f"when: {time.strftime('%Y-%m-%dT%H:%M:%SZ', time.gmtime())}\n"
        f"checks: {checks}\n"
        f"result: {'FAIL' if failures else 'PASS'}\n"
    )
    if failures:
        print(f"slopinit-initramfs-test: FAIL ({failures} of {checks} checks); "
              f"report: {report}", file=sys.stderr)
        return 1
    print(f"slopinit-initramfs-test: PASS ({checks} checks); report: {report}")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Exception as exc:
        print(f"slopinit-initramfs-test: FAIL: {exc}", file=sys.stderr)
        sys.exit(1)
