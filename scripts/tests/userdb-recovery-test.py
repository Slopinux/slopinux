#!/usr/bin/env python3
"""User-database trust, diagnostics and recovery on the real ext4 root (#61, #62).

Boot 1 (normal): root logs in; `slopuser check` passes. With the files root-owned on the
real root, a group-writable, hard-linked or non-root-owned /etc/passwd or /etc/shadow
(and a group-readable shadow) is refused by login and by the `user = alice` unit, each
with a clear diagnostic. Then /etc/passwd gets one truncated line; `slopuser check`
reports it as FILE:LINE and an edit through slopuser is refused.
Boot 2 (normal, damaged passwd): slopinit reports the unit's FILE:LINE on the console,
and root cannot log in (generic message). Nobody can log in, so the test cuts the
power, as an administrator would have to: an unclean end of the journaled ext4 root
(D-080), so the kernel replays the ext4 journal when boot 3 mounts it.
Boot 3 (slop.rescue): a root shell without login; the file is repaired with grep, chmod
and mv from the image, `slopuser check` passes. Two background jobs are left running
(one ignores SIGTERM and SIGHUP); the shell exits, slopinit stops both (SIGTERM, then
SIGKILL) and the boot continues to the login prompt; root logs in, neither job is
still running, and the journal holds login's FILE:LINE record.
Boot 4 (normal): root and alice log in and the per-user unit runs.
Boot 5 (slop.rescue): `kill -TERM 1` then exit powers off without starting units.
"""

import hashlib
import os
import re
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
# password check), FAILED_LOGIN_TIMEOUT a refused login. login prints "Login
# incorrect" before its fixed 2 s delay: a refusal at the getty prompt is timed to
# that line (without the delay), one run from the shell to login's exit status (with
# it; measured up to 6.6 s on the Mac, so 30 s by the rule). Empty values mean the
# default.
TIMEOUT = float(os.environ.get("TIMEOUT") or "210")
FAILED_LOGIN_TIMEOUT = float(os.environ.get("FAILED_LOGIN_TIMEOUT") or "30")
LOGIN_TIMEOUT = float(os.environ.get("LOGIN_TIMEOUT") or "25")
LABEL = os.environ.get("LABEL", "user database trust, diagnostics and recovery")
STAMP = datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%SZ") + f"-{os.getpid()}"
REPORT = BUILD / "reports" / f"userdb-recovery-{STAMP}.txt"
RUN_IMAGE = BUILD / f"userdb-recovery-{STAMP}.img"

LOGIN_PROMPT = b"login (ttyS0): "
SHELL_PROMPT = b"slopsh$ "
INCORRECT = b"Login incorrect\r\n"
BAD_LINE = b"/etc/passwd:3: expected 7 colon-separated fields"

checks = 0
failures = 0
# (what, seconds, deadline) per boot and per PBKDF2 step (from sending the password
# line to the result), printed and reported as qemu-timing: lines (D-081).
timings = []


def check(name, condition):
    global checks, failures
    checks += 1
    if condition:
        print(f"userdb-recovery-test: PASS: {name}")
    else:
        failures += 1
        print(f"userdb-recovery-test: FAIL: {name}", file=sys.stderr)
    return condition


class Console:
    """Serial console with a deadline; everything read is kept for the log."""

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

    def wait_for(self, needle, seconds=30.0):
        return self.wait_for_any([needle], seconds) is not None

    def wait_for_regex(self, pattern, seconds=30.0):
        end = min(time.monotonic() + seconds, self.deadline)
        open_console = True
        while True:
            match = pattern.search(self.output, self.seen)
            if match is not None:
                self.seen = match.end()
                return match
            remaining = end - time.monotonic()
            if not open_console or remaining <= 0:
                return None
            open_console = self.read(min(0.2, remaining))

    def since(self, mark):
        return self.output[mark:]

    def type(self, text):
        self.process.stdin.write(text)
        self.process.stdin.flush()


def choose_accelerator():
    """scripts/qemu-accel.sh's line, e.g. "tcg (/dev/kvm is absent)", or None."""
    result = subprocess.run([ROOT / "scripts" / "qemu-accel.sh"], capture_output=True,
                            text=True, check=False)
    if result.returncode != 0:
        print(f"userdb-recovery-test: {result.stderr.strip()}", file=sys.stderr)
        return None
    return result.stdout.strip()


ACCEL_LINE = None


def timing_line(accel, what, seconds, deadline):
    """One "qemu-timing:" line (D-081): what was measured, its time and its deadline."""
    return (f"qemu-timing: accel={accel} duration={seconds:.2f}s deadline={deadline:g}s "
            f"{LABEL}, {what}")


def start_qemu(image, extra_append=""):
    """Start a boot; it is cut off after TIMEOUT seconds."""
    append = ("root=/dev/vda rw rootfstype=ext4 rootwait init=/init "
              "console=ttyS0 panic=1")
    if extra_append:
        append += " " + extra_append
    started = time.monotonic()
    process = subprocess.Popen(
        [
            "qemu-system-x86_64",
            "-accel", ACCEL_LINE.split()[0],
            "-kernel", KERNEL,
            "-drive", f"file={image},format=raw,if=virtio,cache=writethrough",
            "-nographic",
            "-no-reboot",
            "-m", "256",
            "-append", append,
        ],
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        start_new_session=True,
    )
    console = Console(process, started + TIMEOUT)
    console.started = started
    return process, console


def kill_qemu(process):
    os.killpg(process.pid, signal.SIGTERM)
    try:
        process.wait(timeout=5)
    except subprocess.TimeoutExpired:
        os.killpg(process.pid, signal.SIGKILL)
        process.wait()


def finish(process, console, log_path, label, expect_powerdown=True):
    """Wait for a clean power-off (or cut the power) and keep the console log."""
    status = -1
    if expect_powerdown:
        check(f"{label} powers down", console.wait_for(b"reboot: Power down", 60))
        try:
            status = process.wait(timeout=max(1.0, console.deadline - time.monotonic()))
        except subprocess.TimeoutExpired:
            kill_qemu(process)
        check(f"{label} QEMU exits 0", status == 0)
    else:
        kill_qemu(process)
    timings.append((label, time.monotonic() - console.started, TIMEOUT))
    console.read(0.5)
    with open(log_path, "wb") as log:
        log.write(console.output)
    check(f"{label} has no kernel panic", b"Kernel panic" not in console.output)
    check(f"{label} has no restart", b"reboot: Restarting system" not in console.output)


def login(console, user, password, timing=None, step_deadline=None):
    """Log in at the getty prompt; True on a shell prompt, False when refused.
    step_deadline bounds the password check (LOGIN_TIMEOUT unless given)."""
    if step_deadline is None:
        step_deadline = LOGIN_TIMEOUT
    console.type(user + b"\n")
    if not console.wait_for(b"Password: ", LOGIN_TIMEOUT):
        return False
    time.sleep(0.2)
    sent = time.monotonic()
    console.type(password + b"\n")
    found = console.wait_for_any([INCORRECT, SHELL_PROMPT], step_deadline)
    if found is not None and timing is not None:
        timings.append((f"step {timing}", time.monotonic() - sent, step_deadline))
    return found == SHELL_PROMPT


def run(console, command, expected, timeout=30):
    """Type a command; True when `expected` appears. `expected` must not occur in the
    command itself: the line editor echoes (and redraws) what is typed."""
    mark = len(console.output)
    console.type(command + b"\n")
    ok = console.wait_for(expected, timeout)
    if expected != SHELL_PROMPT:
        console.wait_for(SHELL_PROMPT, timeout)
    return ok, console.since(mark)


def run_status(console, command, tag, timeout=30):
    """Run `command; echo TAG-status=$?`; return (exit status or None, output)."""
    mark = len(console.output)
    console.type(command + b"; echo " + tag + b"-status=$?\n")
    match = console.wait_for_regex(re.compile(re.escape(tag) + rb"-status=(\d+)\r\n"),
                                   timeout)
    console.wait_for(SHELL_PROMPT, timeout)
    return (int(match.group(1)) if match else None), console.since(mark)


def shell_login_refused(console, label, journal_reason):
    """login from the root shell (as getty runs it) must refuse root."""
    sent = time.monotonic()
    status, out = run_status(console, b"echo rootpw | /bin/login root", b"login",
                             FAILED_LOGIN_TIMEOUT)
    if status is not None:
        timings.append((f"step refused login ({label})", time.monotonic() - sent,
                        FAILED_LOGIN_TIMEOUT))
    check(f"login refuses root when {label}",
          status == 1 and b"Login incorrect" in out)
    check(f"login's console message stays generic when {label}",
          b"untrusted" not in out and b"/etc/" not in out)
    ok, out = run(console, b"/bin/sloplog -u login -n 1", journal_reason, 20)
    check(f"the journal names the reason when {label}", ok)


def unit_refused(console, label, expected):
    """A reload must re-resolve `user = alice` and fail with a diagnostic."""
    status, out = run_status(console, b"/bin/slopctl reload userdemo", b"reload", 30)
    check(f"the user = alice unit fails to reload when {label}",
          status == 0 and b"userdemo\tfailed" in out)
    check(f"slopinit logs the unit diagnostic when {label}",
          b"userdemo.conf: user 'alice' cannot be resolved: " + expected in out)


def unit_restored(console, label):
    run_status(console, b"/bin/slopctl reload userdemo", b"reload", 30)
    status, out = run_status(console, b"/bin/slopctl start userdemo", b"start", 30)
    ok, out2 = run(console, b"/bin/slopctl status userdemo", b"state=", 20)
    check(f"the unit runs again after {label}",
          status == 0 and ok and b"state=running" in out2)


def boot_one(image, log_path):
    process, console = start_qemu(image)
    check("boot 1 reaches the login prompt", console.wait_for(LOGIN_PROMPT, 120))
    if not check("root logs in on boot 1",
                 login(console, b"root", b"rootpw", "successful login (root, boot 1)")):
        finish(process, console, log_path, "boot 1", False)
        return False

    status, out = run_status(console, b"/bin/slopuser check", b"check", 30)
    check("slopuser check passes on the intact root",
          status == 0 and b"are valid" in out)
    ok, out = run(console, b"/bin/slopctl status userdemo", b"state=", 20)
    check("the per-user unit runs before the trust checks",
          ok and b"state=running" in out)

    # #61: unsafe ownership, permissions and links on the real, root-owned files.
    unsafe = [
        (b"chmod 664 /etc/passwd", b"chmod 644 /etc/passwd",
         "/etc/passwd is group-writable", b"/etc/passwd: untrusted file: writable",
         True),
        (b"ln /etc/passwd /root/passwd.link", b"rm /root/passwd.link",
         "/etc/passwd has a second hard link",
         b"/etc/passwd: untrusted file: more than one hard link", True),
        (b"chown 1000 /etc/passwd", b"chown 0 /etc/passwd",
         "/etc/passwd is not owned by root",
         b"/etc/passwd: untrusted file: not owned by root", True),
        (b"chmod 640 /etc/shadow", b"chmod 600 /etc/shadow",
         "/etc/shadow is group-readable",
         b"/etc/shadow: untrusted file: shadow is accessible", False),
        (b"ln /etc/shadow /root/shadow.link", b"rm /root/shadow.link",
         "/etc/shadow has a second hard link",
         b"/etc/shadow: untrusted file: more than one hard link", False),
    ]
    for make_unsafe, restore, label, reason, unit in unsafe:
        run(console, make_unsafe, SHELL_PROMPT, 15)
        shell_login_refused(console, label, reason)
        if unit:
            unit_refused(console, label, reason)
        status, out = run_status(console, b"/bin/slopuser check", b"check", 30)
        check(f"slopuser check reports it when {label}", status == 1 and reason in out)
        run(console, restore, SHELL_PROMPT, 15)
        if unit:
            unit_restored(console, label)

    status, out = run_status(console, b"echo rootpw | /bin/login root", b"login",
                             LOGIN_TIMEOUT)
    check("login accepts root again on the restored files", status == 0)

    # #62: a truncated line, as a crash mid-edit would leave it.
    run(console, b"echo mallory:x:1001 >> /etc/passwd", SHELL_PROMPT, 15)
    ok, out = run(console, b"/bin/grep -c mallory /etc/passwd", b"\r\n1\r\n", 15)
    damaged = check("the truncated line is in /etc/passwd", ok)
    status, out = run_status(console, b"/bin/slopuser check", b"check", 30)
    check("slopuser check reports the damaged line as FILE:LINE",
          status == 1 and BAD_LINE in out)
    status, out = run_status(console, b"/bin/slopuser add carol", b"add", 30)
    check("slopuser refuses to publish a passwd with the damaged line",
          status == 1 and b"refusing to write an invalid database: " + BAD_LINE in out)
    run(console, b"sync", SHELL_PROMPT, 15)
    console.type(b"/bin/slopctl poweroff\n")
    finish(process, console, log_path, "boot 1")
    # The later boots need the damaged passwd written in this boot; earlier failed
    # checks do not stop them.
    return damaged


def boot_two(image, log_path):
    process, console = start_qemu(image)
    check("boot 2 reaches the login prompt", console.wait_for(LOGIN_PROMPT, 120))
    check("slopinit names the damaged line on the console",
          b"user 'alice' cannot be resolved: " + BAD_LINE in console.output)
    mark = len(console.output)
    check("root cannot log in with the damaged passwd",
          not login(console, b"root", b"rootpw",
                    "refused login (root, damaged passwd, boot 2)",
                    FAILED_LOGIN_TIMEOUT))
    check("the console only says Login incorrect",
          INCORRECT in console.since(mark) and BAD_LINE not in console.since(mark))
    # The journal record is fsynced before login returns; give sloplogd time to write
    # it, then cut the power: no one can log in to shut down cleanly.
    check("the login prompt returns", console.wait_for(LOGIN_PROMPT, 30))
    time.sleep(5)
    finish(process, console, log_path, "boot 2", expect_powerdown=False)


def background_pid(console, command):
    """Start `command` (ending in &) in the shell; return the job's PID or None."""
    console.type(command + b"\n")
    console.wait_for(SHELL_PROMPT, 15)
    console.type(b"echo bg=$!\n")
    match = console.wait_for_regex(re.compile(rb"bg=(\d+)\r\n"), 15)
    console.wait_for(SHELL_PROMPT, 15)
    return int(match.group(1)) if match else None


def boot_three(image, log_path):
    process, console = start_qemu(image, "slop.rescue")
    check("rescue mode is announced", console.wait_for(b"slopinit: rescue mode", 120))
    check("rescue mode gives a shell without login",
          console.wait_for(SHELL_PROMPT, 60) and LOGIN_PROMPT not in console.output)
    ok, out = run(console, b"id -u", b"\r\n0\r\n", 15)
    check("the rescue shell runs as root", ok)
    # Boot 2 ended in a power cut; the console runs at a quiet log level, so the
    # kernel's replay line is read from the ring buffer.
    ok, out = run(console, b"dmesg | grep EXT4-fs", b"recovery complete", 15)
    check("boot 3 replays the ext4 journal after the power cut", ok)
    status, out = run_status(console, b"/bin/slopuser check", b"check", 30)
    check("slopuser check reports the damage in rescue mode",
          status == 1 and BAD_LINE in out)
    run(console, b"grep -v mallory /etc/passwd > /etc/passwd.new", SHELL_PROMPT, 15)
    run(console, b"chmod 644 /etc/passwd.new", SHELL_PROMPT, 15)
    run(console, b"mv /etc/passwd.new /etc/passwd", SHELL_PROMPT, 15)
    status, out = run_status(console, b"/bin/slopuser check", b"check", 30)
    check("slopuser check passes after the repair", status == 0 and b"are valid" in out)
    # Root processes started from the rescue shell must not outlive it (D-077): a plain
    # background job, and one that ignores SIGTERM and SIGHUP, so only SIGKILL ends it.
    # (The image links no `sleep` applet; Slopbox runs it by name.)
    plain = background_pid(console, b"/bin/slopbox sleep 1001 &")
    stubborn = background_pid(console, b"trap '' TERM HUP; /bin/slopbox sleep 1003 &")
    running = plain is not None and stubborn is not None
    for pid in (plain, stubborn):
        if pid is not None:
            status, out = run_status(console, b"test -d /proc/%d" % pid, b"alive", 15)
            running = running and status == 0
    check("both background jobs run before the rescue shell exits", running)
    console.type(b"exit\n")
    check("the boot continues when the rescue shell exits",
          console.wait_for(b"rescue shell exited with status 0; continuing the boot", 30))
    check("slopinit stops the processes the rescue shell left",
          console.wait_for(b"slopinit: rescue: stopping the processes the rescue shell "
                           b"left running", 15))
    check("a job that ignores SIGTERM gets SIGKILL",
          console.wait_for(b"sending SIGKILL", 15))
    ended = console.wait_for_regex(re.compile(rb"rescue: (\d+) leftover process\(es\) "
                                              rb"ended"), 15)
    check("slopinit reports both leftover jobs ended",
          ended is not None and int(ended.group(1)) >= 2)
    check("the login prompt follows the rescue shell", console.wait_for(LOGIN_PROMPT, 120))
    if check("root logs in after the repair", login(console, b"root", b"rootpw")):
        for label, pid in (("plain", plain), ("SIGTERM-ignoring", stubborn)):
            if pid is None:
                continue
            status, out = run_status(console, b"test -d /proc/%d" % pid, b"gone", 15)
            check(f"the {label} rescue job is not running in the normal boot",
                  status == 1)
        ok, out = run(console, b"/bin/sloplog -u login -n 20", BAD_LINE, 20)
        check("the journal holds login's FILE:LINE record from boot 2", ok)
        ok, out = run(console, b"/bin/slopctl status userdemo", b"state=", 20)
        check("the per-user unit runs after the repair", ok and b"state=running" in out)
        console.type(b"/bin/slopctl poweroff\n")
        finish(process, console, log_path, "boot 3")
    else:
        finish(process, console, log_path, "boot 3", False)


def boot_four(image, log_path):
    process, console = start_qemu(image)
    check("boot 4 reaches the login prompt", console.wait_for(LOGIN_PROMPT, 120))
    check("boot 4 has no unit configuration error",
          b"configuration error" not in console.output)
    check("boot 4 is not in rescue mode", b"rescue mode" not in console.output)
    if check("root logs in on boot 4", login(console, b"root", b"rootpw")):
        # The control socket is root-only, so the unit is checked from root's session.
        ok, out = run(console, b"/bin/slopctl status userdemo", b"state=", 20)
        check("the per-user unit runs on boot 4", ok and b"state=running" in out)
        console.type(b"logout\n")
        console.wait_for(LOGIN_PROMPT, 30)
    if check("alice logs in on boot 4", login(console, b"alice", b"secret")):
        ok, out = run(console, b"id", b"uid=1000(alice)", 15)
        check("id resolves alice through the repaired passwd", ok)
        console.type(b"logout\n")
        console.wait_for(LOGIN_PROMPT, 30)
    if login(console, b"root", b"rootpw"):
        console.type(b"/bin/slopctl poweroff\n")
        finish(process, console, log_path, "boot 4")
    else:
        check("root logs in again to power off", False)
        finish(process, console, log_path, "boot 4", False)


def boot_five(image, log_path):
    process, console = start_qemu(image, "slop.rescue")
    check("boot 5 starts the rescue shell", console.wait_for(SHELL_PROMPT, 120))
    run(console, b"kill -TERM 1", SHELL_PROMPT, 15)
    console.type(b"exit\n")
    finish(process, console, log_path, "boot 5")
    check("a SIGTERM from the rescue shell powers off without starting units",
          LOGIN_PROMPT not in console.output and
          b"boot complete" not in console.output)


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

    (BUILD / "logs").mkdir(parents=True, exist_ok=True)
    (BUILD / "reports").mkdir(parents=True, exist_ok=True)
    shutil.copy2(IMAGE, RUN_IMAGE)
    image_hash = hashlib.sha256(IMAGE.read_bytes()).hexdigest()
    logs = [BUILD / "logs" / f"userdb-recovery-boot{n}-{STAMP}.log" for n in range(1, 6)]
    started = time.monotonic()
    try:
        if boot_one(RUN_IMAGE, logs[0]):
            boot_two(RUN_IMAGE, logs[1])
            boot_three(RUN_IMAGE, logs[2])
            boot_four(RUN_IMAGE, logs[3])
            boot_five(RUN_IMAGE, logs[4])
        else:
            check("boots 2-5 run after boot 1 damaged /etc/passwd", False)
    finally:
        if RUN_IMAGE.exists():
            RUN_IMAGE.unlink()
    elapsed = time.monotonic() - started
    result = "PASS" if failures == 0 else "FAIL"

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
        report.write(f"elapsed: {elapsed:.0f}s\n")
        report.write(f"checks: {checks}\n")
        report.write(f"failures: {failures}\n")
        report.write(f"result: {result}\n")
        for path in logs:
            report.write(f"log: {path}\n")

    if failures:
        print(f"userdb-recovery-test: FAIL ({failures}/{checks}); report: {REPORT}",
              file=sys.stderr)
        return 1
    print(f"userdb-recovery-test: PASS ({checks} checks); report: {REPORT}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
