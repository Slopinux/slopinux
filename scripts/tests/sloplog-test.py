#!/usr/bin/env python3
"""Host tests for the persistent sloplogd journal and sloplog (Stage 3 #5, Stage 6 #7)."""

import os
import re
import resource
import select
import shutil
import signal
import socket
import subprocess
import sys
import threading
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tests/sloplogd"))
sys.dont_write_bytecode = True
from messages import DATAGRAMS, QUERIES, RECORDS, REPLIES  # noqa: E402

BUILD = Path(os.environ.get("BUILD", ROOT / "build"))
WORK = None
LOGD = Path(os.environ.get("SLOPLOG_LOGD", str(BUILD / "bin" / "sloplogd")))
LOG = BUILD / "bin" / "sloplog"
JOURNAL_TEST = BUILD / "bin" / "journal-test"
RATELIMIT_TEST = Path(os.environ.get("SLOPLOG_RATELIMIT_TEST",
                                     str(BUILD / "bin" / "ratelimit-test")))
failures = 0
checks = 0
daemon = None


def limit(name, default):
    """A time limit in seconds. The slopcc build's target passes longer ones: its code is
    not optimised (Stage 8 #14j, D-149)."""
    text = os.environ.get(name) or str(default)
    if not re.fullmatch(r"[1-9][0-9]*", text):
        print(f"sloplog-test: {name}={text!r}: expected a positive integer", file=sys.stderr)
        sys.exit(2)
    return int(text)


# Records reach the journal asynchronously: a check that needs one polls for it, up
# to this many seconds, instead of sleeping a fixed time a loaded machine overruns.
POLL_TIMEOUT = limit("SLOPLOG_TEST_POLL_LIMIT", 10)
# One run of the sloplog client.
QUERY_TIMEOUT = limit("SLOPLOG_TEST_QUERY_LIMIT", 5)


def check(name, condition, detail=""):
    global failures, checks
    checks += 1
    if condition:
        print(f"sloplog-test: PASS: {name}")
    else:
        failures += 1
        print(f"sloplog-test: FAIL: {name}{': ' + detail if detail else ''}",
              file=sys.stderr)


def env(journal=None, devlog=None, config=None):
    value = os.environ.copy()
    value["SLOPLOG_SOCKET_DIR"] = str(WORK)
    value["SLOPLOG_JOURNAL_DIR"] = str(journal or (WORK / "journal"))
    value["SLOPLOG_DEV_LOG"] = str(devlog or (WORK / "dev.log"))
    value["SLOPLOG_CONFIG"] = str(config or (WORK / "sloplog.conf"))
    return value


def write_config(text):
    path = WORK / "sloplog.conf"
    path.write_text(text)
    return path


def stop_logd(process):
    if process is None or process.poll() is not None:
        return process
    process.terminate()
    try:
        process.wait(timeout=2)
    except subprocess.TimeoutExpired:
        process.kill()
        process.wait()
    return process


def start_logd(overrides=None, preexec=None):
    global daemon
    for name in ("log.sock", "logq.sock", "dev.log"):
        try:
            (WORK / name).unlink()
        except FileNotFoundError:
            pass
    process = subprocess.Popen([str(LOGD)], env=overrides or env(),
                               stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                               preexec_fn=preexec)
    daemon = process
    deadline = time.monotonic() + POLL_TIMEOUT
    while process.poll() is None and time.monotonic() < deadline:
        if (WORK / "logq.sock").exists() and (WORK / "log.sock").exists() and \
                (WORK / "dev.log").exists():
            # A socket file exists once bound; an answered query shows the daemon
            # has entered its loop and serves all three sockets.
            if wait_for_query(max(0.0, deadline - time.monotonic())):
                return process
            break
        time.sleep(0.02)
    stop_logd(process)
    out, err = process.communicate(timeout=2)
    raise RuntimeError(f"sloplogd did not start: {out!r} {err!r}")


def ingest(sock, service, text, pid=42, stream="out", uid=None, gid=None):
    payload = text.encode()
    identity = ""
    if uid is not None:
        identity += f" uid={uid}"
    if gid is not None:
        identity += f" gid={gid}"
    header = (f"RECORD {time.time_ns()} {pid} {service} {stream} "
              f"{len(payload)}{identity}\n").encode()
    sock.sendall(header + payload)


def devlog_send(ident, text, total_size=None):
    payload = (ident + "\n" + text).encode()
    if total_size is not None:
        payload = payload + b"x" * max(0, total_size - len(payload))
    sock = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
    sock.connect(str(WORK / "dev.log"))
    sock.send(payload)
    sock.close()


def query(*args):
    result = subprocess.run([str(LOG), *args], env=env(), capture_output=True,
                            timeout=QUERY_TIMEOUT)
    return result


class Entry:
    def __init__(self, fields, payload):
        self.seq = int(fields[1])
        self.timestamp = int(fields[2])
        self.pid = int(fields[3])
        self.uid = int(fields[4])
        self.gid = int(fields[5])
        self.origin = int(fields[6])
        self.service = fields[7].decode()
        self.ident = fields[8].decode()
        self.stream = fields[9].decode()
        self.payload = payload


def raw_query(*args):
    """Run the query protocol directly and return (entries, END counters)."""
    return raw_request(("QUERY " + " ".join(args) + "\n").encode())


def raw_request(request):
    sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    # A daemon that stops answering fails the check instead of hanging the suite.
    sock.settimeout(30)
    sock.connect(str(WORK / "logq.sock"))
    sock.sendall(request)
    stream = sock.makefile("rb")
    entries = []
    counters = None
    try:
        while True:
            line = stream.readline()
            if not line:
                raise RuntimeError("query ended without END")
            fields = line.split()
            if not fields:
                continue
            if fields[0] == b"END":
                values = [int(value) for value in fields[1:]]
                if len(values) != 11:
                    raise RuntimeError(f"bad END line: {line!r}")
                counters = {
                    "next_seq": values[0],
                    "disk_drops": values[1],
                    "oversized": values[2],
                    "rate_limited": values[3],
                    "spoofed": values[4],
                    "no_credentials": values[5],
                    "malformed": values[6],
                    "refused_ingest": values[7],
                    "trusted_drops": values[8],
                    "untrusted_drops": values[9],
                    "byte_drops": values[10],
                }
                break
            if fields[0] != b"ENTRY" or len(fields) != 11:
                raise RuntimeError(f"bad response line: {line!r}")
            length = int(fields[10])
            payload = stream.read(length)
            if len(payload) != length:
                raise RuntimeError("truncated entry payload")
            entries.append(Entry(fields, payload))
    finally:
        stream.close()
        sock.close()
    return entries, counters


def wait_for_query(timeout=3.0):
    deadline = time.time() + timeout
    while time.time() < deadline:
        try:
            raw_query()
            return True
        except (OSError, RuntimeError):
            time.sleep(0.02)
    return False


def journal_state(*args):
    """raw_query(), or ([], None) when the daemon does not answer."""
    try:
        return raw_query(*args)
    except (OSError, RuntimeError):
        return [], None


def has_payload(payload, *args):
    return any(entry.payload == payload for entry in journal_state(*args)[0])


def counter(name):
    counters = journal_state("service=nonesuch")[1]
    return counters[name] if counters is not None else -1


def daemon_answers():
    """A query round trip. The daemon serves queries one at a time in accept order,
    so an answer means every query client that connected earlier has been handled."""
    return journal_state("service=nonesuch")[1] is not None


def wait_until(condition, timeout=POLL_TIMEOUT):
    """Poll `condition` until it is true or `timeout` seconds pass; return its last
    value. The check that follows still decides the outcome."""
    deadline = time.monotonic() + timeout
    while True:
        value = condition()
        if value or time.monotonic() >= deadline:
            return value
        time.sleep(0.02)


def kept_requests():
    """sloplogd still accepts every message in tests/sloplogd/messages.py (D-266)."""
    logd = start_logd(env(journal=WORK / "kept"))
    stored = []
    for data, (stamp, pid, uid, gid, service, stream, payload) in RECORDS:
        stored.append((stamp, pid, os.getuid() if uid is None else uid,
                       os.getgid() if gid is None else gid, 0, service, "-", stream, payload))
        with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as sock:
            sock.connect(str(WORK / "log.sock"))
            sock.sendall(data)
            wait_until(lambda: len(journal_state()[0]) >= len(stored))
        check(f"sloplogd stores the kept record {data[:60]!r}",
              [fields_of(entry) for entry in journal_state()[0]] == stored,
              repr([fields_of(entry) for entry in journal_state()[0]][-1:]))
    before = time.time_ns()
    for data, (ident, payload) in DATAGRAMS:
        with socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM) as sock:
            sock.connect(str(WORK / "dev.log"))
            sock.send(data)
        stored.append((None, os.getpid(), os.getuid(), os.getgid(), 1, "-", ident, "out", payload))
        wait_until(lambda: len(journal_state()[0]) >= len(stored))
        entry = (journal_state()[0] or [None])[-1]
        check(f"sloplogd stores the kept datagram {data!r}",
              entry is not None and fields_of(entry)[1:] == stored[-1][1:] and
              before <= entry.timestamp <= time.time_ns(),
              repr(entry and fields_of(entry)))
    for request, expected in QUERIES:
        try:
            entries, counters = raw_request(request)
        except (OSError, RuntimeError) as error:
            check(f"sloplogd answers the kept query {request!r}", False, repr(error))
            continue
        check(f"sloplogd answers the kept query {request!r}",
              [entry.seq for entry in entries] == expected and
              all(fields_of(entry)[1:] == stored[entry.seq - 1][1:] for entry in entries) and
              counters["next_seq"] == len(stored) + 1,
              f"{[entry.seq for entry in entries]} {counters}")
    stop_logd(logd)


def fields_of(entry):
    return (entry.timestamp, entry.pid, entry.uid, entry.gid, entry.origin, entry.service,
            entry.ident, entry.stream, entry.payload)


def kept_replies():
    """sloplog still understands every answer in tests/sloplogd/messages.py (D-266)."""
    directory = WORK / "r"
    directory.mkdir()
    with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as server:
        server.bind(str(directory / "logq.sock"))
        server.listen()
        server.settimeout(QUERY_TIMEOUT)

        def answer(reply):
            connection, _ = server.accept()
            with connection:
                connection.settimeout(QUERY_TIMEOUT)
                with connection.makefile("rb") as stream:
                    stream.readline()
                connection.sendall(reply)

        for name, reply, output, errors in REPLIES:
            thread = threading.Thread(target=answer, args=(reply,), daemon=True)
            thread.start()
            result = subprocess.run([str(LOG)], env=env() | {"SLOPLOG_SOCKET_DIR": str(directory),
                                                             "TZ": "UTC0"},
                                    capture_output=True, timeout=QUERY_TIMEOUT)
            thread.join()
            check(f"sloplog understands a kept reply, {name}",
                  (result.returncode, result.stdout, result.stderr) == (0, output, errors),
                  repr((result.returncode, result.stdout, result.stderr)))


def main():
    global WORK, daemon
    # Unix socket paths are limited to 108 bytes. Keep the fixture under build/
    # and pass a short relative path to the daemon/client.
    os.chdir(ROOT)
    build_rel = os.path.relpath(BUILD, ROOT)
    # One fixture per daemon binary, so make -j can run sloplog-test and
    # sloplog-test-ubsan at once (#68).
    WORK = Path(build_rel) / ("s" if LOGD.name == "sloplogd" else "s-" + LOGD.name)
    if len(str(WORK / "log.sock")) >= 108:
        print(f"sloplog-test: FAIL: socket path too long: {WORK}", file=sys.stderr)
        shutil.rmtree(WORK, ignore_errors=True)
        return 1
    shutil.rmtree(WORK, ignore_errors=True)
    WORK.mkdir(parents=True)
    write_config("# sloplogd defaults\n")

    unit = subprocess.run([str(JOURNAL_TEST), str(WORK / "unit")],
                          capture_output=True, timeout=30)
    check("journal record/recovery/rotation unit suite passes",
          unit.returncode == 0,
          (unit.stdout + unit.stderr).decode(errors="replace")[-1000:])
    # More than 64 distinct /dev/log uids (#69) need foreign SCM_CREDENTIALS, which this
    # unprivileged suite cannot send, so the rate limiter is unit-tested with a clock.
    unit = subprocess.run([str(RATELIMIT_TEST)], capture_output=True, timeout=30)
    check(f"rate limiter unit suite passes ({RATELIMIT_TEST.name})",
          unit.returncode == 0,
          (unit.stdout + unit.stderr).decode(errors="replace")[-2000:])

    # D-147: sloplogd runs with umask 077 for its files, but a missing /var or
    # /var/log must still be created 0755; otherwise a system-scope SPAM state
    # under /var/lib/spam is correctly refused as unsearchable. The journal
    # directory itself stays 0700 (D-053), and an existing parent keeps its mode.
    deep = WORK / "deep" / "log" / "slop"
    deep_logd = start_logd(overrides=env(journal=deep))
    try:
        check("journal parents are created 0755 and the journal directory 0700 under umask 077",
              (WORK / "deep").stat().st_mode & 0o777 == 0o755 and
              (WORK / "deep" / "log").stat().st_mode & 0o777 == 0o755 and
              deep.stat().st_mode & 0o777 == 0o700)
    finally:
        stop_logd(deep_logd)

    existing = WORK / "existing"
    existing.mkdir(mode=0o700)
    existing.chmod(0o700)
    deep = existing / "log" / "slop"
    deep_logd = start_logd(overrides=env(journal=deep))
    try:
        check("a pre-existing 0700 parent keeps its mode",
              (existing.stat().st_mode & 0o777) == 0o700 and
              ((existing / "log").stat().st_mode & 0o777) == 0o755 and
              (deep.stat().st_mode & 0o777) == 0o700)
    finally:
        stop_logd(deep_logd)

    # Exercise the actual PID 1 forwarder and journal, not just socket writes.
    for order in ("flood-first", "quiet-first"):
        logd = start_logd(overrides=env(journal=WORK / order))
        try:
            result = subprocess.run([BUILD / "bin/logfwd-test", order], env=env(),
                                    capture_output=True, timeout=30)
            check(f"{order}: queue drops counted and reported",
                  result.returncode == 0 and wait_until(lambda: any(
                      b"bytes dropped" in e.payload and b"noisy" in e.payload
                      for e in raw_query("service=slopinit")[0])))
            quiet, _ = raw_query("service=quiet")
            check(f"{order}: quiet root records all reach the journal",
                  [e.payload for e in quiet] == [f"quiet {i}\n".encode() for i in range(80)],
                  f"received {len(quiet)} of 80")
            check(f"{order}: flooding service still gets through",
                  any(e.uid == 1000 for e in raw_query("service=noisy")[0]))
        finally:
            stop_logd(logd)

    # A single service's burst larger than its 16 KiB share must still arrive
    # completely while sloplogd is live: both the per-service and queue limits
    # make one flush attempt before dropping.
    for mode, count in (("supervise-read", 200), ("supervise-close", 400)):
        logd = start_logd(overrides=env(journal=WORK / mode))
        try:
            result = subprocess.run([BUILD / "bin/logfwd-test", mode], env=env(),
                                    capture_output=True, timeout=30)
            check(f"{mode}: forwarder exits 0", result.returncode == 0,
                  result.stderr.decode(errors="replace"))
            wait_until(lambda: len(raw_query("service=svc")[0]) >= count)
            entries, _ = raw_query("service=svc")
            expected = [(f"line-{i:03d} " + "x" * 70 + "\n").encode()
                        for i in range(count)]
            check(f"{mode}: all {count} lines arrive",
                  [entry.payload for entry in entries] == expected,
                  f"received {len(entries)} of {count}")
            notes = [entry.payload for entry in raw_query("service=slopinit")[0]
                     if b"bytes dropped" in entry.payload]
            check(f"{mode}: no loss note", not notes, repr(notes))
        finally:
            stop_logd(logd)

    kept_requests()
    kept_replies()

    logd = start_logd()
    ingest_sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    ingest_sock.connect(str(WORK / "log.sock"))
    try:
        ingest(ingest_sock, "alpha", "alpha one\n")
        ingest(ingest_sock, "beta", "beta one\n")
        ingest(ingest_sock, "alpha", "alpha two\n")
        # One stream is ingested in order: the last record implies the others.
        wait_until(lambda: has_payload(b"alpha two\n", "service=alpha"))

        result = query("-u", "alpha")
        check("filter succeeds", result.returncode == 0, result.stderr.decode())
        check("filter keeps alpha", b"alpha one" in result.stdout and
              b"alpha two" in result.stdout, result.stdout.decode())
        check("filter drops beta", b"beta one" not in result.stdout)

        result = query("-n", "2")
        check("tail succeeds", result.returncode == 0, result.stderr.decode())
        check("tail keeps the last two", b"beta one" in result.stdout and
              b"alpha two" in result.stdout and b"alpha one" not in result.stdout)

        result = query()
        check("all records", b"alpha one" in result.stdout and
              b"beta one" in result.stdout and b"alpha two" in result.stdout)

        # #58: a query client that disconnects before reading its whole answer must
        # not kill the daemon with SIGPIPE (it did: slopinit then logged "logger
        # exited (status 13)" and the /dev/log selftest checks failed in QEMU). The
        # answer is about 1 MiB, far more than a Unix socket buffer holds (about
        # 100 KB), so the daemon is blocked in write() when a client that read only a
        # few bytes closes. Linux then fails that write with ECONNRESET (unread data),
        # which raises no signal. A client that closes before the daemon's first write
        # makes it fail with EPIPE and SIGPIPE; the second loop covers that path.
        for number in range(1000):
            ingest(ingest_sock, "bulk", f"bulk {number:04d} " + "x" * 1000 + "\n")
        ingest(ingest_sock, "bulkdone", "done\n")
        deadline = time.time() + 30
        while time.time() < deadline and not raw_query("service=bulkdone")[0]:
            time.sleep(0.1)
        _, before = raw_query("service=nonesuch")
        partial = []
        for _ in range(3):
            quitter = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            quitter.settimeout(10)
            quitter.connect(str(WORK / "logq.sock"))
            quitter.sendall(b"QUERY\n")
            partial.append(quitter.recv(16))
            time.sleep(0.2)  # let the daemon fill the socket buffer and block
            quitter.close()
        answered = daemon_answers()
        check("the hung-up clients received the start of an answer",
              all(chunk.startswith(b"ENTRY ") for chunk in partial), repr(partial))
        check("a query client that hangs up mid-answer does not kill sloplogd",
              answered and logd.poll() is None, f"exit status {logd.returncode}")
        for _ in range(3):
            quitter = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            quitter.connect(str(WORK / "logq.sock"))
            quitter.sendall(b"QUERY\n")
            quitter.close()
        answered = daemon_answers()
        check("a query client that hangs up before reading does not kill sloplogd",
              answered and logd.poll() is None, f"exit status {logd.returncode}")
        result = query("-u", "alpha")
        check("queries still work after a client hung up",
              result.returncode == 0 and b"alpha two" in result.stdout,
              result.stderr.decode())
        entries, after = raw_query("service=bulk")
        check("a later query still gets the whole answer", len(entries) == 1000,
              str(len(entries)))
        check("a hung-up client is not counted as a journal failure",
              before is not None and after is not None and
              after["disk_drops"] == before["disk_drops"], f"{before} {after}")
        ingest(ingest_sock, "alpha", "after hangup\n")
        devlog_send("hangup", "devlog after hangup")
        wait_until(lambda: has_payload(b"after hangup\n", "service=alpha") and
                   has_payload(b"devlog after hangup", "ident=hangup"))
        entries, _ = raw_query("service=alpha")
        check("ingest still works after a client hung up",
              any(entry.payload == b"after hangup\n" for entry in entries))
        entries, _ = raw_query("ident=hangup")
        check("/dev/log still works after a client hung up",
              len(entries) == 1 and entries[0].payload == b"devlog after hangup",
              str([(e.ident, e.payload) for e in entries]))

        journal_file = WORK / "journal" / "journal.log"
        status = journal_file.stat() if journal_file.exists() else None
        check("the active journal file exists", status is not None)
        if status is not None:
            check("the active journal file is mode 0600",
                  (status.st_mode & 0o777) == 0o600, oct(status.st_mode & 0o777))
            check("the journal holds records on disk", status.st_size > 0,
                  str(status.st_size))

        for identity in ("uid=1000", "gid=1000"):
            with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as half:
                half.settimeout(2)
                half.connect(str(WORK / "log.sock"))
                half.sendall(f"RECORD 1 42 half out 1 {identity}\nx".encode())
                half.shutdown(socket.SHUT_WR)
                try:
                    half.recv(1)
                except ConnectionResetError:
                    pass
            check(f"reject incomplete identity {identity}", not raw_query("service=half")[0])
        # A malformed managed record must close only its connection.
        bad = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        bad.connect(str(WORK / "log.sock"))
        bad.sendall(b"RECORD bad\n")
        time.sleep(0.05)
        bad.close()
        ingest(ingest_sock, "alpha", "after bad\n")
        wait_until(lambda: has_payload(b"after bad\n", "service=alpha"))
        result = query("-u", "alpha")
        check("logd survives a malformed record", b"after bad" in result.stdout)

        # A second root-only writer (login) must not displace PID 1's connection.
        second = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        second.connect(str(WORK / "log.sock"))
        ingest(second, "login", "login failed\n", pid=77, stream="err")
        ingest(ingest_sock, "alpha", "first still connected\n")
        wait_until(lambda: has_payload(b"login failed\n", "service=login") and
                   has_payload(b"first still connected\n", "service=alpha"))
        second.close()
        result = query()
        check("a second ingest writer is accepted",
              b"login failed" in result.stdout)
        check("the first ingest writer stays connected",
              b"first still connected" in result.stdout)

        # Follow mode: start with no history, then inject a record.
        follower = subprocess.Popen([str(LOG), "-f"], env=env(),
                                    stdout=subprocess.PIPE,
                                    stderr=subprocess.PIPE)
        time.sleep(0.1)
        ingest(ingest_sock, "gamma", "follow me\n")
        line = b""
        deadline = time.time() + POLL_TIMEOUT
        while time.time() < deadline:
            ready, _, _ = select.select([follower.stdout], [], [],
                                        max(0.0, deadline - time.time()))
            if not ready:
                break
            line = follower.stdout.readline()
            if b"follow me" in line:
                break
        check("follow prints a new record", b"follow me" in line, repr(line))
        follower.terminate()
        try:
            follower.wait(timeout=2)
        except subprocess.TimeoutExpired:
            follower.kill()

        # The journal is a disk store now: all 600 records must be queryable, and
        # the tail filter still returns only the last five.
        for i in range(600):
            ingest(ingest_sock, "ring", f"msg-{i}\n")
        wait_until(lambda: has_payload(b"msg-599\n", "service=ring"))
        result = query("-u", "ring", "-n", "5")
        check("ring tail succeeds", result.returncode == 0, result.stderr.decode())
        for i in range(595, 600):
            check(f"tail keeps msg-{i}", f"msg-{i}".encode() in result.stdout)
        entries, _ = raw_query("service=ring")
        check("all 600 disk records are returned", len(entries) == 600,
              str(len(entries)))
        check("the oldest disk record is kept", entries[0].payload == b"msg-0\n")

        # /dev/log: kernel credentials, sanitized ident, and no managed-service spoof.
        devlog_send("sensor", "devlog payload")
        ingest(ingest_sock, "spoofme", "managed payload\n")
        wait_until(lambda: has_payload(b"managed payload\n", "service=spoofme"))
        managed, _ = raw_query("service=spoofme")
        check("the managed record is on disk before the spoof test",
              len(managed) == 1, str([(e.service, e.payload) for e in managed]))
        devlog_send("spoofme", "untrusted payload")
        devlog_send("bad ident\x01", "sanitized payload")

        def devlog_done():
            sensors, _ = journal_state("ident=sensor")
            sanitized, counters = journal_state("ident=bad_ident_")
            return (any(e.origin == 1 for e in sensors) and sanitized and
                    counters is not None and counters["spoofed"] >= 1)
        # The datagrams are read in order: the last one implies the spoofed one.
        wait_until(devlog_done)
        entries, counters = raw_query()
        sensor = [entry for entry in entries
                  if entry.origin == 1 and entry.ident == "sensor"]
        check("/dev/log records are written",
              len(sensor) == 1 and sensor[0].payload == b"devlog payload",
              str([(e.ident, e.payload) for e in sensor]))
        if sensor:
            check("/dev/log records the kernel uid",
                  sensor[0].uid == os.getuid(), str(sensor[0].uid))
            check("/dev/log records the kernel gid",
                  sensor[0].gid == os.getgid(), str(sensor[0].gid))
        check("/dev/log ident is sanitized",
              any(entry.ident == "bad_ident_" for entry in entries))
        result = query("-i", "sensor")
        check("sloplog filters by /dev/log ident",
              result.returncode == 0 and b"devlog payload" in result.stdout,
              result.stdout.decode())
        result = query("-u", "sensor")
        check("a /dev/log ident is not a service filter",
              result.returncode == 0 and b"devlog payload" not in result.stdout)
        spoof_entries, _ = raw_query("service=spoofme")
        check("a /dev/log ident is never a managed service name",
              len(spoof_entries) == 1 and spoof_entries[0].payload ==
              b"managed payload\n", str([(e.service, e.payload) for e in spoof_entries]))
        check("spoofed /dev/log idents are counted",
              counters is not None and counters["spoofed"] >= 1,
              str(counters))

        # Hostile messages stay intact on disk, but cannot control the terminal or
        # impersonate a new record in the human-readable client output.
        hostile = "CONTROL:\x1b[31mred\x1b[0m\r\b\x7f\\x1b\té\nFORGED\n"
        devlog_send("escapecheck", hostile)
        wait_until(lambda: has_payload(hostile.encode(), "ident=escapecheck"))
        entries, _ = raw_query("ident=escapecheck")
        check("escaping preserves the original journal payload",
              len(entries) == 1 and entries[0].payload == hostile.encode())
        result = query("-i", "escapecheck")
        escaped = (b"CONTROL:\\x1b[31mred\\x1b[0m\\x0d\\x08\\x7f"
                   b"\\\\x1b\t\\xc3\\xa9\n    FORGED\n")
        check("sloplog escapes controls, non-ASCII and literal backslashes",
              result.returncode == 0 and escaped in result.stdout and
              b"\x1b" not in result.stdout and b"\r" not in result.stdout)
        check("embedded newlines cannot start an unindented forged record",
              b"\n    FORGED\n" in result.stdout and
              b"\nFORGED" not in result.stdout and
              not result.stdout.endswith(b"\n\n"))

        # Oversized datagrams are rejected and counted.
        devlog_send("big", "x" * 5000)
        wait_until(lambda: counter("oversized") >= 1)
        _, counters = raw_query()
        check("oversized /dev/log datagrams are counted",
              counters is not None and counters["oversized"] >= 1,
              str(counters))

        # #162: four ingest slots are available. A fifth concurrent connection
        # is closed, counted, and logged once for the whole refusal burst.
        extra_clients = []
        for index in range(3):
            client = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            client.connect(str(WORK / "log.sock"))
            extra_clients.append(client)
            ingest(client, f"extraslot{index}", f"extra slot {index}\n")
        wait_until(lambda: all(
            has_payload(f"extra slot {index}\n".encode(),
                        f"service=extraslot{index}") for index in range(3)))
        extra_entries = [entry for entry in raw_query()[0]
                         if entry.service.startswith("extraslot")]
        check("three more ingest writers are accepted when slots are free",
              len(extra_entries) == 3, str(len(extra_entries)))
        before_refused = counter("refused_ingest")
        for index in range(3):
            refused = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            refused.connect(str(WORK / "log.sock"))
            try:
                ingest(refused, "refused", f"refused {index}\n")
            except OSError:
                pass
            refused.close()
        wait_until(lambda: counter("refused_ingest") >= before_refused + 3)
        _, counters = raw_query()
        check("a fifth ingest connection is refused and counted",
              counters is not None and
              counters["refused_ingest"] >= before_refused + 3,
              str(counters))
        refused_entries, _ = raw_query("service=refused")
        check("records from refused ingest connections are not stored",
              not refused_entries,
              str([(entry.service, entry.payload) for entry in refused_entries]))
        result = query("-u", "alpha")
        check("sloplog reports refused ingest connections",
              result.returncode == 0 and
              b"ingest connection(s) refused" in result.stderr,
              result.stderr.decode())

        # Freeing one slot and accepting a new client ends the burst: the next
        # refusal is a new burst and logs another line.
        extra_clients.pop().close()
        replacement = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        replacement.connect(str(WORK / "log.sock"))
        ingest(replacement, "replacement", "replacement writer\n")
        wait_until(lambda: has_payload(b"replacement writer\n",
                                       "service=replacement"))
        before_second = counter("refused_ingest")
        refused = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        refused.connect(str(WORK / "log.sock"))
        refused.close()
        wait_until(lambda: counter("refused_ingest") >= before_second + 1)
        replacement.close()
        for client in extra_clients:
            client.close()

        # Restart: every record written before the restart is still there.
        ingest_sock.close()
        logd = stop_logd(logd)
        out, err = logd.communicate()
        check("logd stops cleanly", logd.returncode in (0, -signal.SIGTERM),
              f"returncode={logd.returncode} {err.decode(errors='replace')[-500:]}")
        check("each refusal burst logs one line",
              err.count(b"ingest connection refused") == 2,
              err.decode(errors="replace")[-500:])
        # Append garbage after the last record: startup must truncate it and keep
        # the good records.
        with journal_file.open("ab") as handle:
            handle.write(b"SLOPJNL1\x00\x00")
        logd = start_logd()
        ingest_sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        ingest_sock.connect(str(WORK / "log.sock"))
        entries, _ = raw_query("service=alpha")
        check("records survive a daemon restart",
              any(entry.payload == b"alpha one\n" for entry in entries))
        ingest(ingest_sock, "alpha", "after restart\n")
        wait_until(lambda: has_payload(b"after restart\n", "service=alpha"))
        entries, _ = raw_query("service=alpha")
        check("the journal appends after a truncated tail",
              any(entry.payload == b"after restart\n" for entry in entries))
        result = query("-u", "ring", "-n", "2")
        check("rotated/previous records survive a restart",
              b"msg-598" in result.stdout and b"msg-599" in result.stdout,
              result.stdout.decode()[-500:])

        # Two files in each ring. Untrusted traffic must rotate independently.
        ingest_sock.close()
        logd = stop_logd(logd)
        write_config("max_file_size = 8192\nkeep_files = 4\n")
        logd = start_logd(overrides=env(journal=WORK / "journal-config"))
        ingest_sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        ingest_sock.connect(str(WORK / "log.sock"))
        for i in range(10):
            ingest(ingest_sock, "rotatecfg", f"{i}:" + "z" * 1500 + "\n")
        wait_until(lambda: any(entry.payload.startswith(b"9:") for entry in
                               journal_state("service=rotatecfg")[0]))
        result = query("-u", "rotatecfg", "-n", "1")
        check("configured rotation keeps new records",
              result.returncode == 0 and b"9:" in result.stdout,
              result.stdout.decode()[-300:])
        check("configured rotation keeps journal.log.1",
              (WORK / "journal-config" / "journal.log.1").exists())
        check("configured rotation keeps only keep_files files",
              not (WORK / "journal-config" / "journal.log.2").exists())
        ingest(ingest_sock, "login", "trusted marker\n", uid=0, gid=0)
        wait_until(lambda: has_payload(b"trusted marker\n", "service=login"))
        for i in range(24):
            devlog_send("pressure", f"{i}:" + "d" * 1500)
        wait_until(lambda: any(e.payload.startswith(b"23:") for e in
                               journal_state("ident=pressure")[0]))
        check("devlog cannot rotate login records",
              has_payload(b"trusted marker\n", "service=login"))
        for i in range(24):
            ingest(ingest_sock, "worker", f"{i}:" + "w" * 1500, uid=1234, gid=1234)
        ingest(ingest_sock, "login", "after pressure\n", uid=0, gid=0)
        wait_until(lambda: has_payload(b"after pressure\n", "service=login"))
        entries, _ = raw_query()
        check("non-root unit cannot evict trusted marker",
              any(e.payload == b"trusted marker\n" for e in entries))
        check("both rings merge in sequence order",
              entries[0].service != "worker" and entries[-1].payload == b"after pressure\n"
              and any(e.service == "worker" for e in entries)
              and all(a.seq < b.seq for a, b in zip(entries, entries[1:])))
        files = list((WORK / "journal-config").rglob("journal.log*"))
        check("two independent two-file rings within the configured budget",
              len(files) == 4 and all(f.stat().st_size <= 8192 for f in files))
        for i in range(100):
            ingest(ingest_sock, "bytes", "b" * 4000, uid=1235, gid=1235)
        ingest(ingest_sock, "other", "other uid\n", uid=1236, gid=1236)
        wait_until(lambda: has_payload(b"other uid\n", "service=other"))
        entries, stats = raw_query()
        check("byte budget is per uid and independent of message count",
              stats["untrusted_drops"] == stats["byte_drops"] > 0 and
              stats["trusted_drops"] == stats["rate_limited"] == 0 and
              entries[-1].payload == b"other uid\n")
        previous = entries[-1].seq
        ingest_sock.close()
        logd = stop_logd(logd)
        logd = start_logd(overrides=env(journal=WORK / "journal-config"))
        with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as writer:
            writer.connect(str(WORK / "log.sock"))
            ingest(writer, "login", "next seq\n", uid=0, gid=0)
            wait_until(lambda: has_payload(b"next seq\n", "service=login"))
        entries, _ = raw_query(f"after={previous}")
        check("restart recovers the higher sequence from the untrusted ring",
              len(entries) == 1 and entries[0].seq == previous + 1 and
              entries[0].payload == b"next seq\n")

        # Rate limiting: a fresh configuration with a tiny bucket.
        logd = stop_logd(logd)
        write_config("rate = 1\nburst = 3\n")
        logd = start_logd()
        for _ in range(20):
            devlog_send("flood", "rate limited")

        def flood_done():
            entries, counters = journal_state("ident=flood")
            accepted = sum(1 for e in entries if e.origin == 1)
            return counters is not None and counters["rate_limited"] + accepted >= 20
        # Every datagram is either written or counted once all 20 have been read.
        wait_until(flood_done)
        entries, counters = raw_query()
        accepted = [entry for entry in entries
                    if entry.origin == 1 and entry.ident == "flood"]
        check("rate-limited /dev/log senders are counted",
              counters is not None and counters["rate_limited"] >= 10,
              str(counters))
        check("the rate limiter keeps only the burst",
              len(accepted) <= 5, str(len(accepted)))

        # A managed record may carry its unit's uid/gid instead of the daemon's.
        # A non-root identity shares the per-uid token bucket; root writers (the
        # absent identity fields, covered by the 600/1000-record bursts above) stay
        # unlimited.
        managed_uid = 1234 if os.getuid() != 1234 else 1235
        managed_gid = 1235 if os.getgid() != 1235 else 1236
        before_rate = counters["rate_limited"] if counters is not None else 0
        managed_sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        managed_sock.connect(str(WORK / "log.sock"))
        try:
            for i in range(20):
                try:
                    ingest(managed_sock, "managedflood", f"managed-{i}\n",
                           uid=managed_uid, gid=managed_gid)
                except OSError:
                    break

            def managed_done():
                entries, managed_counters = journal_state("service=managedflood")
                return (managed_counters is not None and
                        len(entries) + (managed_counters["rate_limited"] -
                                        before_rate) >= 20)
            wait_until(managed_done)
        finally:
            managed_sock.close()
        entries, managed_counters = raw_query("service=managedflood")
        check("managed sender visible in sloplog",
              f"uid={managed_uid} gid={managed_gid}".encode() in query("-u", "managedflood", "-n", "1").stdout)
        check("a non-root managed identity is rate-limited",
              1 <= len(entries) <= 5, str(len(entries)))
        check("a managed record carries its unit uid/gid, not the daemon's",
              len(entries) > 0 and entries[0].uid == managed_uid and
              entries[0].gid == managed_gid and
              entries[0].uid != os.getuid() and entries[0].gid != os.getgid(),
              str([(e.uid, e.gid) for e in entries]) +
              f" daemon {os.getuid()}/{os.getgid()}")
        check("rate-limited managed records are counted",
              managed_counters is not None and
              managed_counters["rate_limited"] - before_rate >= 10,
              f"before={before_rate} after={managed_counters}")

        # A root unit with a non-root group is stored with that gid; sloplog must
        # show the identity even though the uid is 0.
        root_group_sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        root_group_sock.connect(str(WORK / "log.sock"))
        try:
            ingest(root_group_sock, "managedrootgroup", "root group\n",
                   uid=0, gid=managed_gid)
            wait_until(lambda: journal_state("service=managedrootgroup")[0])
        finally:
            root_group_sock.close()
        check("a root managed sender with a non-root gid is visible in sloplog",
              f"uid=0 gid={managed_gid}".encode() in
              query("-u", "managedrootgroup", "-n", "1").stdout)

        # A write failure (file-size limit standing in for a full disk) is counted
        # and the daemon keeps serving. The unit suite injects ENOSPC and EIO too.
        logd = stop_logd(logd)
        full_env = env(journal=WORK / "journal-full",
                       config=WORK / "sloplog.conf")

        def limit_file_size():
            signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
            resource.setrlimit(resource.RLIMIT_FSIZE, (65536, 65536))

        write_config("")
        logd = start_logd(overrides=full_env, preexec=limit_file_size)
        full_ingest = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        full_ingest.connect(str(WORK / "log.sock"))
        for i in range(24):
            ingest(full_ingest, "fill", f"record-{i}:" + "y" * 4000 + "\n")
        wait_until(lambda: counter("disk_drops") >= 1)
        _, counters = raw_query()
        check("journal write failures are counted",
              counters is not None and counters["disk_drops"] >= 1 and
              counters["trusted_drops"] == counters["disk_drops"],
              str(counters))
        full_ingest.close()
        check("the daemon still answers after a write failure",
              wait_for_query(), "query failed after the write error")

        # A malformed configuration is reported with file:line and ignored.
        logd = stop_logd(logd)
        write_config("max_file_size = 4096\nbogus line\n")
        logd = start_logd()
        logd = stop_logd(logd)
        out, err = logd.communicate()
        text = err.decode(errors="replace")
        check("an out-of-range config value reports file:line",
              "sloplog.conf:1:" in text, text[-500:])
        check("a malformed config reports file:line",
              "sloplog.conf:2:" in text, text[-500:])
        check("an invalid config does not stop the daemon",
              logd.returncode in (0, -signal.SIGTERM),
              f"returncode={logd.returncode}")

        # A query with no listener must fail cleanly after the daemon stops.
        result = query()
        check("query without logd fails", result.returncode == 1)
        logd = None
    finally:
        if 'ingest_sock' in locals():
            ingest_sock.close()
        if daemon is not None and daemon.poll() is None:
            stop_logd(daemon)
        shutil.rmtree(WORK, ignore_errors=True)

    reports = BUILD / "reports"
    reports.mkdir(parents=True, exist_ok=True)
    report = reports / f"sloplog-{time.strftime('%Y%m%dT%H%M%SZ', time.gmtime())}-{os.getpid()}.txt"
    report.write_text(
        "test: sloplogd and sloplog host tests\n"
        f"when: {time.strftime('%Y-%m-%dT%H:%M:%SZ', time.gmtime())}\n"
        f"checks: {checks}\n"
        f"result: {'FAIL' if failures else 'PASS'}\n"
    )
    if failures:
        print(f"sloplog-test: FAIL ({failures} of {checks} checks); report: {report}",
              file=sys.stderr)
        return 1
    print(f"sloplog-test: PASS ({checks} checks); report: {report}")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Exception as exc:  # keep the harness output useful
        print(f"sloplog-test: FAIL: {exc}", file=sys.stderr)
        sys.exit(1)
