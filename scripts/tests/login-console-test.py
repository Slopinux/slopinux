#!/usr/bin/env python3
"""Drive the Stage 6 #5b console login on the QEMU serial console."""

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
INITRAMFS = Path(os.environ.get("INITRAMFS", BUILD / "login-initramfs.cpio"))
# The make target that boots INITRAMFS interactively: run-login, or run-login-ubsan for
# the UBSan image. The target, not an inherited INITRAMFS, selects the image, because
# a target's recipe sets INITRAMFS itself; the harness checks which image it booted.
RUN_TARGET = os.environ.get("RUN_TARGET") or "run-login"
# Where the report and log go; the console-image regression test points it elsewhere.
OUT = Path(os.environ.get("CONSOLE_TEST_OUT") or BUILD)
# Deadlines (D-081): TIMEOUT bounds the whole boot; LOGIN_TIMEOUT bounds one PBKDF2
# step (a password check or change), FAILED_LOGIN_TIMEOUT a refused login up to its
# result line, which comes before the fixed 2 s delay. Empty values mean the default.
TIMEOUT = float(os.environ.get("TIMEOUT") or "180")
LOGIN_TIMEOUT = float(os.environ.get("LOGIN_TIMEOUT") or "25")
FAILED_LOGIN_TIMEOUT = float(os.environ.get("FAILED_LOGIN_TIMEOUT") or "25")
LABEL = os.environ.get("LABEL", "console login on ttyS0 (make run-login)")
PROMPT = b"login (ttyS0): "
SHELL_PROMPT = b"slopsh$ "
STAMP = datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%SZ") + f"-{os.getpid()}"
REPORT = OUT / "reports" / f"login-console-{STAMP}.txt"
LOG = OUT / "logs" / f"login-console-{STAMP}.log"

checks = 0
failures = 0
# (step, seconds from sending a password line to the result, deadline) (D-081).
timings = []
console_output = b""
# Seconds from starting make run-login until QEMU has ended (bounded by TIMEOUT).
run_seconds = None
# The initramfs QEMU was started with, from run-qemu.sh's "run: booting" line.
booted = None
# The shipped PBKDF2 cost (D-045): every stored hash must carry it.
SHIPPED_HASH_PREFIX = b"$pbkdf2-sha256$600000$"
ALICE_FIXTURE_SALT = b"101112131415161718191a1b1c1d1e1f"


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


def login(console, user, password, timing=None):
    """Type a login and return (failure, elapsed) or (None, elapsed) on success.

    With `timing`, the time from sending the password to the result is recorded."""
    start = time.monotonic()
    console.type(user + b"\n")
    if not console.wait_for(b"Password: ", 20):
        return False, time.monotonic() - start
    time.sleep(0.1)
    sent = time.monotonic()
    console.type(password + b"\n")
    found = console.wait_for_any([b"Login incorrect\r\n", SHELL_PROMPT],
                                 max(LOGIN_TIMEOUT, FAILED_LOGIN_TIMEOUT))
    if found is not None and timing is not None:
        timings.append((timing, time.monotonic() - sent,
                        max(LOGIN_TIMEOUT, FAILED_LOGIN_TIMEOUT)))
    if found == b"Login incorrect\r\n":
        if not console.wait_for(PROMPT, 15):
            return False, time.monotonic() - start
        return True, time.monotonic() - start
    if found == SHELL_PROMPT:
        return None, time.monotonic() - start
    return False, time.monotonic() - start


def shadow_hashes(console):
    """Print /etc/shadow (as root) and return {name: hash field}, or None."""
    start = len(console.output)
    console.type(b"cat /etc/shadow; printf '%s-%s\\n' shadow end\n")
    if not console.wait_for(b"shadow-end\r\n", 15):
        return None
    hashes = {}
    for line in console.output[start:console.seen].split(b"\r\n"):
        fields = line.split(b":")
        if len(fields) == 9 and b"pbkdf2" in fields[1]:
            hashes[fields[0]] = fields[1]
    return hashes


def check_shadow_metadata(console, when):
    """As root: /etc/shadow is root:root, mode 0600, one link; no temporary file is left."""
    start = len(console.output)
    console.type(b"stat /etc/shadow; ls -a /etc; printf '%s-%s\\n' meta end\n")
    done = console.wait_for(b"meta-end\r\n", 15)
    out = console.output[start:console.seen]
    check(f"/etc/shadow is owned root:root {when}", done and b"Uid: 0 Gid: 0\r\n" in out)
    check(f"/etc/shadow has mode 0600 {when}", done and b"Mode: (0600)" in out)
    check(f"/etc/shadow has one link {when}", done and b"Links: 1\r\n" in out)
    check(f"no temporary database file is left in /etc {when}",
          done and b".tmp." not in out and b".slopuser.intent" not in out)
    check(f"the shell survives the metadata check {when}", console.wait_for(SHELL_PROMPT))


def accelerator(output):
    """The accelerator line run-qemu.sh printed before starting QEMU."""
    marker = b"run: accelerator: "
    index = output.find(marker)
    if index < 0:
        return "unknown (no accelerator line from run-qemu.sh)"
    end = output.find(b"\n", index)
    line = output[index + len(marker):end if end >= 0 else len(output)]
    return line.decode("ascii", "replace").strip()


def booted_image(output):
    """The initramfs run-qemu.sh passed to QEMU, from its "run: booting" line, or None."""
    match = re.search(rb"run: booting \S+ with (\S+) \(Ctrl-A X", output)
    return match.group(1).decode("utf-8", "replace") if match else None


def same_file(a, b):
    return a is not None and os.path.realpath(a) == os.path.realpath(b)


def timing_line(accel, what, seconds, deadline):
    """One "qemu-timing:" line (D-081): what was measured, its time and its deadline."""
    return (f"qemu-timing: accel={accel} duration={seconds:.2f}s deadline={deadline:g}s "
            f"{LABEL}, {what}")


def run(make):
    if not KERNEL or not Path(KERNEL).is_file():
        check(f"kernel not found: '{KERNEL}' (set KERNEL=/path/to/bzImage)", False)
        return 1
    if not INITRAMFS.is_file():
        check(f"initramfs not found: {INITRAMFS}", False)
        return 1
    started = time.monotonic()
    try:
        # --output-sync=none: under `make -j -Otarget` the nested make would otherwise hold
        # back the whole console until the guest has ended (D-189).
        process = subprocess.Popen(
            [make, "--no-print-directory", "--output-sync=none", RUN_TARGET], cwd=ROOT,
            start_new_session=True, stdin=subprocess.PIPE,
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    except OSError as error:
        check(f"could not start make {RUN_TARGET}: {error}", False)
        return 1
    console = Console(process, time.monotonic() + TIMEOUT)
    try:
        # The image under test is the one QEMU gets, not the one requested (#101 review).
        global booted
        console.wait_for(b"(Ctrl-A X quits QEMU)", 60)
        booted = booted_image(console.output)
        check(f"make {RUN_TARGET} boots the requested image {INITRAMFS} (got {booted})",
              same_file(booted, INITRAMFS))
        check("the login prompt appears", console.wait_for(PROMPT, 60))
        if failures:
            return 1

        # Unknown user: failure message, no echo, two-second delay, prompt returns.
        failed, elapsed = login(console, b"nosuchuser", b"not-a-password",
                                "failed login (unknown user)")
        check("an unknown user is refused", failed is True)
        check("an unknown user takes at least two seconds to fail", elapsed >= 1.8)
        check("the password is not echoed",
              b"not-a-password" not in console.output)

        # Wrong password for a real account.
        failed, elapsed = login(console, b"alice", b"wrong-password",
                                "failed login (wrong password)")
        check("a wrong password is refused", failed is True)
        check("a wrong password takes at least two seconds to fail", elapsed >= 1.8)

        # A locked account is refused even with the right password.
        failed, _ = login(console, b"locked", b"secret")
        check("a locked account is refused", failed is True)
        failed, _ = login(console, b"expired", b"secret")
        check("an expired account is refused", failed is True)

        console.type(b"renew\n")
        check("renewal starts with authentication", console.wait_for(b"Password: "))
        time.sleep(0.1)
        console.type(b"secret\n")
        prompt = b"Current password: "
        forced = console.wait_for_any([prompt, SHELL_PROMPT, b"Login incorrect\r\n"],
                                      LOGIN_TIMEOUT)
        check("zero last-change day requires passwd before shell", forced == prompt)
        if forced != prompt:
            return 1
        console.type(b"secret\n")
        check("renewal verifies current password", console.wait_for(b"New password: ", LOGIN_TIMEOUT))
        console.type(b"renewedsecret\n")
        check("renewal requests confirmation", console.wait_for(b"Retype new password: "))
        console.type(b"renewedsecret\n")
        check("renewal returns to login without a shell",
              console.wait_for_any([PROMPT, SHELL_PROMPT], LOGIN_TIMEOUT) == PROMPT)
        failed, _ = login(console, b"renew", b"renewedsecret")
        check("new password unlocks shell", failed is None)
        if failed is not None:
            return 1
        console.type(b"exit\n")
        check("renew logs out", console.wait_for(PROMPT, 15))

        # Successful login: uid/gid, passwd-backed names, environment and tty.
        failed, _ = login(console, b"alice", b"secret", "successful login")
        check("the correct password starts the user's shell", failed is None)
        if failed is not None:
            return 1
        console.type(b"printf '%s|%s|%s|%s|%s|%s\\n' \"$HOME\" \"$USER\" "
                     b"\"$LOGNAME\" \"$SHELL\" \"$TERM\" \"$PWD\"\n")
        check("login sets HOME/USER/LOGNAME/SHELL/TERM/PWD",
              console.wait_for(b"/home/alice|alice|alice|/bin/slopsh|linux|"
                               b"/home/alice\r\n"))
        # D-093 decision 11 and owner answer (d): ~/.local/bin is on PATH because
        # alice owns /home/alice (issue #140), before the system SPAM profile and /bin.
        console.type(b"printf '%s\\n' \"$PATH\"\n")
        check("login sets PATH with ~/.local/bin for alice's own home",
              console.wait_for(b"/home/alice/.local/bin:"
                               b"/var/lib/spam/profiles/default/current/tree/bin:"
                               b"/bin\r\n"))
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
        console.type(b"touch /home/alice/writetest; echo touch-status=$?\n")
        check("alice can write in her own home",
              console.wait_for(b"touch-status=0\r\n"))
        start = console.seen
        console.type(b"ls /home/locked; echo ls-status=$?\n")
        check("alice cannot list another account's home",
              console.wait_for(b"ls-status=1\r\n") and
              b"Permission denied" in console.output[start:console.seen])

        # passwd is setuid root but only changes the caller's own password.
        console.type(b"passwd root\n")
        check("a user may not change another user's password",
              console.wait_for(b"only root may change another user's password"))
        check("the shell survives the refused cross-user attempt",
              console.wait_for(SHELL_PROMPT))
        console.type(b"passwd\n")
        check("passwd asks for the old password",
              console.wait_for(b"Current password: "))
        sent = time.monotonic()
        console.type(b"wrong-old\n")
        refused = console.wait_for(b"authentication failure", FAILED_LOGIN_TIMEOUT)
        elapsed = time.monotonic() - sent
        if refused:
            timings.append(("passwd wrong old password", elapsed, FAILED_LOGIN_TIMEOUT))
        check("a wrong old password is refused", refused)
        check("a wrong old password takes at least two seconds to fail (D-083)",
              refused and elapsed >= 1.8)
        check("the shell survives the wrong old password",
              console.wait_for(SHELL_PROMPT))
        console.type(b"passwd\n")
        check("passwd asks again for the old password",
              console.wait_for(b"Current password: "))
        sent = time.monotonic()
        console.type(b"secret\n")
        asked = console.wait_for(b"New password: ", LOGIN_TIMEOUT)
        if asked:
            timings.append(("passwd old password check", time.monotonic() - sent,
                            LOGIN_TIMEOUT))
        check("passwd asks for the new password", asked)
        console.type(b"newsecret\n")
        check("passwd asks to retype the new password",
              console.wait_for(b"Retype new password: "))
        sent = time.monotonic()
        console.type(b"newsecret\n")
        updated = console.wait_for(b"password updated for alice", LOGIN_TIMEOUT)
        if updated:
            timings.append(("passwd new hash and write", time.monotonic() - sent,
                            LOGIN_TIMEOUT))
        check("passwd updates the password", updated)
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
        # The shipped iteration count: the fixtures and the hash passwd just wrote.
        hashes = shadow_hashes(console) or {}
        check("root can read all five shadow entries",
              set(hashes) == {b"root", b"alice", b"locked", b"expired", b"renew"})
        check("every stored hash uses 600,000 PBKDF2 iterations",
              bool(hashes) and all(h.lstrip(b"!").startswith(SHIPPED_HASH_PREFIX)
                                   for h in hashes.values()))
        check("alice's hash is the one passwd wrote, not the fixture",
              ALICE_FIXTURE_SALT not in hashes.get(b"alice", ALICE_FIXTURE_SALT))
        check("the shell survives reading /etc/shadow", console.wait_for(SHELL_PROMPT))
        # The shadow file the setuid passwd replaced (D-057 residual, D-083).
        check_shadow_metadata(console, "after alice's passwd")
        console.type(b"sloplog -u login -n 20\n")
        check("the journal records the unknown user",
              console.wait_for(b"unknown user for 'nosuchuser'", 10))
        check("the journal records the wrong password",
              console.wait_for(b"authentication failure for 'alice'", 10))
        check("the journal records the locked account",
              console.wait_for(b"account is locked for 'locked'", 10))
        check("the journal records the expired account",
              console.wait_for(b"account expired for 'expired'", 10))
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
    lines = [timing_line(accel, f"step {name}", seconds, deadline)
             for name, seconds, deadline in timings]
    if run_seconds is not None:
        lines.append(timing_line(accel, "whole run", run_seconds, TIMEOUT))
    for line in lines:
        print(line)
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
        f"timeouts: boot {TIMEOUT:g}s, login step {LOGIN_TIMEOUT:g}s, "
        f"failed login {FAILED_LOGIN_TIMEOUT:g}s\n"
        + "".join(line + "\n" for line in lines) +
        "checks: login prompt, unknown user, wrong password and two-second delay, "
        "locked account, correct login environment and passwd-backed id/whoami, "
        "home writable by its owner and private from another account, "
        "terminal, setuid passwd and cross-user refusal, two-second wrong-old-password "
        "delay, password change, root:root 0600 single-link "
        "shadow after passwd, logout, "
        "old/new password, root login, 600,000-iteration hashes in /etc/shadow, "
        "failure journal, poweroff\n"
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
