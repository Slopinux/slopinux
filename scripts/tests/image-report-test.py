#!/usr/bin/env python3
"""The report of an image says what is in it (D-251), shown with the Stage 6 image.

The report must be exactly what debugfs finds in the image. A copy of the image in which
files are changed, added and removed must differ from the report in exactly these paths, so
that the comparison is known to notice them. A program that fails the ELF audit, or is no
ELF file, must stop the build and leave the previous image and report alone, and no build may
write through a link in the place of either. Two builds at the same time with other programs must
leave the image and the report of one of them. The report of an
installer must lead to a right report of the disk in it. The reports of the other images are
compared by locked-image-test.py.

Everything is made in a new directory in BUILD.

Environment: BUILD, IMAGE.
"""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time
from unittest.mock import patch

import image_contents
sys.path.insert(0, str(image_contents.ROOT / "scripts"))
import image_report
import stage10

BUILD, IMAGE = (Path(os.environ[name]).resolve() for name in ("BUILD", "IMAGE"))
REPORT = Path(f"{IMAGE}.report")
scratch = None  # the directory of this run


def check(ok, what):
    if not ok:
        sys.exit(f"image-report-test: FAIL: {what}")


def build(binaries, fails=False):
    result = subprocess.run([sys.executable, "scripts/stage10.py", "stage6", binaries,
                             scratch / IMAGE.name, scratch / "tree"],
                            cwd=image_contents.ROOT, capture_output=True, text=True)
    check((result.returncode != 0) == fails, f"exit {result.returncode}: {result.stderr}")
    return result.stderr


def test_links():
    """Another run of this test, with a link where its files used to be: `test` in the build
    directory, or the entry in it. What the link leads to must stay as it is. That run ends at its
    first check, because its image is not the one of the report."""
    for place in ("test", "test/image-report"):
        with tempfile.TemporaryDirectory(dir=BUILD, prefix="image-report-test-") as work:
            outside, other = Path(work, "outside"), Path(work, "build")
            for path in (outside, outside / "image-report"):
                path.mkdir()
                (path / "marker").write_text("of somebody else")
            outside.chmod(0o750)
            link = other / place
            link.parent.mkdir(parents=True)
            link.symlink_to(outside)
            image = other / "another.img"
            image.hardlink_to(IMAGE)
            Path(f"{image}.report").write_text(
                REPORT.read_text().replace(image_contents.digest(IMAGE), "0" * 64))

            def state():
                return [(path, path.lstat().st_mode, path.lstat().st_mtime_ns)
                        for path in (outside, *sorted([*outside.rglob("*"), *other.rglob("*")]))]

            before = state()
            result = subprocess.run(
                [sys.executable, __file__], capture_output=True, text=True, timeout=60,
                env=os.environ | {"BUILD": str(other), "IMAGE": str(image)})
            check(result.returncode == 1 and "FAIL: the report is wrong:\nthe image's SHA-256"
                  in result.stderr, f"{place}: {result.returncode} {result.stderr}")
            check(state() == before, f"{place} is a link: something behind it changed, or is left")


def installer():
    """The report of an installer must name the report of its disk, which must be there and be
    right. The Stage 6 image is the disk here, so that this runs without the media tools."""
    iso, name = scratch / "slopinux.iso", "slopinux.iso.disk.report"
    iso.write_bytes(b"an installer")
    entry = "file", "0400", image_contents.digest(IMAGE)
    header = REPORT.read_text().split("\n# PATH")[0].replace(entry[2], image_contents.digest(iso))
    own = (f"{header}\n#\nPATH\tTYPE\tMODE\tCONTENT\tSOURCE\n"
           + "\t".join(("initrd/disk.img", *entry, f"slopinux.img, described in {name}")) + "\n")
    real = image_contents.contents

    def contents(image, kind, disk=None):
        if kind != iso.name:
            return real(image, IMAGE.name)
        shutil.copyfile(IMAGE, disk)
        return {"initrd/disk.img": entry}

    good = image_report.renamed(REPORT, entry[2], "initrd/disk.img of slopinux.iso")
    check(good.split("\n", 1)[1] == REPORT.read_text().split("\n", 1)[1]
          and "initrd/disk.img of slopinux.iso" in good.split("\n", 1)[0], "a wrong copy")
    try:
        image_report.renamed(REPORT, image_contents.digest(iso), "x")
        check(False, "the report of another image was taken")
    except SystemExit as error:
        check("is not about" in str(error), error)
    unnamed = [f"initrd/disk.img: the report does not name {name}"]
    init = next(line for line in good.splitlines() if line.startswith("root/init\t"))
    with patch.object(image_contents, "contents", contents):
        for report, disk, expected in (
                (own, good, []),
                (own, None, [f"{name} is missing"]),
                (own, good.replace(entry[2], "0" * 64), [f"{name}: the image's SHA-256"]),
                (own, good.replace(f"{init}\n", ""), [f"{name}: root/init: report None"]),
                (own.replace(name, "slopinux.img.report"), good, unnamed),
                (own.replace(f", described in {name}", ""), good, unnamed)):
            Path(f"{iso}.report").write_text(report)
            (scratch / name).unlink(missing_ok=True)
            if disk is not None:
                (scratch / name).write_text(disk)
            wrong = image_contents.differences(iso, f"{iso}.report")
            check([line.split(", image (")[0] for line in wrong] == expected,
                  f"expected {expected}, found {wrong}")


def links(binaries):
    """Where a report should be is a link to another file, or a directory: that file must stay as
    it is, whether the build replaces the link or refuses it."""
    image, report = scratch / IMAGE.name, scratch / REPORT.name
    with tempfile.TemporaryDirectory() as outside:
        other = Path(outside, "other")
        other.write_text("the bytes of another file\n")
        other.chmod(0o640)

        def state():
            status = other.stat()
            return other.read_bytes(), status.st_mode, status.st_ino, os.listdir(outside)

        before = state()
        report.unlink()
        report.symlink_to(other)
        old = image.stat()
        message = "is not a regular file; nothing was replaced"
        check(f"{report} {message}" in build(binaries, fails=True), "a symbolic link was accepted")
        check(state() == before and image.stat() == old, "a file behind a symbolic link changed")
        report.unlink()
        report.mkdir()
        check(f"{report} {message}" in build(binaries, fails=True), "a directory was accepted")
        check(image.stat() == old, "the image was replaced, although its report could not be")
        report.rmdir()
        hard = scratch / "hard"  # build/ can be on another filesystem than the other file
        hard.write_bytes(before[0])
        hard.chmod(0o640)
        report.hardlink_to(hard)
        build(binaries)
        check((hard.read_bytes(), hard.stat().st_mode & 0o777, hard.stat().st_nlink)
              == (before[0], 0o640, 1), "another name of the old report was written")
        check(report.read_bytes() == REPORT.read_bytes(), "the report beside it is wrong")

        # The image, or the tree, is a link to something else in build/ or outside it: neither that
        # nor a report beside it may change.
        tree, inside = scratch / "tree", scratch / "inside"
        inside.mkdir()
        for name in ("other.bin", "other.bin.report"):
            (inside / name).write_text(name)
        for place, target in ((image, inside / "other.bin"), (image, other), (tree, inside),
                              (tree, Path(outside))):
            place.rename(kept := scratch / "kept")
            place.symlink_to(target)
            status = place.lstat(), report.stat()
            check(f"{place} is a symbolic link; nothing was replaced"
                  in build(binaries, fails=True), f"the link {place.name} was accepted")
            check((place.lstat(), report.stat()) == status, f"{place.name} or the report changed")
            check(state() == before and {path.name: path.read_text() for path in inside.iterdir()}
                  == {name: name for name in ("other.bin", "other.bin.report")},
                  f"something behind the link {place.name} changed")
            place.unlink()
            kept.rename(place)
    check(not any(path.is_dir() for path in scratch.glob("stage6-*")), "the build left a directory")


# stage10.py, which stops at a MOMENT until the file GO is there: before it makes the filesystem
# from the tree ("filesystem"), or when the new image is in its place and its report is not
# ("image"). First it makes the file THERE. Arguments: MOMENT THERE GO, then those of stage10.py.
PAUSED = """
import os, runpy, subprocess, sys, time
moment, there, go, *sys.argv = sys.argv[1:]
replace, run = os.replace, subprocess.run
def pause():
    open(there, "w").close()
    while not os.path.exists(go):
        time.sleep(0.02)
def replaced(source, target):
    replace(source, target)
    if moment == "image" and os.fspath(target) == sys.argv[-2]:
        pause()
def started(command, **options):
    if moment == "filesystem" and any("make-disk-image" in str(word) for word in command):
        pause()
    return run(command, **options)
os.replace, subprocess.run = replaced, started
sys.path.insert(0, "scripts")
runpy.run_path(sys.argv[0], run_name="__main__")
"""


def two_builds(binaries, others, moment):
    """Another build, with another program and the same places, runs while the first one stops at
    `moment`. The image, its report and the tree must be those of the build that ended last."""
    image, there, go = scratch / IMAGE.name, scratch / "there", scratch / "go"
    logs = [scratch / name for name in ("first.log", "second.log")]
    command = ["scripts/stage10.py", "stage6"]
    started = []

    def start(log, *arguments):
        with open(log, "w") as output:
            started.append(subprocess.Popen(
                [sys.executable, *arguments, image, scratch / "tree"], cwd=image_contents.ROOT,
                stdout=output, stderr=output))

    def until(condition):
        end = time.monotonic() + 120
        while not condition():
            if time.monotonic() > end:
                sys.exit("image-report-test: FAIL: two builds, one of them hangs: "
                         f"{[log.read_text() for log in logs if log.exists()]}")
            time.sleep(0.02)

    try:
        start(logs[0], "-c", PAUSED, moment, there, go, *command, binaries)
        until(lambda: there.exists() or started[0].poll() is not None)
        start(logs[1], *command, others)
        until(lambda: started[1].poll() is not None
              or "waiting for another run" in logs[1].read_text())
        waits = started[1].poll() is None
        go.touch()
        for process, log in zip(started, logs):
            check(process.wait(timeout=120) == 0, log.read_text())
    finally:
        for process in started:
            process.kill()
            process.wait()
        for path in (there, go):
            path.unlink(missing_ok=True)
    wrong = image_contents.differences(image, scratch / REPORT.name)
    check(not wrong, "\n".join([f"two builds, {moment}: these files are not of one:", *wrong]))
    check(waits == (moment == "image"), f"two builds, {moment}: the second one waited: {waits}")
    rows, _ = image_contents.read(scratch / REPORT.name)
    last = image_contents.digest((others if waits else binaries) / "stage6-crash-writer")
    check(rows["root/bin/stage6-crash-writer"]["CONTENT"] == last
          == image_contents.digest(scratch / "tree/bin/stage6-crash-writer"),
          f"two builds, {moment}: not the files of the last one")


def main():
    wrong = image_contents.differences(IMAGE, REPORT)
    check(not wrong, "\n".join(["the report is wrong:", *wrong]))
    test_links()
    rows, _ = image_contents.read(REPORT)
    programs = {"root/init", *(f"root/bin/{name}" for name in stage10.STAGE6.programs.split())}
    check({path for path, row in rows.items() if row["AUDIT"] == "4/7"} == programs,
          "not exactly the programs have an audit result")

    # A changed, an additional and a missing file, and so on, are all noticed.
    changed = scratch / "changed.img"
    shutil.copyfile(IMAGE, changed)
    (scratch / "new").write_text("new\n")
    changes = {
        "etc/slop/sloplog.conf": f"rm /etc/slop/sloplog.conf\nwrite {scratch}/new etc/slop/x\n"
                                 "ln etc/slop/x etc/slop/sloplog.conf\nunlink etc/slop/x",
        "etc/added": f"write {scratch}/new etc/added",
        "bin/slopctl": "rm /bin/slopctl",
        "bin/passwd": "sif /bin/passwd mode 0100755",
        "bin/ls": "rm /bin/ls\nsymlink /bin/ls slopsh",
        "etc/directory": "mkdir /etc/directory",
        "home/alice/userdemo.fifo": "rm /home/alice/userdemo.fifo"}
    script = scratch / "changes"
    script.write_text("\n".join(changes.values()) + "\n")
    subprocess.run(["debugfs", "-w", "-f", script, changed], check=True, capture_output=True)
    wrong = image_contents.differences(changed, REPORT)
    check([line.split(":")[0] for line in wrong]
          == ["the image's SHA-256", *sorted(f"root/{path}" for path in changes)],
          "\n".join(["the changes of the image are not what was found:", *wrong]))

    installer()

    # The same inputs give the same report; a program of the host stops the build.
    binaries = scratch / "bin"
    shutil.copytree(BUILD / "bin", binaries, ignore=shutil.ignore_patterns("*.map"))
    build(binaries)
    report = scratch / REPORT.name
    check(report.read_bytes() == REPORT.read_bytes(), "the same image has another report")
    before = [path.stat() for path in (scratch / IMAGE.name, report)]
    shutil.copy(shutil.which("env"), binaries / "slopsh")
    error = build(binaries, fails=True)
    for code in ("bin/slopsh does not pass the ELF audit", "E_INTERP", "E_DYNAMIC_SECTION",
                 "E_UNDEFINED", "E_FOREIGN_STRING"):
        check(code in error, f"the error does not say {code}:\n{error}")
    # So does what is no ELF file at all, wherever a program should be, and one that is cut off.
    shell = (BUILD / "bin/slopsh").read_bytes()
    shutil.copy(BUILD / "bin/slopsh", binaries)
    for name, place, content in (("slopsh", "bin/slopsh", b"#!/bin/sh\n"),
                                 ("slopinit", "init", b""),
                                 ("login", "bin/login", (BUILD / "bin/login").read_bytes()[1:]),
                                 ("slopsh", "bin/slopsh", shell[:len(shell) // 2]),
                                 ("slopsh", "bin/slopsh", shell[:-1])):
        (binaries / name).write_bytes(content)
        error = build(binaries, fails=True)
        check(f"/{place} does not pass the ELF audit" in error, f"{name}: {error}")
        shutil.copy(BUILD / "bin" / name, binaries)
    check(before == [path.stat() for path in (scratch / IMAGE.name, report)],
          "the previous image or report changed")
    links(binaries)
    others = scratch / "other-bin"
    shutil.copytree(binaries, others)
    shutil.copy(BUILD / "bin/slophello", others / "stage6-crash-writer")
    for moment in ("image", "filesystem"):
        two_builds(binaries, others, moment)
    print(f"image-report-test: PASS ({len(rows)} entries)")


os.umask(0o022)
# New, so that nothing which is there already, or behind a link, is written or removed.
with tempfile.TemporaryDirectory(dir=BUILD, prefix="image-report-test-") as directory:
    scratch = Path(directory)
    main()
