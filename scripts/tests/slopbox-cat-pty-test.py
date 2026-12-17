#!/usr/bin/env python3
"""Regression test for issue #160: `slopbox cat` on a terminal must write each line
as it arrives, not wait for a full read buffer or end of input.

Usage: slopbox-cat-pty-test.py PATH-TO-SLOPBOX
"""

import errno
import os
import select
import subprocess
import sys
import termios
import time


def fail(message, output=b""):
    if output:
        print(f"slopbox-cat-pty-test: FAIL: {message}: {output!r}", file=sys.stderr)
    else:
        print(f"slopbox-cat-pty-test: FAIL: {message}", file=sys.stderr)
    return 1


def read_until(master, expected, timeout):
    """Reads until expected appears or timeout expires; returns everything read."""
    data = b""
    deadline = time.monotonic() + timeout
    while expected not in data:
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            break
        ready, _, _ = select.select([master], [], [], remaining)
        if not ready:
            break
        try:
            chunk = os.read(master, 4096)
        except OSError as error:
            if error.errno == errno.EIO:
                break
            raise
        if not chunk:
            break
        data += chunk
    return data


def main():
    if len(sys.argv) != 2:
        return fail("usage: slopbox-cat-pty-test.py PATH-TO-SLOPBOX")
    box = sys.argv[1]
    master, slave = os.openpty()
    child = None
    try:
        attrs = termios.tcgetattr(slave)
        attrs[1] &= ~termios.OPOST  # keep the bytes exact
        attrs[3] &= ~termios.ECHO   # only cat may put the line on the terminal
        termios.tcsetattr(slave, termios.TCSANOW, attrs)

        child = subprocess.Popen([box, "cat"], stdin=slave, stdout=slave,
                                 stderr=subprocess.PIPE)
        os.close(slave)
        slave = -1

        first = b"first line\n"
        os.write(master, first)
        data = read_until(master, first, 3.0)
        if data != first:
            return fail("first line did not appear before end of input", data)

        second = b"second line\n"
        os.write(master, second)
        data = read_until(master, second, 3.0)
        if data != second:
            return fail("second line did not appear before end of input", data)

        os.write(master, b"\x04")  # Ctrl-D at the start of a line: end of input
        try:
            stderr = child.communicate(timeout=3.0)[1]
        except subprocess.TimeoutExpired:
            return fail("cat did not exit after Ctrl-D")
        if child.returncode != 0:
            return fail(f"cat exited {child.returncode} after Ctrl-D", stderr)
        if stderr:
            return fail("cat wrote to stderr", stderr)
        print("slopbox-cat-pty-test: PASS")
        return 0
    finally:
        if child is not None and child.poll() is None:
            child.kill()
            child.wait(timeout=2)
        if slave >= 0:
            os.close(slave)
        os.close(master)


if __name__ == "__main__":
    sys.exit(main())
