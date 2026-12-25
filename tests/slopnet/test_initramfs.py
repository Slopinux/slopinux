#!/usr/bin/env python3
"""make-slopnet-initramfs.py: what goes into a network test image, and what it refuses.

An overlay with a link or a special file, or outside the repository, and a load-order with
anything but names of modules must stop the build, name the entry and leave the archive that is
there alone. The base is a small tree made here, so no program is built or run.

usage: test_initramfs.py BUILD MKCPIO; all files are in a new directory in BUILD
"""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
checks = 0


def check(ok, what):
    global checks
    checks += 1
    if not ok:
        sys.exit(f"slopnet-initramfs-test: FAIL: {what}")


def write(path, text, mode=0o644):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text)
    path.chmod(mode)


def main(top, outside):
    base, archive = top / "base.cpio", top / "image.cpio"
    kmods, units, overlay, second = (top / name for name in ("kmods", "units", "first", "second"))
    for name in ("bin/slopnet", "etc/slop/services/available/base.conf"):
        write(top / "base" / name, "of the base")
    for name in ("dev", "root", "tmp"):
        (top / "base" / name).mkdir()
    subprocess.run([sys.executable, MKCPIO, top / "base", base], check=True,
                   stdout=subprocess.DEVNULL)
    write(top / "slopnet", "the program", 0o755)
    write(units / "available/net.conf", "a unit")
    (units / "enabled").mkdir()
    (units / "enabled/net.conf").symlink_to("../available/net.conf")
    write(overlay / "bin/selftest", "a script", 0o755)
    write(overlay / "etc/hosts", "first")
    write(second / "etc/hosts", "second", 0o600)
    for name in ("one.ko", "two-b.ko"):
        write(kmods / name, name)

    def build(*overlays):
        result = subprocess.run(
            [sys.executable, "scripts/make-slopnet-initramfs.py", base, top / "slopnet", kmods,
             units, archive, *overlays], cwd=ROOT, env={**os.environ, "MKCPIO": str(MKCPIO)},
            capture_output=True, text=True)
        return result.returncode, result.stderr

    def contents():
        tree = Path(tempfile.mkdtemp(dir=top))
        subprocess.run([sys.executable, MKCPIO, "--extract", archive, tree / "root"], check=True,
                       stdout=subprocess.DEVNULL)
        found = {}
        for path in (tree / "root").rglob("*"):
            name = path.relative_to(tree / "root").as_posix()
            if path.is_symlink():
                found[name] = os.readlink(path)
            elif path.is_file():
                found[name] = path.read_text(), path.stat().st_mode & 0o777
        return found

    # What the image has, with modules and, if the drivers are in the kernel, without one.
    expected = {"bin/slopnet": ("the program", 0o755), "bin/selftest": ("a script", 0o755),
                "etc/hosts": ("second", 0o644),
                "etc/slop/services/available/net.conf": ("a unit", 0o644),
                "etc/slop/services/enabled/net.conf": "../available/net.conf"}
    for order in ("", "one.ko\ntwo-b.ko\n"):
        write(kmods / "load-order", order)
        status, errors = build(overlay, second)
        check(status == 0, f"load-order {order!r}: {errors}")
        found = contents()
        check(found == {**expected, "lib/modules/load-order": (order, 0o644),
                        **{f"lib/modules/{name}": (name, 0o644) for name in order.split()}},
              f"load-order {order!r}: {found}")

    def state():
        status = archive.stat()
        return status.st_ino, status.st_mtime_ns, archive.read_bytes(), sorted(top.iterdir())

    before = state()

    def refused(what, message, *overlays):
        status, errors = build(*overlays)
        check(status == 1 and errors.startswith("make-slopnet-initramfs: ") and message in errors,
              f"{what}: {status} {errors}")
        check(state() == before, f"{what}: the archive changed, or something is left")

    # Overlays: links to a file and a directory outside, also deeper, and to a file beside it.
    secret = outside / "secret"
    write(secret, "of the host", 0o600)
    entry = "overlay entry is not a regular file or directory: "
    for what, place, target in (("a linked file", "sample", secret),
                                ("a linked directory", "sample", outside),
                                ("a linked file below", "etc/sample", secret),
                                ("a linked directory below", "etc/sample", outside),
                                ("a link inside", "etc/sample", "hosts"),
                                ("a link to nothing", "sample", "nothing")):
        (second / place).symlink_to(target)
        refused(what, f"{entry}{second / place}", overlay, second)
        (second / place).unlink()
    os.mkfifo(second / "pipe")
    refused("a FIFO", f"{entry}{second / 'pipe'}", overlay, second)
    (second / "pipe").unlink()
    refused("an overlay outside", f"overlay must be inside {ROOT}: {outside}", overlay, outside)
    (top / "link").symlink_to(outside)
    before = state()
    refused("a link to an overlay outside", f"overlay must be inside {ROOT}", top / "link")
    refused("the repository itself", f"overlay must be inside {ROOT}", ROOT)
    refused("no overlay", f"missing overlay directory: {top / 'none'}", top / "none")
    check(secret.read_text() == "of the host" and list(outside.iterdir()) == [secret],
          "the directory outside changed")

    # Modules: every line is the plain name of a module that is there.
    write(top / "review.ko", "beside it")
    write(kmods / "note.txt", "no module")
    write(kmods / "deeper/three.ko", "deeper")
    before = state()
    for line in ("../review.ko", "note.txt", f"{top}/review.ko", "deeper/three.ko", ".ko", "..",
                 "", " one.ko", "one.ko two-b.ko", "load-order", "-one.ko"):
        for order in (f"{line}\n", f"one.ko\n{line}\ntwo-b.ko\n"):
            write(kmods / "load-order", order)
            refused(f"load-order {order!r}", f"bad load-order entry: {line!r}", overlay)
    write(kmods / "load-order", "one.ko\nthree.ko\n")
    refused("a missing module", f"missing {kmods / 'three.ko'}", overlay)
    (kmods / "load-order").unlink()
    refused("no load-order", f"missing {kmods / 'load-order'}", overlay)
    print(f"slopnet-initramfs-test: PASS ({checks} checks)")


if __name__ == "__main__":
    BUILD, MKCPIO = (Path(argument).resolve() for argument in sys.argv[1:])
    os.umask(0o022)
    with tempfile.TemporaryDirectory(dir=BUILD, prefix="slopnet-initramfs-test-") as inside, \
            tempfile.TemporaryDirectory() as other:
        main(Path(inside), Path(other))
