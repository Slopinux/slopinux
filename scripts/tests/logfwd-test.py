#!/usr/bin/env python3
"""Host regression test for the partial-record drop count (Stage 3 #9)."""

import os
import shutil
import socket
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BUILD = Path(os.environ.get("BUILD", ROOT / "build"))
if not BUILD.is_absolute():
    BUILD = ROOT / BUILD
BIN = BUILD / "bin" / "logfwd-test"
REPORTS = BUILD / "reports"
LOG = BUILD / "logs" / "logfwd-test.log"
WORK = Path("build/logfwd-test")
failures = 0
checks = 0


def check(name, condition, detail=""):
    global failures, checks
    checks += 1
    if condition:
        print(f"logfwd-test: PASS: {name}")
    else:
        failures += 1
        print(f"logfwd-test: FAIL: {name}{': ' + detail if detail else ''}",
              file=sys.stderr)


def main():
    global failures
    os.chdir(ROOT)
    shutil.rmtree(WORK, ignore_errors=True)
    WORK.mkdir(parents=True)
    socket_path = WORK / "log.sock"
    if len(str(socket_path)) >= 108:
        print(f"logfwd-test: FAIL: socket path too long: {socket_path}",
              file=sys.stderr)
        shutil.rmtree(WORK, ignore_errors=True)
        return 1

    server = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    server.bind(str(socket_path))
    server.listen(1)
    env = os.environ.copy()
    env["SLOPLOG_SOCKET_DIR"] = str(WORK)
    process = subprocess.Popen([str(BIN)], cwd=ROOT, env=env,
                               stdout=subprocess.PIPE,
                               stderr=subprocess.PIPE)
    server.settimeout(5)
    try:
        conn, _ = server.accept()
        first = conn.recv(8)
        check("server receives a partial record", len(first) == 8, repr(first))
        # Reset the peer so the next send fails instead of being buffered.
        conn.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER,
                        struct.pack("ii", 1, 0))
        conn.close()
        # The forwarder reconnects and emits the dropped-bytes note.
        server.settimeout(5)
        note_conn, _ = server.accept()
        note_data = b""
        while True:
            chunk = note_conn.recv(4096)
            if not chunk:
                break
            note_data += chunk
        note_conn.close()
        check("dropped-bytes note is emitted", b"bytes dropped" in note_data,
              repr(note_data))
    except Exception as exc:
        print(f"logfwd-test: FAIL: server: {exc}", file=sys.stderr)
        failures += 1
    finally:
        server.close()
    try:
        out, err = process.communicate(timeout=5)
    except subprocess.TimeoutExpired:
        process.kill()
        out, err = process.communicate()
        check("test binary exits", False, "timeout")
        out = b""
    check("test binary exits 0", process.returncode == 0,
          f"status {process.returncode}, stderr {err.decode(errors='replace')}")
    dropped = 0
    for line in out.decode(errors="replace").splitlines():
        if line.startswith("dropped="):
            try:
                dropped = int(line.split("=", 1)[1])
            except ValueError:
                dropped = 0
    check("dropped tail is counted", dropped > 0, f"dropped={dropped}")

    REPORTS.mkdir(parents=True, exist_ok=True)
    LOG.parent.mkdir(parents=True, exist_ok=True)
    with LOG.open("a") as stream:
        stream.write(f"binary: {BIN}\n")
        stream.write(f"stdout: {out.decode(errors='replace')}\n")
        stream.write(f"stderr: {err.decode(errors='replace')}\n")
    report = REPORTS / f"logfwd-test-{os.getpid()}.txt"
    report.write_text(
        "test: logfwd partial-record drop\n"
        f"checks: {checks}\n"
        f"result: {'FAIL' if failures else 'PASS'}\n"
        f"log: {LOG}\n"
    )
    shutil.rmtree(WORK, ignore_errors=True)
    if failures:
        print(f"logfwd-test: FAIL ({failures} of {checks} checks); report: {report}",
              file=sys.stderr)
        return 1
    print(f"logfwd-test: PASS ({checks} checks); report: {report}")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Exception as exc:
        print(f"logfwd-test: FAIL: {exc}", file=sys.stderr)
        sys.exit(1)
