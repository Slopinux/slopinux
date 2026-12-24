#!/usr/bin/env python3
"""An installed slopuser package leaves `passwd` working (D-243).

Boots a copy of the Stage 6 image with a second disk that holds SPAM and a repository made
here with keys made here. Root installs slopuser into the system profile, updates it and
goes back (tests/stage6/packages.sl). After each step alice logs in and changes her
password: `passwd` must be /bin/passwd with the set-user-ID bit, and the next login needs
the new password. At last root installs a package with passwd in bin/, as the rule forbids:
then the same checks must fail, because that passwd is found first and may do nothing.

Environment: BUILD, KERNEL, IMAGE, TIMEOUT and optionally QEMU_ACCEL.
"""
import importlib.util
import os
from pathlib import Path
import re
import shutil
import sys

from package_repository import Repository, run

spec = importlib.util.spec_from_file_location("stage6_system_test",
                                              Path(__file__).with_name("stage6-system-test.py"))
system = importlib.util.module_from_spec(spec)
spec.loader.exec_module(system)
check = system.check

sys.path.insert(0, str(system.ROOT / "scripts"))
import base_packages
import release

BIN = system.BUILD / "bin"
WORK = system.BUILD / "test/stage6-packages-boot"
PROFILE = "/var/lib/spam/profiles/default/current/tree/bin"


def second_disk():
    """SPAM, the repository with slopuser 1.0.0 and 2.0.0 and passwd-in-bin, and the script."""
    repository = Repository(WORK, BIN / "spam", "test")
    trees = [WORK / "trees" / name for name in ("1.0.0", "2.0.0", "passwd-in-bin")]
    for tree in trees[:2]:
        base_packages.write(tree, "slopuser", BIN, tree.name)
    wrong = base_packages.manifest("passwd-in-bin", "1.0.0", "A package that breaks D-243")
    release.write_tree(trees[2], wrong, {"libexec/passwd": (BIN / "passwd").read_bytes()}, {})
    (trees[2] / "payload/libexec").rename(trees[2] / "payload/bin")
    repository.publish(*trees)

    disk = WORK / "disk"
    shutil.copytree(repository.path, disk / "repository")
    shutil.copy(BIN / "spam", disk / "spam")
    shutil.copy(system.ROOT / "tests/stage6/packages.sl", disk / "packages.sl")
    (disk / "root-sha256").write_text(repository.fingerprint)
    image = WORK / "disk.img"
    run(["fakeroot", "sh", "-c", 'chown -R 0:0 "$1" && mke2fs -q -t ext4 -d "$1" "$2" 32M',
         "sh", disk, image], WORK)
    return image


def passwd_works(section, version):
    """Whether alice found the system's passwd, but login in the profile, and passwd changed
    the hash of her password."""
    return (f"slopuser@{version}\n" in section
            and "Mode: (4755)" in section and "Uid: 0 Gid: 0" in section
            and f"Password: /bin/passwd\n{PROFILE}/login\n" in section
            and "passwd: password updated for alice" in section
            and len(set(hashes(section))) == 2)


def hashes(section):
    """The hashes of alice's password before and after her session."""
    return re.findall(r"^alice:([^:]+):", section, re.M)


def main():
    if not Path(system.KERNEL).is_file() or not system.IMAGE.is_file():
        sys.exit(f"{system.NAME}: no kernel {system.KERNEL!r} or no image {system.IMAGE}")
    system.ACCEL_LINE = system.choose_accelerator()
    if system.ACCEL_LINE is None:
        sys.exit(f"{system.NAME}: no accelerator")
    os.umask(0o022)
    shutil.rmtree(WORK, ignore_errors=True)
    WORK.mkdir(parents=True)
    for name in ("logs", "reports"):
        (system.BUILD / name).mkdir(exist_ok=True)
    disk = second_disk()
    image = shutil.copy(system.IMAGE, WORK / "root.img")

    log_path = system.BUILD / "logs" / f"stage6-packages-boot-{system.STAMP}.log"
    process, log, console = system.start_qemu(
        image, log_path, "-drive", f"file={disk},format=raw,if=virtio")
    check("the image reaches the login prompt", console.wait_for(system.LOGIN_PROMPT, 90))
    check("root logs in", system.login(console, b"root", b"rootpw"))
    console.type(b"mkdir /mnt && mount -t ext4 /dev/vdb /mnt && slopsh /mnt/packages.sl\n")
    check("the script runs to its end", console.wait_for(b"== end\r\n", system.TIMEOUT))
    system.stop_qemu(process, log, console, label="the boot")

    text = console.output.decode(errors="replace").replace("\r", "")
    sections = dict(re.findall(r"^== (.*)\n((?:(?!== ).*\n)*)", text, re.M))
    for name, version in (("installed", "1.0.0"), ("updated", "2.0.0"),
                          ("rolled back", "1.0.0")):
        check(f"slopuser {version} {name}: passwd is the system's and works",
              passwd_works(sections.get(name, ""), version))
    wrong = sections.get("in bin", "")
    check("a package with passwd in bin/ breaks it, and the check above notices",
          not passwd_works(wrong, "1.0.0") and f"Password: {PROFILE}/passwd\n" in wrong
          and "passwd: must be setuid root" in wrong and len(set(hashes(wrong))) == 1)

    line = system.timing_line(system.ACCEL_LINE.split()[0], *system.timings[0])
    result = "PASS" if system.failures == 0 else "FAIL"
    report = system.BUILD / "reports" / f"stage6-packages-boot-{system.STAMP}.txt"
    report.write_text(f"test: {system.LABEL}\nkernel: {system.KERNEL}\n"
                      f"accelerator: {system.ACCEL_LINE}\n{line}\nchecks: {system.checks}\n"
                      f"failures: {system.failures}\nresult: {result}\nlog: {log_path}\n")
    print(line)
    print(f"{system.NAME}: {result} ({system.checks} checks, {system.failures} failed); "
          f"report: {report}")
    if system.failures:
        return 1
    shutil.rmtree(WORK)
    return 0


if __name__ == "__main__":
    sys.exit(main())
