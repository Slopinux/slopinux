"""The disk image slopinux.img through firmware: set up the accounts, reboot. The installer is tested by
medium-test.py (D-284)."""
import os
from pathlib import Path
import select
import shutil
import subprocess
import sys
import tempfile
import time

BUILD = Path(sys.argv[1]).resolve()
BUILD.relative_to(Path(__file__).resolve().parents[2] / "build")
LOGS = BUILD / "logs"
ACCEL = subprocess.check_output(["scripts/qemu-accel.sh"], text=True).split()[0]
TIMEOUT = float(os.getenv("TIMEOUT") or 180)


CTRL_D = b"\x04"


def boot(disk, label, dialogue):
    args = ["qemu-system-x86_64", "-accel", ACCEL, "-m", "1536", "-bios", sys.argv[2],
            "-display", "none", "-serial", "stdio", "-monitor", "none", "-nic", "none",
            "-no-reboot", "-drive", f"file={disk},format=raw,if=virtio"]
    start = time.monotonic()
    pending = b""
    log = LOGS / f"stage10-{label.replace(' ', '-')}.log"
    with log.open("wb") as console, \
         subprocess.Popen(args, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT) as proc:
        try:
            for prompt, reply in [(b"SlopBoot  /  Slopinux", None),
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
                if reply is not None:
                    proc.stdin.write(reply if reply == CTRL_D else reply + b"\n")
                    proc.stdin.flush()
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
    shutil.copyfile(BUILD / "slopinux.img", disk)
    login = b"login (ttyS0): "
    here = (b"Press Enter to set up Slopinux on this console: ", b"")
    shell = b"slopsh$ "
    user, root = b"Local-test-123!", b"Admin-test-456!"
    boot(disk, "password mismatch", [
        here, (b"new username: ", b"john doe"), (b"Choose another name.", None),
        (b"new username: ", b"tester"),
        (b"New password: ", user), (b"Retype new password: ", b"mismatch"),
        (b"Press Enter to try again: ", CTRL_D), (b"Setup failed", None)])
    boot(disk, "resume setup", [
        here, (b"Set password for tester", None),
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
    with tempfile.TemporaryDirectory(dir=BUILD) as directory:
        test(Path(directory) / "target.img")
    print("Stage 10 disk PASS")
