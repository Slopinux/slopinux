#!/usr/bin/env python3
"""Drive the VGA text console: the dual-console login image or the VGA shell image.

RUN_TARGET=run-vga-login (the default): one getty on ttyS0 and one on tty1. The test
starts it headless (`QEMU_DISPLAY=none`) with a QMP socket, logs in as root over the
serial console, reads /dev/vcs1 (the kernel's snapshot of tty1), types the VGA login
with QMP send-key, and finally drives both consoles to a clean poweroff.

RUN_TARGET=run-vga: slopsh pinned to tty1 and no serial shell. Commands are typed on
tty1 with QMP send-key and redirect their output to /dev/ttyS0, where the test reads
it. The shell must stay on tty1 after the foreground VT changes and it restarts.
No graphics stack is involved: this is the kernel's vgacon text console.
"""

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
INITRAMFS = Path(os.environ.get("INITRAMFS", BUILD / "vga-login-initramfs.cpio"))
RUN_TARGET = os.environ.get("RUN_TARGET") or "run-vga-login"
TIMEOUT = float(os.environ.get("TIMEOUT") or "180")
LOGIN_TIMEOUT = float(os.environ.get("LOGIN_TIMEOUT") or "25")
OUT = Path(os.environ.get("CONSOLE_TEST_OUT") or BUILD)
STAMP = datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%SZ") + f"-{os.getpid()}"
REPORT = OUT / "reports" / f"vga-console-{STAMP}.txt"
LOG = OUT / "logs" / f"vga-console-{STAMP}.log"
# A short private directory avoids the 108-byte AF_UNIX limit and spaces in BUILD.
QMP_DIR = Path(tempfile.mkdtemp(prefix="slop-vga-qmp-"))
QMP_SOCKET = QMP_DIR / "qmp.sock"
SCREENSHOT = OUT / "logs" / f"vga-console-{STAMP}.ppm"

SHELL_SCENARIO = RUN_TARGET == "run-vga"
LABEL = os.environ.get("LABEL") or f"VGA text console (make {RUN_TARGET})"
SERIAL_PROMPT = b"login (ttyS0): "
VGA_PROMPT = b"login (tty1): "
SHELL_PROMPT = b"slopsh$ "

checks = 0
failures = 0
console_output = b""
booted = None
run_seconds = None


def check(name, condition):
    global checks, failures
    checks += 1
    if condition:
        print(f"vga-console-test: PASS: {name}")
    else:
        failures += 1
        print(f"vga-console-test: FAIL: {name}", file=sys.stderr)


class Console:
    """The QEMU serial console: everything read is kept; waits search from `seen`."""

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

    def type(self, text):
        self.process.stdin.write(text)
        self.process.stdin.flush()


class QMP:
    """Minimal QMP client: capabilities, send-key and screendump."""

    def __init__(self, path, deadline, process=None):
        self.socket = None
        self.stream = None
        while time.monotonic() < deadline:
            if process is not None and process.poll() is not None:
                break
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
            if self.stream is not None:
                self.stream.close()
            if self.socket is not None:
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

    def send_key(self, text):
        keys = {" ": ["spc"], "-": ["minus"], "_": ["shift", "minus"], "\n": ["ret"], "\\": ["backslash"],
                "/": ["slash"], ".": ["dot"], ";": ["semicolon"],
                ">": ["shift", "dot"]}
        for character in text:
            if character in keys:
                self.press(keys[character])
            elif "A" <= character <= "Z":
                self.press(["shift", character.lower()])
            else:
                self.press([character])

    def press(self, qcodes):
        """Press the qcodes together, e.g. ["alt", "f2"]."""
        self.command("send-key",
                     {"keys": [{"type": "qcode", "data": qcode}
                               for qcode in qcodes]})
        time.sleep(0.12)

    def screendump(self, path):
        self.command("screendump", {"filename": str(path)})


def accelerator(output):
    marker = b"run: accelerator: "
    index = output.find(marker)
    if index < 0:
        return "unknown"
    end = output.find(b"\n", index)
    return output[index + len(marker):end if end >= 0 else len(output)].decode(
        "ascii", "replace").strip()


def booted_image(output):
    match = re.search(rb"run: booting \S+ with (\S+) \(Ctrl-A X", output)
    return match.group(1).decode("utf-8", "replace") if match else None


def same_file(a, b):
    return a is not None and os.path.realpath(a) == os.path.realpath(b)


def ppm_nonblack(path):
    """Return (header ok, non-black pixel count) for a binary PPM P6."""
    try:
        data = path.read_bytes()
    except OSError:
        return False, 0
    fields = data.split(b"\n", 3)
    if len(fields) != 4 or fields[0] != b"P6":
        return False, 0
    try:
        width, height = (int(value) for value in fields[1].split())
    except ValueError:
        return False, 0
    pixels = fields[3]
    if width <= 0 or height <= 0 or len(pixels) < width * height * 3:
        return False, 0
    count = 0
    for index in range(0, width * height * 3, 3):
        if pixels[index] or pixels[index + 1] or pixels[index + 2]:
            count += 1
    return True, count


def read_vcs(console):
    """Read /dev/vcs1 over the serial root shell, or return None on failure."""
    start = len(console.output)
    console.type(b"cat /dev/vcs1; printf '\\nVCS-END\\n'\n")
    if not console.wait_for(b"VCS-END\r\n", 15):
        return None
    return console.output[start:console.seen]


def run(make):
    global console_output, booted, run_seconds
    if not KERNEL or not Path(KERNEL).is_file():
        check(f"kernel not found: '{KERNEL}' (set KERNEL=/path/to/bzImage)", False)
        return 1
    if not INITRAMFS.is_file():
        check(f"initramfs not found: {INITRAMFS}", False)
        return 1
    LOG.parent.mkdir(parents=True, exist_ok=True)
    for path in (QMP_SOCKET, SCREENSHOT):
        try:
            path.unlink()
        except FileNotFoundError:
            pass
    environment = os.environ.copy()
    environment["QEMU_QMP"] = str(QMP_SOCKET)
    started = time.monotonic()
    try:
        # --output-sync=none: under `make -j -Otarget` the nested make would otherwise hold
        # back the whole console until the guest has ended (D-189).
        process = subprocess.Popen(
            [make, "--no-print-directory", "--output-sync=none", RUN_TARGET, "QEMU_DISPLAY=none",
             f"KERNEL={KERNEL}", f"BUILD={BUILD}"],
            cwd=ROOT, env=environment, start_new_session=True,
            stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT)
    except OSError as error:
        check(f"could not start make {RUN_TARGET}: {error}", False)
        return 1
    console = Console(process, time.monotonic() + TIMEOUT)
    holder = {"qmp": None}
    try:
        console.wait_for(b"(Ctrl-A X quits QEMU)", 60)
        booted = booted_image(console.output)
        check(f"make {RUN_TARGET} boots the requested image {INITRAMFS} "
              f"(got {booted})", same_file(booted, INITRAMFS))
        if failures:
            return 1
        if SHELL_SCENARIO:
            holder["qmp"] = QMP(QMP_SOCKET, time.monotonic() + 30, process)
            powered_off = run_shell(console, holder["qmp"])
        else:
            powered_off = run_login(console, holder)
        if not powered_off:
            return 1
        console.read(max(0.0, console.deadline - time.monotonic()))
        try:
            status = process.wait(timeout=max(1.0, console.deadline -
                                              time.monotonic()))
        except subprocess.TimeoutExpired:
            status = None
        check("QEMU exits cleanly", status == 0)
        check("no kernel panic", b"Kernel panic" not in console.output)
    except OSError as error:
        check(f"console or QMP I/O failed: {error}", False)
    finally:
        if holder["qmp"] is not None:
            holder["qmp"].close()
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
        try:
            QMP_SOCKET.unlink()
        except FileNotFoundError:
            pass
        shutil.rmtree(QMP_DIR, ignore_errors=True)
    return 0 if failures == 0 else 1


def serial_command(console, qmp, command, marker, seconds=20.0):
    """Type a command on tty1 and wait for its marker on the serial console."""
    qmp.send_key(command + "\n")
    return console.wait_for(marker, seconds)


def run_shell(console, qmp):
    """run-vga: slopsh on tty1, output read back through /dev/ttyS0."""
    # The shell may still be starting; keystrokes typed earlier can be discarded
    # when it sets up the line editor, so retry until the first command answers.
    # The marker is typed as "vga\ok": only a shell that runs the command prints
    # the contiguous "vgaok", and the typed line is never echoed to the serial port.
    ready = False
    deadline = time.monotonic() + LOGIN_TIMEOUT
    while not ready and time.monotonic() < deadline:
        ready = serial_command(console, qmp,
                               "slopbox echo vga\\ok >/dev/ttyS0", b"vgaok", 5)
    check("a command typed on tty1 runs in the VGA shell", ready)
    if not ready:
        return False

    check("the VGA shell's terminal is /dev/tty1",
          serial_command(console, qmp,
                         "slopbox readlink /proc/self/fd/0 >/dev/ttyS0",
                         b"/dev/tty1\r\n"))

    # Switch the foreground VT to tty2, then let the shell exit there. It reports
    # the foreground VT first, so the test knows the switch really happened. With
    # the old tty0 behaviour slopinit would restart the shell on tty2 (D-124).
    # The kernel switches only to an allocated VT; opening /dev/tty2 allocates it.
    qmp.send_key("slopbox echo >/dev/tty2; slopbox sleep 3; "
                 "slopbox cat /sys/class/tty/tty0/active >/dev/ttyS0; exit\n")
    qmp.press(["ctrl", "alt", "f2"])
    check("the foreground VT switched to tty2 before the shell exited",
          console.wait_for(b"tty2\r\n", 15))
    time.sleep(3.0)
    qmp.press(["ctrl", "alt", "f1"])
    restarted = False
    deadline = time.monotonic() + LOGIN_TIMEOUT
    while not restarted and time.monotonic() < deadline:
        restarted = serial_command(console, qmp,
                                   "slopbox echo vga\\back >/dev/ttyS0",
                                   b"vgaback", 5)
    check("the restarted shell is back on tty1, not the foreground VT", restarted)

    qmp.send_key("slopctl poweroff\n")
    powered_off = console.wait_for(b"reboot: Power down", 30)
    check("slopctl poweroff on tty1 powers the VM down", powered_off)
    return powered_off


def run_login(console, holder):
    """run-vga-login: serial and tty1 gettys. True once the VM powered off."""
    check("the serial login prompt appears",
          console.wait_for(SERIAL_PROMPT, 60))
    if failures:
        return False

    # Root session on the serial console. It also gives the test a way to read
    # tty1's screen memory without adding a second helper binary.
    console.type(b"root\n")
    if not console.wait_for(b"Password: ", 20):
        check("serial root login asks for a password", False)
        return False
    console.type(b"rootpw\n")
    check("root can log in on ttyS0", console.wait_for(SHELL_PROMPT, 20))
    if failures:
        return False

    before = read_vcs(console)
    check("tty1 shows the login prompt",
          before is not None and VGA_PROMPT in before)

    # QMP is used only for the VGA console's keyboard and for a screenshot.
    qmp = holder["qmp"] = QMP(QMP_SOCKET, time.monotonic() + 30)
    try:
        qmp.screendump(SCREENSHOT)
        header_ok, nonblack = ppm_nonblack(SCREENSHOT)
        check("the VGA framebuffer screenshot is a non-empty PPM",
              header_ok and nonblack > 1000)
    except OSError as error:
        check(f"the VGA screenshot works: {error}", False)

    # The VGA getty has the keyboard now (tty1 is the active VT). Alice's
    # password is the fixture password from config/slop/login-overlay.
    qmp.send_key("alice\n")
    time.sleep(1.0)
    qmp.send_key("secret\n")

    shell_seen = False
    deadline = time.monotonic() + LOGIN_TIMEOUT
    while time.monotonic() < deadline:
        screen = read_vcs(console)
        if screen is not None and SHELL_PROMPT in screen:
            shell_seen = True
            break
        time.sleep(1.0)
    check("alice can log in on tty1", shell_seen)
    if not shell_seen:
        return False

    qmp.send_key("id\n")
    time.sleep(1.0)
    after_id = read_vcs(console)
    check("tty1 runs commands as alice",
          after_id is not None and b"uid=1000(alice)" in after_id)

    # The command line contains the backslash form "vga\ok"; only a shell that
    # actually runs it can put the contiguous "vgaok" on the screen. The old
    # "vgaok" check was also satisfied by the echoed command line (PR #147 review).
    qmp.send_key("slopbox echo vga\\ok\n")
    time.sleep(1.0)
    after_echo = read_vcs(console)
    check("a command typed on tty1 prints its output there",
          after_echo is not None and b"vgaok" in after_echo)

    console.type(b"slopctl poweroff\n")
    powered_off = console.wait_for(b"reboot: Power down", 30)
    check("slopctl poweroff powers the VM down", powered_off)
    return powered_off


def main():
    result = run(sys.argv[1] if len(sys.argv) > 1 else "make")
    try:
        kernel_version = subprocess.check_output(
            [sys.executable, "-I", ROOT / "scripts/kernel-version.py", KERNEL],
            stderr=subprocess.DEVNULL, text=True, timeout=5).strip()
    except (OSError, subprocess.SubprocessError):
        kernel_version = "unknown"
    accel = accelerator(console_output).split()[0]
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
        f"run target: make {RUN_TARGET}\n"
        f"accelerator: {accelerator(console_output)}\n"
        f"timeout: {TIMEOUT:g}s\n"
        + timing +
        ("checks: command on tty1, shell terminal is tty1, shell restarted on tty1 "
           "after a VT switch, clean poweroff\n" if SHELL_SCENARIO else
           "checks: serial login, tty1 login prompt, screendump, alice login on tty1, "
           "tty1 command output, clean poweroff\n") +
        f"result: {'PASS' if result == 0 else 'FAIL'}\n"
        f"log: {LOG}\n"
        f"screenshot: {SCREENSHOT if not SHELL_SCENARIO else "none (shell scenario)"}\n")
    print(timing, end="")
    if result == 0:
        print(f"QEMU boot (VGA console): PASS ({checks} checks); report: {REPORT}")
    else:
        print(f"QEMU boot (VGA console): FAIL ({failures} of {checks} checks); "
              f"report: {REPORT}", file=sys.stderr)
    return result


if __name__ == "__main__":
    sys.exit(main())
