#!/usr/bin/env python3
"""The pinned kernel (make kernel-pin-test, D-283): what kernel-pin.py unpacks, keeps and refuses.

The curl in the PATH is a stand-in without a network. It gives the files in WORK/served. The archives
are small ones with the names of the real one, and a text in place of the kernel. Which rules fetch the
kernel is checked by run-test-images-test, and how curl is called by slopcc-pin-test.

Last, scripts/kernel.lock must name a release of Slopinux/kernel.

Environment: BUILD.
"""
import gzip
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
WORK = Path(os.environ["BUILD"]).resolve() / "test/kernel-pin"
SERVED, DOWNLOADS, OUT, LOCK = (WORK / name for name in ("served", "downloads", "kernel", "lock"))
SITE = "https://release.invalid"  # a name that no network has
MODULES = "lib/modules/7.4.0-test"
FILES = {f"{MODULES}/vmlinuz": b"the kernel\n", f"{MODULES}/modules.builtin": b"kernel/a.ko\n",
         "config": b"CONFIG_A=y\n", "COPYING": b"GPL\n"}
CURL = f"""#!/bin/sh
for url; do :; done
while [ "$1" != --output ]; do shift; done
name="{SERVED}/${{url##*/}}"
[ -e "$name" ] || {{ echo "curl: no such file" >&2; exit 22; }}
echo fetched >>"{WORK}/calls"
exec cp "$name" "$2"
"""
checks = 0


def check(ok, what):
    global checks
    checks += 1
    if not ok:
        raise SystemExit(f"kernel-pin-test: FAIL: {what}")


def archive(files, *more, sums=None, top="kernel-7.4-1"):
    """An archive of {name: bytes} with its SHA256SUMS, or with `sums`, and the entries `more`."""
    if sums is None:
        sums = "".join(f"{hashlib.sha256(content).hexdigest()}  {name}\n"
                       for name, content in sorted(files.items()))
    data = io.BytesIO()
    with tarfile.open(fileobj=data, mode="w") as tar:
        for name, content in sorted({**files, "SHA256SUMS": sums.encode()}.items()):
            info = tarfile.TarInfo(f"{top}/{name}")
            info.size = len(content)
            tar.addfile(info, io.BytesIO(content))
        for info in more:
            tar.addfile(info, io.BytesIO(b"\0" * info.size))
    return gzip.compress(data.getvalue())


def entry(name, kind=tarfile.REGTYPE, target=""):
    info = tarfile.TarInfo(name)
    info.type, info.linkname = kind, target
    return info


def serve(content, name="kernel.tar.gz", digest=None):
    """Put the archive on the site and its pin into the lock."""
    (SERVED / name).write_bytes(content)
    LOCK.write_text(f"{digest or hashlib.sha256(content).hexdigest()} {SITE}/{name}\n")


def run():
    result = subprocess.run([sys.executable, "-B", ROOT / "scripts/kernel-pin.py", LOCK, DOWNLOADS, OUT],
                            env=dict(os.environ, PATH=f"{WORK / 'bin'}:{os.environ['PATH']}"),
                            capture_output=True, text=True, check=False)
    return result.returncode, result.stdout + result.stderr


def tree():
    return {str(path.relative_to(OUT)): path.read_bytes() for path in OUT.rglob("*") if path.is_file()}


def calls():
    path = WORK / "calls"
    return len(path.read_text().splitlines()) if path.exists() else 0


def refused(what, reason):
    """The run stops for this reason, and what was there before stays."""
    before = tree()
    status, output = run()
    last = output.splitlines()[-1]
    check(status == 1 and last.startswith("kernel-pin") and reason in last,
          f"{what}: status {status}: {output.strip()}")
    check(tree() == before and not list(DOWNLOADS.glob("*.part")), f"{what} changed files")


def main():
    if WORK.exists():
        shutil.rmtree(WORK)
    for path in (SERVED, WORK / "bin"):
        path.mkdir(parents=True)
    (WORK / "bin/curl").write_text(CURL)
    (WORK / "bin/curl").chmod(0o755)

    good = archive(FILES)
    serve(good)
    status, output = run()
    found = tree()
    check(status == 0 and "kernel-pin: 5 files" in output, f"the archive was refused: {output}")
    check(found.pop("vmlinuz", None) == FILES[f"{MODULES}/vmlinuz"], "vmlinuz is not the kernel")
    check(found.pop("pinned", None) == LOCK.read_bytes(), "pinned is not the lock")
    check(found.pop("SHA256SUMS", None) is not None and found == FILES, f"OUT has {sorted(found)}")
    check({path.stat().st_mode & 0o777 for path in OUT.rglob("*") if path.is_file()} == {0o644},
          "a file has another mode than 0644")

    # Unpacked again without a network, also over an unfinished run; a file of another run goes.
    (SERVED / "kernel.tar.gz").unlink()
    (OUT / "old").touch()
    shutil.copytree(OUT, WORK / "kernel.new")
    status, output = run()
    check(status == 0 and calls() == 1 and not (OUT / "old").exists() and
          not (WORK / "kernel.new").exists(), f"the kept archive was not used: {output}")

    other = {**FILES, f"{MODULES}/vmlinuz": b"another kernel\n"}
    serve(archive(other), "other.tar.gz")
    status, output = run()
    check(status == 0 and calls() == 2 and (OUT / "vmlinuz").read_bytes() == b"another kernel\n",
          f"another lock did not give the other kernel: {output}")

    broken = "is not what its SHA256SUMS says"
    link = entry("kernel-7.4-1/link", tarfile.SYMTYPE, "/etc/passwd")
    lines = [f"{hashlib.sha256(content).hexdigest()}  {name}\n" for name, content in FILES.items()]
    without = {name: content for name, content in FILES.items() if not name.endswith("vmlinuz")}
    for what, content, reason in (
            ("a changed file", archive({**FILES, "config": b"x"}, sums="".join(lines)), f"config in the archive {broken}"),
            ("a file that no list names", archive(FILES, sums="".join(lines[1:])), broken),
            ("a missing file", archive(without, sums="".join(lines)), broken),
            ("a symbolic link", archive(FILES, link), "the entry kernel-7.4-1/link"),
            ("a device", archive(FILES, entry("kernel-7.4-1/null", tarfile.CHRTYPE)), "the entry kernel-7.4-1/null"),
            ("a file twice", archive(FILES, entry("kernel-7.4-1/config")), "the entry kernel-7.4-1/config"),
            ("a path that leaves OUT", archive(FILES, entry("kernel-7.4-1/../x")), "not a plain relative path"),
            ("two top directories", archive(FILES, entry("other", tarfile.DIRTYPE)), "2 top directories"),
            ("a file at the top", archive(FILES, entry("file")), "the entry file"),
            ("no kernel", archive(without), "0 kernels"),
            ("two kernels", archive({**FILES, "lib/modules/7.5/vmlinuz": b"x"}), "2 kernels"),
            ("a file with the name of one of its own", archive({**FILES, "pinned": b"x"}), "the entry pinned"),
            ("no archive", b"not an archive", "cannot be read"),
            ("a cut archive", good[:-20], "cannot be read")):
        serve(content, "bad.tar.gz")
        refused(what, reason)

    serve(good, "wrong.tar.gz", "0" * 64)
    refused("a wrong SHA-256", f"not {'0' * 64}")
    LOCK.write_text(f"{'1' * 64} {SITE}/none.tar.gz\n")
    refused("a failed download", "curl failed with status 22")
    for text in ("", "x\n", f"{'1' * 64} http://release.invalid/k\n", LOCK.read_text() * 2):
        LOCK.write_text(text)
        refused(f"the lock {text!r}", "is not one line")
    LOCK.unlink()
    refused("a missing lock", "No such file")

    # What this program did not make stays.
    serve(good)
    (OUT / "pinned").unlink()
    refused("an OUT of somebody else", "was not made by this program")
    shutil.rmtree(OUT)
    (WORK / "elsewhere").mkdir()
    (WORK / "elsewhere/pinned").touch()
    OUT.symlink_to("elsewhere")
    refused("a link in the place of OUT", "was not made by this program")
    check(OUT.is_symlink() and (WORK / "elsewhere/pinned").exists(), "the link was followed")

    lock = (ROOT / "scripts/kernel.lock").read_text()
    check(re.fullmatch(r"[0-9a-f]{64} https://github\.com/Slopinux/kernel/releases/download/v([0-9.]+-[0-9]+)/"
                       r"slopinux-kernel-\1\.tar\.gz\n", lock), f"scripts/kernel.lock is {lock!r}")
    print(f"kernel-pin-test: PASS ({checks} checks)")


if __name__ == "__main__":
    main()
