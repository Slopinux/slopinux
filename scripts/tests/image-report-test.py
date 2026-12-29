#!/usr/bin/env python3
"""The report of an image says what is in it (D-251), shown with the Stage 6 image.

The report must be exactly what debugfs finds in the image. A copy of the image in which
files are changed, added and removed must differ from the report in exactly these paths, so
that the comparison is known to notice them. A program that fails the ELF audit, or is no
ELF file, must stop the build and leave the previous image and report alone, and no build may
write through a link in the place of either. A build that fails while it replaces the image, the
report and the tree, or that has no right place for one, must leave all three as they were. Two
builds at the same time with other programs must leave the three of one of them. The report of an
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


def build(binaries, fails=False, image=None, tree=None, before=()):
    """`before` is what Python runs instead of stage10.py, with the rest as its arguments."""
    result = subprocess.run([sys.executable, *before, "scripts/stage10.py", "stage6", binaries,
                             image or scratch / IMAGE.name, tree or scratch / "tree"],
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
    """The report of the installer must name the report of its template of the disk, which must be there
    and be right. The Stage 6 image is that template here, so that this runs without the media tools."""
    iso, name = scratch / "slopinux.iso", "slopinux.iso.disk.report"
    iso.write_bytes(b"an installer")
    entry = "file", "0400", image_contents.digest(IMAGE)
    header = REPORT.read_text().split("\n# PATH")[0].replace(entry[2], image_contents.digest(iso))
    own = (f"{header}\n#\nPATH\tTYPE\tMODE\tCONTENT\tSOURCE\n"
           + "\t".join(("initrd/media/disk.img", *entry, f"template.img, described in {name}")) + "\n")
    real = image_contents.contents

    def contents(image, kind, disk=None):
        if kind != iso.name:
            return real(image, IMAGE.name)
        shutil.copyfile(IMAGE, disk)
        return {"initrd/media/disk.img": entry}

    good = image_report.renamed(REPORT, entry[2], "initrd/media/disk.img of slopinux.iso")
    check(good.split("\n", 1)[1] == REPORT.read_text().split("\n", 1)[1]
          and "initrd/media/disk.img of slopinux.iso" in good.split("\n", 1)[0], "a wrong copy")
    try:
        image_report.renamed(REPORT, image_contents.digest(iso), "x")
        check(False, "the report of another image was taken")
    except SystemExit as error:
        check("is not about" in str(error), error)
    unnamed = [f"initrd/media/disk.img: the report does not name {name}"]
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


# stage10.py, whose move number NUMBER of a file or directory to another place fails ("error"), as
# do all after it ("errors"), or is followed by a SIGTERM ("signal"). Arguments: NUMBER KIND, then
# those of stage10.py.
FAILING = """
import errno, os, runpy, signal, sys
number, kind, *sys.argv = sys.argv[1:]
number, count = int(number), 0
def failing(move):
    def moved(source, target):
        global count
        count += 1
        if kind == "error" and count == number or kind == "errors" and count >= number:
            raise OSError(errno.ENOSPC, "made by the test", os.fspath(target))
        move(source, target)
        if kind == "signal" and count == number:
            os.kill(os.getpid(), signal.SIGTERM)
    return moved
os.rename, os.replace = failing(os.rename), failing(os.replace)
sys.path.insert(0, "scripts")
runpy.run_path(sys.argv[0], run_name="__main__")
"""


def state(top):
    """All below a directory. The time of a directory changes if something in it is moved and moved
    back."""
    return {path.relative_to(top).as_posix(): (
        (status := path.lstat()).st_ino, status.st_mode,
        None if path.is_dir() else (status.st_size, status.st_mtime_ns))
        for path in top.rglob("*")}


def failures(binaries, others):
    """A build of `others` that fails at any move leaves the previous image, report and tree, or
    none if there were none."""
    top = scratch / "set"
    image, tree = top / IMAGE.name, top / "trees/tree"
    top.mkdir()

    def failed(message, *arguments, **places):
        before = state(top)
        error = build(others, fails=True, **{"image": image, "tree": tree} | places,
                      before=["-c", FAILING, *map(str, arguments)] if arguments else ())
        check(message in error, f"{arguments} {places}: it does not say {message!r}:\n{error}")
        after = state(top)
        changed = sorted(path for path in before.keys() | after.keys()
                         if before.get(path) != after.get(path))
        check(not changed, f"{arguments} {places}: these changed: {changed}\n{error}")

    for moves in 3, 4:  # the tree, the image and the report; then also the old tree
        for number in range(1, moves + 1):
            failed("made by the test", number, "error")
            failed("stopped by a signal", number, "signal")
        # There is no later move that could fail.
        build(binaries, image=image, tree=tree, before=["-c", FAILING, str(moves + 1), "error"])
        check(not image_contents.differences(image, f"{image}.report"), "the set is wrong")
        check(sorted(path.name for path in top.iterdir())
              == [image.name, f"{image.name}.report", "trees"], "something was left")

    # If the old tree cannot be put back, it must be kept, and the message must say where.
    held = state(tree)
    error = build(others, fails=True, image=image, tree=tree, before=["-c", FAILING, "2", "errors"])
    kept = Path(error.partition("the old one is ")[2].partition("\n")[0])
    check(f"  {tree}: made by the test; the old one is {kept}\n" in error
          and kept.is_relative_to(top) and state(kept) == held, f"the old tree is lost:\n{error}")
    check(not tree.exists(), "there is another tree")
    kept.rename(tree)
    shutil.rmtree(top / kept.relative_to(top).parts[0])

    # What is no right place is refused, before anything is replaced.
    file = top / "file"
    file.write_text("no directory\n")
    failed(f"{file} is not a directory; nothing was replaced", tree=file)
    for below in "tree", "trees/tree":
        failed(f"{file} is not a directory; nothing was replaced", tree=file / below)
    failed(f"{file} is not a directory; nothing was replaced", image=file / "image")
    failed(f"{tree} is not a regular file; nothing was replaced", image=tree, tree=top / "other")
    for place, other in ((image, image), (image / "tree", image), (top, image),
                         (Path(f"{image}.report"), f"{image}.report"),
                         (Path(f"{image}.report/tree"), f"{image}.report"),
                         (others, others), (others / "tree", others), (others.parent, others)):
        failed(f"{place} is the place of the tree and overlaps {other}; nothing was replaced",
               tree=place)
    failed("overlaps", image=top / "new", tree=top / "new")  # neither is there yet
    if os.geteuid():  # root may write everywhere
        tree.parent.chmod(0o555)
        failed("Permission denied")
        tree.parent.chmod(0o755)
    shutil.rmtree(top)


# stage10.py, which stops at a MOMENT until the file GO is there: before it makes the filesystem
# from the tree ("filesystem"), when the new tree, image or report has just come to its place
# ("tree", "image", "report"), or when it has let other builds replace files again ("unlocked").
# First it makes the file THERE. Arguments: MOMENT THERE GO, then those of stage10.py.
PAUSED = """
import contextlib, os, runpy, subprocess, sys, time
sys.path.insert(0, "scripts")
import file_set
moment, there, go, *sys.argv = sys.argv[1:]
places = {sys.argv[-1]: "tree", sys.argv[-2]: "image", sys.argv[-2] + ".report": "report"}
run, alone = subprocess.run, file_set.alone
def pause():
    if not os.path.exists(there):
        open(there, "w").close()
        while not os.path.exists(go):
            time.sleep(0.02)
def pausing(move):
    def moved(source, target):
        move(source, target)
        if moment == places.get(os.fspath(target)):
            pause()
    return moved
def started(command, **options):
    if moment == "filesystem" and any("make-disk-image" in str(word) for word in command):
        pause()
    return run(command, **options)
@contextlib.contextmanager
def alone_then_paused():
    with alone():
        yield
    if moment == "unlocked":
        pause()
os.rename, os.replace, subprocess.run = pausing(os.rename), pausing(os.replace), started
file_set.alone = alone_then_paused
runpy.run_path(sys.argv[0], run_name="__main__")
"""


def two_builds(binaries, others, moment, waits, last):
    """Another build, with another program and the same places, runs while the first one stops at
    `moment`. It must wait for the first one or not. The image, its report and the tree must be
    those of the build that replaced them last."""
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
        waited = started[1].poll() is None
        stopped = there.exists()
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
    check((stopped, waited) == (True, waits), f"two builds, {moment}: the first one stopped: "
          f"{stopped}, the second one waited: {waited}")
    rows, _ = image_contents.read(scratch / REPORT.name)
    program = image_contents.digest(last / "test-crash-writer")
    check(rows["root/bin/test-crash-writer"]["CONTENT"] == program
          == image_contents.digest(scratch / "tree/bin/test-crash-writer"),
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
    shutil.copy(BUILD / "bin/slophello", others / "test-crash-writer")
    failures(binaries, others)
    for moment, waits, last in (("filesystem", False, binaries), ("tree", True, others),
                                ("image", True, others), ("report", True, others),
                                ("unlocked", False, others)):
        two_builds(binaries, others, moment, waits, last)
    print(f"image-report-test: PASS ({len(rows)} entries)")


os.umask(0o022)
# New, so that nothing which is there already, or behind a link, is written or removed.
with tempfile.TemporaryDirectory(dir=BUILD, prefix="image-report-test-") as directory:
    scratch = Path(directory)
    main()
