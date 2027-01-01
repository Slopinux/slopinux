"""The installer (D-284): locked_image.py builds its medium from a signed repository made
here, and firmware boots it with virtual disks. It must refuse what it cannot use without a change to
the disk. An installed disk must boot, set up its accounts, be upgraded and rolled back.

medium-test.py OVMF. Environment: BUILD, KERNEL, and PROGRAMS, a directory with `spam`, `slopdisk` and
`slopinstall` from their own repositories; every other program is that of BUILD.
"""
import contextlib
import datetime
import functools
import hashlib
import http.server
import json
import os
from pathlib import Path
import re
import runpy
import select
import shutil
import subprocess
import sys
import socket
import tarfile
import tempfile
import threading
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
VGA = runpy.run_path(str(Path(__file__).with_name("vga-console-test.py")))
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
    return tree_installer.trees(scratch / "trees", BUILD / "bin", version)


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
        repository = Repository(work, BUILD / "bin/spam", "core")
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
                        ("slopbox", "slopctl", "slopdisk", "slopinstall", "slopnet", "slopsh")}},
          f"the programs of the medium: {owners}")
    disk, _ = image_contents.read(out / stage10.INSTALLED_REPORT)
    links = {path: row["CONTENT"] for path, row in disk.items() if row["TYPE"] == "link"
             and row["CONTENT"].startswith("/")}
    check(links.pop("root/init") == f"/{stage10.FIRST_BOOT_LINK}", "/init of the template")
    check(links == {f"root/{'libexec' if name == 'slopsetup' else 'bin'}/{name}":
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

    def __init__(self, label, disk, *more, iso=None, date=None, monitor=False, nic="none", drive="if=virtio", first=()):
        self.args = ["qemu-system-x86_64", "-accel", ACCEL, "-m", "1024", "-bios", OVMF,
                     "-display", "none", "-serial", "stdio", "-monitor", "none", "-nic", nic,
                     "-no-reboot", *first, "-drive", f"file={disk},format=raw,{drive},id=target", *more]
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

    def here(self, question):
        """The person is at this console, and not at the other one."""
        self.until(question)
        self.send("")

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


class Screen:
    """A computer without a serial port. Its screen shows whether it waits, but nobody can read it here."""

    def __init__(self, label, disk, *more):
        control = os.path.relpath(scratch / f"{label}.sock")
        self.label, self.picture, self.end = label, scratch / f"{label}.ppm", time.monotonic() + TIMEOUT
        self.process = subprocess.Popen([
            "qemu-system-x86_64", "-accel", ACCEL, "-m", "1024", "-bios", OVMF, "-display", "none",
            "-serial", "none", "-monitor", "none", "-nic", "none", "-no-reboot",
            "-qmp", f"unix:{control},server=on,wait=off",
            "-drive", f"file={disk},format=raw,if=virtio", *more])
        self.qmp = VGA["QMP"](control, self.end, self.process)

    def look(self):
        """How many pixels are not black, and whether there are colours."""
        if self.process.poll() is not None or time.monotonic() >= self.end:
            sys.exit(f"medium-test: FAIL: {self.label}: no question")
        time.sleep(0.5)
        self.qmp.screendump(self.picture)
        kind, size, _, pixels = self.picture.read_bytes().split(b"\n", 3)
        width, height = map(int, size.split())
        if kind != b"P6" or len(pixels) != width * height * 3:
            sys.exit(f"medium-test: FAIL: {self.label}: not a picture")
        red, green, blue = pixels[::3], pixels[1::3], pixels[2::3]
        return width * height - green.count(0), not red == green == blue

    def start(self):
        """Wait for the menu of SlopBoot, the only thing with colours, and then for its end."""
        while not self.look()[1]:
            pass
        while self.look()[1]:
            pass

    def answer(self, text):
        """Type when there is some text and nothing but the cursor has changed for some seconds."""
        seen = [0]
        while len(seen) < 6 or min(seen) < 200 or max(seen) - min(seen) > 40:
            seen = [*seen[-5:], self.look()[0]]
        self.qmp.send_key(f"{text}\n")

    def leave(self):
        """Press Enter until the computer switches off: before the last question it counts for nothing."""
        while self.process.poll() is None and time.monotonic() < self.end:
            with contextlib.suppress(OSError):  # it may switch off meanwhile
                self.qmp.send_key("\n")
            time.sleep(3)
        self.off()

    def off(self):
        try:
            check(self.process.wait(max(1, self.end - time.monotonic())) == 0, f"{self.label}: QEMU failed")
        finally:
            self.process.kill()
            self.qmp.close()


def without_serial_port(iso, disk):
    """Install and set up with the keyboard and the screen alone (D-290)."""
    password = "Local-test-1234"  # which the helper can type
    screen = Screen("screen-install", disk, "-cdrom", iso, "-boot", "order=d,strict=on")
    screen.start()
    screen.answer("")
    screen.answer("5")
    screen.answer("INSTALL vda")
    screen.leave()
    screen = Screen("screen-first", disk)
    screen.start()
    for answer in ("", "tester", password, password, password, password, "root", password,
                   "ps > /root/processes", "slopctl poweroff"):
        screen.answer(answer)
    screen.off()
    # With a serial port the login is there too, in the same system.
    with Console("screen-second", disk) as console:
        console.login("root", password)
        rows = [line.split() for line in console.command("cat /root/processes").splitlines()[1:]]
        # Without a port the login on it waits. If it were started again and again, there would be thousands.
        check(rows and max(int(row[0]) for row in rows) < 1000,
              f"the processes without a serial port: {rows}")
        console.switch_off()


def blank(name, size):
    disk = scratch / name
    with disk.open("xb") as file:
        file.truncate(size * MIB)
    return disk


SWITCH_OFF = "Press Enter to switch the computer off: "


def refused(iso, label, disk, message, answer=None, after=0, question="Type INSTALL vda to confirm: ", menu="5", **options):
    """The installer ends without a change to the disk. It gets the answer some seconds after its question."""
    before = digest(disk)
    with Console(label, disk, iso=iso, **options) as console:
        console.here("Press Enter to install Slopinux from this console: ")
        if answer is not None:
            if menu is not None:
                console.until("Select [1-6]: ")
                console.send(menu)
            console.until(question)
            time.sleep(after)
            # Ctrl-C has to work at once, also when no line end comes after it.
            console.send(answer, end="" if answer == "\x03" else "\n")
        output = console.until(SWITCH_OFF)
        time.sleep(2)  # it waits, so that a person can read the message
        check(console.process.poll() is None, f"{label}: it did not wait for Enter")
        console.send("")
        output += console.rest()
    check(message in output, f"{label}: no {message!r} in {output}")
    check("Installation aborted. The disk was not changed." in output, f"{label}: {output}")
    check("is installed" not in output, f"{label}: it says that Slopinux is installed")
    check(digest(disk) == before, f"{label}: the disk was changed")


def loader(disk):
    """The name of the loader on the boot partition of a disk."""
    names = run(["mdir", "-b", "-i", f"{disk}@@1M", "::/EFI/BOOT"], scratch).split()
    check(len(names) == 1, f"loaders: {names}")
    return names[0].rpartition("/")[2]


def other_disk(iso):
    """Two disks: the person names one, and the installation is interrupted once (Slopinux/slopinstall#5, #8)."""
    used, disk = blank("other-used.img", 64), blank("other.img", 512)
    with used.open("r+b") as file:
        file.write(b"x")
    before = digest(used)
    first = "-drive", f"file={used},format=raw,if=virtio"
    for label, ends in (("cut", False), ("whole", True)):
        disk.unlink()
        blank(disk.name, 512)
        with Console(f"other-{label}", disk, iso=iso, drive="if=ide", first=first) as console:
            console.here("Press Enter to install Slopinux from this console: ")
            found = console.until("Select [1-6]: ")
            check("vda 64 MiB" in found and "sda 512 MiB QEMU HARDDISK" in found, f"the list of the disks: {found}")
            console.send("5")
            console.until("Type INSTALL and the name of the disk to confirm: ")
            console.send("INSTALL sda")
            console.until("Installing the packages.")
            if ends:
                console.until(SWITCH_OFF)
                console.send("")
                console.rest()
            else:
                console.process.kill()
        check(loader(disk) == ("BOOTX64.EFI" if ends else "BOOTX64.NEW"), f"other-{label}: the loader")
    check(digest(used) == before, "the other disk was changed")
    identifier = disk.open("rb").read(444)[440:]
    check(identifier != stage10.DISK_ID.to_bytes(4, "little"), "the disk has the identifier of the template")
    with Console("other-first", disk, first=first) as console:
        console.until("Press Enter to set up Slopinux on this console: ")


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
    """Install, boot twice, upgrade, boot, roll back, boot, and boot twice with a network."""
    old, new = packages
    with Console("install", disk, iso=iso, monitor=True) as console:
        console.here("Press Enter to install Slopinux from this console: ")
        console.send("\n")  # Enter once too often is no answer to the next question
        console.until("Select [1-6]: ")
        console.send("5")
        console.until("Type INSTALL vda to confirm: ")
        console.send("INSTALL vda")
        output = console.until("Installing the packages.\n")
        console.send("\n")  # and none to the last one
        output += console.until("Verifying the disk.\n")
        before = console.disk_reads()
        output += console.until(SWITCH_OFF)
        time.sleep(2)
        check("Power" not in console.text(), "Enter during the installation switched the computer off")
        console.send("")
        console.until("Power down")
        volume = console.disk_reads() - before
        console.ask("quit")
        check(console.process.wait(20) == 0, f"QEMU failed; log: {console.log}")
    # What it verifies has to come from the disk and not from memory.
    programs = sum((BUILD / "bin" / Path(place).name).stat().st_size for package in needed()
                   for place in base_packages.EVERY[package]["programs"])
    check(volume >= programs, f"it read only {volume} bytes back, but the programs have {programs}")
    for text in ("check: PASS", "slopbase 1.0.0 explicit",
                 "Slopinux is installed and verified. Remove the medium and boot the disk."):
        check(text in output, f"install: no {text!r} in {output}")
    check("aborted" not in output, output)
    with Console("first", disk) as console:
        console.here("Press Enter to set up Slopinux on this console: ")
        console.until("new username: ")
        console.send("tester")
        for _ in ("tester", "root"):
            for question in ("New password: ", "Retype new password: "):
                console.until(question)
                console.send(PASSWORD)
        console.login("root", PASSWORD)
        settings(console)
        versions(console, "1.0.0")
        passwd(console, old)
        size = int(console.command("df /").splitlines()[-1].split()[1])
        check(size > (disk.stat().st_size // MIB - 129) * 1024, f"the file system did not grow: {size}")
        console.switch_off()
    with Console("second", disk, "-drive", f"file={repository},format=raw,if=virtio,readonly=on",
                 ) as console:
        console.login("tester", PASSWORD)
        console.send("ln /etc/hosts hosts; echo end=$?")  # a link to a file of somebody else
        check("Operation not permitted" in console.until("slopsh$ "), "an ordinary user made a link to a file of root")
        console.command("slopnet ping -c 1 127.0.0.1")
        console.send("passwd")  # which needs the set-user-ID bit
        console.until("password: ")
        console.send(PASSWORD)
        for question in ("New password: ", "Retype new password: "):
            console.until(question)
            console.send(CHANGED)
        check("password updated for tester" in console.until("slopsh$ "), "tester's new password")
        console.send("exit")
        console.login("root", PASSWORD)
        check(not any(r.get("status") != "disabled" for r in json.loads(console.command("spam repo list --json"))),
              "the repository of the medium is still there")
        # The system trusts the repository of this test and not the official core, so it does not even try to add that.
        check("core-repository\texited" in console.command("slopctl list"), "it wants to add the official core")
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
    with Console("rolled-back", disk, "-drive", f"file={repository},format=raw,if=virtio,readonly=on") as console:
        console.login("root", PASSWORD)
        versions(console, "1.0.0")
        passwd(console, old)
        # From here on, the repository of this test on the network is what the official core is for others.
        console.command("spam repo remove core")
        console.command("mount -t ext4 -o ro /dev/vdb /mnt")
        console.command("cp /mnt/core-repository /etc/slop/core-repository")
        # As after a power cut before the installer has removed the repository of the medium.
        console.command("mkdir -p /media/core")
        console.command("mount -o bind /mnt/core /media/core")
        console.command(". /mnt/medium")
        console.switch_off()
    network = "user,model=virtio-net-pci"
    with Console("online", disk, nic=network) as console:
        console.login("root", PASSWORD)
        console.command("until [ -e /var/lib/slop/core-added ]; do sleep 1; done")
        check(console.command("spam repo list").startswith("core http://10.0.2.2:"), "core is not configured")
        check("nameserver " in console.command("cat /etc/resolv.conf"), "DHCP gave no name server")
        console.command("spam upgrade")
        versions(console, "2.0.0")
        console.command("spam repo remove core")
        # Regression (slopinux#648): add-core must ignore lookalike repo names (`mycore`, `mirror .../core`)
        # beside disabled `core`, leave core-added absent on failed `repo add`, create it on successful retry,
        # and skip `repo add` when an active `core` row is present.
        console.command("mkdir -p /tmp/ac")
        console.command("printf '#!/bin/slopsh\\n# slopsh-version: 1\\nexit 0\\n' >/tmp/ac/sleep")
        console.command("chmod 755 /tmp/ac/sleep")
        console.command("printf '#!/bin/slopsh\\n# slopsh-version: 1\\ncase \"$*\" in\\n' >/tmp/ac/spam")
        console.command("printf '\"repo list --json\") echo \"[]\"; exit 0 ;;\\n' >>/tmp/ac/spam")
        console.command("printf '\"repo list\") cat /tmp/ac/list; exit 0 ;;\\n' >>/tmp/ac/spam")
        console.command("printf '\"repo add \"*) echo \"$*\" >>/tmp/ac/calls; ' >>/tmp/ac/spam")
        console.command("printf '[ -e /tmp/ac/once ] && exit 0; echo 1 >/tmp/ac/once; ' >>/tmp/ac/spam")
        console.command("printf '[ -e /var/lib/slop/core-added ] || echo absent >/tmp/ac/fail; exit 1 ;;\\n' >>/tmp/ac/spam")
        console.command("printf 'esac\\nexit 1\\n' >>/tmp/ac/spam")
        console.command("chmod 755 /tmp/ac/spam")
        console.command("printf 'mycore https://example.org/repo ok\\n' >/tmp/ac/list")
        console.command("printf 'mirror https://example.org/core ok\\n' >>/tmp/ac/list")
        console.command("printf 'core https://spam.piwo.ovh/core disabled - Core\\n' >>/tmp/ac/list")
        console.command("rm -f /var/lib/slop/core-added /tmp/ac/calls /tmp/ac/once /tmp/ac/fail")
        console.command("PATH=/tmp/ac:$PATH /bin/slopsh /etc/slop/add-core")
        check(console.command("wc -l </tmp/ac/calls").strip() == "2",
              "add-core skipped repo add on lookalike rows or did not retry")
        check(console.command("cat /tmp/ac/fail").strip() == "absent",
              "add-core wrote core-added before repo add succeeded")
        check(console.command("test -f /var/lib/slop/core-added && echo yes").strip() == "yes",
              "add-core did not write core-added after successful retry")
        console.command("printf 'mycore https://example.org/repo ok\\n' >/tmp/ac/list")
        console.command("printf 'core http://10.0.2.2:1 ok\\n' >>/tmp/ac/list")
        console.command("rm -f /var/lib/slop/core-added /tmp/ac/calls")
        console.command("PATH=/tmp/ac:$PATH /bin/slopsh /etc/slop/add-core")
        check(console.command("test ! -e /tmp/ac/calls && echo empty").strip() == "empty",
              "add-core called repo add despite active core row")
        check(console.command("test -f /var/lib/slop/core-added && echo yes").strip() == "yes",
              "add-core did not write core-added when active core row was present")
        console.command("rm -rf /tmp/ac")
        console.switch_off()
    with Console("removed", disk, nic=network) as console:
        console.login("root", PASSWORD)
        console.command("until [ -s /etc/resolv.conf ]; do sleep 1; done")
        check("core-repository\texited" in console.command("slopctl list")
              and not any(r.get("status") != "disabled" for r in json.loads(console.command("spam repo list --json"))),
              "core came back after somebody had removed it")
        change(console, CONFIGURATIONS[0])
    for number, (label, _, addresses, state) in enumerate(CONFIGURATIONS):
        with Console(f"network-{label}", disk, nic=network) as console:
            console.login("root", PASSWORD)
            for _ in range(20):
                time.sleep(1)
                service = next(line.split("\t")[1] for line in console.command("slopctl list").splitlines()
                               if line.startswith("network\t"))
                found = [line.split()[2] for line in console.command("slopnet addr").splitlines()
                         if line.startswith("eth0 inet ")]
                if (service, found) == (state, addresses):
                    break
            client = "slopnet" in console.command("ps")
            check((service, found, client) == (state, addresses, state == "running"),
                  f"network-{label}: the service is {service}, the addresses are {found}, a DHCP client: {client}")
            if state == "failed":  # it is not tried again, and it works at once with a correct file
                check("Nothing was configured." in console.command("sloplog -u network"), "no reason in the journal")
                console.command("echo 'method = dhcp' > /etc/slop/slopnet/eth0.conf")
                console.command("slopctl start network")
                has_address(console, "eth0")
                console.command("slopctl stop network")
                check("eth0 inet " not in console.command("slopnet addr"), "the stopped client left its address")
            if number + 1 < len(CONFIGURATIONS):
                change(console, CONFIGURATIONS[number + 1])
            else:
                console.switch_off()
    # The kernel calls this card usb0, because its address is one that software has set.
    with Console("network-usb", disk, "-device", "qemu-xhci", "-netdev", "user,id=usb",
                 "-device", "usb-net,netdev=usb") as console:
        console.login("root", PASSWORD)
        has_address(console, "usb0")
        console.switch_off()


def graphical_login(disk, repository):
    """`slopgfx login` from its package, with the link and the program that an installed system has (D-239)."""
    place = "/bin/login-verify"
    with Console("graphical", disk, "-drive", f"file={repository},format=raw,if=virtio,readonly=on",
                 monitor=True) as console:
        console.login("root", PASSWORD)
        console.command("mount -t ext4 -o ro /dev/vdb /mnt")
        console.command(". /mnt/add")
        console.command("spam install slopgfx")
        check(console.command(f"readlink {place}").strip() == f"{stage10.PROFILE}{place}", f"{place} is another link")
        console.command("slopuser add painter")
        console.send("slopuser passwd painter")
        for question in ("New password: ", "Retype new password: "):
            console.until(question)
            console.send("paint-the-wall-7")
        console.until("slopsh$ ")
        console.command(f"mv {place} /bin/other")
        console.send("slopgfx login; echo end=$?")
        output = console.until("slopsh$ ")
        check(f"login failed: the program {place} is missing" in output and "end=1\n" in output, f"no program: {output}")
        console.command(f"mv /bin/other {place}")
        qmp = VGA["QMP"](os.path.relpath(console.monitor), console.end, console.process)
        try:
            for password, answer in (("wrong", "slopgfx: Login incorrect\n"),
                                     ("paint-the-wall-7", "slopgfx: desktop ready renderer=")):
                console.send("slopgfx login")
                console.until("slopgfx: login renderer=")
                time.sleep(1)
                qmp.send_key(f"painter\n{password}\n")
                console.until(answer)
            qmp.command("send-key", {"keys": [{"type": "qcode", "data": "f2"}]})
            console.until("slopsh$ ")
            console.send("slopctl poweroff")
            console.until("Power down")
            qmp.command("quit")
        finally:
            qmp.close()
        check(console.process.wait(20) == 0, f"QEMU failed; log: {console.log}")


def has_address(console, interface):
    """slopnet dhcp has got the address that QEMU gives."""
    for _ in range(30):
        found = console.command("slopnet addr")
        if f"{interface} inet 10.0.2.15/24 " in found:
            return
        time.sleep(1)
    check(False, f"{interface} has no address: {found}")


# Files for the interface, the addresses that the plan of slopnet has for them, and what the service does then. The
# service once read the files itself, and its rules were not those of slopnet.
CONFIGURATIONS = (
    ("refused", "method = dhcp\\naddress = 10.0.2.19/24", [], "failed"),
    ("static", "method = dhcp\\nmethod = static\\naddress = 10.0.2.19/24", ["10.0.2.19/24"], "exited"),
    ("spaces", "method =    dhcp", ["10.0.2.15/24"], "running"))


def settings(console):
    """What the boot entry and the template give to every installed system (D-292)."""
    for name, value in (("fs/protected_hardlinks", "1"), ("fs/protected_symlinks", "1"), ("kernel/kptr_restrict", "1"),
                        ("net/ipv4/ping_group_range", "0\t2147483647")):
        found = console.command(f"cat /proc/sys/{name}").strip()
        check(found == value, f"{name} is {found}")
    found = console.command("slopnet lookup localhost")
    check(found.splitlines() == ["localhost inet 127.0.0.1", "localhost inet6 ::1"], f"localhost: {found}")
    check("(0666)" in console.command("stat /dev/pts/ptmx"), "there are no pseudo terminals")


def other_names(disk):
    """The same disk at another controller, and after another disk: the kernel finds it (D-292)."""
    for label, options in (("ide", {"drive": "if=ide"}),
                           ("second", {"first": ("-drive", f"file={blank('first.img', 64)},format=raw,if=virtio")})):
        with Console(f"disk-{label}", disk, **options) as console:
            console.login("root", PASSWORD)
            check("vda2" not in console.command("ls /sys/class/block").split(), f"{label}: the disk has its old name")
            console.switch_off()


def change(console, configuration):
    console.command(f"printf '{configuration[1]}\\n' > /etc/slop/slopnet/eth0.conf")
    console.switch_off()


@contextlib.contextmanager
def web(directory):
    """The directory on a port of this computer's loopback, which is 10.0.2.2 in QEMU's user network."""
    class Handler(http.server.SimpleHTTPRequestHandler):
        def log_message(self, *_):
            pass
    with http.server.ThreadingHTTPServer(("127.0.0.1", 0), functools.partial(
            Handler, directory=directory)) as server:
        threading.Thread(target=server.serve_forever, daemon=True).start()
        try:
            yield server.server_port
        finally:
            server.shutdown()


def online_medium(iso, repository, good):
    """Installer medium with DHCP: custom-medium isolation (D-291) and online channel + extra package install (D-295)."""
    network = "user,model=virtio-net-pci"
    # 1. Custom/development medium whose core.sha256 differs from /etc/spam/channels.toml:
    #    background DHCP comes up, but official online channels stay disabled.
    custom_disk = blank("online-custom.img", 256)
    before = digest(custom_disk)
    with Console("online-custom", custom_disk, iso=iso, nic=network) as console:
        console.here("Press Enter to install Slopinux from this console: ")
        console.until("Select [1-6]: ")
        for _ in range(4):
            console.send("4")
            net_out = console.until("Select [1-6]: ")
            if "Network: online" in net_out:
                break
        check("Network: online" in net_out, f"installer DHCP did not come online: {net_out}")
        console.send("2")
        repo_out = console.until("Select [1-6]: ")
        check("differs from /etc/spam/channels.toml" in repo_out,
              f"custom medium did not disable official channels: {repo_out}")
        console.send("6")
        console.until(SWITCH_OFF)
        console.send("")
        console.rest()
    check(digest(custom_disk) == before, "online-custom aborted but changed disk")

    # 2. Matching-catalog medium over HTTP: enable `core` + `extra` and install `slopgfx` during installation.
    extra_work = scratch / "online-extra"
    extra_work.mkdir()
    extra_repo = Repository(extra_work, BUILD / "bin/spam", "extra")
    extra_repo.publish(*tree_installer.trees(extra_work / "trees", BUILD / "bin", "2.0.0", ["slopgfx"]))
    http_root = scratch / "online-http"
    shutil.copytree(repository.path, http_root / "core")
    shutil.copytree(extra_repo.path, http_root / "extra")

    checkout = scratch / "online-checkout"
    for name in ("config", "packages", "scripts"):
        shutil.copytree(ROOT / name, checkout / name)
    shutil.copy(ROOT / "LICENSE", checkout)
    (checkout / "build/out").mkdir(parents=True)

    with web(http_root) as port:
        (checkout / "config/slop/installed/channels.toml").write_text(
            'order = ["core", "extra"]\n\n'
            "[core]\n"
            f'url = "http://10.0.2.2:{port}/core"\n'
            f'root_sha256 = "{repository.fingerprint}"\n'
            'description = "Test core"\n\n'
            "[extra]\n"
            f'url = "http://10.0.2.2:{port}/extra"\n'
            f'root_sha256 = "{extra_repo.fingerprint}"\n'
            'description = "Test extra"\n'
        )
        lock = checkout / "build/installer.lock"
        base_args = [
            sys.executable, "-B", checkout / "scripts/locked_image.py",
        ]
        common = [
            "installer", lock, repository.path,
            "--spam", repository.program,
            "--kernel", os.environ["KERNEL"],
            "--loader", BUILD / "slopboot/BOOTX64.EFI",
            "--metadata", good,
        ]
        run([*base_args, "write", *common, "--name", "core", "--root-sha256", repository.fingerprint], scratch)
        run([*base_args, "build", *common, "--out", checkout / "build/out"], scratch)
        online_iso = checkout / "build/out/slopinux.iso"
        online_disk = blank("online-install.img", 512)
        with Console("online-install", online_disk, iso=online_iso, nic=network) as console:
            console.here("Press Enter to install Slopinux from this console: ")
            console.until("Select [1-6]: ")
            for _ in range(4):
                console.send("4")
                net_out = console.until("Select [1-6]: ")
                if "Network: online" in net_out:
                    break
            check("Network: online" in net_out, f"online-install DHCP did not come online: {net_out}")
            console.send("2")
            console.until("Toggle number or name (Enter to go back): ")
            console.send("extra")
            console.until("Toggle number or name (Enter to go back): ")
            console.send("")
            console.until("Select [1-6]: ")
            console.send("3")
            console.until("Packages: ")
            console.send("slopgfx")
            console.until("Select [1-6]: ")
            console.send("5")
            summary = console.until("Type INSTALL vda to confirm: ")
            for expected in ("Repositories: core extra", "Packages:     slopbase slopgfx", "Network:      online"):
                check(expected in summary, f"online-install summary missing {expected!r}:\n{summary}")
            console.send("INSTALL vda")
            output = console.until(SWITCH_OFF)
            console.send("")
            console.rest()
        for expected in (
            "Enabling online repository core.",
            "Enabling repository extra.",
            "Installing package slopgfx.",
            "check: PASS",
            "slopgfx 2.0.0 explicit",
            "Slopinux is installed and verified.",
        ):
            check(expected in output, f"online-install output missing {expected!r}:\n{output}")
        check(loader(online_disk) == "BOOTX64.EFI", "online-install did not finish with BOOTX64.EFI")


def main():
    repository = Repository(scratch, BUILD / "bin/spam", "core")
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
    refused(iso, "used", used, "vda is not empty", "INSTALL vda")
    refused(iso, "small", blank("small.img", 128), "vda is too small", "INSTALL vda")
    empty = blank("empty.img", 256)
    refused(iso, "wrong-answer", empty, "Not confirmed.", "install vda")
    refused(iso, "blank-answer", empty, "Not confirmed.", " INSTALL vda")
    refused(iso, "ctrl-c", empty, "", "\x03")
    # The question can be there before the installer reads the answer. This Ctrl-C comes while it waits: an
    # installer that uses `read` would go on waiting for the end of the line. Nothing on the medium shows
    # that it waits, so the test gives it time.
    refused(iso, "ctrl-c-waiting", empty, "", "\x03", after=2)
    # While it still drops what was typed before the question. One Enter has to switch the computer off then.
    refused(iso, "ctrl-c-early", empty, "", "\x03", after=0.4,
            question="all of one empty disk will be used.\n", menu=None)
    refused(iso, "menu-abort", empty, "Not confirmed.", "6", question="Select [1-6]: ", menu=None)
    later = datetime.datetime.now(datetime.UTC) + datetime.timedelta(days=40)
    refused(iso, "expired", empty, "The packages on this medium cannot be used. Is the date right?",
            date=later.strftime("%Y-%m-%dT%H:%M:%S"))

    without_serial_port(iso, blank("screen.img", 512))
    other_disk(iso)
    online_medium(iso, repository, good)

    old = archive_of(repository, "slopuser", "1.0.0")
    repository.publish(*trees("2.0.0"), *tree_installer.trees(scratch / "trees", BUILD / "bin", "2.0.0", ["slopgfx"]))
    copy = scratch / "second"
    shutil.copytree(repository.path, copy / "core")
    (copy / "add").write_text(f"spam repo add core /mnt/core --root-sha256 {repository.fingerprint}\n")
    (copy / "medium").write_text(f"spam repo add core /media/core --root-sha256 {repository.fingerprint}\n")
    second = scratch / "second.img"
    with web(repository.path) as port:
        (copy / "core-repository").write_text(
            f"set -- core http://10.0.2.2:{port} --root-sha256 {repository.fingerprint}\n")
        run(["mke2fs", "-q", "-t", "ext4", "-d", copy, second, "64M"], scratch)
        life(iso, blank("disk.img", 512), second, (old, archive_of(repository, "slopuser", "2.0.0")))
        graphical_login(scratch / "disk.img", second)
    other_names(scratch / "disk.img")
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
    LOGS.mkdir(exist_ok=True)
    os.umask(0o022)
    try:
        main()
    finally:
        shutil.rmtree(scratch)
