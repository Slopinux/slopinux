#!/usr/bin/env python3
"""Images built from a lock file (D-250): the bytes of the ordinary build, or no image.
Their reports (D-251) must be what the images hold, and name the locked packages.

locked-image-test.py [OVMF]

All packages of packages/base.toml are published to a repository `core` made here with keys made
here. Without OVMF (make locked-image-test) the test writes a lock of the Stage 6 image and
builds the image from it, which must be byte for byte IMAGE. A newer package in the
repository must change nothing until the lock is written again. Then every input that is
missing, different or additional must stop the build with a message that names it, and only
it, and the previous image must stay as it is, although build/bin has every program. The
kernel, loader, modules and tools of the media are stand-ins here. With them locked_set.py
writes three locks and three images as one set: wherever that fails or is stopped, also
between two files, every old file must stay, and nothing else may be touched.

With OVMF (make run-test-locked-media, in the CI job with the media tools) it uses the two
targets for the owners, `make image-locks` and `make locked-images`, requires the disk and Live
of `make image live-iso` byte for byte, and boots the disk through firmware to the first question
of its setup. medium-test.py boots the installer. Then the installer gets another version of a
package than the disk image beside it, and must have a report of the disk that it installs.

Environment: BUILD, IMAGE, and for the media MAKE, KERNEL and optionally QEMU_ACCEL and TIMEOUT.
Everything is written below BUILD/test/locked-image*.
"""
import contextlib
import hashlib
import os
from pathlib import Path
import re
import select
import shutil
import signal
import subprocess
import sys
import tempfile
import time

import image_contents
from package_repository import Repository, move_passwd, run

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
import base_packages
import stage10
import tree_installer

BUILD = Path(os.environ.get("BUILD", ROOT / "build")).resolve()
BIN = BUILD / "bin"
# This signs, locks and installs.
SPAM = BIN / "spam"
FIRMWARE = sys.argv[1] if len(sys.argv) > 1 else None
scratch = BUILD / "test" / ("locked-image-media" if FIRMWARE else "locked-image")
out = scratch / "out"
checks = 0


def check(ok, what):
    global checks
    checks += 1
    if not ok:
        raise AssertionError(what)


def digest(path):
    with open(path, "rb") as file:
        return hashlib.file_digest(file, "sha256").hexdigest()


def check_report(file, normal, **versions):
    """The report of an image built from its lock is right (D-251)."""
    wrong = image_contents.differences(out / file, out / f"{file}.report")
    check(not wrong, "\n".join([f"the report of {file} is wrong:", *wrong]))
    check_rows(file, normal, **versions)


def check_rows(file, normal, **versions):
    """A report is that of the normal image, but with the package and version of each program."""
    rows, _ = image_contents.read(out / f"{file}.report")
    others, _ = image_contents.read(f"{normal}.report")
    owners = {place: name for name, package in base_packages.EVERY.items()
              for place in package["programs"]}
    check(any(row["AUDIT"] != "-" for row in rows.values()), f"no program in {file}")
    for path, row in rows.items():
        if row["AUDIT"] != "-":
            package = owners[row["SOURCE"]]
            expected = package, versions.get(package.replace("-", "_"), "1.0.0")
            check((row["PACKAGE"], row["VERSION"]) == expected and Path(row["SOURCE"]).name
                  == Path(others[path]["SOURCE"]).name, f"{path} in {file}: {row}")
            row |= {name: others[path][name] for name in ("PACKAGE", "VERSION", "SOURCE")}
            check(row["PACKAGE"] == "-", f"{path} of a development image is from a package")
    if not versions:
        check(rows == others, f"the reports of {file} differ in more than the packages")


def publish(*names):
    """A repository with these packages in version 1.0.0, and its metadata for the installer."""
    repository = Repository(scratch, SPAM, "core")
    trees = [scratch / "trees" / name for name in names]
    for tree in trees:
        base_packages.write(tree, tree.name, BIN, "1.0.0")
        if tree.name == "test-crash-writer":
            # At another place, another program of the same name.
            (tree / "payload/libexec").mkdir()
            shutil.copy(BIN / "slophello", tree / "payload/libexec/test-crash-writer")
    repository.publish(*trees)
    return repository, tree_installer.metadata(repository, scratch / "metadata.tar")


class Locks:
    """The repository, and the program with the inputs of every image."""

    def __init__(self, kernel, loader, modules):
        self.repository, metadata = publish(*base_packages.EVERY)
        self.inputs = {"--kernel": kernel, "--loader": loader, "--modules": modules,
                       "--metadata": metadata}
        self.program, self.out = ROOT / "scripts/locked_image.py", out

    def run(self, command, image, *more, fails=False, **inputs):
        arguments = [sys.executable, "-B", self.program, command, image,
                     scratch / f"{image}.lock", self.repository.path, "--spam", SPAM]
        if image != "stage6":
            changed = {f"--{name}": path for name, path in inputs.items()}
            for option, value in (self.inputs | changed).items():
                arguments += [option, value]
        return run([*arguments, *more], scratch, fails=fails)

    def write(self, image, **options):
        return self.run("write", image, "--name", "core", "--root-sha256",
                        self.repository.fingerprint, **options)

    def build(self, image, **options):
        return self.run("build", image, "--out", self.out, **options)

    def set_command(self, command, place, **inputs):
        """locked_set.py for the three media, whose locks are in packages/."""
        root = self.program.parents[1]
        arguments = [sys.executable, "-B", root / "scripts/locked_set.py", command]
        if command == "build":
            arguments += ["--locks", root / "packages"]
        arguments += [place, *MEDIA, "--", self.repository.path, "--spam", SPAM]
        changed = {f"--{name}": path for name, path in inputs.items()}
        for option, value in (self.inputs | changed).items():
            arguments += [option, value]
        if command == "write":
            arguments += ["--name", "core", "--root-sha256", self.repository.fingerprint]
        return arguments


# ---------------------------------------------------------------------------
# The three files as one set, for locks and images, directly and through make

CONFIG = "config/slop/sloplog.conf"  # in every image
OUTSIDE = ("", "../" * 40)  # before an absolute path: a place that is no place in a package
MEDIA = {"disk": "slopinux.img", "installer": "slopinux.iso", "live": "slopinux-live.iso"}
# All files of a set in the order in which they are moved.
NAMES = {"write": sorted(f"{image}.lock" for image in MEDIA),
         "build": sorted([*MEDIA.values(), *(f"{file}.report" for file in MEDIA.values()),
                          "slopinux.iso.disk.report"])}
# Python reads this file at its start. FAULT is "NUMBER KIND": what the move with this number
# does in locked_set.py. "error" fails, "errors" too and all after it, and a signal comes
# when the file has just been moved. "FILE" waits then until FILE, which it makes, is gone.
# With FAULT_IN it is about locked_image.py and counts only what goes to that directory.
FAULT = """import errno, os, signal, sys, time
real, count = os.replace, 0
number, _, kind = os.environ.get("FAULT", "0 ").partition(" ")
def replace(*names, **options):
    global count
    place = os.environ.get("FAULT_IN")
    program = "locked_image.py" if place else "locked_set.py"
    if not sys.argv[0].endswith(program) or place and os.path.dirname(names[1]) != place:
        return real(*names, **options)
    count += 1
    if kind == "error" and count == int(number) or kind == "errors" and count >= int(number):
        raise OSError(errno.ENOSPC, "made by the test", names[1])
    real(*names, **options)
    if kind.startswith("SIG") and count == int(number):
        os.kill(os.getpid(), signal.Signals[kind])
    if kind.startswith("/") and count == int(number):
        open(kind, "w").close()
        while os.path.exists(kind):
            time.sleep(0.02)
os.replace = replace
"""


def tree(place):
    """Everything in a directory: which file it is, its mode, and its time and bytes."""
    return {path: (path.lstat().st_ino, path.lstat().st_mode,
                   (path.stat().st_mtime_ns, digest(path)) if path.is_file() else None)
            for path in [place, *place.rglob("*")]} if place.exists() else {}


def fault(value):
    directory = scratch / "fault"
    directory.mkdir(exist_ok=True)
    (directory / "sitecustomize.py").write_text(FAULT)
    os.environ.update(FAULT=value, PYTHONPATH=str(directory))


def old_set(command, place):
    place.mkdir(parents=True, exist_ok=True)
    for name in NAMES[command]:
        (place / name).write_text(f"old {name}")


def unchanged(build, place, start, expected):
    """`start` runs a command that must fail and leave `place` alone and nothing in `build`. What
    run-test-medium has there for a moment, when it runs beside this, goes away by itself."""
    before, others = tree(place), set(build.glob("locked-*"))
    error = start()
    check(expected in error, f"the error does not say {expected!r}:\n{error}")
    check(tree(place) == before, f"something in {place} changed:\n{error}")
    end = time.monotonic() + 60
    left = set(build.glob("locked-*")) - others
    while (left := {path for path in left if path.exists()}) and time.monotonic() < end:
        time.sleep(0.1)
    check(not left, f"files were left: {sorted(map(str, left))}\n{error}")


def two_at_once(locks, place, loader):
    """While one run has replaced the first of three locks, another one that writes or reads
    them must wait. `loader` is another loader, so that its digest tells the two sets apart."""
    marker = scratch / "paused"
    loaders = {"old": locks.inputs["--loader"], "new": loader}

    def start(command, where, kind, value=""):
        fault(value)
        arguments = locks.set_command(command, where, loader=loaders[kind])
        return subprocess.Popen([str(part) for part in arguments], text=True,
                                stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)

    # The second one writes, after a first one that finishes and one that is stopped; then it
    # builds from the locks that the first one is writing.
    images = place.parent / "build/images"
    for command, where, stop, first, second in (("write", place, None, "old", "new"),
                                                ("write", place, signal.SIGTERM, "old", "new"),
                                                ("build", images, None, "old", "old")):
        with start("write", place, first, f"1 {marker}") as one:
            while not marker.exists() and one.poll() is None:
                time.sleep(0.02)
            check(one.poll() is None, "the first run did not wait in the middle")
            with start(command, where, second) as two:
                # It says that it waits, or it ends, which it must not.
                line = two.stderr.readline()
                if stop:
                    one.send_signal(stop)
                marker.unlink()
                errors = one.communicate(timeout=180)[1], line + two.communicate(timeout=180)[1]
        check("waiting for another run" in line, f"{command} did not wait: {errors}")
        check((one.returncode, two.returncode) == (1 if stop else 0, 0),
              f"exit {one.returncode} and {two.returncode}: {errors}")
        for lock in NAMES["write"]:
            check(f"loader BOOTX64.EFI - {digest(loaders[second])}\n"
                  in (place / lock).read_text(), f"{lock} is not of the {second} set")
    fault("")


@contextlib.contextmanager
def empty_filesystems(checkout):
    """For what does not depend on the content of the images: it saves most of the time."""
    ext4, stage10 = checkout / "scripts/make-disk-image.sh", checkout / "scripts/stage10.py"
    before = {file: file.read_text() for file in (ext4, stage10)}
    size = "f.truncate(64 * MIB)"  # of the FAT, which the stand-ins leave empty
    check(before[stage10].count(size) == 1, f"stage10.py has not one {size}")
    ext4.write_text('#!/bin/sh\n: >"$3"\n')
    stage10.write_text(before[stage10].replace(size, "f.truncate(512)"))
    try:
        yield
    finally:
        for file, content in before.items():
            file.write_text(content)


def host_sets(locks, checkout):
    """In a copy of the checkout, so that packages/ and build/ are those of the test."""
    build = checkout / "build"
    marker = scratch / "hangs"

    def failed(command, place, expected, value=""):
        fault(value)
        unchanged(build, place, lambda: run(locks.set_command(command, place), scratch,
                                            fails=True), expected)

    # A place where nothing may be written: neither it nor its neighbour may change.
    outside = scratch / "outside"
    for name in ("images", "images.new"):
        (outside / name).mkdir(parents=True)
        (outside / name / "keep").write_text("keep")
    (build / "link").symlink_to(outside)
    for command, place in (("build", outside / "images"), ("build", outside / "missing"),
                           ("build", build / "link/images"), ("build", build),
                           ("build", checkout / "packages"), ("write", outside / "images"),
                           ("write", outside / "missing"), ("write", checkout)):
        before = tree(outside)
        failed(command, place, "the files must go below ")
        check(tree(outside) == before, f"{command} to {place} changed something beside it")
    (build / "link").unlink()

    # A program from outside the packages, although it is there: no old file may be replaced.
    packages, config = checkout / "packages/base.toml", checkout / CONFIG
    right = packages.read_text()
    elsewhere = scratch / "elsewhere/slopnet"
    elsewhere.parent.mkdir()
    shutil.copy(BIN / "slopnet", elsewhere)
    for command, place in (("write", scratch / "checkout/packages/old"),
                           ("build", build / "old")):
        old_set(command, place)
        for wrong in OUTSIDE:
            packages.write_text(right.replace('"bin/slopnet"', f'"{wrong}{elsewhere}"'))
            failed(command, place, f"{wrong}{elsewhere}' is not a plain relative path")
        packages.write_text(right)
        shutil.rmtree(place)

    # Each run takes seconds, and both commands replace files with the same function: so the
    # locks get the longer list.
    for command, place, first, faults, number in (
            ("write", checkout / "packages", "2 SIGTERM", ("3 error", "1 SIGINT"),
             signal.SIGTERM),
            ("build", build / "images", "7 error", ("7 error", "2 SIGTERM"), signal.SIGINT)):
        def expected(value):
            return "made by the test" if "error" in value else f"stopped by {value.split()[1]}"

        # Nothing is there yet, for the images not even the directory.
        failed(command, place, expected(first), first)
        # Failures of the replacement itself.
        old_set(command, place)
        for value in faults:
            failed(command, place, expected(value), value)
        # What cannot be replaced is found before the first file is.
        last = place / NAMES[command][-1]
        for make, remove in ((Path.mkdir, Path.rmdir),
                             (lambda path: path.symlink_to("nowhere"), Path.unlink)):
            last.unlink()
            make(last)
            failed(command, place, f"{last} is not a regular file; nothing was replaced")
            remove(last)
            old_set(command, place)
        # Stopped in the middle of the work, by a signal to this process alone.
        marker.unlink(missing_ok=True)
        fault("")

        def stopped():
            with subprocess.Popen(
                    [str(part) for part in locks.set_command(command, place)], text=True,
                    env=dict(os.environ, HANG=str(marker)), stdout=subprocess.DEVNULL,
                    stderr=subprocess.PIPE) as process:
                while not marker.exists() and process.poll() is None:
                    time.sleep(0.05)
                process.send_signal(number)
                error = process.communicate(timeout=30)[1]
            check(process.returncode == 1, f"exit {process.returncode}: {error}")
            return error

        unchanged(build, place, stopped, f"stopped by {number.name}")
        if command == "write":
            # One of the three is new: it must be gone again.
            (place / NAMES[command][0]).unlink()
            failed(command, place, "made by the test", "2 error")
            # If the old files cannot be put back either, they must be kept.
            old_set(command, place)
            fault("2 errors")
            error = run(locks.set_command(command, place), scratch, fails=True)
            kept, = build.glob("locked-set-*/old")
            check(f"could not be restored; the old files are in {kept}" in error, error)
            for name in NAMES[command]:
                check((kept / name).read_text() == f"old {name}", f"{name} is lost")
            shutil.rmtree(kept.parent)
        # And without a failure all files of the set are new, and nothing else is.
        fault("")
        before = tree(place)
        run(locks.set_command(command, place), scratch)
        after = tree(place)
        check(after.keys() == before.keys() and {path.name for path in after if path != place
                                                 and after[path] != before[path]}
              == set(NAMES[command]), f"{command} did not replace exactly its files")
        check(not list(build.glob("locked-*")), f"{command} left files in {build}")
    # A change while the locks are written. When the installer's image is made, the lock of the
    # disk is ready and that of Live is not: they would name two versions of one file. When Live's
    # is made, all three name the old one, or the old place of a program, and none can be used.
    edited = scratch / "edited"
    for label, file, text, message in (
            ("SLOPINUX", config, config.read_text() + "# changed\n",
             f"nothing was replaced, because file {CONFIG} changed in the meantime: - "),
            ("SLOPLIVE", config, config.read_text() + "# changed\n",
             f"they changed after it was written\n  file {CONFIG}: locked - "),
            ("SLOPLIVE", packages, right.replace('"bin/slopnet"', '"libexec/slopnet"'),
             "they changed after it was written\n  places packages/base.toml: locked - ")):
        content = file.read_text()
        edited.write_text(text)
        os.environ["EDIT"] = f"{label} {edited} {file}"
        failed("write", checkout / "packages/set", message)
        check(file.read_text() == text != content, "nothing was changed during the run")
        file.write_text(content)
        del os.environ["EDIT"]
        old_set("write", checkout / "packages/set")  # for the next one: these must stay
    shutil.rmtree(checkout / "packages/set")
    # A lock that is not there, and one that is not right: the message names the original.
    lock = checkout / "packages/live.lock"
    content = lock.read_text()
    lock.unlink()
    failed("build", build / "images", f"cannot read the lock {lock}: No such file")
    lock.write_text(content.replace("live", "disk", 1))
    failed("build", build / "images", f"for live failed; its lock is a copy of {lock}\n")
    lock.write_text(content)
    loader = scratch / "second-loader"
    loader.write_bytes(b"a second loader")
    two_at_once(locks, checkout / "packages", loader)
    check(not list(build.glob("locked-*")), f"two runs left files in {build}")


# ---------------------------------------------------------------------------
# The host suite

def one_image(locks, *images):
    """locked_image.py alone replaces an image and its reports as one set too."""
    build = locks.out.parent
    for image, *names in images:
        place = build / f"one-{image}"
        place.mkdir()

        def failed(expected, value=""):
            fault(value)
            os.environ["FAULT_IN"] = str(place)
            before = tree(place)
            error = locks.run("build", image, "--out", place, fails=True)
            del os.environ["FAULT_IN"]
            check(expected in error, f"the error does not say {expected!r}:\n{error}")
            check(tree(place) == before, f"something in {place} changed:\n{error}")

        failed("made by the test", f"{len(names)} error")  # nothing is there yet
        for name in names:
            (place / name).write_text(f"old {name}")
        failed("made by the test", f"{len(names)} error")
        failed("stopped by SIGTERM", "1 SIGTERM")
        for name in names:
            (place / name).unlink()
            (place / name).mkdir()
            failed(f"{place / name} is not a regular file; nothing was replaced")
            (place / name).rmdir()
            (place / name).write_text(f"old {name}")
        fault("")
        locks.run("build", image, "--out", place)
        check(sorted(path.name for path in place.iterdir()) == sorted(names)
              and not any(path.read_bytes().startswith(b"old ") for path in place.iterdir()),
              f"{image}: not exactly its files are new")
        shutil.rmtree(place)


def during_the_build(locks, checkout, tools, refused):
    """Files that change after they were compared with the lock: the image must have the bytes
    that were compared, and only the next build is refused. mkfs.fat makes the first partition of
    the disk, before the root filesystem is prepared, so it is what changes them here."""
    image, lock = locks.out / "slopinux.img", scratch / "disk.lock"
    features, script = scratch / "mke2fs.conf", checkout / "scripts/make-disk-image.sh"
    original, program = lock.read_text(), (tools / "mkfs.fat").read_text()

    def build(*changes):
        """The SHA-256 of the disk built while these files get another content, and its report."""
        commands = ""
        for number, (file, text) in enumerate(changes):
            changed = scratch / f"change-{number}"
            changed.write_text(text)
            commands += f"[ $# = 0 ] || cp '{changed}' '{file}'\n"
        (tools / "mkfs.fat").write_text(program.replace("#!/bin/sh\n", f"#!/bin/sh\n{commands}"))
        locks.build("disk")
        (tools / "mkfs.fat").write_text(program)
        for file, text in changes:
            check(file.read_text() == text, f"{file} was not changed during the build")
        return digest(image), image.with_name(f"{image.name}.report").read_text()

    # mke2fs takes other features and another number of inodes from the second one.
    features.write_text("[defaults]\nbase_features = sparse_super,filetype\ninode_ratio = 16384\n"
                        "[fs_types]\next4 = {\nfeatures = extent\n}\nsmall = {\n}\n")
    more = features.read_text().replace("16384", "8192")
    os.environ["MKE2FS_CONFIG"] = str(features)
    locks.write("disk")
    right = build()
    contents = {path: path.read_text() for path in (features, script, checkout / CONFIG)}
    changes = ((features, more), (script, "#!/bin/sh\nexit 1\n"),
               (checkout / CONFIG, contents[checkout / CONFIG] + "# changed\n"))
    check(build(*changes) == right, "a file that changed during the build is in the image")
    refused("disk", "tool mke2fs.conf: locked - ", "file scripts/make-disk-image.sh: locked - ",
            f"file {CONFIG}: locked - ")
    for path, content in contents.items():
        path.write_text(content)
    # Without a file mke2fs has defaults of its own, also if one appears in the meantime.
    features.unlink()
    locks.write("disk")
    check("\ntool mke2fs.conf - -\n" in lock.read_text(), "the lock names a mke2fs.conf")
    right = build()
    check(build((features, more)) == right, "a new mke2fs.conf was used")
    refused("disk", "tool mke2fs.conf: locked - -, found - ")
    features.unlink()
    features.mkdir()
    refused("disk", f"MKE2FS_CONFIG: Is a directory: {features}")
    # A tool cannot be copied. If another version comes during the build, there is no image.
    del os.environ["MKE2FS_CONFIG"]
    lock.write_text(original)
    (tools / "mkfs.fat").write_text(program.replace("#!/bin/sh\n", f"""#!/bin/sh
[ $# = 0 ] || sed -i s/1.2.3/1.2.4/ '{tools / "mcopy"}'
"""))
    refused("disk", "tool mcopy: locked 1.2.3 -, found 1.2.4 -")
    (tools / "mkfs.fat").write_text(program)
    (tools / "mcopy").write_text((tools / "mcopy").read_text().replace("1.2.4", "1.2.3"))


def stand_ins():
    """Files that are not what they should be, but enough for a lock; and media tools that
    only say a version, so that the suite runs without the real ones."""
    kernel = bytearray(0x2000)  # Documentation/arch/x86/boot.rst: magic, protocol, version
    kernel[0x202:0x206] = b"HdrS"
    kernel[0x206:0x208] = (0x20f).to_bytes(2, "little")
    kernel[0x20e:0x210] = (0xe00).to_bytes(2, "little")
    kernel[0x1000:0x1010] = b"6.1.0-test (x)\0\0"
    files = scratch / "inputs"
    (files / "modules").mkdir(parents=True)
    (files / "vmlinuz").write_bytes(kernel)
    for name in ("COPYING", "GPL-2.0"):
        (files / name).write_text(f"{name} of the test\n")
    (files / "kernel.lock").write_text(f"{'5' * 64} https://source.invalid/linux.tar.xz\n")
    (files / "pinned").write_text(f"{'6' * 64} https://site.invalid/releases/download/v1/kernel.tar.gz\n")
    (files / "loader").write_bytes(b"loader")
    (files / "modules/load-order").write_text("psmouse.ko\n")
    (files / "modules/psmouse.ko").write_bytes(b"module")
    tools = scratch / "tools"
    tools.mkdir()
    for name in ("mkfs.fat", "mmd", "mcopy", "xorriso"):
        # The image of xorriso and the catalog it extracts are empty. With HANG it says where it
        # is and waits, and with EDIT, "LABEL FILE COPY", it puts FILE in the place of COPY when it
        # makes the image LABEL.
        (tools / name).write_text(f"""#!/bin/sh
echo '{name} 1.2.3 (test)'
[ {name} != xorriso ] || [ -z "$HANG" ] || {{ : >"$HANG"; exec sleep 60; }}
case " $* " in *" -V ${{EDIT%% *}} "*) cp ${{EDIT#* }} ;; esac
while [ $# -gt 1 ]; do
    case $1 in -o) : >"$2" ;; -extract) : >"$3" ;; esac
    shift
done
""")
        (tools / name).chmod(0o755)
    os.environ["PATH"] = f"{tools}:{os.environ['PATH']}"
    return files, tools


def host():
    normal = digest(os.environ["IMAGE"])
    image, lock = out / "stage6-root.img", scratch / "stage6.lock"
    files, tools = stand_ins()
    locks = Locks(files / "vmlinuz", files / "loader", files / "modules")
    locks.write("stage6")
    original = lock.read_text()
    locks.build("stage6")
    check(digest(image) == normal, "the image built from the lock is not the normal one")
    check_report(image.name, os.environ["IMAGE"])
    locks.write("stage6")
    check(lock.read_text() == original, "a lock of the same inputs is not the same file")

    def refused(name, *expected, **inputs):
        """No image, and the message has one line for each expected difference."""
        before = {path.name: path.stat() for path in locks.out.iterdir()}
        error = locks.build(name, fails=True, **inputs)
        for text in expected:
            check(text in error, f"the error does not say {text!r}:\n{error}")
        check(max(error.count("\n") - 1, 1) == len(expected),
              f"not only {expected} in the error:\n{error}")
        check({path.name: path.stat() for path in locks.out.iterdir()} == before,
              f"something in {locks.out} changed")

    def edited(old, new, *expected):
        """The same with a lock changed by hand."""
        check(original.count(old) == 1, f"{old!r} is not once in the lock:\n{original}")
        lock.write_text(original.replace(old, new))
        refused("stage6", *expected)
        lock.write_text(original)

    # A newer version changes nothing, until the lock is written again.
    changed = scratch / "changed/test-crash-writer"
    base_packages.write(changed, "test-crash-writer", BIN, "2.0.0")
    shutil.copy(BIN / "slophello", changed / "payload/bin/test-crash-writer")
    locks.repository.publish(changed)
    locks.build("stage6")
    check(digest(image) == normal, "a newer package changed the image")
    locks.write("stage6")
    lines = set(lock.read_text().splitlines()) ^ set(original.splitlines())
    check(sorted(line.rsplit(" ", 1)[0] for line in lines)
          == ["package test-crash-writer 1.0.0", "package test-crash-writer 2.0.0"],
          f"the new lock differs in {lines}")
    locks.build("stage6")
    check(digest(image) != normal, "the newly locked package is not in the image")
    check_report(image.name, os.environ["IMAGE"], test_crash_writer="2.0.0")
    lock.write_text(original)
    locks.build("stage6")
    check(digest(image) == normal, "the old lock no longer gives the old image")

    # Changes in the lock.
    line = {text.split()[1]: text + "\n" for text in original.splitlines()}
    slopsh = line["slopsh"].split()[3]
    edited(line["slopsh"], "", "has no package slopsh")
    edited("slopsh 1.0.0", "slopsh 3.0.0", "offers no slopsh@3.0.0")
    edited(slopsh, "0" * 64, f"package slopsh: locked 1.0.0 {'0' * 64}, found 1.0.0 {slopsh}")
    edited("test-crash-writer 1.0.0", "test-crash-writer 2.0.0",
           "package test-crash-writer: locked 2.0.0")
    # Every line has four fields.
    number = original.splitlines().index(line["slopsh"].strip()) + 1
    for wrong in ("package slopsh 1.0.0", "package slopsh  ", f"package slopsh  {slopsh}",
                  "package slopsh \t -", f"package  1.0.0 {slopsh}", "",
                  f"package slopsh 1.0.0 {slopsh} -"):
        edited(line["slopsh"], f"{wrong}\n", f"line {number} is not KIND NAME VERSION SHA256: "
               f"{wrong!r}")
    edited(line["core"], f"repository  - {locks.repository.fingerprint}\n",
           "is not a lock of the image stage6 as this program writes it: line ")
    extra = f"package slopnet 1.0.0 {slopsh}\n"
    edited(line["slopsh"], line["slopsh"] + extra, "is not a lock of the image stage6")  # order
    edited(line["slopsh"], extra + line["slopsh"],
           f"package slopnet: locked 1.0.0 {slopsh}, found nothing")
    edited(line["mke2fs"], "tool mke2fs 0.1 -\n", "tool mke2fs: locked 0.1 -, found ")
    edited(line["mke2fs.conf"], f"tool mke2fs.conf - {slopsh}\n",
           f"tool mke2fs.conf: locked - {slopsh}")
    edited(line[CONFIG], "", f"file {CONFIG}: locked nothing, found - ")
    edited(line["core"], line["core"] * 2, "is not a lock of the image stage6")
    edited(line["core"], "", "must name one repository")
    edited(line["core"], f"repository core - {slopsh}\n", "repository core was not added")

    # Changes in the repository.
    archive = locks.repository.path / "packages" / f"{slopsh}.slpkg"
    content = archive.read_bytes()
    archive.write_bytes(content[:-1] + bytes([content[-1] ^ 1]))
    refused("stage6", "slopsh@1.0.0 from repository core is refused")
    archive.unlink()
    refused("stage6", "slopsh@1.0.0")
    archive.write_bytes(content)

    # Changes of the other inputs.
    for name in ("disk", "installer", "live"):
        locks.write(name)
    for name, more in (("disk", []),
                       ("installer", ["xorriso", "slopbase", "slopdisk", "slopinstall", "medium.tar"]),
                       ("live", ["xorriso", "psmouse.ko", "load-order"])):
        words = {text.split()[1] for text in (scratch / f"{name}.lock").read_text().splitlines()}
        check({"vmlinuz", *stage10.NOTICES, "BOOTX64.EFI", "mcopy", "slopnet", *more} <= words,
              f"the lock of {name} has only {words}")
    kernel = (files / "vmlinuz").read_bytes()
    other = scratch / "other"
    shutil.copytree(files / "modules", other / "modules")
    (other / "loader").write_bytes(b"another loader")
    (other / "vmlinuz").write_bytes(kernel.replace(b"6.1.0", b"6.1.1"))
    (other / "same-version").write_bytes(kernel + b"\0")
    for name in stage10.NOTICES:
        shutil.copy(files / name, other)
    refused("disk", "kernel vmlinuz: locked 6.1.0-test ", kernel=other / "same-version")
    refused("installer", "kernel vmlinuz: locked 6.1.0-test ", kernel=other / "vmlinuz")
    # What goes with the kernel under its licence (D-289): another text, and none.
    shutil.copy(files / "vmlinuz", other)
    (other / "GPL-2.0").write_text("another\n")
    refused("live", "kernel GPL-2.0: locked - ", kernel=other / "vmlinuz")
    (other / "GPL-2.0").unlink()
    refused("disk", "kernel GPL-2.0: locked - ", kernel=other / "vmlinuz")
    # The images that are given to others must have it, so the locks in the repository must name it.
    for path in sorted((ROOT / "packages").glob("*.lock")):
        words = {text.split()[1] for text in path.read_text().splitlines() if text.startswith("kernel ")}
        check(words in (set(), {"vmlinuz", *stage10.NOTICES}),
              f"packages/{path.name} has a kernel without its licence: {words}")
        # And the licences of the rest (D-294).
        names = {text.split()[1] for text in path.read_text().splitlines() if text.startswith("file ")}
        missing = {source.relative_to(ROOT).as_posix() for source in stage10.licences().values()} - names
        check(not missing, f"packages/{path.name} does not name {missing}")
        # Checkout file/places entries in each real committed lock must match this tree (D-250).
        image_name = path.stem
        probe = subprocess.run(
            [sys.executable, "-B", "-c",
             "import sys, tempfile; from pathlib import Path; "
             "sys.path.insert(0, sys.argv[1]); import locked_image; "
             "image, lock = sys.argv[2], Path(sys.argv[3]); "
             "locked = {k: v for k, v in locked_image.read(lock, image).items() if k.startswith(('file ', 'places '))}; "
             "tmp = tempfile.TemporaryDirectory(dir=sys.argv[4]); "
             "found = locked_image.repository_files(image, Path(tmp.name)) | locked_image.places_digest(image); "
             "tmp.cleanup(); "
             "locked_image.compare(lock, locked, found, 'checkout files/places drifted from committed lock')",
             str(ROOT / "scripts"), image_name, str(path), str(scratch)],
            capture_output=True, text=True)
        check(probe.returncode == 0, f"packages/{path.name} drifted from checkout:\n{probe.stderr}")
    refused("installer", "loader BOOTX64.EFI: locked - ", loader=other / "loader")
    refused("installer", "--metadata: No such file", metadata=other / "missing")
    refused("live", "--loader: No such file", loader=other / "missing")
    (other / "modules/psmouse.ko").write_bytes(b"another module")
    refused("live", "module psmouse.ko: locked - ", modules=other / "modules")
    shutil.copy(files / "modules/psmouse.ko", other / "modules")
    (other / "modules/bochs.ko").write_bytes(b"bochs")
    (other / "modules/load-order").write_text("psmouse.ko\nbochs.ko\n")
    refused("live", "module bochs.ko: locked nothing, found - ",
            "module load-order: locked - ", modules=other / "modules")
    # A list that names itself, a module twice or what is no module. The first was read for ever.
    for text, message in (("load-order\n", "not the file name of a module: 'load-order'"),
                          ("psmouse.ko\nload-order\n", "a module: 'load-order'"),
                          ("psmouse.ko\nbochs.ko\npsmouse.ko\n", "psmouse.ko is there 2 times"),
                          ("psmouse.ko\n\nbochs.ko\n", "a module: ''"),
                          ("../psmouse.ko\n", "a module: '../psmouse.ko'"),
                          ("a b.ko\n", "a module: 'a b.ko'"), (".ko\n", "a module: '.ko'")):
        (other / "modules/load-order").write_text(text)
        refused("live", message, modules=other / "modules")
    xorriso = (tools / "xorriso").read_text()
    (tools / "xorriso").write_text("#!/bin/sh\necho 'xorriso 1.2.4'\n")
    refused("live", "tool xorriso: locked 1.2.3 -, found 1.2.4 -")

    # Changes in the checkout: the configuration and the scripts come from there. This is
    # a copy of what the program uses, with no commit that it could be compared with.
    checkout = scratch / "checkout"
    for name in ("config", "packages", "scripts"):
        shutil.copytree(ROOT / name, checkout / name)
    shutil.copy(ROOT / "LICENSE", checkout)
    locks.program, locks.out = checkout / "scripts/locked_image.py", checkout / "build/out"
    locks.out.mkdir(parents=True)
    locks.build("stage6")
    check(digest(locks.out / image.name) == normal, "a copy of the checkout gives another image")
    (tools / "xorriso").write_text(xorriso)
    for names, path in ((("live",), "gfx/bin/load-gpu-modules"), (("live",), "live/motd"),
                        (("disk", "installer", "live"), "licenses/rust/LICENSE-MIT"),
                        (("installer",), "medium/install"),
                        (("disk", "installer"), "installed/first-boot"),
                        (("installer",), "installed/passwd.conf"),
                        (("stage6",), "stage6-overlay/etc/shadow"),
                        (("stage6", "disk", "installer", "live"), "sloplog.conf")):
        file = checkout / "config/slop" / path
        content = file.read_bytes()
        file.write_bytes(content + b"# changed\n")
        for name in names:
            refused(name, f"file config/slop/{path}: locked - ")
        file.write_bytes(content)
    # The packages stay the same, but another file of one of them becomes the program. What is
    # in no image, or not in this one, changes nothing.
    file = checkout / "packages/base.toml"
    content = file.read_text()
    for old, new in (('"bin/test-crash-writer"', '"libexec/test-crash-writer"'),
                     ('"bin/slopnet"', '"libexec/slopnet"'), ('version = "', 'version = "9')):
        check(old in content, f"packages/base.toml has no {old}")
        file.write_text(content.replace(old, new))
        if "crash" in old:
            refused("stage6", "places packages/base.toml: locked - ")
        else:
            locks.build("stage6")
            check(digest(locks.out / image.name) == normal, f"{new} changed the Stage 6 image")
    # No lock without an image: the place names a program that the package does not have.
    old, new = '"bin/slopnet"', '"libexec/slopnet"'
    file.write_text(content.replace(old, new))
    before = (scratch / "disk.lock").read_bytes()
    error = locks.write("disk", fails=True)
    check("libexec/slopnet" in error, error)
    check((scratch / "disk.lock").read_bytes() == before, "a refused lock was written")
    # A program with two places: which one is used would depend on their order.
    one, two = '"bin/test-crash-writer"', '"libexec/test-crash-writer"'
    for both in (f"{one}, {two}", f"{two}, {one}"):
        file.write_text(content.replace(one, both))
        refused("stage6", "packages/base.toml has more than one place for test-crash-writer")
    # A place outside the package: the file there can change without any change in the lock.
    elsewhere = scratch / "elsewhere/slopnet"
    elsewhere.parent.mkdir()
    shutil.copy(BIN / "slopnet", elsewhere)
    for wrong in OUTSIDE:
        file.write_text(content.replace('"bin/slopnet"', f'"{wrong}{elsewhere}"'))
        message = f"{wrong}{elsewhere}' is not a plain relative path"
        error = locks.write("disk", fails=True)
        check(message in error, error)
        check((scratch / "disk.lock").read_bytes() == before, "a refused lock was written")
        refused("disk", message)
    shutil.rmtree(elsewhere.parent)
    file.write_text(content)
    # The set-user-ID bit goes to another program, and the disk gets another size.
    for name, path, old, new in (
            ("stage6", "stage10.py", '"bin/passwd": 0o4755', '"bin/slopsh": 0o4755'),
            ("disk", "make-disk-image.sh", "#!/bin/sh\n", "#!/bin/sh\nIMAGE_SIZE=1M\n"),
            ("live", "mkcpio.py", "import ", "# changed\nimport "),
            # Its results are in the report about the image.
            ("installer", "elf-audit.py", "import ", "# changed\nimport ")):
        file = checkout / "scripts" / path
        content = file.read_text()
        check(old in content, f"{path} has no {old}")
        file.write_text(content.replace(old, new, 1))
        refused(name, f"file scripts/{path}: locked - ")
        file.write_text(content)
    during_the_build(locks, checkout, tools, refused)
    one_image(locks, ("stage6", "stage6-root.img", "stage6-root.img.report"))
    file = scratch / "installer.lock"
    content = file.read_text()
    with empty_filesystems(checkout):
        locks.write("installer")
        one_image(locks, ("installer", "slopinux.iso", "slopinux.iso.report",
                          "slopinux.iso.disk.report"))
        host_sets(locks, checkout)
    file.write_text(content)

    # The newest packages are valid, but another one than packages/base.toml says has passwd. That
    # gives no lock, and no image from a lock that names them. The media get as far with the
    # stand-ins.
    archives = locks.repository.publish(*move_passwd(scratch / "moved", BIN,
                                                     base_packages.write))
    message = ("libexec/passwd is from the package sloplog, but packages/base.toml has it "
               "in slopuser")
    for name in ("stage6", "disk", "installer", "live"):
        file = scratch / f"{name}.lock"
        content = moved = file.read_text()
        error = locks.write(name, fails=True)
        check(message in error, error)
        check(file.read_text() == content, f"a refused {file.name} was written")
        for package, archive in zip(("slopuser", "sloplog"), archives, strict=True):
            moved = re.sub(f"^package {package} .*", f"package {package} 2.0.0 {digest(archive)}",
                           moved, flags=re.M)
        file.write_text(moved)
        refused(name, message)
        file.write_text(content)

    # A package that brings one the image does not have.
    changed = scratch / "changed/slopnet"
    base_packages.write(changed, "slopnet", BIN, "2.0.0")
    manifest = changed / "package.toml"
    text = manifest.read_text()
    check("runtime = []" in text, "the template names dependencies")
    manifest.write_text(text.replace("runtime = []", 'runtime = ["test-crash-writer"]'))
    locks.repository.publish(changed)
    error = locks.write("disk", fails=True)
    check("test-crash-writer: installed as a dependency" in error, error)


# ---------------------------------------------------------------------------
# The media

def boot(image):
    """The disk asks for the first account, which needs loader, kernel and root filesystem."""
    accel = subprocess.check_output(["scripts/qemu-accel.sh"], cwd=ROOT, text=True).split()[0]
    timeout, start = float(os.environ.get("TIMEOUT") or 180), time.monotonic()
    console = b""
    with subprocess.Popen(
            ["qemu-system-x86_64", "-accel", accel, "-m", "1536", "-bios", FIRMWARE, "-display",
             "none", "-serial", "stdio", "-monitor", "none", "-nic", "none", "-no-reboot",
             "-snapshot", "-drive", f"file={image},format=raw,if=virtio"],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT) as qemu:
        try:
            waiting = True
            while b"new username: " not in console:
                if waiting and b"set up Slopinux on this console: " in console:
                    qemu.stdin.write(b"\n")
                    qemu.stdin.flush()
                    waiting = False
                left = timeout - (time.monotonic() - start)
                ready = left > 0 and select.select([qemu.stdout], [], [], left)[0]
                chunk = os.read(qemu.stdout.fileno(), 4096) if ready else b""
                if not chunk:
                    raise AssertionError(f"no setup prompt: {console[-1500:]!r}")
                console += chunk
        finally:
            qemu.kill()
            (BUILD / "logs").mkdir(exist_ok=True)
            (BUILD / "logs/locked-disk.log").write_bytes(console)
    print(f"qemu-timing: accel={accel} duration={time.monotonic() - start:.2f}s "
          f"deadline={timeout:g}s disk built from its lock")


def media():
    # The Stage 6 image alone has the test programs, and this job does not build them.
    repository, metadata = publish(*(name for name, package in base_packages.EVERY.items()
                                     if not package.get("test-only")))
    for name in ("MAKEFLAGS", "MFLAGS", "MAKELEVEL"):
        os.environ.pop(name, None)
    make = [os.environ["MAKE"], f"BUILD={BUILD}", f"KERNEL={os.environ['KERNEL']}",
            f"LOCKS={scratch}", f"LOCKED_OUT={out}", f"SPAM_REPO={repository.path}",
            f"SPAM_METADATA={metadata}"]
    locks = ["image-locks", "SPAM_REPO_NAME=core", f"SPAM_ROOT_SHA256={repository.fingerprint}"]
    run([*make, *locks], scratch)
    run([*make, "locked-images"], scratch)
    # An xorriso without a version is refused after the disk was built, or its lock written. No
    # file may be of the new set then.
    (scratch / "tools").mkdir()
    (scratch / "tools/xorriso").write_text("#!/bin/sh\necho xorriso\n")
    (scratch / "tools/xorriso").chmod(0o755)

    def state():
        return {path: (path.stat().st_ino, path.stat().st_mtime_ns)
                for path in [*out.iterdir(), *scratch.glob("*.lock")]}

    before = state()
    path = os.environ["PATH"]
    os.environ["PATH"] = f"{scratch / 'tools'}:{path}"
    for command in (["locked-images"], locks):
        error = run([*make, *command], scratch, fails=True)
        check("xorriso does not say its version" in error, error)
        check(state() == before, f"a failed {command[0]} left files of a new set")
    os.environ["PATH"] = path
    # The targets pass every place on, and neither changes anything before it is checked nor
    # leaves a mixed set when the last move fails.
    with tempfile.TemporaryDirectory() as outside:
        outside = Path(outside)
        for name in ("images", "images.new"):
            (outside / name).mkdir()
            (outside / name / "keep").write_text("keep")
        for command in (["locked-images", f"LOCKED_OUT={outside / 'images'}"],
                        ["locked-images", f"LOCKED_OUT={outside / 'missing'}"],
                        [*locks, f"LOCKS={outside / 'images'}"]):
            unchanged(ROOT / "build", outside,
                      lambda: run([*make, *command], scratch, fails=True),
                      "the files must go below ")
    for command, kind, place in ((["locked-images"], "build", scratch / "old-images"),
                                 (locks, "write", scratch / "old-locks")):
        old_set(kind, place)
        fault(f"{len(NAMES[kind])} error")
        name = "LOCKED_OUT" if kind == "build" else "LOCKS"
        unchanged(ROOT / "build", place,
                  lambda: run([*make, *command, f"{name}={place}"], scratch, fails=True),
                  "made by the test")
        fault("")
    for file in ("slopinux.img", "slopinux-live.iso"):
        check(digest(out / file) == digest(BUILD / file),
              f"{file} built from its lock is not the normal one")
        check_report(file, BUILD / file)
    wrong = image_contents.differences(out / "slopinux.iso", out / "slopinux.iso.report")
    check(not wrong, "\n".join(["the reports of the installer are wrong:", *wrong]))
    kernel = Path(os.environ["KERNEL"])
    if stage10.notices(kernel):  # that of another build host has none
        for report in ("slopinux.img", "slopinux.iso", "slopinux.iso.disk", "slopinux-live.iso"):
            rows = image_contents.read(out / f"{report}.report")[0]
            for name, content in stage10.notices(kernel).items():
                row = rows.get(f"esp/licenses/linux/{name}")
                check(row and row["CONTENT"] == hashlib.sha256(content).hexdigest(),
                      f"{report} has not {name} of its kernel: {row}")
    for report in ("slopinux.img", "slopinux.iso", "slopinux.iso.disk", "slopinux-live.iso"):
        rows = image_contents.read(out / f"{report}.report")[0]
        for name, source in stage10.licences().items():
            row = rows.get(f"esp/licenses/{name}")
            check(row and row["CONTENT"] == digest(source) and row["SOURCE"] == source.relative_to(ROOT).as_posix(),
                  f"{report} has not the licence {name}: {row}")
    boot(out / "slopinux.img")
    two_disks(repository, make, locks)


def two_disks(repository, make, locks):
    """The locks of the disk and the installer are both valid, but have two versions of one
    package. The report of the disk that people install must be there, and be right."""
    changed = scratch / "changed/slopnet"
    base_packages.write(changed, "slopnet", BIN, "2.0.0")
    shutil.copy(BIN / "slopsh", changed / "payload/bin/slopnet")
    repository.publish(changed)
    metadata = tree_installer.metadata(repository, scratch / "second.tar")
    make = [*make, f"SPAM_METADATA={metadata}"]
    old = (scratch / "disk.lock").read_text()
    run([*make, *locks], scratch)
    check("\npackage slopnet 1.0.0 " in old and "\npackage slopnet 2.0.0 "
          in (scratch / "installer.lock").read_text(), "the locks do not differ in slopnet")
    (scratch / "disk.lock").write_text(old)
    run([*make, "locked-images"], scratch)

    iso, report = out / "slopinux.iso", out / "slopinux.iso.disk.report"
    check(digest(out / "slopinux.img") == digest(BUILD / "slopinux.img"), "another disk")
    check(report.is_file(), f"no {report.name}: nothing describes the disk in the installer")
    check_report("slopinux.img", BUILD / "slopinux.img")
    wrong = image_contents.differences(iso, f"{iso}.report")
    check(not wrong, "\n".join(["the reports of the installer are wrong:", *wrong]))
    path = "root/bin/slopnet"
    for name, version in (("slopinux.img", "1.0.0"), ("slopinux.iso.disk", "2.0.0")):
        row = image_contents.read(out / f"{name}.report")[0][path]
        check((row["PACKAGE"], row["VERSION"]) == ("slopnet", version), f"{path} in {name}: {row}")
    # The archive in the installer, which has the name of its SHA-256.
    archive = re.search(r"^package slopnet 2\.0\.0 ([0-9a-f]{64})$", (scratch / "installer.lock").read_text(),
                        re.M)[1]
    check(f"initrd/media/core/packages/{archive}.slpkg" in image_contents.read(f"{iso}.report")[0],
          "the installer does not have slopnet 2.0.0")

    # The command of docs/DECENTRALIZATION.md, with the right files and with wrong ones.
    command = [sys.executable, "-B", ROOT / "scripts/tests/image_contents.py", iso]
    run(command, scratch)
    good = report.read_text()
    other = (out / "slopinux.img.report").read_text()
    for text, message in ((None, f"{report.name} is missing"),
                          (other, f"{report.name}: the image's SHA-256"),
                          (good.replace(f"\n{path}\tlink\t0777", f"\n{path}\tlink\t0700"),
                           f"{report.name}: {path}: report ('link', '0700'")):
        check(text != good, "the report was not changed")
        report.unlink() if text is None else report.write_text(text)
        error = run(command, scratch, fails=True)
        check(message in error, f"the error does not say {message!r}:\n{error}")
        report.write_text(good)


if scratch.exists():
    shutil.rmtree(scratch)
os.umask(0o022)
signal.signal(signal.SIGINT, signal.default_int_handler)  # not ignored, as in a background job
out.mkdir(parents=True)
media() if FIRMWARE else host()
for leftover in out.iterdir():
    leftover.unlink()
print(f"locked-image-test: PASS ({checks} checks)")
