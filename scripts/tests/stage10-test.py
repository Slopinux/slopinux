"""Boot firmware only: reject unsafe installs, install, provision, reboot."""
import filecmp
import os
from pathlib import Path
import select
import subprocess
import sys
import tempfile
import time

BUILD = Path(sys.argv[1]).resolve()
BUILD.relative_to(Path(__file__).resolve().parents[2] / "build")
ACCEL = subprocess.check_output(["scripts/qemu-accel.sh"], text=True).split()[0]
TIMEOUT = float(os.getenv("TIMEOUT") or 180)
SIZE = 321 * 1024 * 1024


def boot(disk, label, dialogue, cd=False):
    args = ["qemu-system-x86_64", "-accel", ACCEL, "-m", "1536", "-bios", sys.argv[2],
            "-display", "none", "-serial", "stdio", "-monitor", "none", "-nic", "none",
            "-no-reboot", "-drive", f"file={disk},format=raw,if=virtio"]
    if cd:
        args += ["-cdrom", str(BUILD / "slopinux.iso"), "-boot", "order=d,strict=on"]
    start = time.monotonic()
    pending = b""
    with subprocess.Popen(args, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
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
                    pending = (pending + chunk)[-65536:]
                pending = pending.split(prompt, 1)[1]
                if reply is not None:
                    proc.stdin.write(reply + b"\n")
                    proc.stdin.flush()
            proc.communicate(timeout=max(0, TIMEOUT - (time.monotonic() - start)))
            if proc.returncode:
                raise RuntimeError(proc.returncode)
        except BaseException:
            proc.kill()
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
    boot(disk, "install", [(confirm, b"INSTALL vda"), (b"Installation verified", None)], True)
    if not filecmp.cmp(disk, BUILD / "slopinux.img", shallow=False):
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


with tempfile.TemporaryDirectory(dir=BUILD) as directory:
    test(Path(directory) / "target.img")
print("Stage 10 installation PASS")
