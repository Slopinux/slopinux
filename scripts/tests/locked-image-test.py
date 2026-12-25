#!/usr/bin/env python3
"""Images built from a lock file (D-250): the bytes of the ordinary build, or no image.
Their reports (D-251) must be what the images hold, and name the locked packages.

locked-image-test.py [OVMF]

All packages of packages/base.toml are published to a repository made here with keys made
here. Without OVMF (make locked-image-test) the test writes a lock of the Stage 6 image and
builds the image from it, which must be byte for byte IMAGE. A newer package in the
repository must change nothing until the lock is written again. Then every input that is
missing, different or additional must stop the build with a message that names it, and only
it, and the previous image must stay as it is, although build/bin has every program. The
media are only refused here: their kernel, loader, modules and tools are stand-ins.

With OVMF (make run-test-locked-media, in the CI job with the media tools) it uses the two
targets for the owners, `make image-locks` and `make locked-images`, requires the images of
`make iso live-iso` byte for byte, and boots the disk through firmware to the first question
of its setup. Then the disk in the installer gets another version of a package than the disk
beside it, and must have a report of its own.

Environment: BUILD, IMAGE, and for the media MAKE, KERNEL and optionally QEMU_ACCEL and
TIMEOUT. Everything is written below BUILD/test/locked-image*.
"""
import hashlib
import os
from pathlib import Path
import select
import shutil
import subprocess
import sys
import time

import image_contents
from package_repository import Repository, move_passwd, run

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
import base_packages

BUILD = Path(os.environ.get("BUILD", ROOT / "build")).resolve()
BIN = BUILD / "bin"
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
    owners = {place: name for name, package in base_packages.PACKAGES.items()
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
    """A repository with these packages in version 1.0.0."""
    repository = Repository(scratch, BIN / "spam", "test")
    trees = [scratch / "trees" / name for name in names]
    for tree in trees:
        base_packages.write(tree, tree.name, BIN, "1.0.0")
        if tree.name == "stage6-tests":  # at another place, another program of the same name
            (tree / "payload/libexec").mkdir()
            shutil.copy(BIN / "slophello", tree / "payload/libexec/stage6-crash-writer")
    repository.publish(*trees)
    return repository


class Locks:
    """The repository, and the program with the inputs of every image."""

    def __init__(self, kernel, loader, modules):
        self.repository = publish(*base_packages.PACKAGES)
        self.inputs = {"--kernel": kernel, "--loader": loader, "--modules": modules}
        self.program, self.out = ROOT / "scripts/locked_image.py", out

    def run(self, command, image, *more, fails=False, **inputs):
        arguments = [sys.executable, "-B", self.program, command, image,
                     scratch / f"{image}.lock", self.repository.path, "--spam", BIN / "spam"]
        if image != "stage6":
            changed = {f"--{name}": path for name, path in inputs.items()}
            for option, value in (self.inputs | changed).items():
                arguments += [option, value]
        return run([*arguments, *more], scratch, fails=fails)

    def write(self, image, **options):
        return self.run("write", image, "--name", "test", "--root-sha256",
                        self.repository.fingerprint, **options)

    def build(self, image, **options):
        return self.run("build", image, "--out", self.out, **options)


# ---------------------------------------------------------------------------
# The host suite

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
    (files / "loader").write_bytes(b"loader")
    (files / "modules/load-order").write_text("psmouse.ko\n")
    (files / "modules/psmouse.ko").write_bytes(b"module")
    tools = scratch / "tools"
    tools.mkdir()
    for name in ("mkfs.fat", "mcopy", "xorriso"):
        (tools / name).write_text(f"#!/bin/sh\necho '{name} 1.2.3 (test)'\n")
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
    changed = scratch / "changed/stage6-tests"
    base_packages.write(changed, "stage6-tests", BIN, "2.0.0")
    shutil.copy(BIN / "slophello", changed / "payload/bin/stage6-crash-writer")
    locks.repository.publish(changed)
    locks.build("stage6")
    check(digest(image) == normal, "a newer package changed the image")
    locks.write("stage6")
    lines = set(lock.read_text().splitlines()) ^ set(original.splitlines())
    check(sorted(line.rsplit(" ", 1)[0] for line in lines)
          == ["package stage6-tests 1.0.0", "package stage6-tests 2.0.0"],
          f"the new lock differs in {lines}")
    locks.build("stage6")
    check(digest(image) != normal, "the newly locked package is not in the image")
    check_report(image.name, os.environ["IMAGE"], stage6_tests="2.0.0")
    lock.write_text(original)
    locks.build("stage6")
    check(digest(image) == normal, "the old lock no longer gives the old image")

    # Changes in the lock.
    line = {text.split()[1]: text + "\n" for text in original.splitlines()}
    slopsh = line["slopsh"].split()[3]
    edited(line["slopsh"], "", "has no package slopsh")
    edited("slopsh 1.0.0", "slopsh 3.0.0", "offers no slopsh@3.0.0")
    edited(slopsh, "0" * 64, f"package slopsh: locked 1.0.0 {'0' * 64}, found 1.0.0 {slopsh}")
    edited("stage6-tests 1.0.0", "stage6-tests 2.0.0", "package stage6-tests: locked 2.0.0")
    edited(line["slopsh"], "package slopsh 1.0.0\n", "is not a lock of the image stage6")
    extra = f"package slopnet 1.0.0 {slopsh}\n"
    edited(line["slopsh"], line["slopsh"] + extra, "is not a lock of the image stage6")  # order
    edited(line["slopsh"], extra + line["slopsh"],
           f"package slopnet: locked 1.0.0 {slopsh}, found nothing")
    edited(line["mke2fs"], "tool mke2fs 0.1 -\n", "tool mke2fs: locked 0.1 -, found ")
    edited(line["mke2fs.conf"], f"tool mke2fs.conf - {slopsh}\n",
           f"tool mke2fs.conf: locked - {slopsh}")
    config = "config/slop/sloplog.conf"
    edited(line[config], "", f"file {config}: locked nothing, found - ")
    edited(line["test"], line["test"] * 2, "is not a lock of the image stage6")
    edited(line["test"], "", "must name one repository")
    edited(line["test"], f"repository test - {slopsh}\n", "repository test was not added")

    # Changes in the repository.
    archive = locks.repository.path / "packages" / f"{slopsh}.slpkg"
    content = archive.read_bytes()
    archive.write_bytes(content[:-1] + bytes([content[-1] ^ 1]))
    refused("stage6", "slopsh@1.0.0 from repository test is refused")
    archive.unlink()
    refused("stage6", "slopsh@1.0.0")
    archive.write_bytes(content)

    # Changes of the other inputs.
    for name in ("disk", "installer", "live"):
        locks.write(name)
    for name, more in (("disk", []), ("installer", ["xorriso"]),
                       ("live", ["xorriso", "psmouse.ko", "load-order"])):
        words = {text.split()[1] for text in (scratch / f"{name}.lock").read_text().splitlines()}
        check({"vmlinuz", "BOOTX64.EFI", "mcopy", "slopnet", *more} <= words,
              f"the lock of {name} has only {words}")
    kernel = (files / "vmlinuz").read_bytes()
    other = scratch / "other"
    shutil.copytree(files / "modules", other / "modules")
    (other / "loader").write_bytes(b"another loader")
    (other / "vmlinuz").write_bytes(kernel.replace(b"6.1.0", b"6.1.1"))
    (other / "same-version").write_bytes(kernel + b"\0")
    refused("disk", "kernel vmlinuz: locked 6.1.0-test ", kernel=other / "same-version")
    refused("installer", "kernel vmlinuz: locked 6.1.0-test ", kernel=other / "vmlinuz")
    refused("installer", "loader BOOTX64.EFI: locked - ", loader=other / "loader")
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
    (tools / "xorriso").write_text("#!/bin/sh\necho 'xorriso 1.2.4'\n")
    refused("live", "tool xorriso: locked 1.2.3 -, found 1.2.4 -")

    # Changes in the checkout: the configuration and the scripts come from there. This is
    # a copy of what the program uses, with no commit that it could be compared with.
    checkout = scratch / "checkout"
    for name in ("config", "packages", "scripts"):
        shutil.copytree(ROOT / name, checkout / name)
    locks.program, locks.out = checkout / "scripts/locked_image.py", checkout / "build/out"
    locks.out.mkdir(parents=True)
    locks.build("stage6")
    check(digest(locks.out / image.name) == normal, "a copy of the checkout gives another image")
    (tools / "xorriso").write_text("#!/bin/sh\necho 'xorriso 1.2.3'\n")
    for names, path in ((("live",), "gfx/bin/load-gpu-modules"), (("live",), "live/motd"),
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
    for old, new in (('"bin/stage6-crash-writer"', '"libexec/stage6-crash-writer"'),
                     ('"bin/slopnet"', '"libexec/slopnet"'), ("0.1.0", "0.1.9")):
        check(old in content, f"packages/base.toml has no {old}")
        file.write_text(content.replace(old, new))
        if "crash" in old:
            refused("stage6", "places packages/base.toml: locked - ")
        else:
            locks.build("stage6")
            check(digest(locks.out / image.name) == normal, f"{new} changed the Stage 6 image")
    # A program with two places: which one is used would depend on their order.
    one, two = '"bin/stage6-crash-writer"', '"libexec/stage6-crash-writer"'
    for both in (f"{one}, {two}", f"{two}, {one}"):
        file.write_text(content.replace(one, both))
        refused("stage6", "packages/base.toml has more than one place for stage6-crash-writer")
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
    # Also one that is made during the build.
    file = checkout / config
    (tools / "mke2fs").write_text(f"#!/bin/sh\n[ \"$1\" = -V ] || echo >>'{file}'\n"
                                  f"exec '{shutil.which('mke2fs')}' \"$@\"\n")
    (tools / "mke2fs").chmod(0o755)
    refused("stage6", f"file {config}: locked - ")
    (tools / "mke2fs").unlink()

    # The newest packages are valid and give a lock, but another one than packages/base.toml says
    # has passwd. The media get as far with the stand-ins.
    locks.repository.publish(*move_passwd(scratch / "moved", BIN, base_packages.write))
    for name in ("stage6", "disk", "installer", "live"):
        locks.write(name)
        refused(name, "libexec/passwd is from the package sloplog, but packages/base.toml has it "
                      "in slopuser")

    # A package that brings one the image does not have.
    changed = scratch / "changed/slopnet"
    base_packages.write(changed, "slopnet", BIN, "2.0.0")
    manifest = changed / "package.toml"
    text = manifest.read_text()
    check("runtime = []" in text, "the template names dependencies")
    manifest.write_text(text.replace("runtime = []", 'runtime = ["stage6-tests"]'))
    locks.repository.publish(changed)
    error = locks.write("disk", fails=True)
    check("stage6-tests: installed as a dependency" in error, error)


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
            stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT) as qemu:
        try:
            while b"new username: " not in console:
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
    repository = publish(*(name for name, package in base_packages.PACKAGES.items()
                           if not package.get("test-only")))
    for name in ("MAKEFLAGS", "MFLAGS", "MAKELEVEL"):
        os.environ.pop(name, None)
    make = [os.environ["MAKE"], f"BUILD={BUILD}", f"KERNEL={os.environ['KERNEL']}",
            f"LOCKS={scratch}", f"LOCKED_OUT={out}", f"SPAM_REPO={repository.path}"]
    run([*make, "image-locks", "SPAM_REPO_NAME=test",
         f"SPAM_ROOT_SHA256={repository.fingerprint}"], scratch)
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
    for command in (["locked-images"], ["image-locks", "SPAM_REPO_NAME=test",
                                        f"SPAM_ROOT_SHA256={repository.fingerprint}"]):
        error = run([*make, *command], scratch, fails=True)
        check("xorriso does not say its version" in error, error)
        check(state() == before, f"a failed {command[0]} left files of a new set")
    os.environ["PATH"] = path
    for file in ("slopinux.img", "slopinux.iso", "slopinux-live.iso"):
        check(digest(out / file) == digest(BUILD / file),
              f"{file} built from its lock is not the normal one")
        check_report(file, BUILD / file)
    check_rows("slopinux.iso.disk", BUILD / "slopinux.img")
    for directory in (out, BUILD):  # with the same inputs both are one disk
        rows, _ = image_contents.read(directory / "slopinux.iso.report")
        check(rows["initrd/disk.img"]["CONTENT"] == digest(directory / "slopinux.img"),
              f"the installer in {directory} has another disk")
    wrong = image_contents.differences(BUILD / "slopinux.iso", BUILD / "slopinux.iso.report")
    check(not wrong, "\n".join(["the report of the ordinary installer is wrong:", *wrong]))
    boot(out / "slopinux.img")
    two_disks(repository, make)


def two_disks(repository, make):
    """The locks of the disk and the installer are both valid, but have two versions of one
    package. The report of the disk that people install must be there, and be right."""
    changed = scratch / "changed/slopfetch"
    base_packages.write(changed, "slopfetch", BIN, "2.0.0")
    shutil.copy(BIN / "slopnet", changed / "payload/bin/slopfetch")
    repository.publish(changed)
    old = (scratch / "disk.lock").read_text()
    run([*make, "image-locks", "SPAM_REPO_NAME=test",
         f"SPAM_ROOT_SHA256={repository.fingerprint}"], scratch)
    check("\npackage slopfetch 1.0.0 " in old and "\npackage slopfetch 2.0.0 "
          in (scratch / "installer.lock").read_text(), "the locks do not differ in slopfetch")
    (scratch / "disk.lock").write_text(old)
    run([*make, "locked-images"], scratch)

    iso, report = out / "slopinux.iso", out / "slopinux.iso.disk.report"
    check(digest(out / "slopinux.img") == digest(BUILD / "slopinux.img"), "another disk")
    check(report.is_file(), f"no {report.name}: nothing describes the disk in the installer")
    check_report("slopinux.img", BUILD / "slopinux.img")
    wrong = image_contents.differences(iso, f"{iso}.report")
    check(not wrong, "\n".join(["the reports of the installer are wrong:", *wrong]))
    rows = {name: image_contents.read(out / f"{name}.report")[0]
            for name in ("slopinux.img", "slopinux.iso.disk")}
    path = "root/bin/slopfetch"
    for name, version, program in (("slopinux.img", "1.0.0", "slopfetch"),
                                   ("slopinux.iso.disk", "2.0.0", "slopnet")):
        row = rows[name].pop(path)
        check((row["PACKAGE"], row["VERSION"], row["CONTENT"])
              == ("slopfetch", version, digest(BIN / program)), f"{path} in {name}: {row}")
    check(rows["slopinux.img"] == rows["slopinux.iso.disk"],
          "the two disks differ in more than slopfetch")

    # The command of docs/DECENTRALIZATION.md, with the right files and with wrong ones.
    command = [sys.executable, "-B", ROOT / "scripts/tests/image_contents.py", iso]
    run(command, scratch)
    good = report.read_text()
    other = (out / "slopinux.img.report").read_text()
    for text, message in ((None, f"{report.name} is missing"),
                          (other, f"{report.name}: the image's SHA-256"),
                          (good.replace(f"\n{path}\tfile\t0755", f"\n{path}\tfile\t0700"),
                           f"{report.name}: {path}: report ('file', '0700'")):
        check(text != good, "the report was not changed")
        report.unlink() if text is None else report.write_text(text)
        error = run(command, scratch, fails=True)
        check(message in error, f"the error does not say {message!r}:\n{error}")
        report.write_text(good)


if scratch.exists():
    shutil.rmtree(scratch)
os.umask(0o022)
out.mkdir(parents=True)
media() if FIRMWARE else host()
for leftover in out.iterdir():
    leftover.unlink()
print(f"locked-image-test: PASS ({checks} checks)")
