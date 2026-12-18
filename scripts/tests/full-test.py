#!/usr/bin/env python3
"""Drive the make run-full image headlessly (D-193).

One boot checks every part the image combines: the root shell's PATH with the
system SPAM profile, the network configured by slopnet (address, route,
resolv.conf), the bochs framebuffer with slopgfx (a red fill seen in a QMP
screendump), the desktop with its two counter windows and Esc, spam in the
system scope, and the CA file's certificate fingerprint read back from the guest.

With ONLINE=1 it also needs the Internet: add-live-repo adds
https://spam.piwo.ovh, `spam install slopfetch` installs from it and `slopfetch`
runs by name. make run-tests does not run the online part.
"""

import base64
import hashlib
import json
import os
import re
import select
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import time
from datetime import datetime, timezone
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BUILD = Path(os.environ.get("BUILD", ROOT / "build"))
if not BUILD.is_absolute():
    BUILD = ROOT / BUILD
KERNEL = os.environ.get("KERNEL", "")
INITRAMFS = Path(os.environ.get("INITRAMFS", BUILD / "full-initramfs.cpio"))
TIMEOUT = float(os.environ.get("TIMEOUT") or "180")
ONLINE = os.environ.get("ONLINE") == "1"
CA_SHA256 = os.environ.get("FULL_CA_SHA256", "")
STAMP = datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%SZ") + f"-{os.getpid()}"
NAME = "full-online" if ONLINE else "full"
REPORT = BUILD / "reports" / f"{NAME}-{STAMP}.txt"
LOG = BUILD / "logs" / f"{NAME}-{STAMP}.log"
# A short private directory avoids the 108-byte AF_UNIX limit and spaces in BUILD.
QMP_DIR = Path(tempfile.mkdtemp(prefix="slop-full-qmp-"))
QMP_SOCKET = QMP_DIR / "qmp.sock"
RED = BUILD / "logs" / f"{NAME}-red-{STAMP}.ppm"
DESKTOP = BUILD / "logs" / f"{NAME}-desktop-{STAMP}.ppm"
LABEL = ("make run-full with the live repository" if ONLINE else "make run-full")
PROMPT = b"slopsh$ "
SPAM_BIN = b"/var/lib/spam/profiles/default/current/tree/bin"

checks = 0
failures = 0
console_output = b""
booted = None
run_seconds = None


def check(name, condition):
    global checks, failures
    checks += 1
    if condition:
        print(f"full-test: PASS: {name}")
    else:
        failures += 1
        print(f"full-test: FAIL: {name}", file=sys.stderr)


class Console:
    def __init__(self, process, deadline):
        self.process = process
        self.deadline = deadline
        self.output = b""
        self.seen = 0

    def read(self, seconds):
        end = min(time.monotonic() + seconds, self.deadline)
        while time.monotonic() < end:
            ready, _, _ = select.select([self.process.stdout], [], [],
                                        max(0.0, end - time.monotonic()))
            if not ready:
                break
            chunk = os.read(self.process.stdout.fileno(), 4096)
            if not chunk:
                return False
            self.output += chunk
        return True

    def wait_for(self, needle, seconds=30.0):
        end = min(time.monotonic() + seconds, self.deadline)
        open_console = True
        while True:
            index = self.output.find(needle, self.seen)
            if index >= 0:
                self.seen = index + len(needle)
                return True
            remaining = end - time.monotonic()
            if not open_console or remaining <= 0:
                return False
            open_console = self.read(min(0.2, remaining))

    def run(self, command, marker, seconds=20.0):
        """Type command; return its output up to the printed marker, or None.
        The marker is printed with printf '%s-%s' so the echoed command line,
        which shows the two halves apart, cannot satisfy the wait."""
        first, second = marker.split("-", 1)
        self.type(f"{command}; printf '%s-%s\\n' {first} {second}\n".encode())
        start = len(self.output)
        if not self.wait_for(marker.encode() + b"\r\n", seconds):
            return None
        return self.output[start:self.seen]

    def type(self, text):
        self.process.stdin.write(text)
        self.process.stdin.flush()


class QMP:
    def __init__(self, path, deadline):
        self.socket = None
        while time.monotonic() < deadline:
            try:
                self.socket = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
                self.socket.connect(str(path))
                break
            except OSError:
                if self.socket is not None:
                    self.socket.close()
                self.socket = None
                time.sleep(0.1)
        if self.socket is None:
            raise OSError(f"QMP socket did not appear: {path}")
        self.socket.settimeout(10)
        self.stream = self.socket.makefile("rwb")
        self._receive()
        self.command("qmp_capabilities")

    def close(self):
        try:
            self.stream.close()
            self.socket.close()
        except OSError:
            pass

    def _receive(self):
        while True:
            line = self.stream.readline()
            if not line:
                raise OSError("QMP connection closed")
            message = json.loads(line)
            if "event" not in message:
                return message

    def command(self, name, arguments=None):
        request = {"execute": name}
        if arguments is not None:
            request["arguments"] = arguments
        self.stream.write((json.dumps(request) + "\n").encode())
        self.stream.flush()
        response = self._receive()
        if "error" in response:
            raise OSError(f"QMP {name}: {response['error']}")
        return response


def ppm_pixel(path, x, y):
    try:
        data = path.read_bytes()
    except OSError:
        return None
    parts = data.split(b"\n", 3)
    if len(parts) != 4 or parts[0] != b"P6":
        return None
    try:
        width, height = (int(value) for value in parts[1].split())
    except ValueError:
        return None
    pixels = parts[3]
    if not (0 <= x < width and 0 <= y < height) or len(pixels) < width * height * 3:
        return None
    index = (y * width + x) * 3
    return tuple(pixels[index:index + 3])


def snapshot(console, qmp, path, expected, seconds=4.0):
    """Screendump until every (x, y, rgb) in expected matches."""
    deadline = min(console.deadline, time.monotonic() + seconds)
    while time.monotonic() < deadline:
        qmp.command("screendump", {"filename": str(path)})
        if all(ppm_pixel(path, x, y) == rgb for x, y, rgb in expected):
            return True
        time.sleep(0.1)
    return False


def certificate_sha256(text):
    match = re.search(rb"-----BEGIN CERTIFICATE-----(.*?)-----END CERTIFICATE-----",
                      text, re.S)
    if match is None:
        return None
    try:
        return hashlib.sha256(base64.b64decode(b"".join(match.group(1).split()),
                                               validate=True)).hexdigest()
    except ValueError:
        return None


def accelerator(output):
    match = re.search(rb"run: accelerator: ([^\r\n]*)", output)
    return match.group(1).decode("ascii", "replace").strip() if match else "unknown"


def booted_image(output):
    match = re.search(rb"run: booting \S+ with (\S+) \(Ctrl-A X", output)
    return match.group(1).decode("utf-8", "replace") if match else None


def offline_checks(console, qmp):
    out = console.run("echo PATH=$PATH", "path-end")
    check("the shell's PATH starts with the system SPAM profile, then /bin",
          out is not None and b"PATH=" + SPAM_BIN + b":/bin\r\n" in out)

    out = console.run("slopnet addr show eth0", "addr-end")
    check("slopnet configured 10.0.2.15/24 on eth0",
          out is not None and b"10.0.2.15/24" in out)
    out = console.run("slopnet route show", "route-end")
    check("slopnet configured the default route via 10.0.2.2",
          out is not None and b"10.0.2.2" in out)
    out = console.run("cat /etc/resolv.conf", "resolv-end")
    check("slopnet wrote QEMU's DNS proxy to /etc/resolv.conf",
          out is not None and b"nameserver 10.0.2.3" in out)

    # "crw" is the ls mode prefix and is absent from the echoed command line.
    out = console.run("ls -l /dev/fb0 /dev/dri/card0", "dev-end")
    check("the framebuffer and DRM devices exist",
          out is not None and out.count(b"crw") >= 2)
    out = console.run("slopgfx info", "info-end")
    match = re.search(rb"slopgfx: (\d+)x(\d+), 32 bpp", out or b"")
    check("slopgfx info reports a 32-bit framebuffer", match is not None)
    width, height = (int(match.group(1)), int(match.group(2))) if match else (0, 0)

    console.type(b"slopgfx clear ff0000 --hold 3\n")
    check("slopgfx clear paints and holds the screen",
          console.wait_for(b"slopgfx: cleared", 10))
    check("a QMP screendump shows the red framebuffer",
          width > 0 and snapshot(console, qmp, RED, [
              (0, 0, (255, 0, 0)), (width // 2, height // 2, (255, 0, 0)),
              (width - 1, height - 1, (255, 0, 0))]))
    check("slopgfx clear returns to the prompt", console.wait_for(PROMPT, 10))

    console.type(b"slopgfx desktop &\n")
    check("slopgfx desktop starts", console.wait_for(b"slopgfx: desktop ready", 10))
    x, y = width // 2, height // 2
    # The same title-bar, window and button pixels gfx-test.py checks.
    check("the desktop shows both counter windows", snapshot(console, qmp, DESKTOP, [
        (x - 306, y - 166, (8, 127, 133)), (x - 46, y - 14, (0x96, 0x52, 0xdf)),
        (x - 270, y - 24, (147, 197, 253)), (x - 10, y + 128, (147, 197, 253))]))
    qmp.command("send-key", {"keys": [{"type": "qcode", "data": "esc"}],
                             "hold-time": 20})
    out = console.run("wait $!; echo desktop-status=$?; slopgfx mode", "desktop-end")
    check("Esc closes the desktop with status 0 and restores text mode",
          out is not None and b"desktop-status=0" in out and
          b"slopgfx: mode text" in out)

    out = console.run("spam list; echo spam-list=$?", "list-end")
    check("spam list runs as root in the system scope",
          out is not None and b"spam-list=0" in out)
    out = console.run("ls -l /etc/ssl/gts-root-r4.pem /bin/add-live-repo", "ca-ls-end")
    check("the CA file is a root-owned 0644 regular file and add-live-repo exists",
          out is not None and re.search(rb"-rw-r--r-- +1 +0 +0 .*gts-root-r4\.pem",
                                        out) is not None and
          re.search(rb"-rwxr-xr-x .*add-live-repo", out) is not None)
    out = console.run("cat /etc/ssl/gts-root-r4.pem", "ca-end")
    digest = certificate_sha256(out or b"")
    check(f"the CA file read from the guest holds the pinned certificate "
          f"(got {digest})", bool(CA_SHA256) and digest == CA_SHA256)


def online_checks(console):
    out = console.run("add-live-repo; echo added=$?", "added-end", 120)
    check("add-live-repo adds https://spam.piwo.ovh and updates",
          out is not None and b"added=0" in out and b"add-live-repo: ready" in out)
    out = console.run("spam install slopfetch; echo installed=$?", "installed-end", 120)
    check("spam install slopfetch installs from the live repository",
          out is not None and b"installed=0" in out)
    out = console.run("slopfetch --version", "version-end")
    check("slopfetch runs by name from the system profile",
          out is not None and re.search(rb"slopfetch \d+\.\d+\.\d+", out) is not None)
    out = console.run("slopfetch --no-color", "fetch-end")
    check("slopfetch prints the OS and counts the installed package",
          out is not None and b"Slopinux" in out and
          re.search(rb"Packages[^\r\n]*\b[1-9]", out) is not None)


def run(make):
    global console_output, booted, run_seconds
    if not KERNEL or not Path(KERNEL).is_file():
        check(f"kernel not found: '{KERNEL}' (set KERNEL=/path/to/bzImage)", False)
        return 1
    if not INITRAMFS.is_file():
        check(f"initramfs not found: {INITRAMFS}", False)
        return 1
    LOG.parent.mkdir(parents=True, exist_ok=True)
    environment = os.environ.copy()
    environment["QEMU_QMP"] = str(QMP_SOCKET)
    started = time.monotonic()
    try:
        # --output-sync=none: under make -j -Otarget the nested make would hold back
        # the console until the guest has ended (D-189).
        process = subprocess.Popen(
            [make, "--no-print-directory", "--output-sync=none", "run-full",
             "QEMU_DISPLAY=none", f"KERNEL={KERNEL}", f"BUILD={BUILD}"],
            cwd=ROOT, env=environment, start_new_session=True,
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    except OSError as error:
        check(f"could not start make run-full: {error}", False)
        return 1
    console = Console(process, time.monotonic() + TIMEOUT)
    qmp = None
    try:
        console.wait_for(b"(Ctrl-A X quits QEMU)", 60)
        booted = booted_image(console.output)
        check(f"make run-full boots the requested image {INITRAMFS} (got {booted})",
              booted is not None and os.path.realpath(booted) == os.path.realpath(INITRAMFS))
        check("the serial shell prompt appears", console.wait_for(PROMPT, 90))
        if failures:
            return 1
        qmp = QMP(QMP_SOCKET, time.monotonic() + 30)
        offline_checks(console, qmp)
        if ONLINE:
            online_checks(console)
        console.type(b"slopctl poweroff\n")
        check("slopctl poweroff powers the VM down",
              console.wait_for(b"reboot: Power down", 30))
        console.read(max(0.0, console.deadline - time.monotonic()))
        try:
            status = process.wait(timeout=max(1.0, console.deadline - time.monotonic()))
        except subprocess.TimeoutExpired:
            status = None
        check("QEMU exits cleanly", status == 0)
        check("no kernel panic", b"Kernel panic" not in console.output)
    except OSError as error:
        check(f"console or QMP I/O failed: {error}", False)
    finally:
        if qmp is not None:
            qmp.close()
        if process.returncode is None:
            try:
                os.killpg(process.pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
            process.wait()
        process.stdout.close()
        try:
            process.stdin.close()
        except BrokenPipeError:
            pass
        run_seconds = time.monotonic() - started
        LOG.write_bytes(console.output)
        console_output = console.output
        shutil.rmtree(QMP_DIR, ignore_errors=True)
    return 0 if failures == 0 else 1


def main():
    result = run(sys.argv[1] if len(sys.argv) > 1 else "make")
    try:
        kernel_version = subprocess.check_output(
            [sys.executable, "-I", ROOT / "scripts/kernel-version.py", KERNEL],
            stderr=subprocess.DEVNULL, text=True, timeout=5).strip()
    except (OSError, subprocess.SubprocessError):
        kernel_version = "unknown"
    accel = accelerator(console_output).split()[0] if console_output else "unknown"
    timing = ""
    if run_seconds is not None:
        timing = (f"qemu-timing: accel={accel} duration={run_seconds:.2f}s "
                  f"deadline={TIMEOUT:g}s {LABEL}, whole run\n")
    REPORT.parent.mkdir(parents=True, exist_ok=True)
    REPORT.write_text(
        f"test: {LABEL}\n"
        f"when: {STAMP}\n"
        f"kernel: {KERNEL}\n"
        f"kernel version: {kernel_version}\n"
        f"initramfs requested: {INITRAMFS}\n"
        f"initramfs booted: {booted or 'unknown (no run: booting line)'}\n"
        f"accelerator: {accelerator(console_output)}\n"
        f"timeout: {TIMEOUT:g}s\n"
        + timing +
        "checks: PATH, slopnet address/route/resolv.conf, framebuffer devices, "
        "slopgfx info and red screendump, desktop windows and Esc, spam list, "
        "CA file mode and fingerprint"
        + (", add-live-repo, spam install slopfetch, slopfetch" if ONLINE else "") +
        ", clean poweroff\n"
        f"result: {'PASS' if result == 0 else 'FAIL'} ({checks - failures}/{checks})\n"
        f"log: {LOG}\n")
    print(timing, end="")
    if result == 0:
        print(f"QEMU boot ({LABEL}): PASS ({checks} checks); report: {REPORT}")
    else:
        print(f"QEMU boot ({LABEL}): FAIL ({failures} of {checks} checks); "
              f"report: {REPORT}", file=sys.stderr)
    return result


if __name__ == "__main__":
    sys.exit(main())
