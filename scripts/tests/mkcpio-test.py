#!/usr/bin/env python3
"""Unit tests for scripts/mkcpio.py (Stage 3 #2, D-020)."""

import os
import shutil
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
MKCPIO = ROOT / "scripts" / "mkcpio.py"
BUILD = Path(os.environ.get("BUILD", ROOT / "build"))
WORK = BUILD / "test" / "mkcpio"
failures = 0
cases = 0


def check(name, condition, detail=""):
    global failures, cases
    cases += 1
    if condition:
        print(f"mkcpio-test: PASS: {name}")
    else:
        failures += 1
        print(f"mkcpio-test: FAIL: {name}{': ' + detail if detail else ''}",
              file=sys.stderr)


def run(args, env=None, expect=0):
    actual_env = os.environ.copy()
    if env:
        actual_env.update(env)
    result = subprocess.run(
        [sys.executable, str(MKCPIO), *args],
        capture_output=True,
        env=actual_env,
        cwd=ROOT,
    )
    if result.returncode != expect:
        return result
    return result


def make_tree(base):
    (base / "dev").mkdir(parents=True)
    (base / "etc/slop/services").mkdir(parents=True)
    (base / "empty").mkdir()
    (base / "init").write_bytes(b"INIT\n")
    (base / "data").write_bytes(b"\x00\xffbinary\n")
    os.chmod(base / "init", 0o755)
    os.chmod(base / "data", 0o640)
    os.symlink("data", base / "link")
    return base


def list_entries(archive):
    result = run(["--list", str(archive)])
    if result.returncode != 0:
        return None
    entries = {}
    for line in result.stdout.decode().splitlines():
        fields = line.split("\t")
        if len(fields) != 9:
            return None
        entries[fields[0]] = fields[1:]
    return entries


def main():
    shutil.rmtree(WORK, ignore_errors=True)
    WORK.mkdir(parents=True)
    tree = make_tree(WORK / "root")
    archive_a = WORK / "a.cpio"
    archive_b = WORK / "b.cpio"
    env = {"SOURCE_DATE_EPOCH": "1234"}
    result = run([str(tree), str(archive_a), "--device", "dev/console:600:5:1"],
                 env=env)
    check("writer succeeds", result.returncode == 0,
          result.stderr.decode(errors="replace"))
    if result.returncode != 0:
        return 1

    entries = list_entries(archive_a)
    check("archive lists", entries is not None)
    if entries is None:
        return 1
    check("root entry", entries.get(".", [None])[0] == "40755",
          str(entries.get(".")))
    check("directory entry", entries.get("etc", [None])[0] == "40755",
          str(entries.get("etc")))
    check("regular entry", entries.get("init", [None])[0] == "100755",
          str(entries.get("init")))
    check("regular data", entries.get("data", [None])[0] == "100640",
          str(entries.get("data")))
    check("symlink entry", entries.get("link", [None])[0] == "120777",
          str(entries.get("link")))
    check("symlink target", entries.get("link", [None] * 8)[7] == "data",
          str(entries.get("link")))
    check("device entry", entries.get("dev/console", [None])[0] == "20600",
          str(entries.get("dev/console")))
    check("device major/minor",
          entries.get("dev/console", [None] * 8)[5:7] == ["5", "1"],
          str(entries.get("dev/console")))
    check("uid and gid are zero",
          all(fields[1] == "0" and fields[2] == "0" for fields in entries.values()))
    check("mtime is fixed", all(fields[3] == "1234" for fields in entries.values()))
    check("sorted names", list(entries) == sorted(entries))

    extract = WORK / "extract"
    result = run(["--extract", str(archive_a), str(extract)])
    check("extract succeeds", result.returncode == 0,
          result.stderr.decode(errors="replace"))
    check("extracted root", extract.is_dir())
    check("extracted init", (extract / "init").read_bytes() == b"INIT\n")
    check("extracted data", (extract / "data").read_bytes() == b"\x00\xffbinary\n")
    check("extracted symlink", os.readlink(extract / "link") == "data")
    check("device node is not extracted", not os.path.lexists(extract / "dev/console"))

    result = run([str(tree), str(archive_b), "--device", "dev/console:600:5:1"],
                 env=env)
    check("second build succeeds", result.returncode == 0)
    check("archive is byte-reproducible", archive_a.read_bytes() == archive_b.read_bytes())

    archive_c = WORK / "c.cpio"
    result = run([str(tree), str(archive_c), "--device", "dev/console:600:5:1"],
                 env={"SOURCE_DATE_EPOCH": "1235"})
    check("a different epoch changes the archive",
          result.returncode == 0 and archive_a.read_bytes() != archive_c.read_bytes())

    owner_a = WORK / "owner-a.cpio"
    owner_b = WORK / "owner-b.cpio"
    owner_options = [
        "--device", "dev/console:600:5:1",
        "--owner", "init:1000:1001",
        "--owner", "data:4000000000:4294967295",
        "--owner", "dev/console:0:5",
    ]
    result = run([str(tree), str(owner_a), *owner_options], env=env)
    check("owner writer succeeds", result.returncode == 0,
          result.stderr.decode(errors="replace"))
    if result.returncode == 0:
        owned = list_entries(owner_a)
        check("owner sets uid and gid",
              owned is not None and owned.get("init", [None] * 4)[1:3] ==
              ["1000", "1001"], str(owned.get("init") if owned else None))
        check("owner accepts the 32-bit maximum",
              owned is not None and owned.get("data", [None] * 4)[1:3] ==
              ["4000000000", "4294967295"],
              str(owned.get("data") if owned else None))
        check("owner can name a device entry",
              owned is not None and owned.get("dev/console", [None] * 4)[1:3] ==
              ["0", "5"], str(owned.get("dev/console") if owned else None))
        check("unowned entries stay uid/gid 0",
              owned is not None and
              all(fields[1] == "0" and fields[2] == "0"
                  for name, fields in owned.items()
                  if name not in ("init", "data", "dev/console")))
        check("owner entries keep their modes and mtimes",
              owned is not None and
              owned.get("init", [None])[0] == "100755" and
              owned.get("init", [None] * 4)[3] == "1234")
    result = run([str(tree), str(owner_b), *owner_options], env=env)
    check("second owner build succeeds", result.returncode == 0)
    check("owner archive is byte-reproducible",
          owner_a.exists() and owner_b.exists() and
          owner_a.read_bytes() == owner_b.read_bytes())

    bad = WORK / "bad.cpio"
    for label, options in [
        ("missing owner entry", ["--owner", "missing:1:1"]),
        ("unsafe owner path", ["--owner", "../evil:1:1"]),
        ("absolute owner path", ["--owner", "/init:1:1"]),
        ("malformed owner", ["--owner", "init:1"]),
        ("non-decimal owner uid", ["--owner", "init:x:1"]),
        ("non-decimal owner gid", ["--owner", "init:1:y"]),
        ("negative owner uid", ["--owner", "init:-1:1"]),
        ("owner uid out of 32-bit range", ["--owner", "init:4294967296:1"]),
        ("owner gid out of 32-bit range", ["--owner", "init:1:4294967296"]),
        ("duplicate owner entry",
         ["--owner", "init:1:1", "--owner", "init:2:2"]),
        ("missing owner argument", ["--owner"]),
    ]:
        result = run([str(tree), str(bad), *options], env=env, expect=2)
        check(f"{label} rejected", result.returncode == 2)
    result = run([str(tree), str(bad), "--device", "../evil:600:5:1"], env=env,
                 expect=2)
    check("unsafe device path rejected", result.returncode == 2)
    result = run([str(tree), str(bad), "--device", "missing/console:600:5:1"],
                 env=env, expect=2)
    check("missing device parent rejected", result.returncode == 2)
    result = run([str(tree), str(bad), "--device", "dev/console:600:5:1",
                  "--device", "dev/console:600:5:1"], env=env, expect=2)
    check("duplicate device rejected", result.returncode == 2)
    result = run([str(tree), str(bad), "--device", "dev/console:9999:5:1"], env=env,
                 expect=2)
    check("bad device mode rejected", result.returncode == 2)

    truncated = WORK / "truncated.cpio"
    truncated.write_bytes(b"070701")
    result = run(["--list", str(truncated)], expect=2)
    check("truncated archive rejected", result.returncode == 2)
    wrong = WORK / "wrong.cpio"
    wrong.write_bytes(b"not-cpio")
    result = run(["--list", str(wrong)], expect=2)
    check("bad magic rejected", result.returncode == 2)
    result = run(["--extract", str(truncated), str(WORK / "bad-extract")], expect=2)
    check("truncated extraction rejected", result.returncode == 2)

    traversal_root = WORK / "traversal-root"
    (traversal_root / "a").mkdir(parents=True)
    (traversal_root / "a/x").write_bytes(b"x")
    traversal_archive = WORK / "traversal.cpio"
    result = run([str(traversal_root), str(traversal_archive)], env=env)
    check("traversal archive builds", result.returncode == 0)
    outside = WORK / "outside"
    outside.mkdir()
    destination = WORK / "symlink-destination"
    destination.mkdir()
    os.symlink(outside, destination / "a")
    result = run(["--extract", str(traversal_archive), str(destination)], expect=2)
    check("extraction refuses a symlink parent", result.returncode == 2)
    check("extraction did not write outside the destination",
          not (outside / "x").exists())

    empty_root = WORK / "empty-root"
    empty_root.mkdir()
    empty_archive = WORK / "empty.cpio"
    result = run([str(empty_root), str(empty_archive)], env=env)
    check("empty tree succeeds", result.returncode == 0)
    empty_entries = list_entries(empty_archive)
    check("empty tree has only the root entry",
          empty_entries is not None and set(empty_entries) == {"."} and
          empty_entries["."][0] == "40755")

    reports = BUILD / "reports"
    reports.mkdir(parents=True, exist_ok=True)
    report = reports / f"mkcpio-{time.strftime('%Y%m%dT%H%M%SZ', time.gmtime())}-{os.getpid()}.txt"
    report.write_text(
        "test: newc writer\n"
        f"when: {time.strftime('%Y-%m-%dT%H:%M:%SZ', time.gmtime())}\n"
        f"checks: {cases}\n"
        f"result: {'FAIL' if failures else 'PASS'}\n"
    )
    if failures:
        print(f"mkcpio-test: FAIL ({failures} of {cases} checks); report: {report}",
              file=sys.stderr)
        return 1
    print(f"mkcpio-test: PASS ({cases} checks); report: {report}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
