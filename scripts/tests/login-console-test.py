#!/usr/bin/env python3
"""Drive the Stage 6 #5b console login on the QEMU serial console."""

import os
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
INITRAMFS = Path(os.environ.get("INITRAMFS", BUILD / "login-initramfs.cpio"))
TIMEOUT = float(os.environ.get("TIMEOUT", "180"))
LABEL = os.environ.get("LABEL", "console login on ttyS0 (make run-login)")
PROMPT = b"login (ttyS0): "
SHELL_PROMPT = b"slopsh$ "
STAMP = datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%SZ") + f"-{os.getpid()}"
REPORT = BUILD / "reports" / f"login-console-{STAMP}.txt"
LOG = BUILD / "logs" / f"login-console-{STAMP}.log"

checks = 0
failures = 0


def check(name, condition):
    global checks, failures
    checks += 1
    if condition:
        print(f"login-console-test: PASS: {name}")
    else:
        failures += 1
        print(f"login-console-test: FAIL: {name}", file=sys.stderr)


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


def login(console, user, password):
    """Type a login and return (failure, elapsed) or (None, elapsed) on success."""
    start = time.monotonic()
    console.type(user + b"\n")
    if not console.wait_for(b"Password: ", 20):
        return False, time.monotonic() - start
    time.sleep(0.1)
    console.type(password + b"\n")
    found = console.wait_for_any([b"Login incorrect\r\n", SHELL_PROMPT], 30)
    if found == b"Login incorrect\r\n":
        if not console.wait_for(PROMPT, 15):
            return False, time.monotonic() - start
        return True, time.monotonic() - start
    if found == SHELL_PROMPT:
        return None, time.monotonic() - start
    return False, time.monotonic() - start


def run(make):
    if not KERNEL or not Path(KERNEL).is_file():
        check(f"kernel not found: '{KERNEL}' (set KERNEL=/path/to/bzImage)", False)
        return 1
    if not INITRAMFS.is_file():
        check(f"initramfs not found: {INITRAMFS}", False)
        return 1
    try:
        process = subprocess.Popen(
            [make, "--no-print-directory", "run-login"], cwd=ROOT,
            start_new_session=True, stdin=subprocess.PIPE,
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    except OSError as error:
        check(f"could not start make run-login: {error}", False)
        return 1
    console = Console(process, time.monotonic() + TIMEOUT)
    try:
        check("the login prompt appears", console.wait_for(PROMPT, 60))
        if failures:
            return 1

        # Unknown user: failure message, no echo, two-second delay, prompt returns.
        failed, elapsed = login(console, b"nosuchuser", b"not-a-password")
        check("an unknown user is refused", failed is True)
        check("an unknown user takes at least two seconds to fail", elapsed >= 1.8)
        check("the password is not echoed",
              b"not-a-password" not in console.output)

        # Wrong password for a real account.
        failed, elapsed = login(console, b"alice", b"wrong-password")
        check("a wrong password is refused", failed is True)
        check("a wrong password takes at least two seconds to fail", elapsed >= 1.8)

        # A locked account is refused even with the right password.
        failed, _ = login(console, b"locked", b"secret")
        check("a locked account is refused", failed is True)

        # Successful login: uid/gid, passwd-backed names, environment and tty.
        failed, _ = login(console, b"alice", b"secret")
        check("the correct password starts the user's shell", failed is None)
        if failed is not None:
            return 1
        console.type(b"printf '%s|%s|%s|%s|%s|%s\\n' \"$HOME\" \"$USER\" "
                     b"\"$LOGNAME\" \"$SHELL\" \"$TERM\" \"$PWD\"\n")
        check("login sets HOME/USER/LOGNAME/SHELL/TERM/PWD",
              console.wait_for(b"/home/alice|alice|alice|/bin/slopsh|linux|"
                               b"/home/alice\r\n"))
        # D-093 decision 11: ~/.local/bin, then the system SPAM profile, then /bin.
        console.type(b"printf '%s\\n' \"$PATH\"\n")
        check("login sets PATH to ~/.local/bin, the system SPAM profile and /bin",
              console.wait_for(b"/home/alice/.local/bin:"
                               b"/var/lib/spam/profiles/default/current/tree/bin:/bin\r\n"))
        console.type(b"id\n")
        check("id resolves alice through /etc/passwd",
              console.wait_for(b"uid=1000(alice) gid=1000(alice)"))
        console.type(b"whoami\n")
        check("whoami prints alice", console.wait_for(b"alice\r\n"))
        console.type(b"pwd\n")
        check("login changes to the home directory",
              console.wait_for(b"/home/alice\r\n"))
        console.type(b"readlink /proc/self/fd/0\n")
        check("the session has a terminal on stdin",
              console.wait_for(b"/dev/ttyS0\r\n"))

        # passwd is setuid root but only changes the caller's own password.
        console.type(b"passwd root\n")
        check("a user may not change another user's password",
              console.wait_for(b"only root may change another user's password"))
        check("the shell survives the refused cross-user attempt",
              console.wait_for(SHELL_PROMPT))
        console.type(b"passwd\n")
        check("passwd asks for the old password",
              console.wait_for(b"Current password: "))
        console.type(b"wrong-old\n")
        check("a wrong old password is refused",
              console.wait_for(b"authentication failure"))
        check("the shell survives the wrong old password",
              console.wait_for(SHELL_PROMPT))
        console.type(b"passwd\n")
        check("passwd asks again for the old password",
              console.wait_for(b"Current password: "))
        console.type(b"secret\n")
        check("passwd asks for the new password",
              console.wait_for(b"New password: "))
        console.type(b"newsecret\n")
        check("passwd asks to retype the new password",
              console.wait_for(b"Retype new password: "))
        console.type(b"newsecret\n")
        check("passwd updates the password",
              console.wait_for(b"password updated for alice"))
        check("the shell survives passwd", console.wait_for(SHELL_PROMPT))

        # logout ends the shell; getty restarts and the login prompt returns.
        console.type(b"logout\n")
        check("logout returns to the login prompt", console.wait_for(PROMPT, 15))

        # The old password no longer works; the new one does.
        failed, _ = login(console, b"alice", b"secret")
        check("the old password is rejected after the change", failed is True)
        failed, _ = login(console, b"alice", b"newsecret")
        check("the new password is accepted", failed is None)
        if failed is None:
            console.type(b"logout\n")
            check("logout after the password change returns to login",
                  console.wait_for(PROMPT, 15))

        # Root can log in and read the failure journal through the root-only socket.
        failed, _ = login(console, b"root", b"rootpw")
        check("root can log in", failed is None)
        if failed is not None:
            return 1
        console.type(b"sloplog -u login -n 20\n")
        check("the journal records the unknown user",
              console.wait_for(b"unknown user for 'nosuchuser'", 10))
        check("the journal records the wrong password",
              console.wait_for(b"authentication failure for 'alice'", 10))
        check("the journal records the locked account",
              console.wait_for(b"account is locked for 'locked'", 10))
        check("the shell survives sloplog", console.wait_for(SHELL_PROMPT))

        console.type(b"slopctl poweroff\n")
        check("slopctl poweroff powers the VM down",
              console.wait_for(b"reboot: Power down", 30))
        console.read(max(0.0, console.deadline - time.monotonic()))
        try:
            status = process.wait(timeout=max(1.0, console.deadline -
                                              time.monotonic()))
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
        LOG.parent.mkdir(parents=True, exist_ok=True)
        LOG.write_bytes(console.output)
    return 0 if failures == 0 else 1


def main():
    result = run(sys.argv[1] if len(sys.argv) > 1 else "make")
    try:
        kernel_version = subprocess.check_output(
            [sys.executable, "-I", ROOT / "scripts/kernel-version.py", KERNEL],
            stderr=subprocess.DEVNULL, text=True, timeout=5).strip()
    except (OSError, subprocess.SubprocessError):
        kernel_version = "unknown"
    REPORT.parent.mkdir(parents=True, exist_ok=True)
    REPORT.write_text(
        f"test: {LABEL}\n"
        f"when: {STAMP}\n"
        f"kernel: {KERNEL}\n"
        f"kernel version: {kernel_version}\n"
        f"initramfs: {INITRAMFS}\n"
        "checks: login prompt, unknown user, wrong password and two-second delay, "
        "locked account, correct login environment and passwd-backed id/whoami, "
        "terminal, setuid passwd and cross-user refusal, password change, logout, "
        "old/new password, root login, failure journal, poweroff\n"
        f"result: {'PASS' if result == 0 else 'FAIL'}\n"
        f"log: {LOG}\n")
    if result == 0:
        print(f"QEMU boot (console login): PASS ({checks} checks); report: {REPORT}")
    else:
        print(f"QEMU boot (console login): FAIL ({failures} of {checks} checks); "
              f"report: {REPORT}", file=sys.stderr)
    return result


if __name__ == "__main__":
    sys.exit(main())
