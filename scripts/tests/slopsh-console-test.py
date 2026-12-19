#!/usr/bin/env python3
"""Drive the Stage 5 acceptance session on `make run`'s QEMU serial console."""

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
INITRAMFS = Path(os.environ.get("INITRAMFS", BUILD / "run-initramfs.cpio"))
# The whole boot's deadline; an empty value means the default (D-081).
TIMEOUT = float(os.environ.get("TIMEOUT") or "120")
PROMPT = b"slopsh$ "
STAMP = datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%SZ") + f"-{os.getpid()}"
# Where the report and log go; the console-image regression test points it elsewhere.
OUT = Path(os.environ.get("CONSOLE_TEST_OUT") or BUILD)
REPORT = OUT / "reports" / f"slopsh-console-{STAMP}.txt"
LOG = OUT / "logs" / f"slopsh-console-{STAMP}.log"

checks = 0
failures = 0
console_output = b""
# Seconds from starting make run until QEMU has ended (bounded by TIMEOUT, D-081).
run_seconds = None
# The initramfs QEMU was started with, from run-qemu.sh's "run: booting" line.
booted = None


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
            [make, "--no-print-directory", "--output-sync=none", "run"],
            cwd=ROOT, start_new_session=True,
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    except OSError as error:
        check(f"could not start make run: {error}", False)
        return 1
    console = Console(process, time.monotonic() + TIMEOUT)
    try:
        # The image under test is the one QEMU gets, not the one requested (#101 review).
        global booted
        console.wait_for(b"(Ctrl-A X quits QEMU)", 60)
        booted = booted_image(console.output)
        check(f"make run boots the requested image {INITRAMFS} (got {booted})",
              same_file(booted, INITRAMFS))
        prompt = console.wait_for(PROMPT, 60)
        check("make run reaches the interactive prompt", prompt)
        if not prompt:
            return 1

        # Test the development image's real boot configuration at the prompt.
        # The fake-QEMU image check deliberately supplies the offline shell archive.
        commands = [
            ("network is configured at the prompt", "slopnet check"),
            ("the gateway replies", "slopnet ping -c 1 -W 2 10.0.2.2"),
        ]
        if os.environ.get("RUN_INTERNET_TEST") == "1":
            commands += [
                ("kernel.org resolves through QEMU DNS", "slopnet lookup -4 www.kernel.org"),
                ("kernel.org replies to ping", "slopnet ping -c 3 -W 2 www.kernel.org"),
                ("kernel.org accepts TCP on port 443", "slopnet connect -W 5 www.kernel.org 443"),
            ]
        for name, command in commands:
            # Split the success marker in the input, so terminal echo cannot pass it.
            before = console.seen
            console.type((command + " && printf 'net-%s\\n' ok\n").encode())
            returned = console.wait_for(PROMPT)
            check(name, returned and b"net-ok\r\n" in
                  console.output[before:console.seen])

        # The output differs from the echoed input, so a match proves the shell ran it.
        console.type(b'X=con; slopbox echo "${X}sole-ok"\n')
        check("a typed command runs", console.wait_for(b"console-ok\r\n"))
        check("the prompt returns", console.wait_for(PROMPT))

        console.type(b"\x1b[A\n")
        check("Up recalls and runs the previous command", console.wait_for(b"console-ok\r\n"))
        check("the prompt returns after history recall", console.wait_for(PROMPT))

        console.type(b"printf '%s-%s\\n' \"$(printf sub)\" ok &&\n")
        check("an unfinished command shows the continuation prompt",
              console.wait_for(b"\r\n> "))
        console.type(b"printf 'line\\n' | cat\n")
        check("a command spanning two lines runs",
              console.wait_for(b"sub-ok\r\nline\r\n"))
        check("the prompt returns after a multiline command", console.wait_for(PROMPT))

        before = console.seen
        console.type(b"printf 'pipe-%s\\n' redirected | cat >/tmp/slopsh-pipe\n")
        check("the redirected pipeline emits no console output",
              console.wait_for(PROMPT) and b"\r\npipe-redirected\r\n" not in
              console.output[before:console.seen])
        console.type(b"cat /tmp/slopsh-pipe\n")
        check("the pipeline wrote its output to the redirected file",
              console.wait_for(b"\r\npipe-redirected\r\n"))
        check("the prompt returns after reading the file", console.wait_for(PROMPT))

        console.type(b": >/tmp/slopsh-glob-b; : >/tmp/slopsh-glob-a\n")
        check("the prompt returns after creating the glob fixtures", console.wait_for(PROMPT))
        console.type(b"printf '<%s>\\n' /tmp/slopsh-glob-?\n")
        check("the glob expands to both paths in byte order",
              console.wait_for(b"\r\n</tmp/slopsh-glob-a>\r\n</tmp/slopsh-glob-b>\r\n"))
        check("the prompt returns after globbing", console.wait_for(PROMPT))

        for line in (b"stage5_emit() {\n", b"cat <<EOF\n", b"function-${1}\n", b"EOF\n"):
            console.type(line)
            check(f"continuation prompt after {line.rstrip().decode()!r}",
                  console.wait_for(b"\r\n> "))
        console.type(b"}\n")
        check("the function definition is complete", console.wait_for(PROMPT))
        console.type(b"stage5_emit ok\n")
        check("the function expands its argument in the here-document",
              console.wait_for(b"\r\nfunction-ok\r\n"))
        check("the prompt returns after the function", console.wait_for(PROMPT))

        # Ctrl-C at the prompt drops the line being typed.
        console.type(b"printf 'drop-%s\\n' ran")
        console.read(0.5)
        console.type(b"\x03")
        check("Ctrl-C at the prompt shows a fresh prompt", console.wait_for(PROMPT))
        console.type(b"printf 'status=%s\\n' \"$?\"\n")
        check("the dropped line did not run (status 130)",
              console.wait_for(b"status=130\r\n") and b"drop-ran\r\n" not in console.output)
        check("the prompt returns after the status", console.wait_for(PROMPT))

        # Ctrl-C ends the foreground job only; the shell keeps running.
        console.type(b"cat; printf 'not-%s\\n' run\n")
        console.read(1.0)
        console.type(b"\x03")
        check("Ctrl-C ends the foreground command", console.wait_for(PROMPT))
        console.type(b"printf 'after-%s\\n' \"$?\"\n")
        check("the shell keeps running and reports status 130",
              console.wait_for(b"after-130\r\n"))
        check("the rest of the interrupted line did not run",
              b"not-run" not in console.output)
        check("the shell did not exit", b"slopinit: shell exited" not in console.output)
        check("the prompt returns after Ctrl-C", console.wait_for(PROMPT))

        # A trap on INT runs at the prompt.
        console.type(b"trap 'printf \"trap-%s\\n\" ran' INT\n")
        check("trap is set", console.wait_for(PROMPT))
        console.type(b"\x03")
        check("Ctrl-C runs the INT trap", console.wait_for(b"trap-ran\r\n"))
        check("the prompt returns after the trap", console.wait_for(PROMPT))
        console.type(b"trap - INT\n")
        check("the trap is reset", console.wait_for(PROMPT))

        # A background job that reads the terminal stops; fg resumes it.
        console.type(b"cat &\n")
        check("& reports the job number", console.wait_for(b"[1] "))
        check("the prompt returns after &", console.wait_for(PROMPT))
        console.read(1.0)
        console.type(b"jobs\n")
        check("jobs lists the job stopped by terminal input",
              console.wait_for(b"[1] + Stopped (SIGTTIN) cat\r\n"))
        check("the prompt returns after jobs", console.wait_for(PROMPT))
        console.type(b"fg\n")
        check("fg names the job", console.wait_for(b"fg\r\ncat\r\n"))
        console.read(0.5)
        console.type(b"from-fg\n")
        console.read(0.5)
        console.type(b"\x04")
        check("the job reads the terminal in the foreground",
              console.wait_for(b"from-fg\r\nfrom-fg\r\n"))
        check("the prompt returns after the job ends", console.wait_for(PROMPT))

        # Ctrl-Z stops the foreground job; fg continues it; Ctrl-C ends it.
        console.type(b"cat\n")
        console.read(1.0)
        console.type(b"\x1a")
        check("Ctrl-Z stops the foreground job",
              console.wait_for(b"[1] + Stopped (SIGTSTP) cat\r\n"))
        check("the prompt returns after Ctrl-Z", console.wait_for(PROMPT))
        console.type(b"fg %1\n")
        check("fg continues the stopped job", console.wait_for(b"cat\r\n"))
        console.read(1.0)
        console.type(b"\x03")
        check("Ctrl-C ends the continued job", console.wait_for(PROMPT))

        console.type(b"slopctl status shell\n")
        check("PID 1 still supervises the shell", console.wait_for(b"state=running"))
        check("the prompt returns after slopctl", console.wait_for(PROMPT))

        console.type(b"slopctl poweroff\n")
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
            # make, the runner, QEMU and tee share the test's private process group.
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


def booted_image(output):
    """The initramfs run-qemu.sh passed to QEMU, from its "run: booting" line, or None."""
    match = re.search(rb"run: booting \S+ with (\S+) \(Ctrl-A X", output)
    return match.group(1).decode("utf-8", "replace") if match else None


def same_file(a, b):
    return a is not None and os.path.realpath(a) == os.path.realpath(b)


def accelerator(output):
    """The accelerator line run-qemu.sh printed before starting QEMU."""
    marker = b"run: accelerator: "
    index = output.find(marker)
    if index < 0:
        return "unknown (no accelerator line from run-qemu.sh)"
    end = output.find(b"\n", index)
    line = output[index + len(marker):end if end >= 0 else len(output)]
    return line.decode("ascii", "replace").strip()


def main():
    result = run(sys.argv[1] if len(sys.argv) > 1 else "make")
    try:
        kernel_version = subprocess.check_output(
            [sys.executable, "-I", ROOT / "scripts/kernel-version.py", KERNEL],
            stderr=subprocess.DEVNULL, text=True, timeout=5).strip()
    except (OSError, subprocess.SubprocessError):
        kernel_version = "unknown"
    accel = accelerator(console_output).split()[0]
    lines = []
    if run_seconds is not None:
        lines.append(f"qemu-timing: accel={accel} duration={run_seconds:.2f}s "
                     f"deadline={TIMEOUT:g}s QEMU boot (slopsh console), whole run")
    for line in lines:
        print(line)
    REPORT.parent.mkdir(parents=True, exist_ok=True)
    REPORT.write_text(
        "test: interactive Slopsh on the QEMU console (make run)\n"
        f"when: {STAMP}\n"
        f"kernel: {KERNEL}\n"
        f"kernel version: {kernel_version}\n"
        f"initramfs requested: {INITRAMFS}\n"
        f"initramfs booted: {booted or 'unknown (no run: booting line)'}\n"
        f"accelerator: {accelerator(console_output)}\n"
        f"timeout: {TIMEOUT:g}s\n"
        + "".join(line + "\n" for line in lines) +
        "checks: boot network configuration, gateway ping, optional kernel.org DNS/ping/TCP, prompt, typed and multiline commands, history recall, redirected pipeline, "
        "glob, function with here-document, Ctrl-C at the prompt and on a foreground job, "
        "INT trap, background job stopped by terminal input and fg, "
        "Ctrl-Z and fg, slopctl status, slopctl poweroff\n"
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
