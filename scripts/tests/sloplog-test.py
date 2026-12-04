#!/usr/bin/env python3
"""Host tests for sloplogd/sloplog (Stage 3 #5, D-019)."""

import os
import select
import shutil
import signal
import socket
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BUILD = Path(os.environ.get("BUILD", ROOT / "build"))
WORK = None
LOGD = BUILD / "bin" / "sloplogd"
LOG = BUILD / "bin" / "sloplog"
failures = 0
checks = 0


def check(name, condition, detail=""):
    global failures, checks
    checks += 1
    if condition:
        print(f"sloplog-test: PASS: {name}")
    else:
        failures += 1
        print(f"sloplog-test: FAIL: {name}{': ' + detail if detail else ''}",
              file=sys.stderr)


def env():
    value = os.environ.copy()
    value["SLOPLOG_SOCKET_DIR"] = str(WORK)
    return value


def start_logd():
    process = subprocess.Popen([str(LOGD)], env=env(), stdout=subprocess.PIPE,
                               stderr=subprocess.PIPE)
    for _ in range(100):
        if (WORK / "logq.sock").exists() and (WORK / "log.sock").exists():
            return process
        if process.poll() is not None:
            break
        time.sleep(0.02)
    if process.poll() is None:
        process.kill()
    out, err = process.communicate(timeout=2)
    raise RuntimeError(f"sloplogd did not start: {out!r} {err!r}")


def ingest(sock, service, text, pid=42, stream="out"):
    payload = text.encode()
    header = f"RECORD {time.time_ns()} {pid} {service} {stream} {len(payload)}\n".encode()
    sock.sendall(header + payload)


def query(*args):
    result = subprocess.run([str(LOG), *args], env=env(), capture_output=True,
                            timeout=5)
    return result


def raw_query(request):
    """Sends one raw query line and returns everything the daemon answers."""
    sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    sock.connect(str(WORK / "logq.sock"))
    sock.settimeout(5)
    sock.sendall(request)
    data = b""
    while True:
        chunk = sock.recv(65536)
        if not chunk:
            break
        data += chunk
    sock.close()
    return data


def ingest_raw(data):
    """Sends raw bytes as one writer connection and reports whether the daemon closed
    it ("closed") or kept it open ("open"). The daemon serves one writer at a time,
    so the connection is closed before returning."""
    sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    sock.connect(str(WORK / "log.sock"))
    try:
        sock.sendall(data)
    except OSError:
        pass
    time.sleep(0.1)
    sock.settimeout(0.5)
    try:
        state = "closed" if sock.recv(1) == b"" else "data"
    except socket.timeout:
        state = "open"
    except OSError:
        state = "closed"
    sock.close()
    time.sleep(0.05)
    return state


def protocol_checks(logd):
    """Wire-format limits and the handling of hostile input (D-019)."""
    # 5 earlier records and 600 ring records went into a 512-entry ring.
    check("END reports the next sequence and the drop count",
          raw_query(b"QUERY tail=1\n").endswith(b"END 606 93\n"))

    hostile = {
        "missing field": b"RECORD 1 2 neg out",
        "length over 4096": b"RECORD 1 2 big out 4097\n" + b"x" * 4097,
        "negative pid": b"RECORD 1 -1 neg out 1\nA",
        "negative length": b"RECORD 1 1 neg out -1\nA",
        "timestamp over 64 bits": b"RECORD 18446744073709551616 1 neg out 1\nA",
        "pid over 32 bits": b"RECORD 1 4294967296 neg out 1\nA",
        "unknown stream": b"RECORD 1 1 neg foo 1\nA",
        "service with a space": b"RECORD 1 1 my svc out 1\nA",
        "service of 64 bytes": b"RECORD 1 1 " + b"s" * 64 + b" out 1\nA",
        "extra field": b"RECORD 1 1 neg out 1 more\nA",
        "plus sign": b"RECORD +1 1 neg out 1\nA",
        "header longer than the buffer": b"RECORD " + b"1" * 5000,
    }
    for name, data in hostile.items():
        state = ingest_raw(data + b"\n" + b"RECORD 1 1 neg out 4\nlost")
        check(f"hostile record ({name}) closes the connection", state == "closed", state)
        check(f"logd survives a hostile record ({name})", logd.poll() is None)
    check("an unfinished header keeps the connection open",
          ingest_raw(b"RECORD 1 2 neg out") == "open")
    check("no hostile record was stored", b" neg " not in raw_query(b"QUERY\n"))

    ingest_raw(b"RECORD 1 1 cut out 10\nabc")
    ingest_raw(b"RECORD 5 4294967295 edge out 4096\n" + b"y" * 4096
               + b"RECORD 6 7 " + b"e" * 63 + b" err 0\n"
               + b"RECORD   0007   0008  edge2 out 0003   \nabc"
               + b"RECORD 9 10 edge3 out 3\0junk\nxyz")
    answer = raw_query(b"QUERY after=0\n")
    check("a record cut by a disconnect is dropped", b" cut " not in answer)
    check("a 4096-byte payload is kept",
          b"edge out 4096\n" + b"y" * 4096 in answer)
    check("a pid above INT_MAX is answered as negative", b" 5 -1 edge out " in answer)
    check("a 63-byte service name is kept", b" 6 7 " + b"e" * 63 + b" err 0\n" in answer)
    check("leading zeros and repeated spaces are accepted", b" 7 8 edge2 out 3\nabc" in answer)
    check("a NUL ends the header line", b" 9 10 edge3 out 3\nxyz" in answer)

    # Queries: parameters, and requests that are dropped without an answer.
    last = raw_query(b"QUERY tail=1\n")
    check("tail=1 answers one record", last.count(b"ENTRY ") == 1, repr(last))
    seq = int(last.split(b" ")[1])
    check("after= skips older records",
          raw_query(f"QUERY after={seq - 1}\n".encode()).startswith(f"ENTRY {seq} ".encode()))
    check("limit= caps the answer",
          raw_query(b"QUERY service=ring limit=2\n").count(b"ENTRY ") == 2)
    check("service= filters", raw_query(b"QUERY service=edge2\n").count(b"ENTRY ") == 1)
    check("unknown query fields are ignored",
          raw_query(b"QUERY bogus=1 tail=1\n").count(b"ENTRY ") == 1)
    for request in (b"QUERY tail=x\n", b"QUERY tail=4294967296\n", b"QUERY limit=-1\n",
                    b"QUERY after=18446744073709551616\n", b"QUERY after=\n", b"query\n",
                    b"QUERY\nextra", b"QUERY " + b"x" * 300 + b"\n"):
        try:
            answer = raw_query(request)
        except OSError:
            answer = b"<reset>"
        check(f"bad query {request[:24]!r} gets no answer", answer in (b"", b"<reset>"),
              repr(answer[:80]))
    check("logd survives bad queries", logd.poll() is None)

    # One writer at a time: a second writer waits until the first disconnects.
    first = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    first.connect(str(WORK / "log.sock"))
    second = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    second.connect(str(WORK / "log.sock"))
    second.sendall(b"RECORD 1 1 second out 2\nb\n")
    time.sleep(0.1)
    check("a second writer waits", b" second " not in raw_query(b"QUERY\n"))
    first.close()
    time.sleep(0.2)
    check("a second writer is served after the first",
          b" second " in raw_query(b"QUERY\n"))
    second.close()
    time.sleep(0.05)

    # Client output: local time, service[pid], "!" for stderr, added final newline.
    ingest_raw(b"RECORD 1000000000 7 fmt err 4\nnone"
               + b"RECORD 2000000000 8 fmt out 0\n"
               + b"RECORD 3000000000 9 fmt out 4\n\x00\xffz\n")
    result = subprocess.run([str(LOG), "-u", "fmt"], env={**env(), "TZ": "UTC"},
                            capture_output=True, timeout=5)
    check("client output format", result.returncode == 0 and result.stdout ==
          b"1970-01-01 00:00:01 fmt[7]!: none\n1970-01-01 00:00:02 fmt[8]: \n"
          b"1970-01-01 00:00:03 fmt[9]: \x00\xffz\n", repr(result.stdout))
    result = subprocess.run([str(LOG), "-u", "fmt", "-n", "1"],
                            env={**env(), "TZ": "CET-1"}, capture_output=True, timeout=5)
    check("client follows TZ", result.stdout == b"1970-01-01 01:00:03 fmt[9]: \x00\xffz\n",
          repr(result.stdout))
    for args, status in ((["--help"], 0), (["-x"], 2), (["-n", "abc"], 2), (["-n"], 2),
                         (["-u"], 2), (["-n", "4294967296"], 2)):
        result = query(*args)
        check(f"client {' '.join(args)} exits {status}", result.returncode == status and
              result.stdout == b"usage: sloplog [-u SERVICE] [-n COUNT] [-f]\n",
              f"{result.returncode} {result.stdout!r}")


def main():
    global WORK
    # Unix socket paths are limited to 108 bytes. Keep the fixture under build/
    # and pass a short relative path to the daemon/client (Stage 3 #10).
    os.chdir(ROOT)
    build_rel = os.path.relpath(BUILD, ROOT)
    WORK = Path(build_rel) / "s"
    if len(str(WORK / "log.sock")) >= 108:
        print(f"sloplog-test: FAIL: socket path too long: {WORK}", file=sys.stderr)
        shutil.rmtree(WORK, ignore_errors=True)
        return 1
    shutil.rmtree(WORK, ignore_errors=True)
    WORK.mkdir(parents=True)
    # The 2 MiB ring must be zero-initialised storage (.bss), not bytes of the file:
    # one non-zero field in the daemon's static state once put all of it in the binary.
    size = LOGD.stat().st_size
    check("the journal ring is not stored in the sloplogd binary",
          size < 512 * 1024, f"{size} bytes")
    logd = start_logd()
    try:
        ingest_sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        ingest_sock.connect(str(WORK / "log.sock"))
        ingest(ingest_sock, "alpha", "alpha one\n")
        ingest(ingest_sock, "beta", "beta one\n")
        ingest(ingest_sock, "alpha", "alpha two\n")
        time.sleep(0.05)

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

        # A malformed record must close only its connection.
        bad = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        bad.connect(str(WORK / "log.sock"))
        bad.sendall(b"RECORD bad\n")
        time.sleep(0.05)
        bad.close()
        ingest(ingest_sock, "alpha", "after bad\n")
        time.sleep(0.05)
        result = query("-u", "alpha")
        check("logd survives a malformed record", b"after bad" in result.stdout)

        # Follow mode: start with no history, then inject a record.
        follower = subprocess.Popen([str(LOG), "-f"], env=env(),
                                    stdout=subprocess.PIPE,
                                    stderr=subprocess.PIPE)
        time.sleep(0.1)
        ingest(ingest_sock, "gamma", "follow me\n")
        line = b""
        deadline = time.time() + 3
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

        # Ring eviction: 600 records into a 512-entry ring.
        for i in range(600):
            ingest(ingest_sock, "ring", f"msg-{i}\n")
        time.sleep(0.1)
        result = query("-u", "ring", "-n", "5")
        check("ring tail succeeds", result.returncode == 0, result.stderr.decode())
        for i in range(595, 600):
            check(f"ring keeps msg-{i}", f"msg-{i}".encode() in result.stdout)
        check("ring evicted old records", b"msg-0\n" not in result.stdout)

        ingest_sock.close()
        time.sleep(0.1)
        protocol_checks(logd)

        # A query with no listener must fail cleanly after the daemon stops.
        ingest_sock.close()
        logd.terminate()
        try:
            logd.wait(timeout=2)
        except subprocess.TimeoutExpired:
            logd.kill()
            logd.wait()
        result = query()
        check("query without logd fails", result.returncode == 1)
        logd = None
    finally:
        if logd is not None and logd.poll() is None:
            logd.terminate()
            try:
                logd.wait(timeout=2)
            except subprocess.TimeoutExpired:
                logd.kill()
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
