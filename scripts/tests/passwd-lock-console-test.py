#!/usr/bin/env python3
"""Test caller signal denial and root-controlled recovery of real passwd in QEMU."""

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
INITRAMFS = Path(os.environ.get("INITRAMFS", BUILD / "passwd-lock-initramfs.cpio"))
if not INITRAMFS.is_absolute():
    INITRAMFS = ROOT / INITRAMFS
TIMEOUT = float(os.environ.get("TIMEOUT") or "540")
LOGIN_TIMEOUT = float(os.environ.get("LOGIN_TIMEOUT") or "25")
FAILED_LOGIN_TIMEOUT = float(os.environ.get("FAILED_LOGIN_TIMEOUT") or "25")
STOP_TIMEOUT = float(os.environ.get("STOP_TIMEOUT") or "90")
EDIT_TIMEOUT = float(os.environ.get("EDIT_TIMEOUT") or "90")
LABEL = os.environ.get("LABEL", "passwd lock-holder protection (make run-test-passwd-lock)")
STAMP = datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%SZ") + f"-{os.getpid()}"
REPORT = BUILD / "reports" / f"passwd-lock-{STAMP}.txt"
LOG = BUILD / "logs" / f"passwd-lock-{STAMP}.log"

PROMPT = b"login (ttyS0): "
SHELL_PROMPT = b"slopsh$ "
CHECKS = 0
FAILURES = 0
TIMINGS = []
ACCEL_LINE = "unknown"
CONSOLE_OUTPUT = b""
RUN_SECONDS = None
MARKER_SEQ = 0


def check(name, condition):
    global CHECKS, FAILURES
    CHECKS += 1
    if condition:
        print(f"passwd-lock-test: PASS: {name}")
    else:
        FAILURES += 1
        print(f"passwd-lock-test: FAIL: {name}", file=sys.stderr)


class Console:
    """QEMU serial console: everything read is kept; waits search from `seen`."""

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
            chunk = os.read(self.process.stdout.fileno(), 16384)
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
                return index
            remaining = end - time.monotonic()
            if not open_console or remaining <= 0:
                return -1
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


def record_timing(what, seconds, deadline):
    TIMINGS.append((what, seconds, deadline))


def parse_line(line):
    """Parse 'key=value' fields of a passwd-lock-probe line."""
    fields = {}
    parts = line.strip().split()
    for token in parts[2:]:
        if "=" in token:
            key, value = token.split("=", 1)
            fields[key] = value
    return fields


def next_line(console, index):
    """The complete line starting at `index`, consuming it from `seen`."""
    end = console.output.find(b"\n", index)
    if end < 0:
        console.read(0.5)
        end = console.output.find(b"\n", index)
    if end < 0:
        return None
    console.seen = max(console.seen, end + 1)
    return console.output[index:end].strip().decode("utf-8", "replace")


def wait_probe(console, kind, timeout=30.0):
    needle = f"passwd-lock-probe: {kind}".encode()
    index = console.wait_for(needle, timeout)
    if index < 0:
        return None
    line = next_line(console, index)
    if line is None:
        return None
    return parse_line(line)


def run_command(console, command, timeout=30.0):
    """Run a shell command and wait for a marker that is not in the echoed input."""
    global MARKER_SEQ
    MARKER_SEQ += 1
    word = f"marker{MARKER_SEQ}"
    marker = f"{word}-end".encode()
    console.type(command + f"; printf '%s-%s\\n' {word} end\n".encode())
    index = console.wait_for(marker + b"\r\n", timeout)
    return index >= 0


def run_command_capture(console, command, timeout=30.0):
    """Run a command; return (ok, output between command echo and marker)."""
    global MARKER_SEQ
    MARKER_SEQ += 1
    word = f"marker{MARKER_SEQ}"
    marker = f"{word}-end".encode()
    before = len(console.output)
    console.type(command + f"; printf '%s-%s\\n' {word} end\n".encode())
    index = console.wait_for(marker + b"\r\n", timeout)
    if index < 0:
        return False, b""
    return True, console.output[before:index]


def login(console, user, password, timing=None, expect_prompt=True):
    started = time.monotonic()
    console.type(user + b"\n")
    if console.wait_for(b"Password: ", 20) < 0:
        return False, time.monotonic() - started
    time.sleep(0.1)
    console.type(password + b"\n")
    found = console.wait_for_any([b"Login incorrect\r\n", SHELL_PROMPT],
                                 max(LOGIN_TIMEOUT, FAILED_LOGIN_TIMEOUT))
    elapsed = time.monotonic() - started
    if timing is not None:
        record_timing(timing, elapsed, LOGIN_TIMEOUT)
    if found == SHELL_PROMPT:
        return None, elapsed
    if found == b"Login incorrect\r\n":
        if expect_prompt and console.wait_for(PROMPT, 15) < 0:
            return False, elapsed
        return True, elapsed
    return False, elapsed


def stop_scenario(console, stage, old_password, new_password, *, miss_first=False):
    """Start a background stop and return the parsed stopped line or None."""
    action = "stop-retry" if miss_first else "stop"
    console.type(f"/bin/passwd-lock-probe {action} {stage} {old_password} "
                 f"{new_password} &\n".encode())
    started = time.monotonic()
    if stage != "prompt":
        permission = wait_probe(console, "permission", STOP_TIMEOUT)
        if miss_first:
            check("staged retry recovered from a stopped child after rename",
                  permission is not None and permission.get("late_retry") == "1")
        check(f"alice cannot SIGSTOP the {stage} holder",
              permission is not None and permission.get("denied") == "1")
    fields = wait_probe(console, "stopped", STOP_TIMEOUT)
    elapsed = time.monotonic() - started
    if fields is not None:
        record_timing(f"stop {stage}", elapsed, STOP_TIMEOUT)
    return fields


def send_signal(console, pid, signal_name):
    console.type(f"kill -{signal_name} {pid}\n".encode())
    return wait_probe(console, "done", STOP_TIMEOUT)


def wait_edit(console, old_password, new_password):
    started = time.monotonic()
    console.type(f"/bin/passwd-lock-probe try-edit {old_password} "
                 f"{new_password}\n".encode())
    fields = wait_probe(console, "edit", EDIT_TIMEOUT)
    elapsed = time.monotonic() - started
    if fields is not None:
        record_timing(f"edit {old_password}->{new_password}", elapsed,
                      EDIT_TIMEOUT)
    return fields, elapsed


def expect_fields(prefix, fields, **expected):
    if fields is None:
        check(f"{prefix}: probe line present", False)
        return
    for key, value in expected.items():
        if key in ("state",):
            actual = fields.get(key)
        else:
            try:
                actual = int(fields.get(key, "missing"))
            except ValueError:
                actual = fields.get(key)
        check(f"{prefix}: {key}={value}", actual == value)


def start_qemu():
    global ACCEL_LINE
    try:
        ACCEL_LINE = subprocess.check_output(
            [ROOT / "scripts" / "qemu-accel.sh"], text=True).strip()
    except subprocess.SubprocessError as error:
        check(f"accelerator choice failed: {error}", False)
        return None
    process = subprocess.Popen(
        [
            "qemu-system-x86_64",
            "-accel", ACCEL_LINE.split()[0],
            "-smp", "2",
            "-kernel", KERNEL,
            "-initrd", str(INITRAMFS),
            "-nographic",
            "-no-reboot",
            "-m", "256",
            "-append", "console=ttyS0 panic=1",
        ],
        cwd=ROOT, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT, start_new_session=True)
    console = Console(process, time.monotonic() + TIMEOUT)
    return process, console


def run():
    global CONSOLE_OUTPUT, RUN_SECONDS
    if not KERNEL or not Path(KERNEL).is_file():
        check(f"kernel not found: '{KERNEL}' (set KERNEL=/path/to/bzImage)", False)
        return 1
    if not INITRAMFS.is_file():
        check(f"initramfs not found: {INITRAMFS}", False)
        return 1
    started = time.monotonic()
    started_qemu = start_qemu()
    if started_qemu is None:
        return 1
    process, console = started_qemu
    try:
        check("the login prompt appears", console.wait_for(PROMPT, 60) >= 0)
        if FAILURES:
            return 1

        # Root session: verify the setuid binary, enlarge shadow for observable
        # transaction stages.
        failed, _ = login(console, b"root", b"rootpw", "successful login (root)")
        check("root can log in", failed is None)
        if failed is not None:
            return 1
        ok, out = run_command_capture(console, b"stat /bin/passwd", 15)
        check("/bin/passwd is the real setuid-root binary (mode 4755, 0:0)",
              ok and b"Mode: (4755)" in out and b"Uid: 0 Gid: 0" in out)
        console.type(b"/bin/passwd-lock-probe grow-shadow 37000\n")
        grow = wait_probe(console, "grow", 30)
        check("the test enlarges /etc/shadow below the 1 MiB parser limit",
              grow is not None and 900000 < int(grow.get("size", "0")) < 1048576)
        console.type(b"logout\n")
        check("logout from root returns to the login prompt",
              console.wait_for(PROMPT, 15) >= 0)

        failed, _ = login(console, b"alice", b"secret",
                          "successful login (alice)")
        check("alice can log in", failed is None)
        if failed is not None:
            return 1

        # ---- prompt stage: stop before the lock; another edit succeeds ----------------
        stopped = stop_scenario(console, "prompt", "secret", "discarded")
        expect_fields(
            "prompt stop", stopped, state="T", missing=0, lock=0, temp=0,
            temp_read=0, shadow_changed=0, mem_open=0)
        check("the caller stops the real setuid passwd before it takes the lock",
              stopped is not None and stopped.get("state") == "T" and
              stopped.get("lock") == "0")
        prompt_pid = stopped.get("pid") if stopped else None
        if prompt_pid is not None:
            ok, out = run_command_capture(console, b"id", 15)
            check("readers still resolve alice while passwd is stopped at the prompt",
                  ok and b"uid=1000(alice) gid=1000(alice)" in out)
            ok, out = run_command_capture(console, b"whoami", 15)
            check("whoami still prints alice while passwd is stopped at the prompt",
                  ok and b"alice\r\n" in out)
            ok, out = run_command_capture(console, b"cat /etc/passwd", 15)
            check("the passwd database is readable while passwd is stopped at the prompt",
                  ok and b"alice:x:1000:1000:" in out)
        edit, elapsed = wait_edit(console, "secret", "otherpass")
        expect_fields(
            "prompt concurrent edit", edit, exited=1, code=0, timed_out=0,
            updated=1, lock_timeout=0, changed=0, authfail=0,
            shadow_changed=1)
        check("a concurrent edit succeeds while passwd is stopped at its prompt",
              edit is not None and edit.get("updated") == "1" and
              edit.get("lock_timeout") == "0")
        if prompt_pid is not None:
            done = send_signal(console, prompt_pid, "KILL")
            expect_fields(
                "prompt kill", done, exited=0, signaled=1, sig=9, lock=0,
                temp=0, updated=0)
            check("SIGKILL of the prompt-stopped passwd leaves no temp file",
                  done is not None and done.get("temp") == "0")

        # ---- prompt stage: continue completes the change after no concurrent edit ---
        stopped = stop_scenario(console, "prompt", "otherpass", "promptpass")
        expect_fields(
            "prompt stop (continue)", stopped, state="T", lock=0, temp=0,
            shadow_changed=0, mem_open=0)
        if stopped is not None:
            done = send_signal(console, stopped["pid"], "CONT")
            expect_fields(
                "prompt continue", done, exited=1, code=0, signaled=0,
                updated=1, lock=0, temp=0, shadow_changed=1)
            check("SIGCONT at the prompt completes the password change",
                  done is not None and done.get("updated") == "1" and
                  done.get("code") == "0")

        # Root can still freeze a transaction for deterministic recovery tests.
        # The probe always runs passwd as alice, then tests her signal permission.
        console.type(b"logout\n")
        check("alice logs out", console.wait_for(PROMPT, 15) >= 0)
        failed, _ = login(console, b"root", b"rootpw", "root supervisor")
        check("root can supervise the lock tests", failed is None)
        if failed is not None:
            return 1

        stopped = stop_scenario(console, "verify", "promptpass", "promptpass")
        expect_fields("pending verification", stopped, state="T", lock=0,
                      shadow_changed=0)
        if stopped is not None:
            done = send_signal(console, stopped["pid"], "CONT")
            expect_fields("verification resumes", done, exited=1, code=0, updated=1)
            ok, out = run_command_capture(
                console, b"printf 'rootpw\\nrootpw\\n' | passwd root", 30)
            check("root can change another account after the denied stop",
                  ok and b"password updated for root" in out)

        # ---- locked stage: waiter times out, SIGCONT completes ----------------------
        stopped = stop_scenario(console, "locked", "promptpass", "lockedpass")
        expect_fields(
            "locked stop", stopped, state="T", missing=0, lock=1, temp=0,
            temp_size=0, shadow_changed=0, mem_open=0)
        check("the real passwd stops while holding the lock before staging",
              stopped is not None and stopped.get("lock") == "1" and
              stopped.get("temp") == "0" and
              stopped.get("shadow_changed") == "0")
        locked_pid = stopped.get("pid") if stopped else None
        locked_inode = stopped.get("old_inode") if stopped else None
        if locked_pid is not None:
            ok, out = run_command_capture(console, b"/bin/passwd-lock-probe as-alice cat /etc/passwd", 15)
            check("readers work while a stopped holder holds the lock",
                  ok and b"alice:x:1000:1000:" in out)
            edit, _ = wait_edit(console, "promptpass", "waiterpass")
            expect_fields(
                "locked concurrent edit timeout", edit, exited=1, code=1,
                timed_out=0, updated=0, lock_timeout=1, changed=0,
                authfail=0, shadow_changed=0)
            check("a concurrent edit gives up after the 10 s lock timeout",
                  edit is not None and edit.get("lock_timeout") == "1" and
                  int(edit.get("elapsed_ms", "0")) >= 9000)
            if locked_inode is not None:
                console.type(f"/bin/passwd-lock-probe as-alice /bin/passwd-lock-probe inspect {locked_pid} "
                             f"{locked_inode}\n".encode())
                inspect = wait_probe(console, "inspect", 10)
                expect_fields(
                    "inspect locked holder", inspect, state="T", missing=0,
                    lock=1, temp=0, shadow_changed=0, mem_open=0)
            console.type(b"slopuser groupadd lockwait 3456 &\n")
            time.sleep(0.3)
            done = send_signal(console, locked_pid, "CONT")
            ok, groups = run_command_capture(console, b"wait; cat /etc/group", 15)
            check("a waiting root edit succeeds after the protected change",
                  ok and b"lockwait:x:3456:" in groups)
            expect_fields(
                "locked continue", done, exited=1, code=0, signaled=0,
                updated=1, lock=0, temp=0, shadow_changed=1)
            check("SIGCONT at the locked stage completes the change",
                  done is not None and done.get("updated") == "1")

        # ---- locked stage: SIGKILL leaves the old password and no temp --------------
        stopped = stop_scenario(console, "locked", "lockedpass", "lockedkill")
        expect_fields(
            "locked stop (kill)", stopped, state="T", lock=1, temp=0,
            shadow_changed=0)
        if stopped is not None:
            done = send_signal(console, stopped["pid"], "KILL")
            expect_fields(
                "locked kill", done, exited=0, signaled=1, sig=9, lock=0,
                temp=0, shadow_changed=0, updated=0)
            check("SIGKILL before staging leaves the old password in place",
                  done is not None and done.get("shadow_changed") == "0" and
                  done.get("temp") == "0")

        # ---- staged stage: waiter timeout, root inspect + login, kill, cleanup ------
        # Force both a completed change (#336) and a late SIGSTOP (#451).
        stopped = stop_scenario(console, "staged", "lockedpass", "stagedpass",
                                miss_first=True)
        expect_fields(
            "staged stop", stopped, state="T", missing=0, lock=1, temp=1,
            temp_uid=0, temp_mode=600, temp_read=0, shadow_changed=0,
            mem_open=0)
        check("the stopped holder has one root-owned staged shadow file (0600)",
              stopped is not None and stopped.get("lock") == "1" and
              stopped.get("temp") == "1" and
              int(stopped.get("temp_size", "0")) > 0 and
              stopped.get("temp_uid") == "0" and
              stopped.get("temp_mode") == "600")
        staged_pid = stopped.get("pid") if stopped else None
        staged_inode = stopped.get("old_inode") if stopped else None
        if staged_pid is not None:
            ok, out = run_command_capture(console, b"/bin/passwd-lock-probe as-alice id", 15)
            check("readers work while the staged shadow file exists",
                  ok and b"uid=1000(alice) gid=1000(alice)" in out)
            ok, out = run_command_capture(console, b"/bin/passwd-lock-probe as-alice cat /etc/shadow", 15)
            check("alice still cannot read /etc/shadow while passwd is stopped",
                  ok and b"Permission denied" in out)
            console.type(b"/bin/passwd-lock-probe as-alice passwd root\n")
            check("alice still cannot change another user's password",
                  console.wait_for(b"only root may change another user's password", 15) >= 0)
            check("the shell survives the refused cross-user passwd",
                  console.wait_for(SHELL_PROMPT, 15) >= 0)
            edit, _ = wait_edit(console, "lockedpass", "waiter2")
            expect_fields(
                "staged concurrent edit timeout", edit, exited=1, code=1,
                timed_out=0, updated=0, lock_timeout=1, changed=0,
                authfail=0, shadow_changed=0)
            check("a concurrent edit gives up after the 10 s lock timeout at staged",
                  edit is not None and edit.get("lock_timeout") == "1" and
                  int(edit.get("elapsed_ms", "0")) >= 9000)
            if staged_inode is not None:
                console.type(f"/bin/passwd-lock-probe inspect {staged_pid} "
                             f"{staged_inode} stagedpass\n".encode())
                root_inspect = wait_probe(console, "inspect", 10)
                console.type(b"/bin/passwd-lock-probe login-check alice lockedpass\n")
                login_fields = wait_probe(console, "login", 30)
                expect_fields(
                    "root inspect of staged holder", root_inspect, state="T",
                    missing=0, lock=1, temp=1, temp_uid=0, temp_mode=600,
                    temp_read=1, temp_secret=0, shadow_changed=0)
                check("root can read the staged shadow file and it contains no "
                      "plaintext password",
                      root_inspect is not None and
                      root_inspect.get("temp_read") == "1" and
                      root_inspect.get("temp_secret") == "0" and
                      int(root_inspect.get("temp_size", "0")) > 0)
                expect_fields(
                    "login while lock is held", login_fields, exited=1,
                    code=0, signaled=0, ok=1, uid=1, incorrect=0)
                check("the real /bin/login authenticates and starts alice's shell "
                      "while the lock is held",
                      login_fields is not None and
                      login_fields.get("ok") == "1" and
                      login_fields.get("uid") == "1")
            done = send_signal(console, staged_pid, "KILL")
            expect_fields(
                "staged kill", done, exited=0, signaled=1, sig=9, lock=0,
                temp=1, shadow_changed=0, updated=0)
            check("SIGKILL before the rename leaves the old hash and the staged file",
                  done is not None and done.get("temp") == "1" and
                  done.get("shadow_changed") == "0")
            edit, _ = wait_edit(console, "lockedpass", "afterkill")
            expect_fields(
                "edit after staged kill", edit, exited=1, code=0, timed_out=0,
                updated=1, lock_timeout=0, changed=0, authfail=0,
                shadow_changed=1)
            check("the next edit succeeds with the old password and removes the "
                  "stale staged file",
                  edit is not None and edit.get("updated") == "1")
            console.type(b"/bin/passwd-lock-probe inspect 0 0 x\n")
            after = wait_probe(console, "inspect", 10)
            expect_fields(
                "stale temp removed", after, lock=0, temp=0, missing=1)

        # ---- staged stage: SIGCONT completes and removes the staged file ------------
        stopped = stop_scenario(console, "staged", "afterkill", "stagedcont")
        expect_fields(
            "staged stop (continue)", stopped, state="T", lock=1, temp=1,
            shadow_changed=0)
        if stopped is not None:
            done = send_signal(console, stopped["pid"], "CONT")
            expect_fields(
                "staged continue", done, exited=1, code=0, signaled=0,
                updated=1, lock=0, temp=0, shadow_changed=1)
            check("SIGCONT at the staged stage completes the change and removes "
                  "the staged file",
                  done is not None and done.get("updated") == "1" and
                  done.get("temp") == "0")

        # ---- renamed stage: waiter timeout, SIGCONT completes -----------------------
        stopped = stop_scenario(console, "renamed", "stagedcont", "renamedcont")
        expect_fields(
            "renamed stop", stopped, state="T", missing=0, lock=1, temp=0,
            shadow_changed=1, mem_open=0)
        check("the holder stops after the rename while still holding the lock",
              stopped is not None and stopped.get("lock") == "1" and
              stopped.get("shadow_changed") == "1" and
              stopped.get("temp") == "0")
        renamed_pid = stopped.get("pid") if stopped else None
        if renamed_pid is not None:
            ok, out = run_command_capture(console, b"/bin/passwd-lock-probe as-alice whoami", 15)
            check("readers work after the rename while the holder is stopped",
                  ok and b"alice\r\n" in out)
            # The new hash is already active at the rename, so the waiter
            # authenticates with the new password before hitting the lock.
            edit, _ = wait_edit(console, "renamedcont", "waiter3")
            expect_fields(
                "renamed concurrent edit timeout", edit, exited=1, code=1,
                timed_out=0, updated=0, lock_timeout=1, changed=0,
                authfail=0, shadow_changed=0)
            check("the new password is active at the renamed stage and a "
                  "concurrent edit still times out",
                  edit is not None and edit.get("lock_timeout") == "1" and
                  int(edit.get("elapsed_ms", "0")) >= 9000)
            done = send_signal(console, renamed_pid, "CONT")
            expect_fields(
                "renamed continue", done, exited=1, code=0, signaled=0,
                updated=1, lock=0, temp=0, shadow_changed=1)
            check("SIGCONT at the renamed stage completes the change",
                  done is not None and done.get("updated") == "1")

        # ---- renamed stage: SIGKILL keeps the atomically renamed new hash -----------
        stopped = stop_scenario(console, "renamed", "renamedcont", "renamedkill")
        expect_fields(
            "renamed stop (kill)", stopped, state="T", lock=1, temp=0,
            shadow_changed=1)
        if stopped is not None:
            done = send_signal(console, stopped["pid"], "KILL")
            expect_fields(
                "renamed kill", done, exited=0, signaled=1, sig=9, lock=0,
                temp=0, shadow_changed=1, updated=0)
            check("SIGKILL after the rename keeps the new hash and releases the "
                  "lock with no temp file",
                  done is not None and done.get("shadow_changed") == "1" and
                  done.get("temp") == "0")

        # ---- final login checks and clean shutdown ----------------------------------
        console.type(b"logout\n")
        check("logout returns to the login prompt",
              console.wait_for(PROMPT, 15) >= 0)
        stale, elapsed = login(console, b"alice", b"renamedcont",
                               "failed login (stale password after rename)")
        check("the pre-rename password is rejected after the killed rename",
              stale is True)
        current, elapsed = login(console, b"alice", b"renamedkill",
                                 "successful login (password from killed rename)")
        check("the password from the killed renamed change works", current is None)
        if current is None:
            console.type(b"logout\n")
            check("logout after the renamed-password check returns to login",
                  console.wait_for(PROMPT, 15) >= 0)
        failed, _ = login(console, b"root", b"rootpw", "successful login (root end)")
        check("root can log in at the end", failed is None)
        if failed is None:
            ok, out = run_command_capture(
                console, b"stat /etc/shadow; ls -a /etc", 15)
            check("final /etc/shadow is root:root 0600 with one link",
                  ok and b"Uid: 0 Gid: 0" in out and b"Mode: (0600)" in out and
                  b"Links: 1" in out)
            check("no temporary database file is left in /etc",
                  ok and b".tmp." not in out and b".slopuser.intent" not in out)
            console.type(b"slopctl poweroff\n")
            check("slopctl poweroff powers the VM down",
                  console.wait_for(b"reboot: Power down", 30) >= 0)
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
        try:
            process.stdout.close()
        except OSError:
            pass
        try:
            process.stdin.close()
        except (OSError, BrokenPipeError):
            pass
        RUN_SECONDS = time.monotonic() - started
        LOG.parent.mkdir(parents=True, exist_ok=True)
        LOG.write_bytes(console.output)
        CONSOLE_OUTPUT = console.output
    return 0 if FAILURES == 0 else 1


def main():
    result = run()
    try:
        kernel_version = subprocess.check_output(
            [sys.executable, "-I", ROOT / "scripts/kernel-version.py", KERNEL],
            stderr=subprocess.DEVNULL, text=True, timeout=5).strip()
    except (OSError, subprocess.SubprocessError):
        kernel_version = "unknown"
    lines = [f"qemu-timing: accel={ACCEL_LINE.split()[0]} duration={seconds:.2f}s "
             f"deadline={deadline:g}s {LABEL}, {what}"
             for what, seconds, deadline in TIMINGS]
    if RUN_SECONDS is not None:
        lines.append(f"qemu-timing: accel={ACCEL_LINE.split()[0]} "
                     f"duration={RUN_SECONDS:.2f}s deadline={TIMEOUT:g}s {LABEL}, "
                     f"whole run")
    for line in lines:
        print(line)
    REPORT.parent.mkdir(parents=True, exist_ok=True)
    REPORT.write_text(
        f"test: {LABEL}\n"
        f"when: {STAMP}\n"
        f"kernel: {KERNEL}\n"
        f"kernel version: {kernel_version}\n"
        f"initramfs: {INITRAMFS}\n"
        f"accelerator: {ACCEL_LINE}\n"
        f"timeouts: boot {TIMEOUT:g}s, login step {LOGIN_TIMEOUT:g}s, "
        f"failed login {FAILED_LOGIN_TIMEOUT:g}s, stop {STOP_TIMEOUT:g}s, "
        f"edit {EDIT_TIMEOUT:g}s\n"
        + "".join(line + "\n" for line in lines) +
        f"checks: {CHECKS - FAILURES} of {CHECKS} passed; real setuid passwd "
        "caller stop at prompt only; root stop and caller denial during transaction; "
        "concurrent edit timeout and no-lock edit, readers, /bin/login, root "
        "inspection of the staged secret, no attacker read of /etc/shadow, "
        "temp or /proc/PID/mem, SIGCONT/SIGKILL recovery and cleanup, final "
        "atomic rename and clean poweroff\n"
        f"result: {'PASS' if result == 0 else 'FAIL'}\n"
        f"log: {LOG}\n")
    if result == 0:
        print(f"QEMU boot (passwd lock holder): PASS ({CHECKS} checks); "
              f"report: {REPORT}")
    else:
        print(f"QEMU boot (passwd lock holder): FAIL ({FAILURES} of {CHECKS} "
              f"checks); report: {REPORT}", file=sys.stderr)
    return result


if __name__ == "__main__":
    sys.exit(main())
