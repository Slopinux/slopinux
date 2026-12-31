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

import iso_owner


def check_mounts(table):
    roots = []
    for line in table.splitlines():
        fields = line.split()
        if len(fields) != 6 or fields[-2:] != [b"0", b"0"]:
            raise RuntimeError(f"invalid /proc/mounts record: {line!r}")
        source, target, fs = fields[:3]
        if source.startswith(b"/dev/"):
            raise RuntimeError(f"Live mounted a device: {line!r}")
        if target == b"/":
            roots.append(fs)
    if len(roots) != 1 or roots[0] not in (b"rootfs", b"tmpfs", b"ramfs"):
        raise RuntimeError(f"expected a single RAM-backed root, got {roots!r}")


def digest(path):
    sha = hashlib.sha256()
    with path.open("rb") as stream:
        while chunk := stream.read(1024**2):
            sha.update(chunk)
    return sha.digest()


def check_unchanged(original):
    for path, before in original.items():
        if before != digest(path):
            raise RuntimeError(f"{path.name} changed during Live boot")


def make_sentinel(path):
    with path.open("xb") as disk:
        disk.truncate(16 * 1024**2)
    subprocess.run(["mke2fs", "-q", "-t", "ext4", "-L", "sentinel", path], check=True)


def desktop(qmp, deadline, mode):
    screenshot = logs / f"live-{mode}-desktop.ppm"
    while time.monotonic() < deadline:
        qmp.screendump(screenshot)
        pixels = screenshot.read_bytes().split(b"\n", 3)[-1]
        if pixels.count(bytes((16, 24, 39))) > 50000:
            break
        time.sleep(0.25)
    else:
        raise TimeoutError("no graphical terminal")
    # Verify a command actually runs in the unprivileged graphical PTY.
    qmp.send_key("id -u > /tmp/desktop-uid\n")
    time.sleep(0.5)
    qmp.press(["ctrl", "alt", "backspace"] if mode == "graphical" else ["f2"])


def boot(work, mode):
    start = time.monotonic()
    deadline = start + timeout
    disk = work / "sentinel.img"
    original = {disk: digest(disk)}
    args = ["qemu-system-x86_64", "-accel", accel, "-m", "1024", "-bios", sys.argv[2],
            "-display", "none", "-serial", "stdio", "-monitor", "none", "-nic", "none",
            "-no-reboot", "-qmp", "unix:control,server=on,wait=off",
            "-drive", f"file={disk},format=raw,if=virtio"]
    if mode in ("cd", "graphical"):
        args += ["-cdrom", str(iso), "-boot", "order=d,strict=on"]
    else:
        stick = work / "usb.img"
        shutil.copyfile(iso, stick)
        with stick.open("r+b") as f:
            f.truncate(1024**3)
        original[stick] = digest(stick)
        args += ["-machine", "pc,i8042=off", "-device", "qemu-xhci", "-device", "usb-kbd",
                 "-drive", f"file={stick},format=raw,if=none,id=stick",
                 "-device", "usb-storage,drive=stick,bootindex=1"]
        if mode == "usb-graphical":
            args += ["-device", "usb-mouse"]
    with subprocess.Popen(args, cwd=work, stdin=subprocess.DEVNULL,
                          stdout=subprocess.PIPE, stderr=subprocess.STDOUT) as proc:
        console = vga["Console"](proc, deadline)
        qmp = None
        try:
            qmp = vga["QMP"](work / "control", deadline, proc)
            if not console.wait_for(b"SlopBoot  /  Slopinux Live", timeout):
                raise TimeoutError("missing SlopBoot Live menu")
            if not console.wait_for(b"Starting automatically", 10):
                raise TimeoutError("missing SlopBoot countdown")
            text_deadline = time.monotonic() + 4
            qmp.screendump(logs / f"live-{mode}-slopboot.ppm")
            graphical = mode in ("graphical", "usb-graphical", "fallback")
            if graphical:
                qmp.send_key("g")
                if not console.wait_for(b"Graphical desktop", 10):
                    raise TimeoutError("graphical boot was not selected")
            elif mode == "text":
                qmp.send_key("t")
            elif mode == "usb":
                qmp.send_key("v")
                if not console.wait_for(b"Loading Linux (verbose)", 10):
                    raise TimeoutError("verbose boot was not selected")
            if mode == "text":
                if (not console.wait_for(b"Loading Linux...", text_deadline - time.monotonic())
                        or time.monotonic() >= text_deadline):
                    raise TimeoutError("T did not start loading within four seconds")
            elif mode != "usb" and not console.wait_for(b"Loading Linux...", 20):
                raise TimeoutError("boot did not start")
            if graphical and mode != "fallback":
                desktop(qmp, min(deadline, time.monotonic()+30), mode)
            # No serial shell: issue commands using only the local keyboard.
            while time.monotonic() < deadline and proc.poll() is None:
                qmp.send_key("\ncat /etc/motd > /dev/ttyS0\n")
                if console.wait_for(b"Slopinux Live", 2):
                    break
            else:
                raise TimeoutError("no response from tty1")
            qmp.screendump(logs / f"live-{mode}.ppm")
            if mode == "fallback":
                # The renderer's diagnostic must be inside the one-shot marker directory.
                qmp.send_key("cat /run/live-desktop-started/error > /dev/ttyS0\n")
                if not console.wait_for(b"slopgfx: no compatible mouse or tablet found", 5):
                    raise RuntimeError("missing desktop attempt or wrong fallback reason")
                # Exercise the printed retry command with a genuinely late USB mouse.
                qmp.send_key("slopgfx desktop --live terminal\n")
                time.sleep(1)
                qmp.command("device_add", {"driver": "usb-mouse", "id": "late-mouse"})
                desktop(qmp, min(deadline, time.monotonic()+30), mode)
                time.sleep(0.5)  # Allow VT restoration before typing the first command.
            if graphical:
                qmp.send_key("cat /tmp/desktop-uid > /dev/ttyS0\n")
                if not console.wait_for(b"65534", 5):
                    raise RuntimeError("no command output from graphical terminal")
            if mode == "cd":  # the desktop later, by hand (D-292). This computer has a mouse.
                qmp.send_key("slopgfx desktop --live terminal\n")
                desktop(qmp, min(deadline, time.monotonic()+30), mode)
                time.sleep(0.5)
                qmp.send_key("cat /tmp/desktop-uid > /dev/ttyS0\n")
                if not console.wait_for(b"65534", 5):
                    raise RuntimeError("the desktop has no terminal when it is started from text mode")
            qmp.send_key("cat /proc/sys/fs/protected_hardlinks > /dev/ttyS0\n")
            if not console.wait_for(b"\n1", 5):
                raise RuntimeError("the kernel's protection of links is off")
            qmp.send_key("cat /proc/cmdline > /dev/ttyS0\n")
            selected = b"graphical" if graphical else b"text"
            if not console.wait_for(b"console=tty0 quiet panic=1 slop.live=" + selected, 10):
                raise RuntimeError("wrong kernel command line")
            qmp.send_key("echo livebegin > /dev/ttyS0\n")
            if not console.wait_for(b"livebegin", 10) or not console.wait_for(b"\n", 2):
                raise RuntimeError("missing start of mount list")
            start_mounts = console.seen
            qmp.send_key("cat /proc/mounts > /dev/ttyS0\n")
            qmp.send_key("echo liveend > /dev/ttyS0\n")
            if not console.wait_for(b"\nliveend", 10):
                raise RuntimeError("no mount list")
            check_mounts(console.output[start_mounts:console.seen - len(b"liveend")])
            if (b"loglevel=7" in console.output) != (mode == "usb"):
                raise RuntimeError("wrong verbosity")
            qmp.send_key("slopctl poweroff\n")
            console.read(deadline - time.monotonic())
            if proc.wait(timeout=max(1, deadline - time.monotonic())):
                raise RuntimeError("QEMU failed")
        except BaseException:
            if qmp and proc.poll() is None:
                qmp.screendump(logs / f"live-{mode}-failure.ppm")
            print(console.output[-1200:], file=sys.stderr)
            raise
        finally:
            proc.kill()
            (logs / f"live-{mode}.log").write_bytes(console.output)
            if qmp:
                qmp.close()
    check_unchanged(original)
    print(f"qemu-timing: accel={accel} duration={time.monotonic()-start:.2f}s "
          f"deadline={timeout:g}s Live {mode} PASS", flush=True)


if __name__ == "__main__":
    vga = runpy.run_path(str(Path(__file__).with_name("vga-console-test.py")))
    build = Path(sys.argv[1]).resolve()
    build.relative_to(Path(__file__).resolve().parents[2] / "build")
    logs = build / "logs"
    logs.mkdir(exist_ok=True)
    iso = build / "slopinux-live.iso"
    iso_owner.check(iso)
    accel = subprocess.check_output(["scripts/qemu-accel.sh"], text=True).split()[0]
    # Four times the slowest boot under TCG, 55 s, rounded up (D-081).
    timeout = float(os.getenv("TIMEOUT") or 240)
    with tempfile.TemporaryDirectory(dir=build) as tmp:
        directory = Path(tmp)
        make_sentinel(directory / "sentinel.img")
        for medium in ("graphical", "text", "cd", "usb", "usb-graphical", "fallback"):
            boot(directory, medium)
