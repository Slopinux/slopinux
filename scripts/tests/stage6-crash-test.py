#!/usr/bin/env python3
"""Stage 6 (#64, D-080): kill the VM mid-write on the real ext4 root, boot again.

The suite boots a scratch copy of the real root image several times. Each boot waits
for the login prompt and checks the kernel's mount lines (root mounted read-write; after
an unclean end, the journal replay line and no "unchecked fs"/error line), logs in as
root, checks that / is writable, verifies every earlier cycle's data with
`stage6-crash-writer verify`, and checks that sloplogd accepts and returns a record.
In the first boots it then starts `stage6-crash-writer write`, which appends records
and fsyncs every 16, printing a "durable N" line only after the fsync; once a fixed
number of those lines has been seen, plus a fixed extra delay, QEMU is killed with
SIGKILL while the writer is still writing. The last boot also logs in as alice and
powers off cleanly.

What it proves: after an unclean power-off at these moments the next boot mounts /
read-write, reaches the login prompt, root and alice can log in (passwd and shadow are
intact), every record acknowledged as durable is present and correct, and the journal
daemon works. It does not prove that every possible cut point is safe, and an image
without the journal may survive the same kills (see D-080).
"""

import hashlib
import os
import re
import select
import shutil
import signal
import struct
import subprocess
import sys
import time
from datetime import datetime, timezone
from pathlib import Path

from stage6_journal import read_record, send_record

ROOT = Path(__file__).resolve().parents[2]
BUILD = Path(os.environ.get("BUILD", ROOT / "build"))
if not BUILD.is_absolute():
    BUILD = ROOT / BUILD
KERNEL = os.environ.get("KERNEL", "")
IMAGE = Path(os.environ.get("IMAGE", BUILD / "stage6-root.img"))
if not IMAGE.is_absolute():
    IMAGE = ROOT / IMAGE
# Deadlines (D-081); empty values mean the default.
TIMEOUT = float(os.environ.get("TIMEOUT") or "180")
LOGIN_TIMEOUT = float(os.environ.get("LOGIN_TIMEOUT") or "25")
WRITE_TIMEOUT = float(os.environ.get("WRITE_TIMEOUT") or "60")
LABEL = os.environ.get("LABEL", "Stage 6 unclean power-off on the ext4 root")
STAMP = datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%SZ") + f"-{os.getpid()}"
REPORT = BUILD / "reports" / f"stage6-crash-{STAMP}.txt"
RUN_IMAGE = BUILD / f"stage6-crash-{STAMP}.img"

# The fixed kill pattern: (durable lines to see, extra seconds before SIGKILL). The
# exact cut point still varies with timing; what the test does at each step does not.
KILLS = [(1, 0.0), (4, 0.5), (12, 1.5)]
DATA_DIR = b"/var/lib/crashtest"

LOGIN_PROMPT = b"login (ttyS0): "
SHELL_PROMPT = b"slopsh$ "
ROOT_MOUNTED = re.compile(rb"EXT4-fs \(vda\): mounted filesystem [^\r\n]* r/w ")
RECOVERY = b"EXT4-fs (vda): recovery complete"
BAD_MOUNT_LINES = (b"EXT4-fs error", b"mounting unchecked fs",
                   b"mounting fs with errors", b"Remounting filesystem read-only",
                   b"VFS: Unable to mount root")

checks = 0
failures = 0
# (what, seconds, deadline): each boot and each login step (D-081).
timings = []
notes = []


def check(name, condition):
    global checks, failures
    checks += 1
    if condition:
        print(f"stage6-crash-test: PASS: {name}")
    else:
        failures += 1
        print(f"stage6-crash-test: FAIL: {name}", file=sys.stderr)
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
        print(f"stage6-crash-test: {result.stderr.strip()}", file=sys.stderr)
        return None
    return result.stdout.strip()


def timing_line(accel, what, seconds, deadline):
    """One "qemu-timing:" line (D-081): what was measured, its time and its deadline."""
    return (f"qemu-timing: accel={accel} duration={seconds:.2f}s deadline={deadline:g}s "
            f"{LABEL}, {what}")


def superblock(image):
    """(has_journal, errors behaviour) from the ext4 superblock, or None."""
    with open(image, "rb") as f:
        f.seek(1024)
        block = f.read(1024)
    if len(block) < 1024 or struct.unpack_from("<H", block, 0x38)[0] != 0xEF53:
        return None
    errors = struct.unpack_from("<H", block, 0x3C)[0]
    compat = struct.unpack_from("<I", block, 0x5C)[0]
    names = {1: "continue", 2: "remount-ro", 3: "panic"}
    return bool(compat & 0x4), names.get(errors, f"unknown ({errors})")


def start_qemu(accel, image, log_path):
    log = open(log_path, "wb")
    process = subprocess.Popen(
        [
            "qemu-system-x86_64",
            "-accel", accel,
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
    return process, log, Console(process, time.monotonic() + TIMEOUT)


def kill_qemu(process):
    try:
        os.killpg(process.pid, signal.SIGKILL)
    except ProcessLookupError:
        pass
    return process.wait()


def login(console, user, password, label):
    console.type(user + b"\n")
    if not console.wait_for(b"Password: ", LOGIN_TIMEOUT):
        return False
    time.sleep(0.1)
    sent = time.monotonic()
    console.type(password + b"\n")
    found = console.wait_for_any([b"Login incorrect\r\n", SHELL_PROMPT], LOGIN_TIMEOUT)
    if found is not None:
        timings.append((f"step login {user.decode()} ({label})", time.monotonic() - sent,
                        LOGIN_TIMEOUT))
    return found == SHELL_PROMPT


def run_command(console, command, expected, timeout=30):
    console.type(command + b"\n")
    return console.wait_for(expected, timeout)


def probe_root(console, boot):
    number = str(boot).encode()
    return run_command(console, b"printf '%s-%s\\n' rw " + number +
                       b" >/root/rw-probe; cat /root/rw-probe",
                       b"\r\nrw-" + number + b"\r\n", WRITE_TIMEOUT)


def verify_cycle(console, label, tag, acked):
    """Run the verifier for one earlier cycle and check it against what was acked."""
    console.type(b"/bin/stage6-crash-writer verify " + DATA_DIR + b" " + tag + b"\n")
    pattern = re.compile(rb"crash-writer: verify " + re.escape(tag) +
                         rb" records=(\d+) state=(\d+|none) tail=(\d+)\r\n")
    start = console.seen
    # "verify TAG FAIL" is a failed check; "TAG FAIL" is an I/O error on the files.
    found = console.wait_for_any([b"crash-writer: verify " + tag + b" ok\r\n",
                                  b"crash-writer: verify " + tag + b" FAIL",
                                  b"crash-writer: " + tag + b" FAIL"], 120)
    match = pattern.search(console.output, start)
    if match:
        summary = match.group(0).decode().strip()
    else:
        console.wait_for(b"\r\n", 5)
        end = console.seen
        line_start = console.output.rfind(b"crash-writer: ", start, console.seen)
        summary = ("no verify summary" if line_start < 0 else
                   console.output[line_start:end].decode("ascii", "replace").strip())
    notes.append(f"{label}: {summary} (acknowledged before the kill: {acked})")
    check(f"{label}: the verifier accepts cycle {tag.decode()}'s log and state",
          found == b"crash-writer: verify " + tag + b" ok\r\n")
    if match is None or match.group(2) == b"none":
        check(f"{label}: cycle {tag.decode()} kept every acknowledged record", False)
        return
    records, state = int(match.group(1)), int(match.group(2))
    check(f"{label}: cycle {tag.decode()} kept all {acked} acknowledged records "
          f"(found {records})", records >= acked)
    check(f"{label}: cycle {tag.decode()}'s state file reached {acked} "
          f"(found {state})", state >= acked)
    console.wait_for(SHELL_PROMPT, 15)


def boot(accel, image, index, history, kill):
    """One boot; returns (acked count, tag) when it ends in a kill, else None."""
    label = f"boot {index + 1}"
    log_path = BUILD / "logs" / f"stage6-crash-boot{index + 1}-{STAMP}.log"
    process, log, console = start_qemu(accel, image, log_path)
    boot_started = time.monotonic()
    result = None
    try:
        reached = check(f"{label} reaches the login prompt",
                        console.wait_for(LOGIN_PROMPT, TIMEOUT))
        if not reached:
            return None
        if kill is None:
            # The last boot also logs in as the unprivileged user, then as root.
            check(f"{label}: alice can log in", login(console, b"alice", b"secret",
                                                       label))
            check(f"{label}: id resolves alice",
                  run_command(console, b"id", b"uid=1000(alice)", 15))
            console.type(b"logout\n")
            check(f"{label}: logout returns to the login prompt",
                  console.wait_for(LOGIN_PROMPT, 15))
        if not check(f"{label}: root can log in", login(console, b"root", b"rootpw",
                                                         label)):
            return None

        # The console runs at a quiet log level, so read the kernel's ext4 lines from
        # the ring buffer (dmesg needs root). The printf output differs from its echo.
        start = len(console.output)
        console.type(b"dmesg | grep EXT4-fs; printf '%s-%s\\n' dmesg end\n")
        console.wait_for(b"dmesg-end\r\n", 30)
        kernel_log = console.output[:start] + console.output[start:console.seen]
        for line in kernel_log[start:].split(b"\r\n"):
            if b"EXT4-fs (" in line and b"grep" not in line:
                notes.append(f"{label} dmesg: {line.decode('ascii', 'replace')}")
        check(f"{label} mounted the root read-write", ROOT_MOUNTED.search(kernel_log))
        if index > 0:
            replayed = RECOVERY in kernel_log
            notes.append(f"{label}: journal replay line "
                         f"{'present' if replayed else 'absent'}")
            check(f"{label} replayed the ext4 journal after the kill", replayed)
        for line in BAD_MOUNT_LINES:
            check(f"{label} kernel log has no '{line.decode()}'", line not in kernel_log)
        console.wait_for(SHELL_PROMPT, 15)
        check(f"{label}: id resolves root",
              run_command(console, b"id", b"uid=0(root) gid=0(root)", 15))
        check(f"{label}: / is writable", probe_root(console, index + 1))
        for tag, acked in history:
            verify_cycle(console, label, tag, acked)

        record = f"crash-boot{index + 1}".encode()
        marker = f"crash-boot{index + 1}-journal-ok".encode()
        sent = send_record(console, record, marker)
        ready = console.wait_for(SHELL_PROMPT, 15)
        check(f"{label}: sloplogd accepts a record", sent and ready)
        check(f"{label}: sloplog returns the record",
              sent and ready and read_record(console, record, marker) and
              console.wait_for(SHELL_PROMPT, 15))

        if kill is None:
            console.type(b"/bin/slopctl poweroff\n")
            check(f"{label} powers off cleanly",
                  console.wait_for(b"reboot: Power down", 60))
            try:
                status = process.wait(timeout=max(1.0, console.deadline -
                                                  time.monotonic()))
            except subprocess.TimeoutExpired:
                status = kill_qemu(process)
            check(f"{label} QEMU exits 0", status == 0)
            return None

        lines, delay = kill
        tag = f"c{index + 1}".encode()
        console.type(b"/bin/stage6-crash-writer write " + DATA_DIR + b" " + tag + b"\n")
        started = check(f"{label}: the writer starts",
                        console.wait_for(b"crash-writer: " + tag + b" started", 30))
        durable = b"crash-writer: " + tag + b" durable "
        seen = 0
        while started and seen < lines:
            if not console.wait_for(durable, WRITE_TIMEOUT):
                break
            seen += 1
        check(f"{label}: the writer acknowledged {lines} batch(es)", seen >= lines)
        console.read(delay)
        stop = len(console.output)
        status = kill_qemu(process)
        # Bytes QEMU wrote to the pipe before it died are still guest output.
        console.deadline = time.monotonic() + 2
        console.read(2)
        check(f"{label}: QEMU was killed by SIGKILL", status == -signal.SIGKILL)
        tail = console.output
        acked = max([int(n) for n in re.findall(re.escape(durable) + rb"(\d+)", tail)],
                    default=0)
        check(f"{label}: the writer was still writing at the kill",
              b"crash-writer: " + tag + b" finished" not in tail and
              b"crash-writer: " + tag + b" FAIL" not in tail)
        notes.append(f"{label}: killed {delay:g}s after durable line {lines}; "
                     f"last durable count seen {acked}; console bytes at the kill "
                     f"{stop}")
        result = (tag, acked)
        return result
    except OSError as error:
        check(f"{label}: serial console I/O failed: {error}", False)
        return None
    finally:
        if process.returncode is None:
            kill_qemu(process)
        timings.append((label + (" (ended by the planned kill)" if result else ""),
                        time.monotonic() - boot_started, TIMEOUT))
        log.write(console.output)
        log.close()
        check(f"{label} has no kernel panic", b"Kernel panic" not in console.output)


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
    accel_line = choose_accelerator()
    if accel_line is None:
        check("scripts/qemu-accel.sh chooses an accelerator", False)
        return 1

    (BUILD / "logs").mkdir(parents=True, exist_ok=True)
    (BUILD / "reports").mkdir(parents=True, exist_ok=True)
    image_hash = hashlib.sha256(IMAGE.read_bytes()).hexdigest()
    sb = superblock(IMAGE)
    check("the root image is ext4", sb is not None)
    has_journal, errors = sb if sb is not None else (False, "unknown")
    check("the root image has the ext4 journal", has_journal)
    check("the root image's error behaviour is remount-ro", errors == "remount-ro")

    shutil.copy2(IMAGE, RUN_IMAGE)
    history = []
    try:
        for index in range(len(KILLS) + 1):
            kill = KILLS[index] if index < len(KILLS) else None
            ended = boot(accel_line.split()[0], RUN_IMAGE, index, history, kill)
            if kill is not None:
                if ended is None:
                    check(f"boot {index + 1} ended in the planned kill", False)
                    break
                history.append(ended)
    finally:
        if RUN_IMAGE.exists():
            RUN_IMAGE.unlink()

    result = "PASS" if failures == 0 else "FAIL"
    lines = [timing_line(accel_line.split()[0], what, seconds, deadline)
             for what, seconds, deadline in timings]
    for line in lines:
        print(line)
    with REPORT.open("w") as report:
        report.write(f"test: {LABEL}\n")
        report.write(f"when: {STAMP}\n")
        report.write(f"kernel: {KERNEL}\n")
        report.write(f"image: {IMAGE}\n")
        report.write(f"image sha256: {image_hash}\n")
        report.write(f"image has_journal: {'yes' if has_journal else 'no'}\n")
        report.write(f"image errors behaviour: {errors}\n")
        report.write(f"accelerator: {accel_line}\n")
        report.write(f"timeout: {TIMEOUT:g}s per boot, login step {LOGIN_TIMEOUT:g}s, "
                     f"root probe and writer acknowledgement {WRITE_TIMEOUT:g}s\n")
        report.write("kill pattern: " + ", ".join(
            f"after {lines} durable line(s) + {delay:g}s" for lines, delay in KILLS) +
            "\n")
        for note in notes:
            report.write(f"note: {note}\n")
        for line in lines:
            report.write(line + "\n")
        report.write(f"checks: {checks}\n")
        report.write(f"failures: {failures}\n")
        report.write(f"result: {result}\n")
        for index in range(len(KILLS) + 1):
            report.write(f"log {index + 1}: "
                         f"{BUILD / 'logs' / f'stage6-crash-boot{index + 1}-{STAMP}.log'}\n")

    if failures:
        print(f"stage6-crash-test: FAIL ({failures}/{checks}); report: {REPORT}",
              file=sys.stderr)
        return 1
    print(f"stage6-crash-test: PASS ({checks} checks); report: {REPORT}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
