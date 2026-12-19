"""Running a test program that is expected to die of a signal (slopcc's UBSan suites).

A program that dies of SIGILL, SIGFPE or SIGSEGV makes the kernel produce a core dump
when the core-size limit allows it, and the process is not reaped until the dump is
written or a core_pattern pipe handler (apport, systemd-coredump) has consumed it. One
such handler costs from milliseconds to seconds per crash, and under load more than any
per-run timeout. The project's shell suites therefore run every crashing child as
`(ulimit -c 0; timeout N prog)` (scripts/tests/ubsan-trap-test.sh, libc-test.sh,
malloc-test.sh, ...). run_program() does the same: RLIMIT_CORE 0 (soft and hard) in the
child, stdin from /dev/null, and a timeout that covers only the program's own run. A
timeout is reported as such, with the elapsed time, never as a status.
"""
import resource
import subprocess
import time

SIGNALS = {-4: "trap", -8: "sigfpe", -11: "sigsegv"}
# The status the suites' run() helpers give a command that timed out (no real status
# is below -64); the message beside it says "timed out after S s".
TIMED_OUT = -1000


def _no_core():
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))


def run_program(argv, timeout, cwd=None, env=None):
    """Run argv without core dumps; (status, stdout, stderr, seconds). status is None
    when the program did not finish within timeout seconds (it is then killed)."""
    start = time.monotonic()
    try:
        p = subprocess.run(argv, cwd=cwd, env=env, stdin=subprocess.DEVNULL,
                           stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                           timeout=timeout, preexec_fn=_no_core)
    except subprocess.TimeoutExpired:
        return None, "", "", time.monotonic() - start
    return (p.returncode, p.stdout.decode("utf-8", "replace"),
            p.stderr.decode("utf-8", "replace"), time.monotonic() - start)


def outcome(status, seconds):
    """A case's outcome: ok, trap, sigfpe, sigsegv, "status N" or "timeout after S s"."""
    if status is None:
        return "timeout after %.1f s" % seconds
    if status == 0:
        return "ok"
    return SIGNALS.get(status, "status %d" % status)


def core_note():
    """The host's core-dump setting, for the suites' summaries (it explains slow runs
    elsewhere; with RLIMIT_CORE 0 a pipe handler is still started but stores nothing)."""
    try:
        with open("/proc/sys/kernel/core_pattern", encoding="utf-8", errors="replace") as f:
            pattern = f.read().strip()
    except OSError:
        pattern = "unreadable"
    soft, hard = resource.getrlimit(resource.RLIMIT_CORE)
    lim = lambda v: "unlimited" if v == resource.RLIM_INFINITY else str(v)
    return "kernel core_pattern %r, inherited RLIMIT_CORE %s/%s, children run with 0" % (
        pattern, lim(soft), lim(hard))


class Timing:
    """Totals of the program runs of a suite, for its summary line."""

    def __init__(self):
        self.runs = 0
        self.seconds = 0.0
        self.slowest = 0.0

    def add(self, seconds):
        self.runs += 1
        self.seconds += seconds
        self.slowest = max(self.slowest, seconds)

    def summary(self):
        return "%d program runs in %.1f s, slowest %.2f s" % (self.runs, self.seconds,
                                                              self.slowest)
