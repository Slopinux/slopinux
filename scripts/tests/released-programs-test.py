#!/usr/bin/env python3
"""The pinned programs of released packages (make released-programs-test, D-286): what
released-programs.py takes from a release.tar, keeps and refuses.

The curl in the PATH is a stand-in without a network. It gives the files in WORK/served. How curl is
called is checked by slopcc-pin-test. Last, stage10/programs.lock must name published releases.

Environment: BUILD.
"""
import hashlib
import io
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tarfile

ROOT = Path(__file__).resolve().parents[2]
WORK = Path(os.environ["BUILD"]).resolve() / "test/released-programs"
SERVED, DOWNLOADS, OUT, LOCK = (WORK / name for name in ("served", "downloads", "out", "lock"))
SITE = "https://release.invalid"  # a name that no network has
CURL = f"""#!/bin/sh
for url; do :; done
while [ "$1" != --output ]; do shift; done
echo fetched >>"{WORK}/calls"
exec cp "{SERVED}/${{url##*/}}" "$2"
"""
DISK = {"package.toml": b'[package]\nname = "slopdisk"\n', "payload/bin/slopdisk": b"the disk program\n"}
INSTALL = {"package.toml": b'[package]\nname = "slopinstall"\n',
           "payload/libexec/slopinstall": b"#!/bin/slopsh\n"}
checks = 0


def check(ok, what):
    global checks
    checks += 1
    if not ok:
        raise SystemExit(f"released-programs-test: FAIL: {what}")


def archive(files, *more):
    data = io.BytesIO()
    with tarfile.open(fileobj=data, mode="w") as tar:
        for name, content in files.items():
            info = tarfile.TarInfo(f"release/tree/{name}")
            info.size = len(content)
            tar.addfile(info, io.BytesIO(content))
        for info in more:
            tar.addfile(info)
    return data.getvalue()


def serve(*archives):
    """Put the archives on the site; returns their lock."""
    lines = []
    for content in archives:
        digest = hashlib.sha256(content).hexdigest()
        (SERVED / digest).write_bytes(content)
        lines.append(f"{digest} {SITE}/{digest}\n")
    LOCK.write_text("".join(lines))


def run():
    result = subprocess.run([sys.executable, "-B", ROOT / "scripts/released-programs.py", LOCK, DOWNLOADS,
                             OUT], env=dict(os.environ, PATH=f"{WORK / 'bin'}:{os.environ['PATH']}"),
                            capture_output=True, text=True, timeout=60, check=False)
    return result.returncode, result.stdout + result.stderr


def state():
    return {path.name: (path.lstat().st_mode, path.lstat().st_mtime_ns, path.read_bytes())
            for path in OUT.iterdir()}


def calls():
    return len((WORK / "calls").read_text().splitlines())


def made(what, expected):
    status, output = run()
    check(status == 0, f"{what}: {output}")
    found = {name: (oct(mode), content) for name, (mode, _, content) in state().items()}
    check(found == {name: ("0o100755", content) for name, content in expected.items()},
          f"{what}: {found}")


def refused(what, reason):
    before = state()
    status, output = run()
    check(status == 1 and output.startswith("released-programs: ") and reason in output,
          f"{what}: status {status}: {output.strip()}")
    check(state() == before, f"{what} changed files")


def main():
    shutil.rmtree(WORK, ignore_errors=True)
    for path in (SERVED, WORK / "bin"):
        path.mkdir(parents=True)
    (WORK / "bin/curl").write_text(CURL)
    (WORK / "bin/curl").chmod(0o755)
    both = {"slopdisk": DISK["payload/bin/slopdisk"], "slopinstall": INSTALL["payload/libexec/slopinstall"]}

    serve(archive(DISK), archive(INSTALL))
    made("two releases", both)
    before = state()
    made("again", both)
    check(state() == before and calls() == 2, "a second run wrote or fetched something")
    (OUT / "slopdisk").write_bytes(b"changed")
    (OUT / "slopinstall").chmod(0o644)
    made("a changed program and a changed mode", both)
    for mode in (0o4755, 0o2755, 0o1755):
        (OUT / "slopinstall").chmod(mode)
        made(f"the mode {mode:o}", both)
    (OUT / "slopdisk").unlink()
    (OUT / "slopdisk").symlink_to(WORK / "elsewhere")
    made("a link in the place of a program", both)
    check(not (WORK / "elsewhere").exists() and calls() == 2, "it wrote through a link, or fetched again")

    good = LOCK.read_bytes()
    serve(archive(DISK))
    refused("a program that the lock no longer has", "slopinstall is not from ")
    directory = tarfile.TarInfo("release/tree/payload/bin/slopdisk")
    directory.type = tarfile.DIRTYPE
    for what, archives, reason in (
            ("a release without its program", [archive({"package.toml": DISK["package.toml"]})],
             "has no file payload/bin/slopdisk"),
            ("a directory in its place", [archive({"package.toml": DISK["package.toml"]}, directory)],
             "has no file payload/bin/slopdisk"),
            ("no package", [archive({"payload/bin/slopdisk": b"x"})], "has no file package.toml"),
            ("a package that is no table", [archive(DISK | {"package.toml": b"name"})],
             "is not the release of a package"),
            ("another package", [archive({"package.toml": b'[package]\nname = "other"\n'})],
             "which packages/base.toml does not have"),
            ("no archive", [b"not a tar file"], "is not the release of a package"),
            ("the same program twice", [archive(DISK), archive(DISK | {"more": b""})],
             "two releases with the program slopdisk")):
        serve(*archives)
        refused(what, reason)
    serve(archive(DISK), archive(INSTALL))
    for what, lock in (("an empty lock", b""), ("an empty line", good + b"\n"),
                       ("no https address", good.replace(b"https:", b"http:"))):
        LOCK.write_bytes(lock)
        refused(what, "must have one line with a SHA-256")
    LOCK.unlink()
    refused("no lock", "No such file")
    wrong = "0" * 64
    (SERVED / "wrong").write_bytes(b"x")
    LOCK.write_text(f"{wrong} {SITE}/wrong\n")
    refused("another file on the site", f"not {wrong}")

    published = {tuple(line.split()[:2]) for line in
                 (ROOT / "packages/released.txt").read_text().splitlines() if not line.startswith("#")}
    for line in (ROOT / "stage10/programs.lock").read_text().splitlines():
        pin = re.fullmatch(r"[0-9a-f]{64} https://github\.com/Slopinux/([a-z0-9-]+)/releases/download/"
                           r"v([0-9.]+)/release\.tar", line)
        check(pin and pin.groups() in published, f"stage10/programs.lock: no published release: {line}")
    print(f"released-programs-test: PASS ({checks} checks)")


if __name__ == "__main__":
    main()
