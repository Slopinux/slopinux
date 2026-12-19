#!/usr/bin/env python3
"""Check that console termios state does not survive logout (issue #135)."""

import os
import re
import select
import signal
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
INITRAMFS = Path(os.environ.get("INITRAMFS", BUILD / "login-survivor-initramfs.cpio"))
RUN_TARGET = os.environ.get("RUN_TARGET") or "run-login-survivor"
OUT = Path(os.environ.get("CONSOLE_TEST_OUT") or BUILD)
TIMEOUT = float(os.environ.get("TIMEOUT") or "360")
LOGIN_TIMEOUT = float(os.environ.get("LOGIN_TIMEOUT") or "25")
FAILED_LOGIN_TIMEOUT = float(os.environ.get("FAILED_LOGIN_TIMEOUT") or "25")
LABEL = os.environ.get("LABEL", "console termios survival (make run-test-login-termios)")
PROMPT = b"login (ttyS0): "
SHELL_PROMPT = b"slopsh$ "
STAMP = datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%SZ") + f"-{os.getpid()}"
REPORT = OUT / "reports" / f"login-termios-{STAMP}.txt"
LOG = OUT / "logs" / f"login-termios-{STAMP}.log"

checks = 0
failures = 0
console_output = b""
booted = None
run_seconds = None


def check(name, condition):
    global checks, failures
    checks += 1
    if condition:
        print(f"login-termios-test: PASS: {name}")
    else:
        failures += 1
        print(f"login-termios-test: FAIL: {name}", file=sys.stderr)


class Console:
    """QEMU serial console; waits search from `seen` so old output is not reused."""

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

    def wait_for_any(self, needles, seconds=30.0):
        end = min(time.monotonic() + seconds, self.deadline)
        open_console = True
        while True:
            best = None
            for needle in needles:
                index = self.output.find(needle, self.seen)
                if index >= 0 and (best is None or index < best[0]):
                    best = (index, needle)
            if best is not None:
                self.seen = best[0] + len(best[1])
                return best[1]
            remaining = end - time.monotonic()
            if not open_console or remaining <= 0:
                return None
            open_console = self.read(min(0.2, remaining))

    def type(self, text):
        self.process.stdin.write(text)
        self.process.stdin.flush()


def login_attempt(console, user, password, enter=b"\r", login_timeout=None,
                  failed_timeout=None):
    """Type a login; return 'shell', 'refused', 'no-password' or 'timeout'."""
    console.type(user + enter)
    if not console.wait_for(b"Password: ", 10):
        return "no-password"
    console.type(password + enter)
    found = console.wait_for_any(
        [b"Login incorrect", SHELL_PROMPT],
        max(login_timeout or LOGIN_TIMEOUT, failed_timeout or FAILED_LOGIN_TIMEOUT))
    if found == b"Login incorrect":
        if not console.wait_for(PROMPT, 15):
            return "no-prompt-after-refusal"
        return "refused"
    if found == SHELL_PROMPT:
        return "shell"
    return "timeout"


def login_shell(console, user, password, label, enter=b"\r"):
    ok = login_attempt(console, user, password, enter=enter) == "shell"
    check(label, ok)
    return ok


def logout(console, label=None):
    console.type(b"logout\r")
    ok = console.wait_for(PROMPT, 15)
    if label is not None:
        check(label, ok)
    return ok


def exec_survivor(console, mode, prompt_timeout=15):
    console.type(f"exec /bin/login-tty-survivor {mode}\r".encode())
    return console.wait_for(PROMPT, prompt_timeout)


def check_baseline(console):
    console.type(b"login-tty-survivor check-baseline\r")
    found = console.wait_for_any([b"baseline: PASS", b"baseline: FAIL"], 10)
    return found == b"baseline: PASS"


def accelerator(output):
    marker = b"run: accelerator: "
    index = output.find(marker)
    if index < 0:
        return "unknown (no accelerator line from run-qemu.sh)"
    end = output.find(b"\n", index)
    line = output[index + len(marker):end if end >= 0 else len(output)]
    return line.decode("ascii", "replace").strip()


def booted_image(output):
    match = re.search(rb"run: booting \S+ with (\S+) \(Ctrl-A X", output)
    return match.group(1).decode("utf-8", "replace") if match else None


def same_file(a, b):
    return a is not None and os.path.realpath(a) == os.path.realpath(b)


def run(make):
    global booted
    if not KERNEL or not Path(KERNEL).is_file():
        check(f"kernel not found: '{KERNEL}' (set KERNEL=/path/to/bzImage)", False)
        return 1
    if not INITRAMFS.is_file():
        check(f"initramfs not found: {INITRAMFS}", False)
        return 1
    started = time.monotonic()
    try:
        process = subprocess.Popen(
            [make, "--no-print-directory", "--output-sync=none", RUN_TARGET], cwd=ROOT,
            start_new_session=True, stdin=subprocess.PIPE,
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    except OSError as error:
        check(f"could not start make {RUN_TARGET}: {error}", False)
        return 1
    console = Console(process, time.monotonic() + TIMEOUT)
    try:
        console.wait_for(b"(Ctrl-A X quits QEMU)", 60)
        booted = booted_image(console.output)
        check(f"make {RUN_TARGET} boots the requested image {INITRAMFS} (got {booted})",
              same_file(booted, INITRAMFS))
        check("the login prompt appears", console.wait_for(PROMPT, 60))
        if failures:
            return 1

        # Ctrl-C during password entry: login dies with ECHO still off in the old
        # code, and getty must restore the terminal before the next prompt.
        console.type(b"alice\r")
        check("the password prompt appears before Ctrl-C",
              console.wait_for(b"Password: ", 10))
        console.type(b"\x03")
        check("Ctrl-C at the password prompt returns to the login prompt",
              console.wait_for(PROMPT, 15))
        console.type(b"alice")
        echoed = console.wait_for(b"alice", 2)
        check("ECHO is reset for the next session: the user name is visible", echoed)
        console.type(b"\r")
        if console.wait_for(b"Password: ", 10):
            console.type(b"secret\r")
            status = console.wait_for_any([b"Login incorrect", SHELL_PROMPT],
                                          max(LOGIN_TIMEOUT, FAILED_LOGIN_TIMEOUT))
            ok = status == SHELL_PROMPT
            if not ok:
                console.wait_for(PROMPT, 15)
        else:
            ok = False
        check("a login succeeds after Ctrl-C at the password prompt", ok)
        if ok:
            check("the complete baseline is restored after Ctrl-C",
                  check_baseline(console))
            logout(console)

        # A session that clears ICRNL and ends through exec leaves Enter as CR.
        if login_shell(console, b"alice", b"secret",
                       "alice logs in to set no-icrnl"):
            check("the no-icrnl session returns to the login prompt",
                  exec_survivor(console, "no-icrnl"))
            console.type(b"alice\r")
            password_prompt = console.wait_for(b"Password: ", 8)
            check("ICRNL is reset for the next session: Enter (CR) ends the user name",
                  password_prompt)
            if not password_prompt:
                # Let an unfixed getty continue so the remaining cases can run.
                console.type(b"\n")
                password_prompt = console.wait_for(b"Password: ", 10)
            if password_prompt:
                console.type(b"secret\r")
                found = console.wait_for_any(
                    [b"Login incorrect", SHELL_PROMPT],
                    max(LOGIN_TIMEOUT, FAILED_LOGIN_TIMEOUT))
                ok = found == SHELL_PROMPT
                if not ok:
                    console.wait_for(PROMPT, 15)
            else:
                ok = False
            check("a login succeeds after ICRNL was cleared", ok)
            if ok:
                check("the baseline is restored after no-icrnl",
                      check_baseline(console))
                logout(console)

        # Redefining VERASE to 'a' mangles the next user name.
        if login_shell(console, b"alice", b"secret",
                       "alice logs in to set verase-a"):
            check("the verase-a session returns to the login prompt",
                  exec_survivor(console, "verase-a"))
            status = login_attempt(console, b"aliceX\x7f", b"secret")
            check("VERASE is reset for the next session: the next user name works",
                  status == "shell")
            if status == "shell":
                logout(console)

        # IUCLC folds case on input; it must not make an upper-case password match.
        if login_shell(console, b"alice", b"secret",
                       "alice logs in to set iuclc"):
            check("the iuclc session returns to the login prompt",
                  exec_survivor(console, "iuclc"))
            status = login_attempt(console, b"alice", b"SECRET")
            check("IUCLC is reset for the next session: an upper-case password is refused",
                  status == "refused")
            if status == "shell":
                logout(console)
            if login_shell(console, b"alice", b"secret",
                           "the lower-case password still logs in after IUCLC"):
                check("the complete baseline clears IUCLC", check_baseline(console))
                logout(console)

        # The helper waits for a full line so ^S reaches N_TTY before exit.
        if login_shell(console, b"alice", b"secret", "alice logs in to send Ctrl-S"):
            console.type(b"exec /bin/login-tty-survivor ctrl-s\r")
            check("the STOP fixture is ready", console.wait_for(b"ready for STOP", 10))
            console.type(b"\x13\r")
            prompt = console.wait_for(PROMPT, 8)
            check("Ctrl-S does not hide the next prompt", prompt)
            if not prompt:
                console.type(b"\x11")
                console.wait_for(PROMPT, 15)

        # Output suspended by TCOOFF must not block the next getty's prompt.
        if login_shell(console, b"alice", b"secret",
                       "alice logs in to set tcooff"):
            console.type(b"exec /bin/login-tty-survivor tcooff\r")
            prompt = console.wait_for(PROMPT, 5)
            check("suspended output is cleared for the next session: the prompt appears",
                  prompt)
            if not prompt:
                # An unfixed getty is waiting for output to restart; Ctrl-Q frees it.
                console.type(b"\x11")
                prompt = console.wait_for(PROMPT, 15)
            if prompt:
                status = login_attempt(console, b"alice", b"secret")
                check("a login succeeds after output was suspended", status == "shell")
                if status == "shell":
                    logout(console)

        # Every termios field is made hostile at once; the next login must still work
        # and the complete baseline must match exactly.
        if login_shell(console, b"alice", b"secret",
                       "alice logs in to set all termios fields"):
            check("the all-bad session returns to the login prompt",
                  exec_survivor(console, "all-bad", prompt_timeout=10))
            status = login_attempt(console, b"alice", b"secret")
            check("a login succeeds after every termios field was changed",
                  status == "shell")
            if status == "shell":
                check("getty restores the complete termios baseline",
                      check_baseline(console))
                logout(console)

        # Clearing CREAD stops the serial receiver until getty resets it. This is
        # last among the corruption cases because an unfixed guest receives no input.
        if login_shell(console, b"alice", b"secret",
                       "alice logs in to set no-cread"):
            check("the no-cread session returns to the login prompt",
                  exec_survivor(console, "no-cread"))
            status = login_attempt(console, b"alice", b"secret")
            check("CREAD is reset for the next session: the console receives input",
                  status == "shell")
            if status == "shell":
                logout(console)

        if login_shell(console, b"root", b"rootpw",
                       "root logs in after the surviving sessions"):
            console.type(b"slopctl poweroff\r")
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
        check(f"serial console I/O failed: {error}", False)
    finally:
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
        global console_output, run_seconds
        run_seconds = time.monotonic() - started
        LOG.parent.mkdir(parents=True, exist_ok=True)
        LOG.write_bytes(console.output)
        console_output = console.output
    return 0 if failures == 0 else 1


def main():
    result = run(sys.argv[1] if len(sys.argv) > 1 else "make")
    try:
        kernel_version = subprocess.check_output(
            [sys.executable, "-I", ROOT / "scripts/kernel-version.py", KERNEL],
            stderr=subprocess.DEVNULL, text=True, timeout=5).strip()
    except (OSError, subprocess.SubprocessError):
        kernel_version = "unknown"
    accel = accelerator(console_output).split()[0]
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
        f"duration: {run_seconds:.2f}s\n"
        f"checks: Ctrl-C at Password, echo, no-icrnl, verase-a, iuclc, tcooff, "
        "all-bad complete baseline, no-cread, root login and poweroff\n"
        f"result: {'PASS' if result == 0 else 'FAIL'}\n"
        f"log: {LOG}\n")
    if result == 0:
        print(f"QEMU boot (console termios): PASS ({checks} checks); report: {REPORT}")
    else:
        print(f"QEMU boot (console termios): FAIL ({failures} of {checks} checks); "
              f"report: {REPORT}", file=sys.stderr)
    return result


if __name__ == "__main__":
    sys.exit(main())
