"""Boot the same Slopinux Live bytes from optical and USB media under OVMF."""
import hashlib
import os
from pathlib import Path
import runpy
import shutil
import subprocess
import sys
import tempfile
import time

vga = runpy.run_path(str(Path(__file__).with_name("vga-console-test.py")))
build = Path(sys.argv[1]).resolve()
build.relative_to(Path(__file__).resolve().parents[2] / "build")
iso = build / "slopinux-live.iso"
accel = subprocess.check_output(["scripts/qemu-accel.sh"], text=True).split()[0]
timeout = float(os.getenv("TIMEOUT") or 180)


def boot(work, mode):
    start = time.monotonic()
    deadline = start + timeout
    disk = work / "sentinel.img"
    original = hashlib.sha256(disk.read_bytes()).digest()
    args = ["qemu-system-x86_64", "-accel", accel, "-m", "1024", "-bios", sys.argv[2],
            "-display", "none", "-serial", "stdio", "-monitor", "none", "-nic", "none",
            "-no-reboot", "-qmp", "unix:control,server=on,wait=off",
            "-drive", f"file={disk},format=raw,if=virtio"]
    if mode == "cd":
        args += ["-cdrom", str(iso), "-boot", "order=d,strict=on"]
    else:
        stick = work / "usb.img"
        shutil.copyfile(iso, stick)
        with stick.open("r+b") as f:
            f.truncate(1024**3)
        args += ["-machine", "pc,i8042=off", "-device", "qemu-xhci", "-device", "usb-kbd",
                 "-drive", f"file={stick},format=raw,if=none,id=stick",
                 "-device", "usb-storage,drive=stick,bootindex=1"]
    with subprocess.Popen(args, cwd=work, stdin=subprocess.DEVNULL,
                          stdout=subprocess.PIPE, stderr=subprocess.STDOUT) as proc:
        console = vga["Console"](proc, deadline)
        qmp = None
        try:
            qmp = vga["QMP"](work / "control", deadline, proc)
            # Sending keys during POST enters firmware setup. Wait until OVMF
            # hands off, then allow the bootloader's hotkey window to close.
            if not console.wait_for(b"BdsDxe: starting Boot", timeout):
                raise TimeoutError("OVMF did not start the bootloader")
            console.read(4)
            # No serial shell: issue commands using only the local keyboard.
            while time.monotonic() < deadline and proc.poll() is None:
                qmp.send_key("\ncat /etc/motd > /dev/ttyS0\n")
                if console.wait_for(b"Slopinux Live", 2):
                    break
            else:
                raise TimeoutError("no response from tty1")
            qmp.screendump(build / f"live-{mode}.ppm")
            qmp.send_key("cat /proc/mounts > /dev/ttyS0\n")
            qmp.send_key("echo done > /dev/ttyS0\n")
            if not console.wait_for(b"done", 10):
                raise RuntimeError("no mount list")
            if b" / " not in console.output or b"/dev/vda" in console.output:
                raise RuntimeError("unexpected mounts")
            qmp.send_key("slopctl poweroff\n")
            if proc.wait(timeout=max(0, deadline - time.monotonic())):
                raise RuntimeError("QEMU failed")
        except BaseException:
            if qmp and proc.poll() is None:
                qmp.screendump(build / f"live-{mode}-failure.ppm")
            print(console.output[-1200:], file=sys.stderr)
            raise
        finally:
            proc.kill()
            if qmp:
                qmp.close()
    if original != hashlib.sha256(disk.read_bytes()).digest():
        raise RuntimeError("attached disk changed")
    print(f"qemu-timing: accel={accel} duration={time.monotonic()-start:.2f}s "
          f"deadline={timeout:g}s Live {mode} PASS", flush=True)


with tempfile.TemporaryDirectory(dir=build) as tmp:
    directory = Path(tmp)
    (directory / "sentinel.img").write_bytes(b"keep" + bytes(8 * 1024**2 - 4))
    for medium in ("cd", "usb"):
        boot(directory, medium)
