#!/usr/bin/env python3
"""Host tests of sloplog: a socket of this test stands for sloplogd (D-273).

It compares every byte that sloplog asks and prints. sloplogd's own suite sends it the same questions,
and scripts/tests/journal-chain-test.py in Slopinux/slopinux runs the two together.

Environment: BUILD, and optionally SLOPLOG_TEST_QUERY_LIMIT, the seconds that one run may take.
"""
import os
from pathlib import Path
import re
import shutil
import signal
import socket
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
BUILD = Path(os.environ.get("BUILD", ROOT / "build"))
LOG = BUILD / "bin/sloplog"
WORK = Path(os.path.relpath(BUILD, ROOT)) / "l"  # a socket's name has at most 107 bytes
failures = checks = 0

_ENTRIES = (b"ENTRY 1 1766000000123456789 1 0 0 0 slopinit - out 16\nslopinit: ready\n"
            b"ENTRY 2 1766000001000000000 301 1000 1002 0 web-app - err 10\nunit line\n"
            b"ENTRY 3 1766000002000000000 500 1001 1001 1 - sensor out 7\nreading")
_TEXT = (b"2025-12-17 19:33:20 slopinit[1]: slopinit: ready\n"
         b"2025-12-17 19:33:21 web-app[301] uid=1000 gid=1002!: unit line\n"
         b"2025-12-17 19:33:22 devlog:sensor[500] uid=1001 gid=1001: reading\n")
_SIX = (b"sloplog: 1 record(s) dropped because the journal could not be written\n"
        b"sloplog: 2 oversized /dev/log datagram(s) rejected\n"
        b"sloplog: 3 journal record(s) rate-limited\n"
        b"sloplog: 4 /dev/log ident(s) matched a managed service name\n"
        b"sloplog: 5 /dev/log datagram(s) had no credentials\n"
        b"sloplog: 6 malformed /dev/log datagram(s)\n")
_ALL = (_SIX + b"sloplog: 7 ingest connection(s) refused because all slots were in use\n"
        b"sloplog: 10 untrusted record(s) dropped by the storage quota\n")

# What sloplogd answers, and what sloplog prints for it to its output and its error output.
# ONLY ADD to this list: every later sloplog must understand these answers, because the programs of
# one system can have different ages (D-266).
REPLIES = [
    ("today's", _ENTRIES + b"END 4 1 2 3 4 5 6 7 8 9 10\n", _TEXT, _ALL),
    ("today's without a record", b"END 1 0 0 0 0 0 0 0 0 0 0\n", b"", b""),
    # An older sloplogd: the last four counters came later.
    ("one without the last four counters", _ENTRIES + b"END 4 1 2 3 4 5 6\n", _TEXT, _SIX),
    ("one without counters", _ENTRIES + b"END 4\n", _TEXT, b""),
    # What a later sloplogd may add at the end of a line.
    ("one with more fields",
     _ENTRIES.replace(b" out 7\n", b" out 7 new 8\n") + b"END 4 1 2 3 4 5 6 7 8 9 10 11 new=12\n",
     _TEXT, _ALL),
]

EMPTY = b"END 1 0 0 0 0 0 0 0 0 0 0\n"
# The arguments and what sloplog asks: sloplogd's messages.py keeps the same requests (D-266).
REQUESTS = [
    ([], b"QUERY tail=0 after=0\n"),
    (["-n", "3"], b"QUERY tail=3 after=0\n"),
    (["-u", "login"], b"QUERY service=login tail=0 after=0\n"),
    (["-i", "sensor"], b"QUERY ident=sensor tail=0 after=0\n"),
    (["-i", "sensor", "-n", "4294967295", "-u", "login"],
     b"QUERY service=login ident=sensor tail=4294967295 after=0\n"),
]
WRONG = [["-n"], ["-u"], ["-i"], ["-n", "x"], ["-n", ""], ["-n", "-1"], ["-n", "4294967296"],
         ["-x"], ["alpha"], ["-f", "more"]]


def entry(payload, seq=1, uid=0, gid=0, name=b"alpha - out"):
    return b"ENTRY %d 1766000000123456789 42 %d %d %d %s %d\n%s" % (
        seq, uid, gid, name.startswith(b"- "), name, len(payload), payload)


HOSTILE = b"CONTROL:\x1b[31mred\x1b[0m\r\b\x7f\\x1b\t\xc3\xa9\nFORGED\n"
# A payload and its text: it cannot control the terminal or pass for another record.
TEXTS = [
    (HOSTILE, b"CONTROL:\\x1b[31mred\\x1b[0m\\x0d\\x08\\x7f\\\\x1b\t\\xc3\\xa9\n    FORGED\n"),
    (b"no line break", b"no line break\n"),
    (b"", b"\n"),
    (b"two\n\n", b"two\n    \n"),
    (bytes(range(9)), b"".join(b"\\x%02x" % n for n in range(9)) + b"\n"),
    (b"x" * 4096, b"x" * 4096 + b"\n"),
]
STAMP = b"2025-12-17 19:33:20 "
# Users and groups that are not both 0 are shown.
IDENTITIES = [(0, 0, b"alpha[42]: x\n"), (1000, 1002, b"alpha[42] uid=1000 gid=1002: x\n"),
              (0, 1002, b"alpha[42] uid=0 gid=1002: x\n"), (1000, 0, b"alpha[42] uid=1000 gid=0: x\n")]
# What no sloplogd answers: sloplog must stop with an error and not wait, crash or read too far.
BROKEN = {
    "nothing": (b"", b"malformed response"),
    "half a line": (b"END 1", b"malformed response"),
    "no END": (entry(b"x"), b"malformed response"),
    "another word": (b"ENTRIES 1\n", b"malformed entry"),
    "an empty line": (b"\n", b"malformed entry"),
    "too few fields": (b"ENTRY 1 2 3 0 0 0 alpha - out\n", b"malformed entry"),
    "a number that is none": (b"ENTRY 1x 2 3 0 0 0 alpha - out 0\n", b"malformed entry"),
    "a number over 64 bits": (b"ENTRY 18446744073709551616 2 3 0 0 0 alpha - out 0\n",
                              b"malformed entry"),
    "another origin": (b"ENTRY 1 2 3 0 0 2 alpha - out 0\n", b"malformed entry"),
    "another stream": (b"ENTRY 1 2 3 0 0 0 alpha - log 0\n", b"malformed entry"),
    "a payload over the limit": (entry(b"x" * 4097), b"malformed entry"),
    "half a payload": (b"ENTRY 1 2 3 0 0 0 alpha - out 5\nabc", b"truncated entry"),
}


def limit(name, default):
    """A time limit in seconds. The slopcc build's target passes a longer one (D-149)."""
    text = os.environ.get(name) or str(default)
    if not re.fullmatch(r"[1-9][0-9]*", text):
        print(f"sloplog-test: {name}={text!r}: expected a positive integer", file=sys.stderr)
        sys.exit(2)
    return int(text)


QUERY_TIMEOUT = limit("SLOPLOG_TEST_QUERY_LIMIT", 5)


def check(name, condition, detail=""):
    global failures, checks
    checks += 1
    if not condition:
        failures += 1
        print(f"sloplog-test: FAIL: {name}: {detail}", file=sys.stderr)


def environment():
    return {**os.environ, "SLOPLOG_SOCKET_DIR": str(WORK), "TZ": "UTC0"}


def run(*args):
    return subprocess.run([LOG, *args], env=environment(), capture_output=True,
                          timeout=QUERY_TIMEOUT)


def answer(server, reply):
    """Take one connection and its request, answer and hang up; the request."""
    connection, _ = server.accept()
    with connection:
        connection.settimeout(QUERY_TIMEOUT)
        with connection.makefile("rb") as stream:
            request = stream.readline()
        try:
            connection.sendall(reply)
        except ConnectionError:
            pass  # sloplog may stop at the first wrong line
    return request


def ask(server, reply, *args):
    """(status, output, error output, request) of one run of sloplog."""
    with subprocess.Popen([LOG, *args], env=environment(), stdout=subprocess.PIPE,
                          stderr=subprocess.PIPE) as process:
        try:
            request = answer(server, reply)
            output, errors = process.communicate(timeout=QUERY_TIMEOUT)
        except (TimeoutError, subprocess.TimeoutExpired):
            process.kill()
            return None, *process.communicate(), None
    return process.returncode, output, errors, request


def follow(server):
    """sloplog -f begins with ten records and then asks only for newer ones, also after a
    restart of sloplogd, whose counters then begin again."""
    replies = [
        (b"QUERY tail=10 after=0\n", entry(b"one\n", 7) + b"END 8 0 0 2 0 0 0 0 0 0 0\n"),
        (b"QUERY tail=0 after=7\n", b"END 8 0 0 2 0 0 0 0 0 0 0\n"),
        (b"QUERY tail=0 after=7\n", entry(b"two\n", 8) + b"END 9 0 0 3 0 0 0 0 0 0 0\n"),
        (b"QUERY tail=0 after=8\n", b"END 9 0 0 0 0 0 0 0 0 0 0\n"),
        (b"QUERY tail=0 after=8\n", entry(b"three\n", 9) + b"END 10 0 0 0 0 0 0 0 0 0 0\n"),
        (b"QUERY tail=0 after=9\n", b"END 2 0 0 0 0 0 0 0 0 0 0\n"),
        (b"QUERY tail=0 after=0\n", b"END 2 0 0 0 0 0 0 0 0 0 0\n"),
    ]
    with subprocess.Popen([LOG, "-f"], env=environment(), stdout=subprocess.PIPE,
                          stderr=subprocess.PIPE) as process:
        try:
            for number, (wanted, reply) in enumerate(replies):
                request = answer(server, reply)
                check(f"question {number} of sloplog -f", request == wanted, repr(request))
        except TimeoutError:
            check("sloplog -f goes on asking", False, "no question came")
        process.send_signal(signal.SIGTERM)
        try:
            output, errors = process.communicate(timeout=QUERY_TIMEOUT)
        finally:
            process.kill()  # or the end of the block would wait for a follower that goes on
    prefix = STAMP + b"alpha[42]: "
    check("sloplog -f prints each record once",
          output == b"".join(prefix + text for text in (b"one\n", b"two\n", b"three\n")),
          repr(output))
    check("sloplog -f says what was lost since the last answer, and that sloplogd restarted",
          errors == b"sloplog: 2 journal record(s) rate-limited\n"
                    b"sloplog: 1 journal record(s) rate-limited\n"
                    b"sloplog: the journal daemon restarted\n", repr(errors))


def main():
    os.chdir(ROOT)
    shutil.rmtree(WORK, ignore_errors=True)
    WORK.mkdir(parents=True)
    result = run()
    check("without sloplogd", result.returncode == 1 and result.stdout == b"" and
          result.stderr.startswith(b"sloplog: cannot connect to "), repr(result))
    result = run("--help")
    check("--help", result.returncode == 0 and result.stdout.startswith(b"usage: sloplog ") and
          result.stderr == b"", repr(result))
    for args in WRONG:
        result = run(*args)
        check(f"wrong arguments {args}", result.returncode == 2 and
              result.stdout.startswith(b"usage: sloplog "), repr(result))

    with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as server:
        server.bind(str(WORK / "logq.sock"))
        server.listen()
        server.settimeout(QUERY_TIMEOUT)
        for args, request in REQUESTS:
            found = ask(server, EMPTY, *args)
            check(f"the question for {args}", found == (0, b"", b"", request), repr(found))
        found = ask(server, b"", "-u", "s" * 600)
        check("a name too long for a question", found[0] == 1 and found[3] == b"" and
              found[2] == b"sloplog: query too long\n", repr(found))
        for name, reply, output, errors in REPLIES:
            found = ask(server, reply)[:3]
            check(f"a kept reply, {name}", found == (0, output, errors), repr(found))
        for payload, text in TEXTS:
            found = ask(server, entry(payload) + EMPTY)[:3]
            check(f"the text of {payload[:60]!r}",
                  found == (0, STAMP + b"alpha[42]: " + text, b""), repr(found))
        for uid, gid, text in IDENTITIES:
            found = ask(server, entry(b"x", uid=uid, gid=gid) + EMPTY)[:3]
            check(f"a record of {uid} and {gid}", found == (0, STAMP + text, b""), repr(found))
        found = ask(server, entry(b"x", name=b"- sensor err") + EMPTY)[:3]
        check("a record from /dev/log always has its user", found ==
              (0, STAMP + b"devlog:sensor[42] uid=0 gid=0!: x\n", b""), repr(found))
        for name, (reply, message) in BROKEN.items():
            status, _, errors, _ = ask(server, reply)
            check(f"a broken answer, {name}", status == 1 and
                  errors == b"sloplog: " + message + b"\n", repr((status, errors)))
        follow(server)

    shutil.rmtree(WORK, ignore_errors=True)
    if failures:
        print(f"sloplog-test: FAIL ({failures} of {checks} checks)", file=sys.stderr)
        return 1
    print(f"sloplog-test: PASS ({checks} checks)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
