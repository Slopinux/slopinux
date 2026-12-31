#!/usr/bin/env python3
"""Drive the Stage 6 #5b console login on the QEMU serial console."""

import base64
import os
import re
import select
import signal
import struct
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


def shell_command(console, command, marker, seconds=15):
    """Run a shell command and wait for a marker that is not in the echoed input."""
    start = len(console.output)
    console.type(command + b"; printf '%s-%s\\n' " + marker + b" end\n")
    done = console.wait_for(marker + b"-end\r\n", seconds)
    return done, console.output[start:console.seen]


def wait_for_witnesses(console, command, suffix):
    """Wait for both files, published by rename, within the host deadline."""
    done, output = shell_command(
        console, command + b"; tries=0; until [ -f /tmp/tty-det." + suffix +
        b" ] && [ -f /tmp/tty-same." + suffix + b" ]; "
        b"do tries=$((tries+1)); [ $tries -lt 10 ] || break; sleep 1; done; "
        b"[ $tries -lt 10 ] && printf '%s-%s\\n' witnesses ok", b"tty" + suffix)
    complete = done and b"witnesses-ok\r\n" in output
    check(f"both tty witnesses published .{suffix.decode()} files", complete)
    if not complete:
        raise RuntimeError(f"missing tty witness files: {suffix.decode()}")


def arm_witness(console):
    """Only the witness of this getty may answer after the next hangup."""
    shell_command(console, b"rm -f /tmp/tty-*.trigger /tmp/tty-*.result /tmp/tty-*.ready",
                  b"ttyclean")
    shell_command(console, b"/bin/slopinit-test-service tty-current /tmp/unused "
                  b"/tmp/tty-before.result", b"ttybefore")
    ok, data = read_probe_result(console, "/tmp/tty-before.result", b"ttyread")
    session = data.get("session", "")
    if not ok or not session.isdigit() or int(session) <= 1:
        raise RuntimeError("no controlling session for the terminal probes")
    wait_for_witnesses(console, b"touch /tmp/arm-" + session.encode(), b"ready")
    return session


def parse_probe_output(output):
    """Parse the key=value lines written by the console probe helper."""
    fields = {}
    text = output.decode("utf-8", "replace").replace("\r", "\n")
    for line in text.split("\n"):
        line = line.strip()
        if "=" not in line:
            continue
        key, value = line.split("=", 1)
        if (re.fullmatch(r"[A-Za-z][A-Za-z0-9_]*", key) and
                re.fullmatch(r"[A-Za-z0-9_-]+", value)):
            fields[key] = value
    return fields


def read_probe_result(console, path, marker):
    done, output = shell_command(console, b"cat " + path.encode(), marker)
    return done, parse_probe_output(output)


def check_old_descriptor_result(label, data, detached, ok):
    """Check one surviving descendant after the session leader is gone (D-188)."""
    kind = "detach" if detached else "same"
    check(f"the {label} probe finished", ok and data.get("finished") == "1"
          and data.get("kind") == kind)
    check(f"the {label} probe ran unprivileged", data.get("uid") == "1000")
    if detached:
        check(f"the {label} descendant has its own session",
              data.get("pid") == data.get("session") and
              data.get("pid") == data.get("pgrp"))
    else:
        check(f"the {label} descendant stayed in the old session",
              data.get("session") not in (None, "-1") and
              data.get("session") != data.get("pid"))
    check(f"the {label} had an open /dev/tty descriptor", data.get("extra_open") == "1")
    for fd in ("fd0", "fd1", "fd2", "fd10"):
        check(f"the {label} old {fd} is revoked (not a tty, EOF, EIO)",
              data.get(f"{fd}_present") == "1" and
              data.get(f"{fd}_isatty") == "0" and
              data.get(f"{fd}_read") == "0" and
              data.get(f"{fd}_write") == "-1" and
              data.get(f"{fd}_write_errno") == "5")
    check(f"the {label} descendant cannot reopen the console devices",
          data.get("open_ttyS0_noctty") == "-1" and
          data.get("open_ttyS0_noctty_errno") == "13" and
          data.get("open_ttyS0") == "-1" and
          data.get("open_ttyS0_errno") == "13" and
          data.get("open_console") == "-1" and
          data.get("open_console_errno") == "13" and
          data.get("open_dev_tty") == "-1" and
          data.get("open_dev_tty_errno") == "6")


def check_current_session_result(label, data, ok, uid):
    """Check that a new login session has a working controlling terminal."""
    pgrp = data.get("pgrp", "-1")
    fg = data.get("tcgetpgrp0", "-2")
    check(f"the {label} has a controlling terminal and job control",
          ok and data.get("finished") == "1" and
          data.get("kind") == "current" and data.get("uid") == uid and
          data.get("isatty0") == "1" and data.get("tcgetattr0") == "0" and
          pgrp.isdigit() and int(pgrp) > 0 and fg == pgrp and
          data.get("open_dev_tty", "-1") != "-1" and
          data.get("open_dev_tty_isatty") == "1")


ends = []


def request_witness(console):
    """Request a witness for just the next getty invocation."""
    done, out = shell_command(console, b"touch /tmp/tty-next && printf '%s-%s\\n' next ready",
                              b"ttynext")
    if not done or b"next-ready\r\n" not in out:
        raise RuntimeError("could not request the next tty witness")


def end_session(console, command, reason, status):
    """While somebody uses the console, PID 1 writes only into the journal, which root reads later."""
    # Each start of getty shows one prompt. So this is the number of the end that comes now.
    ends.append((reason, status, console.output.count(PROMPT) - 1))
    console.type(command + b"\n")
    check(f"{reason} returns to the login prompt", console.wait_for(PROMPT, 20))


def check_ends(console):
    """What the journal says about the end of each getty: exactly one line for each."""
    prompts = console.output.count(PROMPT)
    done, out = shell_command(console, b"sloplog -u slopinit -n 200 | grep -F 'getty exited'", b"gettyends")
    said = re.findall(rb"slopinit: getty exited \(([a-z0-9 ]+)\)", out) if done else []
    check("PID 1 reports one end of getty for each prompt", len(said) == prompts - 1)
    for reason, status, number in ends:
        check(f"PID 1 reports {status} after {reason}",
              number < len(said) and said[number].decode() == status)


def check_hangup(console, old_session, reason, uid):
    """Trigger the old descriptors only after the next login succeeds."""
    mark = len(console.output)
    wait_for_witnesses(console, b"touch /tmp/tty-det.trigger /tmp/tty-same.trigger", b"result")
    det_ok, det = read_probe_result(console, "/tmp/tty-det.result", b"ttydetread")
    same_ok, same = read_probe_result(console, "/tmp/tty-same.result", b"ttysameread")
    check(f"distinct probes report the original session after {reason}",
          same.get("session") == old_session and same.get("pid") != det.get("pid"))
    check_old_descriptor_result(f"detached witness after {reason}", det, True, det_ok)
    check_old_descriptor_result(f"background witness after {reason}", same, False, same_ok)
    cur_ok, _ = shell_command(console, b"/bin/slopinit-test-service tty-current /tmp/unused "
                              b"/tmp/tty-current.result", b"ttycur")
    read_ok, cur = read_probe_result(console, "/tmp/tty-current.result", b"ttycurread")
    check_current_session_result(f"new session after {reason}", cur, cur_ok and read_ok, uid)
    check(f"session changed after {reason}", cur.get("session") not in (None, "-1", old_session))
    console.read(0.1)
    check(f"PID 1 writes no line about orphans after {reason}",
          b"orphan pid" not in console.output[mark:])


def run_marked(console, command, marker, timeout=120):
    """Run a root-shell command and return (output slice, done) through marker-end."""
    start = len(console.output)
    console.type(command + b"; printf '%s-%s\\n' " + marker + b" end\n")
    done = console.wait_for(marker + b"-end\r\n", timeout)
    return console.output[start:console.seen], done


def read_attempts(console, timeout=30):
    """Return {name: (failures, last)} from /etc/.slopuser.attempts, or None."""
    out, done = run_marked(console, b"cat /etc/.slopuser.attempts 2>/dev/null",
                           b"attempts", timeout)
    if not done or b"slopuser-attempts 1\r\n" not in out:
        return None
    entries = {}
    for line in out.replace(b"\r\n", b"\n").split(b"\n"):
        match = re.fullmatch(rb"([A-Za-z0-9._-]+) ([0-9]+) ([0-9]+)", line)
        if match is not None:
            entries[match.group(1).decode()] = (
                int(match.group(2)), int(match.group(3)))
    return entries


def login_from_root_shell(console, user, password, label, timeout=120):
    """Run the real /bin/login with piped input while the root shell stays open.

    Returns (exit status or None, output slice) where the slice includes login's
    redirected output."""
    out_file = b"/tmp/login-" + label + b".out"
    start = len(console.output)
    console.type(
        b"printf '" + password + b"\\n' | /bin/login " + user +
        b" >" + out_file + b" 2>&1; login_status=$?; cat " + out_file +
        b"; printf 'login-result-%s-%s\\n' " + label + b" \"$login_status\"\n")
    marker = b"login-result-" + label + b"-"
    if not console.wait_for(marker, timeout):
        return None, console.output[start:console.seen]
    end = console.output.find(b"\r\n", console.seen)
    while end < 0 and console.read(0.2):
        end = console.output.find(b"\r\n", console.seen)
    if end < 0:
        return None, console.output[start:console.seen]
    status_bytes = console.output[console.seen:end]
    console.seen = end + 2
    status = int(status_bytes) if status_bytes.isdigit() else None
    return status, console.output[start:end]


def login_verify(console, request, label, arguments=b"", timeout=30):
    """Run login-verify as the current user with `request` on descriptor 0. Returns
    (exit status, answer bytes, seconds); the status is None without a result."""
    path = b"/tmp/verify-" + label
    encoded = base64.b64encode(request)
    write_fixture(console, b"echo " + encoded + b" | base64 -d >" + path, label)
    started = time.monotonic()
    out, done = run_marked(
        console, b"/bin/login-verify" + arguments + b" <" + path + b" >" + path +
        b".out; echo verify-status=$?; echo verify-answer=$(xxd -p " + path + b".out)=",
        b"verify-" + label, timeout)
    elapsed = time.monotonic() - started
    status = re.search(rb"verify-status=([0-9]+)\r\n", out)
    answer = re.search(rb"verify-answer=([0-9a-f]*)=\r\n", out)
    if not done or status is None or answer is None:
        return None, None, elapsed
    return int(status.group(1)), bytes.fromhex(answer.group(1).decode()), elapsed


def write_fixture(console, command, label, timeout=20):
    _, done = run_marked(console, command, b"fixture-" + label, timeout)
    return done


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
        # An account past its shadow expiry date is refused with the right password.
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
        request_witness(console)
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

        # D-239: login-verify is no way for an ordinary user to try passwords.
        status, answer, _ = login_verify(console, b"alice\0secret\0", b"user")
        check("login-verify checks nothing for an ordinary user",
              status == 2 and answer == b"")
        console.type(b"stat /bin/login-verify\n")
        check("login-verify is not setuid", console.wait_for(b"Mode: (0755)"))

        first_session = arm_witness(console)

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
        check("passwd does not echo the wrong old password",
              b"wrong-old" not in console.output)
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
        check("passwd does not echo the new password",
              b"newsecret" not in console.output)
        check("the shell survives passwd", console.wait_for(SHELL_PROMPT))

        # logout ends the shell; getty restarts and the login prompt returns.
        request_witness(console)
        end_session(console, b"logout", "logout", "status 0")

        failed, _ = login(console, b"alice", b"newsecret")
        check("the new password is accepted", failed is None)
        if failed is not None:
            return 1
        check_hangup(console, first_session, "logout", "1000")
        second_session = arm_witness(console)
        done, output = shell_command(console, b"printf 'shell-pid=%s\\n' $$", b"shellpid")
        match = re.search(rb"shell-pid=([0-9]+)\r\n", output)
        if not done or not match or int(match.group(1)) <= 1:
            raise RuntimeError("could not identify the shell before SIGKILL")
        # A shell that is itself the leader dies by signal 9. A supervising
        # login exits with code 137.
        leads = match.group(1).decode() == second_session
        status = "killed by signal 9" if leads else f"status {128 + 9}"
        request_witness(console)
        end_session(console, b"/bin/kill -9 $$", "shell SIGKILL", status)

        # Root can log in and read the failure journal through the root-only socket.
        failed, _ = login(console, b"root", b"rootpw")
        check("root can log in", failed is None)
        if failed is not None:
            return 1
        check_hangup(console, second_session, "shell SIGKILL", "0")

        # With a supervising login, only root can signal the session leader.
        # The witnesses still run as uid 1000 in this guest.
        leader = arm_witness(console)
        end_session(console, b"/bin/kill -9 " + leader.encode(), "session leader SIGKILL",
                    "killed by signal 9")
        # Refuse the old password on a getty without a pending witness.
        failed, _ = login(console, b"alice", b"secret")
        check("the old password is rejected after the change", failed is True)
        failed, _ = login(console, b"root", b"rootpw")
        check("root can log in after session leader SIGKILL", failed is None)
        if failed is not None:
            return 1
        check_hangup(console, leader, "session leader SIGKILL", "0")
        check("getty prompts are not overwritten by unarmed witness exits",
              PROMPT + b"slopinit:" not in console.output)
        check_ends(console)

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

        # D-239: login-verify as the graphical login runs it. gfx-test.py covers the
        # locked, expired and renewal accounts through it.
        slow = max(LOGIN_TIMEOUT, FAILED_LOGIN_TIMEOUT) + 5
        status, answer, _ = login_verify(console, b"alice\0newsecret\0", b"right",
                                         timeout=slow)
        check("login-verify answers with alice's IDs",
              status == 0 and answer == struct.pack("=II", 1000, 1000))
        status, answer, elapsed = login_verify(console, b"alice\0wrong\0", b"wrong",
                                               timeout=slow)
        check("login-verify refuses a wrong password",
              status == 1 and answer == bytes(8))
        check("login-verify takes at least two seconds to refuse", elapsed >= 1.8)
        status, answer, elapsed = login_verify(console, b"root\0rootpw\0", b"root",
                                               timeout=slow)
        check("login-verify refuses root with the right password",
              status == 1 and answer == bytes(8) and elapsed >= 1.8)
        for name, request in ((b"empty", b""), (b"name", b"alice\0"),
                              (b"open", b"alice\0newsecret"),
                              (b"extra", b"alice\0newsecret\0x"),
                              (b"third", b"alice\0newsecret\0\0"),
                              (b"long", b"a" * 387)):
            status, answer, _ = login_verify(console, request, name)
            check(f"login-verify refuses a malformed request ({name.decode()})",
                  status == 2 and answer == b"")
        status, answer, _ = login_verify(console, b"alice\0newsecret\0", b"argument",
                                         b" alice")
        check("login-verify refuses an argument", status == 2 and answer == b"")
        console.type(b"sloplog -u login -n 3\n")
        check("login-verify journals its refusals",
              console.wait_for(b"authentication failure for 'alice'", 10) and
              console.wait_for(b"desktop account not permitted for 'root'", 10))
        check("the shell survives the login-verify checks", console.wait_for(SHELL_PROMPT))

        # Issue #118 / D-194: the shared per-account failure policy, exercised
        # through the real root-owned /etc files and real login/passwd binaries.
        start = len(console.output)
        console.type(b"stat /etc/.slopuser.attempts; ls -a /etc; "
                     b"printf '%s-%s\\n' attempts-meta end\n")
        done = console.wait_for(b"attempts-meta-end\r\n", 15)
        out = console.output[start:console.seen]
        check("/etc/.slopuser.attempts is owned root:root",
              done and b"Uid: 0 Gid: 0\r\n" in out)
        check("/etc/.slopuser.attempts has mode 0600",
              done and b"Mode: (0600)" in out)
        check("/etc/.slopuser.attempts has one link",
              done and b"Links: 1\r\n" in out)
        check("no temporary attempts state file is left in /etc",
              done and b".slopuser.attempts.tmp." not in out)
        entries = read_attempts(console)
        check("successful logins and password changes left no attempt records",
              entries == {})

        # Local login has no budget, even in parallel.
        parallel_command = (
            b"rm -f /etc/.slopuser.attempts; "
            b"(printf 'wrong\\n' | /bin/login alice >/tmp/par1.out 2>&1) & "
            b"(printf 'wrong\\n' | /bin/login alice >/tmp/par2.out 2>&1) & "
            b"(printf 'wrong\\n' | /bin/login alice >/tmp/par3.out 2>&1) & "
            b"(printf 'wrong\\n' | /bin/login alice >/tmp/par4.out 2>&1) & "
            b"(printf 'wrong\\n' | /bin/login alice >/tmp/par5.out 2>&1) & "
            b"(printf 'wrong\\n' | /bin/login alice >/tmp/par6.out 2>&1) & "
            b"wait")
        par_timeout = min(240, max(120, int(LOGIN_TIMEOUT) * 5))
        _, parallel_done = run_marked(console, parallel_command, b"parallel",
                                      par_timeout)
        check("six parallel wrong logins complete", parallel_done)
        par_out, par_done = run_marked(
            console,
            b"cat /tmp/par1.out /tmp/par2.out /tmp/par3.out "
            b"/tmp/par4.out /tmp/par5.out /tmp/par6.out",
            b"parallel-output", 30)
        check("all six parallel wrong logins say Login incorrect",
              par_done and par_out.count(b"Login incorrect") == 6)
        check("console failures create no attempt state", read_attempts(console) is None)

        # A stale record (last failure 15+ minutes ago) no longer blocks: the correct
        # password logs in without touching the record.
        ok = write_fixture(
            console,
            b"printf 'slopuser-attempts 1\\nalice 5 1\\n' "
            b"> /etc/.slopuser.attempts; chmod 0600 /etc/.slopuser.attempts",
            b"old-state")
        check("the root shell can seed an expired attempts record", ok)
        status, out = login_from_root_shell(
            console, b"alice", b"newsecret", b"recovery",
            max(60, int(LOGIN_TIMEOUT)))
        check("an expired attempts record allows the correct password",
              status == 0 and b"Login incorrect" not in out)
        check("a successful login preserves the expired attempts record",
              read_attempts(console) == {"alice": (5, 1)})

        # Tampering: symlinked, malformed and non-root-owned state files are
        # irrelevant to console login and must remain untouched.
        ok = write_fixture(
            console,
            b"rm -f /etc/.slopuser.attempts; "
            b"printf 'slopuser-attempts 1\\n' > /tmp/attempts.target; "
            b"chmod 0600 /tmp/attempts.target; "
            b"ln -s /tmp/attempts.target /etc/.slopuser.attempts",
            b"symlink-state")
        check("the root shell can create a symlinked attempts state", ok)
        status, out = login_from_root_shell(
            console, b"alice", b"newsecret", b"tamper-link",
            max(60, int(LOGIN_TIMEOUT)))
        check("console login ignores a symlinked attempts state",
              status == 0 and b"Login incorrect" not in out)
        link_out, link_done = run_marked(
            console, b"readlink /etc/.slopuser.attempts; "
                     b"cat /tmp/attempts.target", b"link-check", 15)
        check("the symlinked attempts state and its target are unchanged",
              link_done and b"/tmp/attempts.target" in link_out and
              b"slopuser-attempts 1" in link_out)
        write_fixture(console,
                      b"rm -f /etc/.slopuser.attempts /tmp/attempts.target",
                      b"clean-link")

        ok = write_fixture(
            console,
            b"printf 'garbage\\n' > /etc/.slopuser.attempts; "
            b"chmod 0600 /etc/.slopuser.attempts",
            b"bad-state")
        check("the root shell can create a malformed attempts state", ok)
        status, out = login_from_root_shell(
            console, b"alice", b"newsecret", b"tamper-bad",
            max(60, int(LOGIN_TIMEOUT)))
        check("console login ignores a malformed attempts state",
              status == 0 and b"Login incorrect" not in out)
        bad_out, bad_done = run_marked(
            console, b"cat /etc/.slopuser.attempts", b"bad-check", 15)
        check("a malformed attempts state is left unchanged",
              bad_done and b"garbage" in bad_out)

        ok = write_fixture(
            console,
            b"printf 'slopuser-attempts 1\\n' > /etc/.slopuser.attempts; "
            b"chmod 0600 /etc/.slopuser.attempts; "
            b"chown 1000 /etc/.slopuser.attempts",
            b"owner-state")
        check("the root shell can create a non-root-owned attempts state", ok)
        status, out = login_from_root_shell(
            console, b"alice", b"newsecret", b"tamper-owner",
            max(60, int(LOGIN_TIMEOUT)))
        check("console login ignores an attempts state not owned by root",
              status == 0 and b"Login incorrect" not in out)
        owner_out, owner_done = run_marked(
            console, b"stat /etc/.slopuser.attempts; "
                     b"cat /etc/.slopuser.attempts", b"owner-check", 15)
        check("the non-root-owned attempts state is left unchanged",
              owner_done and b"Uid: 1000" in owner_out and
              b"slopuser-attempts 1" in owner_out)

        write_fixture(
            console,
            b"rm -f /etc/.slopuser.attempts /tmp/login-*.out /tmp/par*.out; "
            b"printf 'slopuser-attempts 1\\n' > /etc/.slopuser.attempts; "
            b"chmod 0600 /etc/.slopuser.attempts",
            b"clean-state")
        check("the root shell survives the attempt-policy checks",
              console.wait_for(SHELL_PROMPT))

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
    except (OSError, RuntimeError) as error:
        check(f"console test failed: {error}", False)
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
        "delay, no password echo, password change, root:root 0600 single-link "
        "shadow after passwd, independent background and setsid witnesses after "
        "logout, shell SIGKILL and leader SIGKILL (revoked descriptors, refused console reopens, new "
        "controlling terminal, PID 1 console logs, D-188), old/new password, root "
        "login, 600,000-iteration hashes in /etc/shadow, failure journal, root:root 0600 "
        "/etc/.slopuser.attempts, login-verify answers, refusals, malformed requests and "
        "ordinary users (D-239), six parallel "
        "failures without counting, expired record preserved, "
        "symlink/malformed/non-root-owned state ignored, poweroff\n"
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
