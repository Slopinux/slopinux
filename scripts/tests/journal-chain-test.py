#!/usr/bin/env python3
"""The journal's three programs together on this host (D-273): slopinit's side of it in the test program
logfwd-test, sloplogd and sloplog. In their own repositories each has a suite that speaks the
protocol itself; here they must understand each other. sloplog is the only way this test reads.

Environment: BUILD, and optionally SLOPLOG_LOGD for another build of sloplogd, and
SLOPLOG_TEST_POLL_LIMIT and SLOPLOG_TEST_QUERY_LIMIT in seconds.
"""
from contextlib import contextmanager
import os
from pathlib import Path
import re
import select
import shutil
import signal
import socket
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[2]
BUILD = Path(os.environ.get("BUILD", ROOT / "build"))
LOGD = Path(os.environ.get("SLOPLOG_LOGD", BUILD / "bin/sloplogd"))
LOG = BUILD / "bin/sloplog"
LOGFWD = BUILD / "bin/logfwd-test"
# One for each build of sloplogd, so that two of these tests can run at once.
WORK = Path(os.path.relpath(BUILD, ROOT)) / ("c" + LOGD.name.removeprefix("sloplogd"))
STAMP = r"[0-9]{4}-[0-9]{2}-[0-9]{2} [0-9]{2}:[0-9]{2}:[0-9]{2} "
failures = checks = 0


def limit(name, default):
    """A time limit in seconds. The slopcc build's targets pass longer ones (D-149)."""
    text = os.environ.get(name) or str(default)
    if not re.fullmatch(r"[1-9][0-9]*", text):
        print(f"journal-chain-test: {name}={text!r}: expected a positive integer", file=sys.stderr)
        sys.exit(2)
    return int(text)


POLL_TIMEOUT = limit("SLOPLOG_TEST_POLL_LIMIT", 10)
QUERY_TIMEOUT = limit("SLOPLOG_TEST_QUERY_LIMIT", 5)


def check(name, condition, detail=""):
    global failures, checks
    checks += 1
    if not condition:
        failures += 1
        print(f"journal-chain-test: FAIL: {name}: {detail}", file=sys.stderr)


def environment():
    return {**os.environ, "SLOPLOG_SOCKET_DIR": str(WORK), "SLOPLOG_DEV_LOG": str(WORK / "dev.log"),
            "SLOPLOG_JOURNAL_DIR": str(WORK / "journal"), "SLOPLOG_CONFIG": str(WORK / "none.conf")}


def query(*args):
    return subprocess.run([LOG, *args], env=environment(), capture_output=True,
                          timeout=QUERY_TIMEOUT)


def lines(*args):
    """What sloplog prints, without the times."""
    result = query(*args)
    return [re.sub(f"^{STAMP}", "", line) for line in result.stdout.decode().splitlines()] \
        if result.returncode == 0 else None


def wait_until(condition, timeout=POLL_TIMEOUT):
    deadline = time.monotonic() + timeout
    while not (value := condition()) and time.monotonic() < deadline:
        time.sleep(0.02)
    return value


@contextmanager
def running(command, timeout=POLL_TIMEOUT):
    """A program that ends with this block, with SIGKILL if SIGTERM is not enough."""
    with subprocess.Popen(command, env=environment(), stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT) as process:
        try:
            yield process
        finally:
            process.terminate()
            try:
                process.wait(timeout)
            except subprocess.TimeoutExpired:
                process.kill()


@contextmanager
def journal():
    """A sloplogd with an empty journal."""
    shutil.rmtree(WORK, ignore_errors=True)
    WORK.mkdir(parents=True)
    with running([LOGD]) as process:
        if not wait_until(lambda: query().returncode == 0):
            process.kill()
            raise RuntimeError(f"sloplogd does not answer: {process.communicate()[0]!r}")
        yield
    check("sloplogd ends", process.returncode != -signal.SIGKILL, "it needed SIGKILL")


def follow(command, first, send, then, timeout=POLL_TIMEOUT):
    """FIRST lines of a program that does not end by itself, the result of send(), THEN more lines
    and the program's status. Each part has fewer lines if they do not come in time."""
    with running(command, timeout) as process:
        rest = b""

        def read(count):
            nonlocal rest
            deadline = time.monotonic() + timeout
            while rest.count(b"\n") < count and (left := deadline - time.monotonic()) > 0 \
                    and select.select([process.stdout], [], [], left)[0] \
                    and (data := os.read(process.stdout.fileno(), 65536)):
                rest += data
            *whole, rest = rest.split(b"\n", count)
            return [line.decode(errors="replace") for line in whole]

        before, sent, after = read(first), send(), read(then)
    return before, sent, after, process.returncode


def forward(mode):
    return subprocess.run([LOGFWD, mode], env=environment(), capture_output=True, timeout=30)


def reading():
    """What sloplog shows of records with different users, and its options."""
    with journal():
        result = forward("identity")
        # A record without a user has sloplogd's own, which sloplog shows unless it is root.
        user = f" uid={os.getuid()} gid={os.getgid()}" if os.getuid() or os.getgid() else ""
        unit, own = "unitsvc[4242] uid=1000 gid=1002: unit line", f"slopinit[1]{user}!: unit line"
        wait_until(lambda: len(lines() or []) >= 2)
        check("slopinit's two kinds of record", result.returncode == 0 and lines() == [unit, own],
              repr((result, lines())))
        check("sloplog -u", (lines("-u", "unitsvc"), lines("-u", "slopinit"), lines("-u", "no"))
              == ([unit], [own], []), repr(lines()))
        check("sloplog -n", lines("-n", "1") == [own], repr(lines("-n", "1")))
        with socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM) as sender:
            sender.connect(str(WORK / "dev.log"))
            sender.send(b"sensor\n\x1b[31mred\nFORGED\n")
        devlog = [f"devlog:sensor[{os.getpid()}] uid={os.getuid()} gid={os.getgid()}: "
                  "\\x1b[31mred", "    FORGED"]
        wait_until(lambda: lines("-i", "sensor"))
        check("a hostile message through /dev/log", lines("-i", "sensor") == devlog,
              repr(lines("-i", "sensor")))
        check("an ident is no service", lines("-u", "sensor") == [], repr(lines("-u", "sensor")))
        check("the order", lines() == [unit, own, *devlog], repr(lines()))

        before, sent, after, status = follow([LOG, "-f"], 4, lambda: forward("identity"), 2)
        plain = [[re.sub(f"^{STAMP}", "", line) for line in part] for part in (before, after)]
        check("sloplog -f begins with what is there", plain[0] == [unit, own, *devlog], repr(before))
        check("sloplog -f prints new records", sent.returncode == 0 and plain[1] == [unit, own],
              repr((sent, after)))
        check("sloplog -f ends with SIGTERM", status == -signal.SIGTERM, repr(status))

        # Four writers fit; a fifth is refused, which sloplog reports.
        writers = [socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) for _ in range(5)]
        for writer in writers:
            writer.connect(str(WORK / "log.sock"))
        wait_until(lambda: query().stderr)
        check("a refused writer", query().stderr == b"sloplog: 1 ingest connection(s) refused "
              b"because all slots were in use\n", repr(query().stderr))
        for writer in writers:
            writer.close()


def silence():
    """A follower that lives but does not print enough makes the suite fail soon, not wait, and is
    gone afterwards even if it ignores SIGTERM."""
    for text, first, then in (("", [], []), ("1\\n2\\n3\\nno end", ["1", "2", "3"], []),
                              ("1\\n2\\n3\\n4\\n5\\nno end", ["1", "2", "3", "4"], ["5"])):
        start = time.monotonic()
        found = follow(["sh", "-c", f"trap '' TERM; printf '{text}'; exec sleep 60"], 4,
                       lambda: None, 2, timeout=1)
        check(f"a silent follower after {len(first + then)} lines",
              found == (first, None, then, -signal.SIGKILL) and time.monotonic() - start < 30,
              f"{found} after {time.monotonic() - start:.1f} s")


def losses():
    """slopinit's queue with a service that floods it and one that does not (#287)."""
    for order in ("flood-first", "quiet-first"):
        with journal():
            result = forward(order)
            check(f"{order}: queue drops counted and reported",
                  result.returncode == 0 and wait_until(lambda: any(
                      "bytes dropped" in line and "noisy" in line
                      for line in lines("-u", "slopinit") or [])), repr(lines("-u", "slopinit")))
            quiet = lines("-u", "quiet")
            check(f"{order}: quiet root records all reach the journal",
                  [line.partition(": ")[2] for line in quiet] == [f"quiet {i}" for i in range(80)],
                  f"received {len(quiet)} of 80")
            check(f"{order}: flooding service still gets through",
                  any(" uid=1000 " in line for line in lines("-u", "noisy")))


def bursts():
    """A burst larger than the 16 KiB share of its service must arrive completely while sloplogd
    is there: both limits of the queue make one attempt to send before anything is dropped.
    One larger than any pipe and than the whole queue must end too (#536); what is lost is reported."""
    for mode, count in (("supervise-read", 200), ("supervise-close", 400)):
        with journal():
            result = forward(mode)
            check(f"{mode}: forwarder exits 0", result.returncode == 0,
                  result.stderr.decode(errors="replace"))
            wait_until(lambda: len(lines("-u", "svc") or []) >= count)
            found = [line.partition(": ")[2] for line in lines("-u", "svc")]
            check(f"{mode}: all {count} lines arrive",
                  found == [f"line-{i:03d} " + "x" * 70 for i in range(count)],
                  f"received {len(found)} of {count}")
            notes = [line for line in lines("-u", "slopinit") if "bytes dropped" in line]
            check(f"{mode}: no loss note", not notes, repr(notes))
    with journal():
        result = forward("supervise-large")
        check("supervise-large: forwarder exits 0", result.returncode == 0,
              result.stderr.decode(errors="replace"))

        def lost():
            return any("bytes dropped" in line and " svc=" in line
                       for line in lines("-u", "slopinit") or [])
        # All lines, or a note that some are lost. More lines may follow a note.
        wait_until(lambda: len(lines("-u", "svc") or []) == 900 or lost())
        found = [line.partition(": ")[2] for line in lines("-u", "svc")]
        sent = [f"line-{i:03d} " + "x" * 70 for i in range(900)]
        note = lost()
        check("supervise-large: whole lines in their order, and a note if some are lost",
              found and found == [line for line in sent if line in found] and note == (found != sent),
              f"received {len(found)} of 900, note {note}")


def main():
    os.chdir(ROOT)
    reading()
    silence()
    losses()
    bursts()
    result = query()
    check("sloplog without sloplogd", result.returncode == 1, repr(result))
    shutil.rmtree(WORK, ignore_errors=True)
    if failures:
        print(f"journal-chain-test: FAIL ({failures} of {checks} checks)", file=sys.stderr)
        return 1
    print(f"journal-chain-test: PASS ({checks} checks, {LOGD.name})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
