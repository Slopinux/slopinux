#!/usr/bin/env python3
"""QEMU test for `make run-slopsh`: an interactive Slopsh on the console.

Boots the slopsh image, waits for the prompt and types into the serial console the way
a person would: a command whose output differs from its echoed input, `cat` stopped
with Ctrl-C (SIGINT must reach the shell's session through its controlling terminal,
and slopinit must start a fresh shell), a PID 1 status query, and `slopctl poweroff`.
"""

import os
import select
import subprocess
import sys
import time
from datetime import datetime, timezone
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BUILD = Path(os.environ.get("BUILD", ROOT / "build"))
if not BUILD.is_absolute():
    BUILD = ROOT / BUILD
KERNEL = os.environ.get("KERNEL", "")
INITRAMFS = Path(os.environ.get("INITRAMFS", BUILD / "slopsh-initramfs.cpio"))
TIMEOUT = float(os.environ.get("TIMEOUT", "120"))
PROMPT = b"slopsh$ "
STAMP = datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%SZ") + f"-{os.getpid()}"
REPORT = BUILD / "reports" / f"slopsh-console-{STAMP}.txt"
LOG = BUILD / "logs" / f"slopsh-console-{STAMP}.log"

checks = 0
failures = 0


def check(name, condition):
    global checks, failures
    checks += 1
    if condition:
        print(f"slopsh-console-test: PASS: {name}")
    else:
        failures += 1
        print(f"slopsh-console-test: FAIL: {name}", file=sys.stderr)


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
        while True:
            index = self.output.find(needle, self.seen)
            if index >= 0:
                self.seen = index + len(needle)
                return True
            if time.monotonic() >= end or not self.read(min(0.2, end - time.monotonic())):
                return self.output.find(needle, self.seen) >= 0
            if self.process.poll() is not None and not self.read(0.1):
                return self.output.find(needle, self.seen) >= 0

    def type(self, text):
        self.process.stdin.write(text)
        self.process.stdin.flush()


def run():
    if not KERNEL or not Path(KERNEL).is_file():
        print(f"slopsh-console-test: FAIL: kernel not found: '{KERNEL}' "
              "(set KERNEL=/path/to/bzImage)", file=sys.stderr)
        return 1
    if not INITRAMFS.is_file():
        print(f"slopsh-console-test: FAIL: initramfs not found: {INITRAMFS}",
              file=sys.stderr)
        return 1
    process = subprocess.Popen(
        ["qemu-system-x86_64", "-kernel", KERNEL, "-initrd", str(INITRAMFS),
         "-nographic", "-no-reboot", "-m", "256",
         "-append", "console=ttyS0 panic=1"],
        stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    console = Console(process, time.monotonic() + TIMEOUT)
    try:
        check("the interactive prompt appears", console.wait_for(PROMPT, 60))

        # The output differs from the echoed input, so a match proves the shell ran it.
        console.type(b'X=con; slopbox echo "${X}sole-ok"\n')
        check("a typed command runs", console.wait_for(b"console-ok\r\n"))
        check("the prompt returns", console.wait_for(PROMPT))

        console.type(b"printf '%s-%s\\n' \"$(printf sub)\" ok &&\n")
        check("an unfinished command shows the continuation prompt",
              console.wait_for(b"\r\n> "))
        console.type(b"printf 'line\\n' | cat\n")
        check("a command spanning two lines runs",
              console.wait_for(b"sub-ok\r\nline\r\n"))
        check("the prompt returns after a multiline command", console.wait_for(PROMPT))

        console.type(b"cat\n")
        console.read(1.0)
        console.type(b"\x03")
        check("Ctrl-C reaches the shell's session (the shell ends)",
              console.wait_for(b"slopinit: shell exited"))
        check("slopinit starts a fresh shell", console.wait_for(PROMPT, 15))

        console.type(b"slopctl status shell\n")
        check("PID 1 still supervises the shell", console.wait_for(b"state=running"))
        check("the prompt returns after slopctl", console.wait_for(PROMPT))

        console.type(b"slopctl poweroff\n")
        check("slopctl poweroff powers the VM down",
              console.wait_for(b"reboot: Power down", 30))
        try:
            status = process.wait(timeout=max(1.0, console.deadline - time.monotonic()))
        except subprocess.TimeoutExpired:
            status = None
        check("QEMU exits cleanly", status == 0)
        check("no kernel panic", b"Kernel panic" not in console.output)
    finally:
        if process.poll() is None:
            process.kill()
            process.wait()
        LOG.parent.mkdir(parents=True, exist_ok=True)
        LOG.write_bytes(console.output)
    return 0 if failures == 0 else 1


def main():
    result = run()
    REPORT.parent.mkdir(parents=True, exist_ok=True)
    REPORT.write_text(
        "test: interactive Slopsh on the QEMU console (make run-slopsh image)\n"
        f"when: {STAMP}\n"
        f"kernel: {KERNEL}\n"
        f"initramfs: {INITRAMFS}\n"
        "checks: prompt, typed command, Ctrl-C ends the shell through its controlling "
        "terminal and slopinit restarts it, slopctl status, slopctl poweroff\n"
        f"result: {'PASS' if result == 0 else 'FAIL'}\n"
        f"log: {LOG}\n")
    if result == 0:
        print(f"QEMU boot (slopsh console): PASS ({checks} checks); report: {REPORT}")
    else:
        print(f"QEMU boot (slopsh console): FAIL ({failures} of {checks} checks); "
              f"report: {REPORT}", file=sys.stderr)
    return result


if __name__ == "__main__":
    sys.exit(main())
