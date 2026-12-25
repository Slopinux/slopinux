"""Boot firmware only: reject unsafe installs, install, provision, reboot."""
import json
import os
from pathlib import Path
import select
import socket
import subprocess
import sys
import tempfile
import time

import image_contents
import iso_owner

BUILD = Path(sys.argv[1]).resolve()
BUILD.relative_to(Path(__file__).resolve().parents[2] / "build")
LOGS = BUILD / "logs"
ACCEL = subprocess.check_output(["scripts/qemu-accel.sh"], text=True).split()[0]
TIMEOUT = float(os.getenv("TIMEOUT") or 180)
SIZE = 321 * 1024 * 1024


def qmp(stream, command):
    stream.write(json.dumps({"execute": command}).encode() + b"\n")
    stream.flush()
    while True:
        message = json.loads(stream.readline())
        if "event" not in message:
            if "error" in message:
                raise RuntimeError(message)
            return message["return"]


def reads(stream):
    for drive in qmp(stream, "query-blockstats"):
        if drive.get("device") == "target":
            return drive["stats"]["rd_bytes"]
    raise RuntimeError("missing target disk statistics")


def boot(disk, label, dialogue, cd=False, verify_reads=False):
    args = ["qemu-system-x86_64", "-accel", ACCEL, "-m", "1536", "-bios", sys.argv[2],
            "-display", "none", "-serial", "stdio", "-monitor", "none", "-nic", "none",
            "-no-reboot", "-drive", f"file={disk},format=raw,if=virtio,id=target"]
    if verify_reads:
        monitor = os.path.relpath(disk.parent / "qmp.sock")
        args += ["-no-shutdown", "-qmp", f"unix:{monitor},server=on,wait=off"]
    if cd:
        args += ["-cdrom", str(BUILD / "slopinux.iso"), "-boot", "order=d,strict=on"]
    start = time.monotonic()
    pending = b""
    log = LOGS / f"stage10-{label.replace(' ', '-')}.log"
    with log.open("wb") as console, \
         socket.socket(socket.AF_UNIX) as sock, sock.makefile("rwb") as stream, \
         subprocess.Popen(args, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT) as proc:
        try:
            title = b"Slopinux Installer" if cd else b"Slopinux"
            for prompt, reply in [(b"SlopBoot  /  " + title, None),
                                  (b"Loading Linux...", None), *dialogue]:
                while prompt not in pending:
                    left = TIMEOUT - (time.monotonic() - start)
                    if left <= 0 or not select.select([proc.stdout], [], [], left)[0]:
                        raise TimeoutError(prompt)
                    chunk = os.read(proc.stdout.fileno(), 4096)
                    if not chunk:
                        raise RuntimeError(f"boot ended before {prompt!r}")
                    console.write(chunk)
                    pending = (pending + chunk)[-65536:]
                pending = pending.split(prompt, 1)[1]
                if verify_reads and reply == b"INSTALL vda":
                    sock.settimeout(max(0, TIMEOUT - (time.monotonic() - start)))
                    sock.connect(monitor)
                    if "QMP" not in json.loads(stream.readline()):
                        raise RuntimeError("missing QMP greeting")
                    qmp(stream, "qmp_capabilities")
                    before = reads(stream)
                if reply is not None:
                    proc.stdin.write(reply + b"\n")
                    proc.stdin.flush()
            if verify_reads:
                # -no-shutdown keeps the counters available after guest poweroff.
                while True:
                    sock.settimeout(max(0, TIMEOUT - (time.monotonic() - start)))
                    if json.loads(stream.readline()).get("event") == "SHUTDOWN":
                        break
                volume = reads(stream) - before
                print(f"virtio target read after confirmation: {volume} bytes")
                if volume < SIZE:
                    raise RuntimeError("less than one full virtio read-back")
                qmp(stream, "quit")
            console.write(proc.communicate(
                timeout=max(0, TIMEOUT - (time.monotonic() - start)))[0])
            if proc.returncode:
                raise RuntimeError(proc.returncode)
        except BaseException:
            proc.kill()
            if not proc.stdout.closed:
                # What came after the last prompt, also what a communicate() above has read.
                rest = proc.communicate()[0]
                console.write(rest)
                pending += rest
            print(label, pending[-1200:], file=sys.stderr)
            raise
    print(f"qemu-timing: accel={ACCEL} duration={time.monotonic()-start:.2f}s "
          f"deadline={TIMEOUT:g}s Stage 10 {label}", flush=True)


def test(disk):
    with disk.open("xb") as f:
        f.truncate(SIZE - 512)
    boot(disk, "wrong size", [(b"Need a 321 MiB", None)], True)
    with disk.open("r+b") as f:
        f.seek(SIZE - 1)
        f.write(b"x")
    boot(disk, "nonempty", [(b"Disk not blank", None)], True)
    with disk.open("r+b") as f:
        f.seek(SIZE - 1)
        if f.read() != b"x":
            raise RuntimeError("nonempty disk changed")
        f.seek(SIZE - 1)
        f.write(b"\0")
    confirm = b"Type INSTALL vda to confirm: "
    boot(disk, "cancel", [(confirm, b"no"), (b"Installation aborted", None)], True)
    boot(disk, "install", [(confirm, b"INSTALL vda"), (b"Installation verified", None)],
         cd=True, verify_reads=True)
    # slopinux.img beside the ISO can be another disk, if their locks differ (D-251).
    iso = image_contents.contents(BUILD / "slopinux.iso", "slopinux.iso")
    if image_contents.digest(disk) != iso["initrd/disk.img"][2]:
        raise RuntimeError("installed disk differs from image")
    login = b"login (ttyS0): "
    shell = b"slopsh$ "
    user, root = b"Local-test-123!", b"Admin-test-456!"
    boot(disk, "password mismatch", [
        (b"new username: ", b"tester"),
        (b"New password: ", user), (b"Retype new password: ", b"mismatch"),
        (b"Setup failed", None)])
    boot(disk, "resume setup", [
        (b"Set password for tester", None),
        (b"New password: ", user), (b"Retype new password: ", user),
        (b"New password: ", root), (b"Retype new password: ", root),
        (login, b"root"), (b"Password: ", root),
        (shell, b"echo persistent-marker > /etc/stage10"),
        (shell, b"/bin/slopctl poweroff")])
    boot(disk, "persistence", [
        (login, b"tester"), (b"Password: ", user), (shell, b"whoami"),
        (b"\ntester\r\n", None), (shell, b"cat /etc/stage10"),
        (b"persistent-marker", None), (shell, b"exit"),
        (login, b"root"), (b"Password: ", root), (shell, b"/bin/slopctl poweroff")])


if __name__ == "__main__":
    LOGS.mkdir(exist_ok=True)
    iso_owner.check(BUILD / "slopinux.iso")
    with tempfile.TemporaryDirectory(dir=BUILD) as directory:
        test(Path(directory) / "target.img")
    print("Stage 10 installation PASS")
