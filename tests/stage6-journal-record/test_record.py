#!/usr/bin/env python3
"""What stage6-journal-record sends to sloplogd, and what it refuses, on the host.

The program always uses /run/slop/log.sock. PROGRAM is its source with another socket (at-path.c),
on which this test listens. The expected bytes are those of a managed record in
sloplog/protocol.h of Slopinux/slopinux.

usage: test_record.py PROGRAM DIRECTORY, which is replaced
"""
import os
from pathlib import Path
import re
import shutil
import socket
import subprocess
import sys
import time

checks = 0


def check(ok, what):
    global checks
    checks += 1
    if not ok:
        sys.exit(f"stage6-journal-record-test: FAIL: {what}")


def start(*arguments):
    return subprocess.Popen([PROGRAM, "log.sock", *arguments], stdout=subprocess.PIPE,
                            stderr=subprocess.PIPE)


def end(process):
    output, errors = process.communicate(timeout=60)
    return process.returncode, output, errors.decode()


def main():
    # Nobody listens, and there is no socket at all.
    status, output, errors = end(start("alice", "hello"))
    check((status, output, errors)
          == (1, b"", "stage6-journal-record: connect: No such file or directory\n"),
          f"without a socket: {status} {output} {errors}")

    server = socket.socket(socket.AF_UNIX)
    server.bind("log.sock")  # relative: the path of a checkout may be too long for a socket
    server.listen()
    server.settimeout(60)

    for service, message in (("alice", b"hello"), ("s" * 63, b"x"), ("a", b""),
                             ("a", "Grüße\n RECORD 1 2 b out 3\n".encode()),
                             ("a", b"y" * 100000)):
        before = time.time_ns()
        process = start(service, message)
        connection, _ = server.accept()
        connection.settimeout(60)
        with connection, connection.makefile("rb") as stream:
            data = stream.read()
        status, output, errors = end(process)
        after = time.time_ns()
        name = f"{service} {message[:30]}"
        check((status, output, errors)
              == (0, b"recorded " + service.encode() + b": " + message + b"\n", ""),
              f"{name}: {status} {output[:200]} {errors}")
        header, _, sent = data.partition(b"\n")
        fields = re.fullmatch(rb"RECORD ([0-9]+) ([0-9]+) (\S+) out ([0-9]+)", header)
        check(fields and fields[3] == service.encode() and int(fields[2]) == process.pid,
              f"{name}: the header is {header[:300]}, the process {process.pid}")
        check(before <= int(fields[1]) <= after, f"{name}: the time {fields[1]} is not now")
        check(int(fields[4]) == len(message) and sent == message,
              f"{name}: {len(sent)} bytes after a header that says {fields[4]}")

    server.setblocking(False)
    for arguments in ((), ("a",), ("a", "b", "c"), ("", "b"), ("s" * 64, "b")):
        found = end(start(*arguments))
        check(found == (2, b"", "usage: stage6-journal-record SERVICE MESSAGE\n"),
              f"arguments {arguments}: {found}")
        try:
            server.accept()
            check(False, f"arguments {arguments}: it connects")
        except BlockingIOError:
            pass
    print(f"stage6-journal-record-test: PASS ({checks} checks)")


if __name__ == "__main__":
    PROGRAM, directory = Path(sys.argv[1]).resolve(), Path(sys.argv[2])
    shutil.rmtree(directory, ignore_errors=True)
    directory.mkdir(parents=True)
    os.chdir(directory)
    main()
