#!/usr/bin/env python3
"""The report of an image says what is in it (D-251), shown with the Stage 6 image.

The report must be exactly what debugfs finds in the image. A copy of the image in which
files are changed, added and removed must differ from the report in exactly these paths, so
that the comparison is known to notice them. A program that fails the ELF audit, or is no
ELF file, must stop the build and leave the previous image and report alone, and no build may
write through a link in the place of either. The report of an
installer must lead to a right report of the disk in it. The reports of the other images are
compared by locked-image-test.py.

Environment: BUILD, IMAGE.
"""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
from unittest.mock import patch

import image_contents
sys.path.insert(0, str(image_contents.ROOT / "scripts"))
import image_report
import stage10

BUILD, IMAGE = (Path(os.environ[name]).resolve() for name in ("BUILD", "IMAGE"))
REPORT = Path(f"{IMAGE}.report")
scratch = BUILD / "test/image-report"


def check(ok, what):
    if not ok:
        sys.exit(f"image-report-test: FAIL: {what}")


def build(binaries, fails=False):
    result = subprocess.run([sys.executable, "scripts/stage10.py", "stage6", binaries,
                             scratch / IMAGE.name, scratch / "tree"],
                            cwd=image_contents.ROOT, capture_output=True, text=True)
    check((result.returncode != 0) == fails, f"exit {result.returncode}: {result.stderr}")
    return result.stderr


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

    good = image_report.renamed(REPORT, IMAGE, "initrd/disk.img of slopinux.iso")
    check(good.split("\n", 1)[1] == REPORT.read_text().split("\n", 1)[1]
          and "initrd/disk.img of slopinux.iso" in good.split("\n", 1)[0], "a wrong copy")
    try:
        image_report.renamed(REPORT, iso, "x")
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
    check(not any(path.is_dir() for path in scratch.glob("stage6-*")), "the build left a directory")


def main():
    wrong = image_contents.differences(IMAGE, REPORT)
    check(not wrong, "\n".join(["the report is wrong:", *wrong]))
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
    print(f"image-report-test: PASS ({len(rows)} entries)")


shutil.rmtree(scratch, ignore_errors=True)
scratch.mkdir(parents=True)
os.umask(0o022)
main()
shutil.rmtree(scratch)
