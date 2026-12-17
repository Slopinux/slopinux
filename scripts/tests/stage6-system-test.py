#!/usr/bin/env python3
"""Stage 6 #9: two-boot integration test on the real ext4 root image.

Boot 1 logs in as root, creates the second user and a journal record, then powers off.
Boot 2 requires a login (no root shell at the prompt), logs in as the created user and
as the baked-in user, checks passwd-backed id/whoami, a service running as a user, and
the boot-1 journal record through sloplog, then powers off.
"""

import hashlib
import os
import select
import shutil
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
IMAGE = Path(os.environ.get("IMAGE", BUILD / "stage6-root.img"))
if not IMAGE.is_absolute():
    IMAGE = ROOT / IMAGE
# Deadlines (D-081): TIMEOUT bounds each boot; LOGIN_TIMEOUT one PBKDF2 step (a
# password check or set), FAILED_LOGIN_TIMEOUT a refused login up to its result line,
# which comes before the fixed 2 s delay. The UBSan rule passes longer step deadlines.
# Empty values mean the default.
TIMEOUT = float(os.environ.get("TIMEOUT") or "180")
FAILED_LOGIN_TIMEOUT = float(os.environ.get("FAILED_LOGIN_TIMEOUT") or "25")
LOGIN_TIMEOUT = float(os.environ.get("LOGIN_TIMEOUT") or "25")
LABEL = os.environ.get("LABEL", "Stage 6 #9 two-boot system integration")
STAMP = datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%SZ") + f"-{os.getpid()}"
REPORT = BUILD / "reports" / f"stage6-system-{STAMP}.txt"
RUN_IMAGE = BUILD / f"stage6-system-{STAMP}.img"

LOGIN_PROMPT = b"login (ttyS0): "
SHELL_PROMPT = b"slopsh$ "
MARKER = b"boot1-persistence-marker"
# The shipped PBKDF2 cost (D-045): every stored hash must carry it.
SHIPPED_HASH_PREFIX = b"$pbkdf2-sha256$600000$"

checks = 0
failures = 0
# (what, seconds, deadline): each boot, and each PBKDF2 step from sending the
# password line to the result (D-081).
timings = []


def check(name, condition):
    global checks, failures
    checks += 1
    if condition:
        print(f"stage6-system-test: PASS: {name}")
    else:
        failures += 1
        print(f"stage6-system-test: FAIL: {name}", file=sys.stderr)


class Console:
    """Serial console with a deadline; everything read is kept for the report."""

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


def choose_accelerator():
    """scripts/qemu-accel.sh's line, e.g. "tcg (/dev/kvm is absent)", or None."""
    result = subprocess.run([ROOT / "scripts" / "qemu-accel.sh"], capture_output=True,
                            text=True, check=False)
    if result.returncode != 0:
        print(f"stage6-system-test: {result.stderr.strip()}", file=sys.stderr)
        return None
    return result.stdout.strip()


ACCEL_LINE = None


def timing_line(accel, what, seconds, deadline):
    """One "qemu-timing:" line (D-081): what was measured, its time and its deadline."""
    return (f"qemu-timing: accel={accel} duration={seconds:.2f}s deadline={deadline:g}s "
            f"{LABEL}, {what}")


def start_qemu(image, log_path, boot):
    log = open(log_path, "wb")
    process = subprocess.Popen(
        [
            "qemu-system-x86_64",
            "-accel", ACCEL_LINE.split()[0],
            "-kernel", KERNEL,
            "-drive", f"file={image},format=raw,if=virtio,cache=writethrough",
            "-nographic",
            "-no-reboot",
            "-m", "256",
            "-append",
            "root=/dev/vda rw rootfstype=ext4 rootwait init=/init "
            "console=ttyS0 panic=1",
        ],
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        start_new_session=True,
    )
    console = Console(process, time.monotonic() + TIMEOUT)
    console.started = time.monotonic()
    return process, log, console


def stop_qemu(process, log, console, expect_powerdown=True, label="boot"):
    """Wait for a clean end; kill QEMU if it overruns the deadline."""
    ok = True
    if expect_powerdown:
        if not console.wait_for(b"reboot: Power down", 60):
            ok = False
    try:
        status = process.wait(timeout=max(1.0, console.deadline - time.monotonic()))
    except subprocess.TimeoutExpired:
        ok = False
        os.killpg(process.pid, signal.SIGTERM)
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            os.killpg(process.pid, signal.SIGKILL)
            process.wait()
        status = -1
    timings.append((label, time.monotonic() - console.started, TIMEOUT))
    log.write(console.output)
    log.close()
    check(f"{label} QEMU exits 0", status == 0)
    check(f"{label} has no kernel panic", b"Kernel panic" not in console.output)
    check(f"{label} has no panic/restart", b"reboot: Restarting system" not in console.output)
    return ok


def login(console, user, password, expect_prompt=True, timing=None):
    """Log in; return True on a shell prompt, False on a refused login."""
    console.type(user + b"\n")
    if not console.wait_for(b"Password: ", LOGIN_TIMEOUT):
        return False
    time.sleep(0.1)
    sent = time.monotonic()
    console.type(password + b"\n")
    found = console.wait_for_any([b"Login incorrect\r\n", SHELL_PROMPT], LOGIN_TIMEOUT)
    if found is not None and timing is not None:
        timings.append((f"step {timing}", time.monotonic() - sent, LOGIN_TIMEOUT))
    if found == b"Login incorrect\r\n":
        if expect_prompt:
            console.wait_for(LOGIN_PROMPT, 15)
        return False
    return found == SHELL_PROMPT


def run_command(console, command, expected, timeout=30):
    console.type(command + b"\n")
    return console.wait_for(expected, timeout)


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


def boot_one(image, log_path):
    process, log, console = start_qemu(image, log_path, 1)
    check("boot 1 reaches the login prompt", console.wait_for(LOGIN_PROMPT, 90))
    check("boot 1 does not give a shell before login",
          SHELL_PROMPT not in console.output)

    check("root can log in on boot 1",
          login(console, b"root", b"rootpw", timing="successful login (root, boot 1)"))
    if failures:
        stop_qemu(process, log, console, False, "boot 1")
        return False

    start = len(console.output)
    console.type(b"stat /root; stat /home; stat /home/alice; "
                 b"printf '%s-%s\\n' home end\n")
    done = console.wait_for(b"home-end\r\n", 15)
    out = console.output[start:console.seen]
    root_out, _, rest = out.partition(b"  File: /home\r\n")
    home_out, _, alice_out = rest.partition(b"  File: /home/alice\r\n")
    check("/root is root-only mode 0700",
          done and b"  File: /root\r\n" in root_out and
          b"  Mode: (0700)" in root_out and b"  Uid: 0 Gid: 0\r\n" in root_out)
    check("/home is root:root mode 0755",
          done and b"  Mode: (0755)" in home_out and
          b"  Uid: 0 Gid: 0\r\n" in home_out)
    check("/home/alice is alice-only mode 0700",
          done and b"  Mode: (0700)" in alice_out and
          b"  Uid: 1000 Gid: 1000\r\n" in alice_out)

    check("the per-user service starts in boot 1",
          run_command(console, b"/bin/slopctl status userdemo\n",
                      b"state=running", 20))
    check("the per-user service wrote an alice identity file",
          run_command(console, b"cat /home/alice/userdemo-id\n",
                      b"uid=1000(alice)", 15))

    check("boot 1 creates user bob",
          run_command(console, b"/bin/slopuser add bob\n", b"added bob", 30))
    sent = time.monotonic()
    updated = run_command(console,
                          b"{ echo bobsecret; echo bobsecret; } | "
                          b"/bin/slopuser passwd bob\n",
                          b"password updated for bob", LOGIN_TIMEOUT)
    if updated:
        timings.append(("step slopuser passwd (new hash and write)",
                        time.monotonic() - sent, LOGIN_TIMEOUT))
    check("boot 1 sets bob's password through a pipe", updated)
    check("boot 1 returns to the shell after slopuser passwd",
          console.wait_for(SHELL_PROMPT, 15))
    hashes = shadow_hashes(console) or {}
    check("boot 1 /etc/shadow holds root, alice and bob",
          set(hashes) == {b"root", b"alice", b"bob"})
    check("every stored hash uses 600,000 PBKDF2 iterations",
          bool(hashes) and all(h.lstrip(b"!").startswith(SHIPPED_HASH_PREFIX)
                               for h in hashes.values()))
    check("boot 1 writes the journal marker",
          run_command(console,
                      b"/bin/stage6-journal-record stage6boot "
                      b"boot1-persistence-marker\n",
                      b"recorded stage6boot: boot1-persistence-marker", 30))
    check("the journal writer returns to the shell", console.wait_for(SHELL_PROMPT, 15))
    console.type(b"/bin/slopctl poweroff\n")
    ok = stop_qemu(process, log, console, True, "boot 1")
    return ok


def boot_two(image, log_path):
    process, log, console = start_qemu(image, log_path, 2)
    check("boot 2 reaches the login prompt", console.wait_for(LOGIN_PROMPT, 90))
    check("boot 2 does not give a shell before login",
          SHELL_PROMPT not in console.output)

    # A command typed at the login prompt is a user name, not a root shell.
    console.type(b"id\n")
    check("boot 2 treats a command as a login name",
          console.wait_for(b"Password: ", 15))
    time.sleep(0.2)
    sent = time.monotonic()
    console.type(b"wrong\n")
    refused = console.wait_for(b"Login incorrect\r\n", FAILED_LOGIN_TIMEOUT)
    if refused:
        timings.append(("step failed login (unknown user 'id')", time.monotonic() - sent,
                        FAILED_LOGIN_TIMEOUT))
    check("boot 2 refuses a command at the login prompt", refused)
    check("boot 2 returns to the login prompt",
          console.wait_for(LOGIN_PROMPT, 15))

    check("bob can log in with the boot-1 password",
          login(console, b"bob", b"bobsecret", timing="successful login (bob, boot 2)"))
    check("id resolves bob through /etc/passwd",
          run_command(console, b"id\n", b"uid=1001(bob)", 15) and
          console.wait_for(b"gid=1001(bob)", 15))
    check("whoami prints bob", run_command(console, b"whoami\n", b"bob\r\n", 15))
    check("bob's home is bob-only mode 0700",
          run_command(console, b"stat /home/bob\n", b"Mode: (0700)", 15) and
          console.wait_for(b"Uid: 1001 Gid: 1001\r\n", 15))
    check("bob can create and read a private file",
          run_command(console, b"echo bob-private > /home/bob/private && "
                                b"cat /home/bob/private\n",
                      b"bob-private\r\n", 15) and
          console.wait_for(SHELL_PROMPT, 15))
    # The setuid passwd on the persistent root, run by an ordinary user (D-083).
    console.type(b"passwd\n")
    check("passwd asks bob for the old password",
          console.wait_for(b"Current password: ", 15))
    console.type(b"bobsecret\n")
    check("passwd asks bob for a new password",
          console.wait_for(b"New password: ", LOGIN_TIMEOUT))
    console.type(b"bobsecret2\n")
    check("passwd asks bob to retype it", console.wait_for(b"Retype new password: ", 15))
    sent = time.monotonic()
    console.type(b"bobsecret2\n")
    updated = console.wait_for(b"password updated for bob", LOGIN_TIMEOUT)
    if updated:
        timings.append(("step passwd (new hash and write, bob, boot 2)",
                        time.monotonic() - sent, LOGIN_TIMEOUT))
    check("bob changes his own password with passwd", updated)
    check("bob's shell survives passwd", console.wait_for(SHELL_PROMPT, 15))
    check("bob cannot read alice's home",
          run_command(console, b"cat /home/alice/userdemo-id\n",
                      b"Permission denied\r\n", 15))
    console.type(b"logout\n")
    check("bob's logout returns to the login prompt",
          console.wait_for(LOGIN_PROMPT, 15))

    check("the baked-in second user can log in",
          login(console, b"alice", b"secret"))
    check("the per-user service wrote its identity as alice",
          run_command(console, b"cat /home/alice/userdemo-id\n",
                      b"uid=1000(alice)", 15))
    check("id resolves alice through /etc/passwd",
          run_command(console, b"id\n", b"uid=1000(alice)", 15) and
          console.wait_for(b"gid=1000(alice)", 15))
    check("whoami prints alice", run_command(console, b"whoami\n", b"alice\r\n", 15))
    check("alice cannot list bob's home",
          run_command(console, b"ls /home/bob\n", b"Permission denied\r\n", 15))
    check("alice cannot read bob's private file",
          run_command(console, b"cat /home/bob/private\n",
                      b"Permission denied\r\n", 15))
    console.type(b"logout\n")
    check("alice's logout returns to the login prompt",
          console.wait_for(LOGIN_PROMPT, 15))

    check("root can log in on boot 2", login(console, b"root", b"rootpw"))
    start = len(console.output)
    console.type(b"stat /etc/shadow; ls -a /etc; printf '%s-%s\\n' meta end\n")
    done = console.wait_for(b"meta-end\r\n", 15)
    out = console.output[start:console.seen]
    check("/etc/shadow is root:root after bob's passwd",
          done and b"Uid: 0 Gid: 0\r\n" in out)
    check("/etc/shadow has mode 0600 after bob's passwd", done and b"Mode: (0600)" in out)
    check("/etc/shadow has one link after bob's passwd", done and b"Links: 1\r\n" in out)
    check("no temporary database file is left in /etc",
          done and b".tmp." not in out and b".slopuser.intent" not in out)
    check("the shell survives the metadata check", console.wait_for(SHELL_PROMPT, 15))
    check("sloplog returns the boot-1 journal record",
          run_command(console, b"/bin/sloplog -u stage6boot -n 10\n", MARKER, 20))
    check("sloplog shows the per-user service identity",
          run_command(console, b"/bin/sloplog -u userdemo -n 10\n",
                      b"uid=1000(alice)", 20))
    check("the boot-1 marker is the record, not boot-2 state",
          b"boot1-persistence-marker" in console.output)
    console.type(b"/bin/slopctl poweroff\n")
    ok = stop_qemu(process, log, console, True, "boot 2")
    return ok


def main():
    if not KERNEL or not Path(KERNEL).is_file():
        check(f"kernel not found: '{KERNEL}' (set KERNEL=/path/to/bzImage)", False)
        return 1
    if not IMAGE.is_file():
        check(f"root image not found: {IMAGE}", False)
        return 1
    if shutil.which("qemu-system-x86_64") is None:
        check("qemu-system-x86_64 not found", False)
        return 1
    global ACCEL_LINE
    ACCEL_LINE = choose_accelerator()
    if ACCEL_LINE is None:
        check("scripts/qemu-accel.sh chooses an accelerator", False)
        return 1

    BUILD.mkdir(parents=True, exist_ok=True)
    (BUILD / "logs").mkdir(parents=True, exist_ok=True)
    (BUILD / "reports").mkdir(parents=True, exist_ok=True)
    shutil.copy2(IMAGE, RUN_IMAGE)
    image_hash = hashlib.sha256(IMAGE.read_bytes()).hexdigest()

    log1 = BUILD / "logs" / f"stage6-system-boot1-{STAMP}.log"
    log2 = BUILD / "logs" / f"stage6-system-boot2-{STAMP}.log"
    try:
        boot1 = boot_one(RUN_IMAGE, log1)
        boot2 = False
        if boot1:
            boot2 = boot_two(RUN_IMAGE, log2)
        else:
            check("boot 2 runs after a successful boot 1", False)
        result = "PASS" if failures == 0 else "FAIL"
    finally:
        if RUN_IMAGE.exists():
            RUN_IMAGE.unlink()

    lines = [timing_line(ACCEL_LINE.split()[0], what, seconds, deadline)
             for what, seconds, deadline in timings]
    for line in lines:
        print(line)
    with REPORT.open("w") as report:
        report.write(f"test: {LABEL}\n")
        report.write(f"when: {STAMP}\n")
        report.write(f"kernel: {KERNEL}\n")
        report.write(f"image: {IMAGE}\n")
        report.write(f"image sha256: {image_hash}\n")
        report.write(f"timeout: {TIMEOUT:g}s per boot, login step {LOGIN_TIMEOUT:g}s, "
                     f"failed login {FAILED_LOGIN_TIMEOUT:g}s\n")
        report.write(f"accelerator: {ACCEL_LINE}\n")
        for line in lines:
            report.write(line + "\n")
        report.write(f"checks: {checks}\n")
        report.write(f"failures: {failures}\n")
        report.write(f"result: {result}\n")
        report.write(f"log 1: {log1}\n")
        report.write(f"log 2: {log2}\n")

    if failures:
        print(f"stage6-system-test: FAIL ({failures}/{checks}); report: {REPORT}",
              file=sys.stderr)
        return 1
    print(f"stage6-system-test: PASS ({checks} checks); report: {REPORT}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
