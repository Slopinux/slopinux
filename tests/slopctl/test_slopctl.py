#!/usr/bin/env python3
"""What slopctl sends to PID 1, what it makes of the answer, and what it refuses, on the host.

The program always uses /run/slop/control.sock. PROGRAM is its source with another socket (at-path.c), on
which this test listens in the place of slopinit. The protocol is in slopinit/include/slopinit.h.

usage: test_slopctl.py PROGRAM BUILD; all files are in a new directory in BUILD
"""
import os
from pathlib import Path
import socket
import subprocess
import sys
import tempfile

USAGE = (b"usage: slopctl list|status NAME|start NAME|stop NAME|restart NAME|reload [NAME]|"
         b"enable [--now] NAME|disable NAME|poweroff|reboot\n")

# Answers of slopinit as they were sent on the day they were added here: the command, the answer, and
# slopctl's exit status, output and errors. ONLY ADD to this list. Every later slopctl must understand
# them (D-266), because the programs of one system can have different ages. slopinit's side is in
# tests/slopinit/control-messages.c.
KEPT_ANSWERS = [
    (["list"], b"OK\nlogger\trunning\tenabled\t71\tJournal daemon\n"
               b"spare\tstopped\tdisabled\t0\t\nEND\n", 0,
     b"logger\trunning\tenabled\t71\tJournal daemon\nspare\tstopped\tdisabled\t0\t\n", b""),
    (["status", "logger"], b"OK\nname=logger\nstate=running\nenabled=yes\npid=71\nexit=0\n"
                           b"description=Journal daemon\nEND\n", 0,
     b"name=logger\nstate=running\nenabled=yes\npid=71\nexit=0\n"
     b"description=Journal daemon\n", b""),
    (["reload"], b"OK\nlogger\tunchanged\nspare\tstarted\nEND\n", 0,
     b"logger\tunchanged\nspare\tstarted\n", b""),
    (["reload"], b"OK\nEND\n", 0, b"", b""),
    (["start", "logger"], b"OK\n", 0, b"", b""),
    (["enable", "--now", "logger"], b"OK\n", 0, b"", b""),
    (["poweroff"], b"OK\n", 0, b"", b""),
    (["reboot"], b"OK\n", 0, b"", b""),
    (["stop", "no-such-unit"], b"ERR unknown service\n", 1, b"",
     b"slopctl: unknown service\n"),
    # What a later slopinit may add.
    (["status", "logger"], b"OK\nname=logger\nstate=running\nnew=1\nEND\n", 0,
     b"name=logger\nstate=running\nnew=1\n", b""),
]

# The request for each command.
REQUESTS = [
    (["list"], b"LIST\n"),
    (["status", "web"], b"STATUS web\n"),
    (["start", "web"], b"START web\n"),
    (["stop", "web"], b"STOP web\n"),
    (["restart", "web"], b"RESTART web\n"),
    (["enable", "web"], b"ENABLE web\n"),
    (["enable", "--now", "web"], b"ENABLE web NOW\n"),
    (["enable", "web", "--now"], b"ENABLE web NOW\n"),
    (["disable", "web"], b"DISABLE web\n"),
    (["reload"], b"RELOAD\n"),
    (["reload", "web"], b"RELOAD web\n"),
    (["poweroff"], b"POWEROFF\n"),
    (["reboot"], b"REBOOT\n"),
    # Capitals too; and what it does not know goes to slopinit, which refuses it.
    (["Status", "web"], b"STATUS web\n"),
    (["frobnicate", "web"], b"FROBNICATE web\n"),
]

REFUSED = [
    [], ["list", "web"], ["poweroff", "now"], ["reboot", "now"], ["status"], ["start"],
    ["stop"], ["restart"], ["disable"], ["enable"], ["start", "web", "db"], ["reload", "web", "db"],
    ["enable", "web", "db"], ["enable", "--now", "web", "db"], ["frobnicate"],
    ["x" * 32, "web"],
]

checks = 0


def check(ok, what):
    global checks
    checks += 1
    if not ok:
        sys.exit(f"slopctl-test: FAIL: {what}")


def start(*arguments, output=subprocess.PIPE):
    return subprocess.Popen([PROGRAM, "control.sock", *arguments], stdout=output,
                            stderr=subprocess.PIPE)


def end(process):
    output, errors = process.communicate(timeout=60)
    return process.returncode, output, errors


def ask(server, arguments, pieces, **options):
    """Answer one run of slopctl with `pieces`, and return its request and how it ended."""
    process = start(*arguments, **options)
    connection, _ = server.accept()
    connection.settimeout(60)
    with connection, connection.makefile("rb") as stream:
        request = stream.readline()
        try:
            for piece in pieces:
                connection.sendall(piece)
        except BrokenPipeError:
            pass  # slopctl does not read all of an answer that is too long
    return request, end(process)


def main():
    status = end(start("list"))
    check(status == (1, b"", b"slopctl: cannot connect to /run/slop/control.sock: errno 2\n"),
          f"without a socket: {status}")

    server = socket.socket(socket.AF_UNIX)
    server.bind("control.sock")  # relative: the path of a checkout may be too long for a socket
    server.listen()
    server.settimeout(60)

    for arguments, request in REQUESTS:
        ended = arguments[0].lower() in ("list", "status", "reload")
        found = ask(server, arguments, [b"OK\nEND\n" if ended else b"OK\n"])
        check(found == (request, (0, b"", b"")), f"{arguments}: {found}")
    for arguments, answer, *expected in KEPT_ANSWERS:
        _, found = ask(server, arguments, [answer])
        check(found == tuple(expected), f"{arguments} and the kept answer {answer}: {found}")

    # The limit of the protocol is 511 bytes with the newline.
    name = "n" * (511 - len("STATUS \n"))
    found = ask(server, ["status", name], [b"OK\nEND\n"])
    check(found == (b"STATUS " + name.encode() + b"\n", (0, b"", b"")), f"the longest: {found}")

    # An answer in many pieces, and one of many lines.
    _, found = ask(server, ["list"], [bytes([byte]) for byte in b"OK\na\tb\nEND\n"])
    check(found == (0, b"a\tb\n", b""), f"byte by byte: {found}")
    lines = b"".join(b"unit%03d\tstopped\tdisabled\t0\t%s\n" % (i, b"d" * 100) for i in range(400))
    _, found = ask(server, ["list"], [b"OK\n", lines, b"END\n"])
    check(found == (0, lines, b""), f"{len(lines)} bytes: {found[0]} {len(found[1])} {found[2]}")
    # A line that only begins like the end, and a unit with that name.
    _, found = ask(server, ["list"], [b"OK\nENDING\tx\nEND\ty\nEND\n"])
    check(found == (0, b"ENDING\tx\nEND\ty\n", b""), f"names that look like the end: {found}")

    for answer in (b"", b"OK", b"NO\n", b"ok\nEND\n", b"ERR", b"\n", b"\0OK\n"):
        _, found = ask(server, ["list"], [answer])
        check(found == (1, b"", b"slopctl: malformed response\n"), f"the answer {answer}: {found}")

    # An answer that ends too early, at every byte after the first line, and one that is too long (#557).
    whole = b"OK\na\tb\nEND\n"
    cut = [(["list"], whole[:size]) for size in range(3, len(whole))]
    cut += [(["list"], b"OK\nEND"), (["status", "web"], b"OK\n"), (["reload"], b"OK\n"),
            (["reload", "web"], b"OK\n"), (["start", "web"], b"OK\nweb"),
            (["list"], b"OK\n" + lines * 2 + b"END\n")]
    for arguments, answer in cut:
        _, found = ask(server, arguments, [answer])
        check(found == (1, b"", b"slopctl: incomplete response\n"),
              f"{arguments} and {answer[:30]}, {len(answer)} bytes: {found[0]} {found[1][:30]} {found[2]}")

    with open("/dev/full", "wb") as full:
        _, found = ask(server, ["list"], [b"OK\na\nEND\n"], output=full)
    check(found == (1, None, b"slopctl: cannot write the output: errno 28\n"), f"/dev/full: {found}")

    # Wrong arguments: nothing is sent.
    server.setblocking(False)
    for arguments, expected in [(["--help"], (0, USAGE, b"")),
                                (["status", name + "n"], (2, b"", b"slopctl: request too long\n")),
                                *((arguments, (2, USAGE, b"")) for arguments in REFUSED)]:
        found = end(start(*arguments))
        check(found == expected, f"{arguments}: {found}")
        try:
            server.accept()
            check(False, f"{arguments}: it connects")
        except BlockingIOError:
            pass


if __name__ == "__main__":
    PROGRAM, BUILD = (Path(path).resolve() for path in sys.argv[1:])
    with tempfile.TemporaryDirectory(dir=BUILD, prefix="slopctl-test-") as work:
        os.chdir(work)
        main()
    print(f"slopctl-test: PASS ({checks} checks)")
