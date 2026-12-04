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

        # A second root-only writer (login) must not displace PID 1's connection.
        second = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        second.connect(str(WORK / "log.sock"))
        ingest(second, "login", "login failed\n", pid=77, stream="err")
        ingest(ingest_sock, "alpha", "first still connected\n")
        time.sleep(0.05)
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
