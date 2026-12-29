"""The installer (D-284): locked_image.py builds its medium from a signed repository made
here, and firmware boots it with virtual disks. It must refuse what it cannot use without a change to
the disk. An installed disk must boot, set up its accounts, be upgraded and rolled back.

medium-test.py OVMF. Environment: BUILD, KERNEL, and PROGRAMS, a directory with `spam`, `slopdisk` and
`slopinstall` from their own repositories; every other program is that of BUILD.
"""
import contextlib
import datetime
import hashlib
import json
import os
from pathlib import Path
import re
import select
import shutil
import subprocess
import sys
import socket
import tarfile
import tempfile
import time

sys.path.insert(1, str(Path(__file__).resolve().parents[1]))
import base_packages
import image_contents
import iso_owner
import stage10
import tree_installer
from package_repository import ROOT, Repository, run

BUILD = Path(os.environ["BUILD"]).resolve()
LOGS = BUILD / "logs"
ACCEL = subprocess.check_output(["scripts/qemu-accel.sh"], text=True).split()[0]
TIMEOUT = float(os.getenv("TIMEOUT") or 180)
MIB = 1024 * 1024
PASSWORD, CHANGED = "Local-test-123!", "Another-test-456!"
STORE = "/var/lib/spam/store/"
ESCAPES = re.compile(rb"\x1b\[[0-9;?=]*[A-Za-z]")
scratch = Path(tempfile.mkdtemp(dir=BUILD, prefix="medium-test-"))
checks = 0


def check(good, message):
    global checks
    checks += 1
    if not good:
        sys.exit(f"medium-test: FAIL: {message}")


def digest(path):
    with open(path, "rb") as file:
        return hashlib.file_digest(file, "sha256").hexdigest()


# ---------------------------------------------------------------------------
# The repository, its metadata for a medium, and the medium.

def trees(version):
    """The packages of the installer and of the disk, with the programs that the images take."""
    programs = scratch / "bin"
    if not programs.exists():
        tree_installer.binaries(programs, BUILD, PROGRAMS)
    return tree_installer.trees(scratch / "trees", programs, version)


def needed():
    return tree_installer.DISK


def metadata(repository, name):
    return tree_installer.metadata(repository, scratch / name)


def locked(command, repository, file, *more, fails=False):
    arguments = ["--metadata", file] if file else []
    if command == "build":
        arguments += ["--out", scratch / "out"]
    return tree_installer.locked(command, scratch / "installer.lock", repository, *arguments, *more,
                                 fails=fails)


def refusals(repository, good):
    """Metadata that is missing, has another file, or that no medium could install from."""
    def refused(file, message, command="write", more=()):
        error = locked(command, repository, file, *more, fails=True)
        check(message in error and "Traceback" not in error, f"{message!r} not in {error}")
        check(not (scratch / "out").exists() or not any((scratch / "out").iterdir()),
              "a refused medium was written")

    refused(None, "this image needs --metadata")
    refused(BUILD / "bin/slopbox", "bin/slopbox: ")
    refused(good, "the installer installs from core, not from other", more=("--name", "other"))
    lock = (scratch / "installer.lock").read_bytes()
    for number, (member, message) in enumerate((
            ("../outside.json", "not a file of a medium's metadata"),
            ("packages/1.slpkg", "not a file of a medium's metadata"),
            ("repository.json", "File exists"))):
        bad = scratch / f"bad-{number}.tar"
        shutil.copyfile(good, bad)
        with tarfile.open(bad, "a", format=tarfile.USTAR_FORMAT) as archive:
            archive.add(ROOT / "packages/base.toml", member)
        refused(bad, message)
    # Not the metadata of the lock, although every signature is right.
    other = scratch / "other.tar"
    with tarfile.open(good) as old, tarfile.open(other, "x", format=tarfile.USTAR_FORMAT) as new:
        for member in reversed(old.getmembers()):
            new.addfile(member, old.extractfile(member))
    refused(other, "metadata medium.tar: locked", "build")
    check((scratch / "installer.lock").read_bytes() == lock, "a refused write changed the lock")


def unusable(out):
    """Signed packages from which an installation would fail when the disk is written already. No
    medium is made from them, and the one that is there stays."""
    lock = scratch / "installer.lock"
    before = {path: path.read_bytes() for path in (lock, *out.iterdir())}

    def broken(package):
        package.write_bytes(b"not an ELF program\n")

    def incomplete(manifest):
        text = manifest.read_text()
        check(text.count('"slopnet"') == 1, "slopbase does not name slopnet once")
        manifest.write_text(re.sub(r'\s*"slopnet",?', "", text))

    for number, (path, change, *messages) in enumerate((
            ("slopsetup-1.0.0/payload/libexec/slopsetup", broken,
             "libexec/slopsetup does not pass the ELF audit", "E_ELF"),
            ("slopsetup-1.0.0/payload/libexec/slopsetup", lambda package: package.chmod(0o644),
             "no image was built: a program with the mode 0644 instead of 0755: ",
             "libexec/slopsetup"),
            ("slopbase-1.0.0/package.toml", incomplete, "slopnet@1.0.0 would be missing"))):
        work = scratch / f"unusable-{number}"
        work.mkdir()
        made = [shutil.copytree(tree, work / "trees" / tree.name) for tree in trees("1.0.0")]
        change(work / "trees" / path)
        repository = Repository(work, PROGRAMS / "spam", "core")
        repository.publish(*made)
        error = locked("write", repository, metadata(repository, f"unusable-{number}.tar"), fails=True)
        check(all(message in error for message in messages) and "Traceback" not in error,
              f"{messages} not in {error}")
        check(before == {path: path.read_bytes() for path in (lock, *out.iterdir())},
              f"{path}: the lock or the medium changed")


def contents(out):
    """The reports are right, and the medium has only the packages of the disk."""
    iso, report = out / "slopinux.iso", out / "slopinux.iso.report"
    iso_owner.check(iso)
    wrong = image_contents.differences(iso, report)
    check(not wrong, "\n".join(["the report of the medium is wrong:", *wrong]))
    rows, _ = image_contents.read(report)
    archives = [path for path in rows if path.endswith(".slpkg")]
    check(len(archives) == len(needed()) + 1, f"archives of the medium: {archives}")
    owners = {path: row["PACKAGE"] for path, row in rows.items() if row["PACKAGE"] != "-"}
    check(owners == {"initrd/init": "slopinit", "initrd/bin/spam": "spam",
                     **{f"initrd/bin/{name}": name for name in
                        ("slopbox", "slopctl", "slopdisk", "slopinstall", "slopsh")}},
          f"the programs of the medium: {owners}")
    disk, _ = image_contents.read(out / stage10.INSTALLED_REPORT)
    links = {path: row["CONTENT"] for path, row in disk.items() if row["TYPE"] == "link"
             and row["CONTENT"].startswith("/")}
    check(links == {f"root/{'init' if name == 'slopsetup' else f'bin/{name}'}":
                    f"{stage10.PROFILE}/{stage10.PLACES[name]}"
                    for name in (stage10.DISK.init, *stage10.DISK.programs.split())},
          f"the links of the template: {links}")
    # The installer compares the disk with this list, so it has every link of the template.
    listed = sorted(f"/{path.removeprefix('root/')} {row['CONTENT']}\n" for path, row in disk.items()
                    if row["TYPE"] == "link")
    check(len(listed) > len(links) and any(line.startswith("/init ") for line in listed)
          and rows["initrd/media/links"]["CONTENT"] == hashlib.sha256("".join(listed).encode()).hexdigest(),
          f"/media/links is not the list of the template's links: {listed}")
    # A link has the package and the audit of its program, which is in no file of the template.
    audited = {path: (row["PACKAGE"], row["VERSION"], row["AUDIT"]) for path, row in disk.items()
               if row["PACKAGE"] != "-" or row["AUDIT"] != "-"}
    owner = {place: package for package in needed()
             for place in base_packages.EVERY[package]["programs"]}
    check(audited == {path: (owner[target.removeprefix(f"{stage10.PROFILE}/")], "1.0.0", "4/7")
                      for path, target in links.items()}, f"the programs of the template: {audited}")


# ---------------------------------------------------------------------------
# The boots.

class Console:
    """A computer with this disk and maybe the medium."""

    def __init__(self, label, disk, *more, iso=None, date=None, monitor=False):
        self.args = ["qemu-system-x86_64", "-accel", ACCEL, "-m", "1024", "-bios", OVMF,
                     "-display", "none", "-serial", "stdio", "-monitor", "none", "-nic", "none",
                     "-no-reboot", "-drive", f"file={disk},format=raw,if=virtio,id=target", *more]
        if iso:
            self.args += ["-cdrom", iso, "-boot", "order=d,strict=on"]
        if date:  # with kvmclock the kernel would take the time of the host
            self.args += ["-rtc", f"base={date}", "-cpu", "qemu64,kvmclock=off"]
        if monitor:  # QEMU then stays after the guest switched off, until it is told to quit
            self.monitor = scratch / f"{label}.sock"
            self.args += ["-no-shutdown", "-qmp",
                          f"unix:{os.path.relpath(self.monitor)},server=on,wait=off"]
        self.title = "Slopinux Installer" if iso else "Slopinux"
        self.log, self.pending = LOGS / f"medium-{label}.log", b""

    def __enter__(self):
        self.end = time.monotonic() + TIMEOUT
        # Python calls __exit__ only when this has returned. If it fails before, the stack ends QEMU
        # and closes the log here.
        with contextlib.ExitStack() as opened:
            self.output = opened.enter_context(self.log.open("wb"))
            self.process = opened.enter_context(subprocess.Popen(
                self.args, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT))
            opened.callback(self.process.kill)
            self.until(f"SlopBoot  /  {self.title}")
            self.until("Loading Linux...")
            self.opened = opened.pop_all()
        return self

    def __exit__(self, *error):
        self.opened.close()

    def read(self):
        """More output, or False at the end."""
        left = self.end - time.monotonic()
        if left <= 0 or not select.select([self.process.stdout], [], [], left)[0]:
            sys.exit(f"medium-test: FAIL: no end after {TIMEOUT:.0f} s; log: {self.log}\n"
                     f"{self.text()[-1200:]}")
        part = os.read(self.process.stdout.fileno(), 4096)
        self.output.write(part)
        self.pending += part
        return bool(part)

    def text(self):
        """The output that nobody has asked for yet, without colours."""
        return ESCAPES.sub(b"", self.pending).decode(errors="replace").replace("\r\n", "\n")

    def until(self, wanted):
        """What comes before this text."""
        while wanted not in (text := self.text()):
            if not self.read():
                sys.exit(f"medium-test: FAIL: the end before {wanted!r}; log: {self.log}\n"
                         f"{text[-1200:]}")
        before, after = text.split(wanted, 1)
        self.pending = after.encode()
        return before

    def send(self, line, end="\n"):
        self.process.stdin.write((line + end).encode())
        self.process.stdin.flush()

    def ask(self, command):
        """The answer of QEMU's monitor, on a connection for this command alone."""
        with socket.socket(socket.AF_UNIX) as connection, connection.makefile("rwb") as stream:
            connection.settimeout(20)
            connection.connect(os.path.relpath(self.monitor))  # the whole path can be too long
            for name in ("qmp_capabilities", command):
                stream.write(json.dumps({"execute": name}).encode() + b"\n")
                stream.flush()
                while "return" not in (answer := json.loads(stream.readline())):
                    if "error" in answer:  # anything else is an event, and their number varies
                        raise AssertionError(f"{name}: {answer}")
        return answer["return"]

    def disk_reads(self):
        """How many bytes the guest has read from the disk until now."""
        return next(drive["stats"]["rd_bytes"] for drive in self.ask("query-blockstats")
                    if drive["device"] == "target")

    def rest(self):
        """All until the computer switched off."""
        while self.read():
            pass
        check(self.process.wait(20) == 0, f"QEMU failed; log: {self.log}")
        check(b"Power down" in self.pending, f"it did not switch off; log: {self.log}")
        return self.text()

    def login(self, name, password):
        self.until("login (ttyS0): ")
        self.send(name)
        self.until("Password: ")
        self.send(password)
        self.until("slopsh$ ")

    def command(self, line):
        """The output of a command that has to succeed. The shell shows the line again with each
        letter, but its status only once."""
        self.send(f"{line}; echo end=$?")
        output = self.until("slopsh$ ").rsplit("end=$?\n", 1)[-1]
        check(output.endswith("end=0\n"), f"{line}: {output}; log: {self.log}")
        return output.removesuffix("end=0\n")

    def switch_off(self):
        self.send("slopctl poweroff")
        self.rest()


def blank(name, size):
    disk = scratch / name
    with disk.open("xb") as file:
        file.truncate(size * MIB)
    return disk


def refused(iso, label, disk, message, answer=None, after=0, **options):
    """The installer ends without a change to the disk. It gets the answer some seconds after its question."""
    before = digest(disk)
    with Console(label, disk, iso=iso, **options) as console:
        if answer is not None:
            console.until("Type INSTALL vda to confirm: ")
            time.sleep(after)
            # Ctrl-C has to work at once, also when no line end comes after it.
            console.send(answer, end="" if answer == "\x03" else "\n")
        output = console.rest()
    check(message in output, f"{label}: no {message!r} in {output}")
    check("Installation aborted. The disk was not changed." in output, f"{label}: {output}")
    check("is installed" not in output, f"{label}: it says that Slopinux is installed")
    check(digest(disk) == before, f"{label}: the disk was changed")


def versions(console, version):
    output = console.command("spam list")
    found = dict(line.split()[:2] for line in output.splitlines() if line.startswith("s"))
    check(found == dict.fromkeys(["slopbase", *needed()], version), f"not {version}: {output}")
    check("check: PASS" in console.command("spam check"), "spam check")


def passwd(console, package):
    """/bin/passwd has the set-user-ID bit and comes from this package in the store."""
    check("(4755)" in console.command("stat /bin/passwd"), "passwd is not set-user-ID")
    link = console.command(f"readlink {stage10.PROFILE}/libexec/passwd").strip()
    mark = console.command("cat /var/lib/slop/passwd-package").strip()
    check(link == mark == f"{STORE}{package}/root/libexec/passwd", f"passwd: {link}, {mark}")


def life(iso, disk, repository, packages):
    """Install, boot twice, upgrade, boot, roll back, boot."""
    old, new = packages
    with Console("install", disk, iso=iso, monitor=True) as console:
        console.until("Type INSTALL vda to confirm: ")
        console.send("INSTALL vda")
        output = console.until("Verifying the disk.\n")
        before = console.disk_reads()
        output += console.until("Power down")
        volume = console.disk_reads() - before
        console.ask("quit")
        check(console.process.wait(20) == 0, f"QEMU failed; log: {console.log}")
    # What it verifies has to come from the disk and not from memory.
    programs = sum((scratch / "bin" / Path(place).name).stat().st_size for package in needed()
                   for place in base_packages.EVERY[package]["programs"])
    check(volume >= programs, f"it read only {volume} bytes back, but the programs have {programs}")
    for text in ("check: PASS", "slopbase 1.0.0 explicit",
                 "Slopinux is installed and verified. Remove the medium and boot the disk."):
        check(text in output, f"install: no {text!r} in {output}")
    check("aborted" not in output, output)
    with Console("first", disk) as console:
        console.until("new username: ")
        console.send("tester")
        for _ in ("tester", "root"):
            for question in ("New password: ", "Retype new password: "):
                console.until(question)
                console.send(PASSWORD)
        console.login("root", PASSWORD)
        versions(console, "1.0.0")
        passwd(console, old)
        size = int(console.command("df /").splitlines()[-1].split()[1])
        check(size > (disk.stat().st_size // MIB - 129) * 1024, f"the file system did not grow: {size}")
        console.switch_off()
    with Console("second", disk, "-drive", f"file={repository},format=raw,if=virtio,readonly=on",
                 ) as console:
        console.login("tester", PASSWORD)
        console.send("passwd")  # which needs the set-user-ID bit
        console.until("password: ")
        console.send(PASSWORD)
        for question in ("New password: ", "Retype new password: "):
            console.until(question)
            console.send(CHANGED)
        check("password updated for tester" in console.until("slopsh$ "), "tester's new password")
        console.send("exit")
        console.login("root", PASSWORD)
        check(console.command("spam repo list").startswith("no repositories configured"),
              "the repository of the medium is still there")
        console.command("mkdir /mnt")
        console.command("mount -t ext4 -o ro /dev/vdb /mnt")
        # The terminal shows a long line in parts, so the command is in a file.
        console.command(". /mnt/add")
        console.command("spam upgrade")
        versions(console, "2.0.0")
        console.switch_off()
    with Console("upgraded", disk) as console:
        console.login("tester", CHANGED)
        console.send("exit")
        console.login("root", PASSWORD)
        versions(console, "2.0.0")
        passwd(console, new)
        check(STORE in console.command("readlink /proc/1/exe"), "/init is not from a package")
        console.command("spam rollback")
        versions(console, "1.0.0")
        console.switch_off()
    with Console("rolled-back", disk) as console:
        console.login("root", PASSWORD)
        versions(console, "1.0.0")
        passwd(console, old)
        console.switch_off()


def main():
    repository = Repository(scratch, PROGRAMS / "spam", "core")
    repository.publish(*trees("1.0.0"))
    good = metadata(repository, "medium.tar")
    locked("write", repository, good)
    refusals(repository, good)
    locked("build", repository, good)
    out = scratch / "out"
    contents(out)
    unusable(out)
    first = digest(out / "slopinux.iso")
    locked("build", repository, good)
    check(digest(out / "slopinux.iso") == first, "two builds from one lock differ")

    iso = out / "slopinux.iso"
    used = blank("used.img", 256)
    with used.open("r+b") as file:
        file.seek(-1, os.SEEK_END)
        file.write(b"x")
    refused(iso, "used", used, "vda is not empty")
    refused(iso, "small", blank("small.img", 128), "vda is too small")
    empty = blank("empty.img", 256)
    refused(iso, "wrong-answer", empty, "Not confirmed.", "install vda")
    refused(iso, "blank-answer", empty, "Not confirmed.", " INSTALL vda")
    refused(iso, "ctrl-c", empty, "", "\x03")
    # The question can be there before the installer reads the answer. This Ctrl-C comes while it waits: an
    # installer that uses `read` would go on waiting for the end of the line. Nothing on the medium shows
    # that it waits, so the test gives it time.
    refused(iso, "ctrl-c-waiting", empty, "", "\x03", after=2)
    later = datetime.datetime.now(datetime.UTC) + datetime.timedelta(days=40)
    refused(iso, "expired", empty, "The packages on this medium cannot be used. Is the date right?",
            date=later.strftime("%Y-%m-%dT%H:%M:%S"))

    old = archive_of(repository, "slopuser", "1.0.0")
    repository.publish(*trees("2.0.0"))
    copy = scratch / "second"
    shutil.copytree(repository.path, copy / "core")
    (copy / "add").write_text(f"spam repo add core /mnt/core --root-sha256 {repository.fingerprint}\n")
    second = scratch / "second.img"
    run(["mke2fs", "-q", "-t", "ext4", "-d", copy, second, "64M"], scratch)
    life(iso, blank("disk.img", 512), second, (old, archive_of(repository, "slopuser", "2.0.0")))
    print(f"medium-test: PASS ({checks} checks); logs: {LOGS}/medium-*.log")


def archive_of(repository, name, version):
    """The SHA-256 of the archive, which is also its directory in the store."""
    state = scratch / f"state-{version}"
    repository.spam("repo", "add", "core", repository.path, "--root-sha256", repository.fingerprint,
                    "--root", state)
    repository.spam("install", f"{name}@{version}", "--root", state)
    entries = json.loads(repository.spam("lock", "--dry-run", "--json", "--root", state))["packages"]
    return next(entry["archive"] for entry in entries if entry["name"] == name)


if __name__ == "__main__":
    OVMF = sys.argv[1]
    if not os.environ.get("PROGRAMS"):
        sys.exit("medium-test: PROGRAMS must be a directory with spam, slopdisk and slopinstall")
    PROGRAMS = Path(os.environ["PROGRAMS"]).resolve()
    LOGS.mkdir(exist_ok=True)
    os.umask(0o022)
    try:
        main()
    finally:
        shutil.rmtree(scratch)
