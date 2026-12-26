#!/usr/bin/env python3
"""stage6-crash-writer on the host: it writes until it is killed, and `verify` finds every loss.

Files made here, with the format written out again, must be read in the same way. What a power cut
leaves behind is tested only in QEMU (run-test-stage6-crash in Slopinux/slopinux): SIGKILL loses
nothing that was written.

usage: test_writer.py PROGRAM BUILD; all files are in a new directory in BUILD
"""
import contextlib
import fcntl
import os
from pathlib import Path
import shutil
import signal
import subprocess
import sys
import tempfile
import threading
import time

RECORD, BATCH = 64, 16
USAGE = "usage: stage6-crash-writer write|verify /DIR TAG\n"
checks = 0


def check(ok, what):
    global checks
    checks += 1
    if not ok:
        sys.exit(f"stage6-crash-writer-test: FAIL: {what}")


def run(*arguments):
    try:
        result = subprocess.run([PROGRAM, *arguments], capture_output=True, text=True, timeout=30)
    except subprocess.TimeoutExpired:
        check(False, f"{arguments}: it does not end")
    return result.returncode, result.stdout, result.stderr


@contextlib.contextmanager
def started(*command, limit=30):
    """The running program and its output, a pipe that holds only 4 KiB. It is killed at the end,
    after `limit` seconds, which ends every wait for its output, and when this test is stopped."""
    reading, writing = os.pipe()
    with os.fdopen(reading) as output:
        try:
            # Before it starts: with more than that in the pipe already the kernel refuses it.
            fcntl.fcntl(writing, fcntl.F_SETPIPE_SZ, 4096)
            process = subprocess.Popen(command, stdout=writing)
        finally:
            os.close(writing)
        timer = threading.Timer(limit, process.kill)
        try:
            timer.start()
            yield process, output
        finally:
            timer.cancel()
            process.kill()
            process.wait()


def test_started():
    """With a program that says how much its output holds, and then nothing for a minute."""
    command = (sys.executable, "-c", "import fcntl, time\n"
               "print(fcntl.fcntl(1, fcntl.F_GETPIPE_SZ), flush=True)\ntime.sleep(60)")
    begin = time.monotonic()
    with started(*command, limit=1) as (process, output):
        lines = [output.readline() for _ in range(3)]
    check(lines == ["4096\n", "", ""] and process.returncode == -signal.SIGKILL
          and time.monotonic() - begin < 30, f"a silent program: {lines}, {process.returncode}")
    try:  # SIGTERM while this test waits for a line
        with started(*command) as (process, output):
            output.readline()
            threading.Timer(0.5, os.kill, (os.getpid(), signal.SIGTERM)).start()
            output.readline()
        stopped = None
    except SystemExit as error:
        stopped = error.code
    check(stopped == 128 + signal.SIGTERM and process.returncode == -signal.SIGKILL
          and time.monotonic() - begin < 30, f"SIGTERM: {stopped}, {process.returncode}")


def record(tag, index):
    """TAG INDEX SUM and dots; SUM is FNV-1a of the tag and the index as 8 bytes."""
    total = 2166136261
    for byte in tag.encode() + index.to_bytes(8, "little"):
        total = (total ^ byte) * 16777619 % 2**32
    return f"{tag} {index:010} {total:08x} ".ljust(RECORD - 1, ".").encode() + b"\n"


def log(tag, count):
    return b"".join(record(tag, index) for index in range(count))


def test_links():
    """Another run of this test, with a link where its files used to be: `test` in the build
    directory, or the entry in it. What the link leads to must stay as it is. That run ends at its
    first check, because its program is `false`."""
    for place in ("test", "test/stage6-crash-writer"):
        with tempfile.TemporaryDirectory(dir=BUILD, prefix="stage6-crash-writer-test-") as work:
            outside, build = Path(work, "outside"), Path(work, "build")
            for path in (outside, outside / "stage6-crash-writer"):
                path.mkdir()
                (path / "marker").write_text("of somebody else")
            outside.chmod(0o750)
            link = build / place
            link.parent.mkdir(parents=True)
            link.symlink_to(outside)

            def state():
                return [(path, path.lstat().st_mode, path.lstat().st_mtime_ns)
                        for path in (outside, *sorted([*outside.rglob("*"), *build.rglob("*")]))]

            before = state()
            result = subprocess.run([sys.executable, __file__, shutil.which("false"), build],
                                    capture_output=True, text=True, timeout=60)
            check(result.returncode == 1 and "-test: FAIL: boot-1: it ended" in result.stderr,
                  f"{place}: {result.returncode} {result.stderr}")
            check(state() == before, f"{place} is a link: something behind it changed, or is left")


def main():
    # An exit runs what `started` does at the end; the default action would leave the program there.
    signal.signal(signal.SIGTERM, lambda number, frame: sys.exit(128 + number))
    test_started()
    data = TOP / "data"
    for tag, batches in (("boot-1", 3), ("sixteen-letters0", 1)):
        path, state = data / f"{tag}.log", data / f"{tag}.state"
        with started(PROGRAM, "write", data, tag) as (process, output):
            lines = [output.readline() for _ in range(batches + 1)]
            # A program that ended may still count as running just after the end of its output.
            check(all(lines) and process.poll() is None,
                  f"{tag}: it ended, or was too slow, after {lines}")
            # What it calls durable must be there at once.
            held, claimed = path.read_bytes(), int(state.read_text())
            # Nobody reads its output now, so it soon stops in the middle of a line. The state may
            # not be ahead of the log then.
            size = -1
            while size != (size := path.stat().st_size):
                time.sleep(0.3)
            check(int(state.read_text()) * RECORD <= path.stat().st_size,
                  f"{tag}: the state is ahead of {size} bytes")
        check(lines == [f"crash-writer: {tag} started\n",
                        *(f"crash-writer: {tag} durable {BATCH * (n + 1)}\n"
                          for n in range(batches))], f"{tag}: it says {lines}")
        check(claimed >= batches * BATCH and claimed % BATCH == 0
              and len(held) >= batches * BATCH * RECORD, f"{tag}: {claimed}, {len(held)} bytes")
        check(held == log(tag, len(held) // RECORD + 1)[:len(held)], f"{tag}: other records")
        content, claimed = path.read_bytes(), int(state.read_text())
        valid, tail = divmod(len(content), RECORD)
        found = run("verify", data, tag)
        check(valid >= claimed and found == (
            0, f"crash-writer: verify {tag} records={valid} state={claimed} tail={tail}\n"
               f"crash-writer: verify {tag} ok\n", ""), f"{tag}: {found}")
        found = run("write", data, tag)
        check(found == (1, f"crash-writer: {tag} FAIL: create log: File exists\n", "")
              and path.read_bytes() == content, f"{tag} again: {found}")
        check([p.stat().st_mode & 0o777 for p in (data, path, state)] == [0o700, 0o600, 0o600],
              f"{tag}: other modes")

    # Files made here: the content of TAG.log and of TAG.state, and what verify counts and says.
    def verify(what, content, text, records, tail, why=None, tag="t"):
        for name, value in (("log", content), ("state", text)):
            path = TOP / f"{tag}.{name}"
            path.unlink(missing_ok=True)
            if value is not None:
                path.write_bytes(value)
        shown = "none" if why == "missing" else int(text)
        reason = f"missing or malformed {tag}.state" if why == "missing" else \
            f"state {shown} does not match {records} valid records"
        found = run("verify", TOP, tag)
        check(found == (
            1 if why else 0,
            f"crash-writer: verify {tag} records={records} state={shown} tail={tail}\n"
            f"crash-writer: verify {tag} " + (f"FAIL: {reason}\n" if why else "ok\n"), ""),
            f"{what}: {found}")

    good = log("t", 160)
    verify("the state is the log", good, b"160\n", 160, 0)
    verify("more records than the state", good, b"144\n", 160, 0)
    verify("half a record at the end", good + record("t", 160)[:30], b"160\n", 160, 30)
    verify("nothing yet", b"", b"0\n", 0, 0)
    verify("a record is missing", good[:-RECORD], b"160\n", 159, 0, "lost")
    verify("one byte is missing", good[:-1], b"160\n", 159, RECORD - 1, "lost")
    verify("the log is empty", b"", b"16\n", 0, 0, "lost")
    # verify reads 64 records at a time: a wrong one in the second part, and the last of the first.
    for index in (0, 63, 64, 100):
        for name, wrong in (("a changed byte", record("t", index)[:-2] + b"!\n"),
                            ("another tag", record("u", index)),
                            ("another index", record("t", index + 1)),
                            ("zeros", bytes(RECORD))):
            broken = good[:index * RECORD] + wrong + good[(index + 1) * RECORD:]
            verify(f"{name} in record {index}", broken, b"160\n", index,
                   len(good) - index * RECORD, "lost")
    verify("a wrong record after the state", good + bytes(RECORD), b"160\n", 160, RECORD)
    verify("no whole batch", good, b"150\n", 160, 0, "batch")
    for text in (None, b"", b"\n", b"160", b"16x\n", b"-16\n", b"160\n\n", b"00000000160\n",
                 b"1" * 40 + b"\n"):
        verify(f"the state {text}", good, text, 160, 0, "missing")
    (TOP / "t.log").unlink()
    found = run("verify", TOP, "t")
    check(found == (1, "crash-writer: t FAIL: open log: No such file or directory\n", ""),
          f"no log: {found}")

    # Refused before anything is made.
    before = sorted(TOP.rglob("*"))
    new = f"{TOP}/new"
    for arguments in ((), ("write",), ("write", new), ("write", new, "t", "t"), ("read", new, "t"),
                      ("write", "new", "t"), ("write", "/" + "d" * 200, "t"), ("write", "", "t"),
                      *(("write", new, tag) for tag in ("", "a" * 17, "A", "a/b", "..", "a b"))):
        status, output, errors = run(*arguments)
        check((status, output) == (2, "") and errors.startswith(USAGE),
              f"arguments {arguments}: {status} {output} {errors}")
    check(sorted(TOP.rglob("*")) == before, "a refused command made something")
    found = run("write", f"{new}/deeper", "t")
    check(found == (1, "crash-writer: t FAIL: mkdir: No such file or directory\n", ""),
          f"no parent: {found}")
    test_links()
    print(f"stage6-crash-writer-test: PASS ({checks} checks)")


if __name__ == "__main__":
    PROGRAM, BUILD = (Path(argument).resolve() for argument in sys.argv[1:])
    # New, so that nothing which is there already, or behind a link, is written or removed.
    with tempfile.TemporaryDirectory(dir=BUILD, prefix="stage6-crash-writer-test-") as directory:
        TOP = Path(directory)
        os.chdir(TOP)
        main()
