#!/usr/bin/env python3
"""Stage 8 #10 (D-092): SPAM's HTTP client on real sockets, against the loopback
fixture server in tests/spam/httpfixture.py.

The audited test program build/bin/spam-http-test calls spam::download::run with the
jobs and limits given on its command line and prints every event and result. This
runner starts the fixture server on 127.0.0.1, runs the cases below and checks the
results, the sink files, the requests the server saw and that no descriptor is left
open. Nothing leaves loopback; nothing needs root; all files are under
BUILD/test/spam-http. Time limits are small so that the suite stays fast.
"""

import os
import shutil
import socket
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tests" / "spam"))
import httpfixture  # noqa: E402  (tests/spam/httpfixture.py)
from httpfixture import body  # noqa: E402

BUILD = Path(os.environ.get("BUILD", ROOT / "build")).resolve()
BIN = BUILD / "bin" / "spam-http-test"
SCRATCH = BUILD / "test" / "spam-http"
NAME = "spam-http"
checks = 0
failures = 0
lines = []


def check(what, ok, detail=""):
    global checks, failures
    checks += 1
    line = f"{NAME}: {'PASS' if ok else 'FAIL'}: {what}" + ("" if ok else f": {detail}")
    if not ok:
        failures += 1
        print(line, file=sys.stderr)
    lines.append(line)


class Run:
    def __init__(self, stdout, elapsed):
        self.elapsed = elapsed
        self.events = []
        self.results = {}
        self.fds = None
        self.error = None
        for line in stdout.splitlines():
            words = line.split(" ")
            if words[0] == "event":
                self.events.append(words[1:])
            elif words[0] == "result":
                self.results[int(words[1])] = words[2:]
            elif words[0] == "fds":
                self.fds = (int(words[1]), int(words[2]))
            elif words[0] == "run":
                self.error = words[2]

    def ok(self, job=0):
        r = self.results.get(job)
        return r is not None and r[0] == "ok"

    def failure(self, job=0):
        r = self.results.get(job)
        return r[1] if r is not None and r[0] == "fail" else None

    def events_of(self, kind, job=0):
        return [e for e in self.events if e[0] == kind and e[1] == str(job)]


def run(jobs, concurrency=1, connect=2000, idle=1000, total=10000, hosts=None, what=""):
    """jobs: (file name, max, resume, [urls]). Checks the descriptor count."""
    args = [str(BIN), "--concurrency", str(concurrency), "--connect", str(connect),
            "--idle", str(idle), "--total", str(total)]
    if hosts:
        args += ["--hosts", str(hosts)]
    for name, maximum, resume, urls in jobs:
        args += ["--job", str(SCRATCH / name), str(maximum), "1" if resume else "0", str(len(urls)), *urls]
    start = time.monotonic()
    result = subprocess.run(args, capture_output=True, timeout=60, cwd=SCRATCH)
    r = Run(result.stdout.decode(errors="replace"), time.monotonic() - start)
    check(f"{what}: exit status 0", result.returncode == 0, result.stderr.decode(errors="replace"))
    check(f"{what}: no descriptor left open", r.fds is not None and r.fds[0] == r.fds[1], str(r.fds))
    return r


def content(name):
    path = SCRATCH / name
    return path.read_bytes() if path.exists() else None


def prefill(name, data):
    path = SCRATCH / name
    path.write_bytes(data)
    path.chmod(0o600)


def closed_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def main():
    if not BIN.exists():
        print(f"{NAME}: FAIL: {BIN} is missing; run 'make spam-http-run'", file=sys.stderr)
        return 1
    if SCRATCH.exists():
        shutil.rmtree(SCRATCH)
    SCRATCH.mkdir(parents=True, mode=0o700)
    fx = httpfixture.Fixture()
    p1, p2 = fx.ports
    m1, m2 = f"http://127.0.0.1:{p1}", f"http://127.0.0.1:{p2}"
    try:
        cases(fx, m1, m2, p1, p2)
    finally:
        fx.close()
    return 0 if failures == 0 else 1


def cases(fx, m1, m2, p1, p2):
    # Plain download, and the exact request bytes.
    fx.clear()
    r = run([("plain", 1 << 20, False, [f"{m1}/plain/100000"])], what="plain")
    check("plain: ok", r.ok() and r.results[0][1] == "100000", r.results)
    check("plain: content", content("plain") == body(100000))
    expected = (f"GET /plain/100000 HTTP/1.1\r\nHost: 127.0.0.1:{p1}\r\nUser-Agent: spam\r\n"
                "Accept-Encoding: identity\r\nConnection: close\r\n\r\n").encode()
    check("plain: request bytes", fx.requests() == [expected], fx.requests())
    progress = r.events_of("progress")
    check("plain: progress reaches the total", progress and progress[-1][2:] == ["100000", "100000"], progress[-3:])

    r = run([("chunked", 1 << 20, False, [f"{m1}/chunked/70000"])], what="chunked")
    check("chunked: ok", r.ok() and content("chunked") == body(70000), r.results)
    r = run([("close", 1 << 20, False, [f"{m1}/close/5000"])], what="close-delimited")
    check("close-delimited: ok", r.ok() and content("close") == body(5000), r.results)

    # The size bound: exact size passes, one byte less fails; the sink never grows past it.
    for kind in ("plain", "chunked", "close"):
        r = run([(f"exact-{kind}", 1000, False, [f"{m1}/{kind}/1000"])], what=f"exact bound {kind}")
        check(f"bound {kind}: exactly max", r.ok() and content(f"exact-{kind}") == body(1000), r.results)
        r = run([(f"over-{kind}", 999, False, [f"{m1}/{kind}/1000"])], what=f"over bound {kind}")
        size = len(content(f"over-{kind}") or b"")
        check(f"bound {kind}: one byte over fails", r.failure() == "0:too-large", r.results)
        check(f"bound {kind}: nothing kept", size == 0, size)

    # Framing errors.
    r = run([("short", 1 << 20, False, [f"{m1}/short-length/10000"])], what="wrong Content-Length")
    check("wrong Content-Length: truncated", r.failure() == "0:protocol:Truncated", r.results)
    check("wrong Content-Length: received prefix kept", content("short") == body(5000))
    r = run([("long", 1 << 20, False, [f"{m1}/long-length/1000"])], what="Content-Length below the data")
    check("Content-Length below the data: only that many bytes", r.ok() and content("long") == body(1000), r.results)
    r = run([("cutchunk", 1 << 20, False, [f"{m1}/chunked-cut/20000"])], what="truncated chunked body")
    check("truncated chunked body: truncated", r.failure() == "0:protocol:Truncated", r.results)
    r = run([("badchunk", 1 << 20, False, [f"{m1}/badchunk"])], what="malformed chunk")
    check("malformed chunk: error", r.failure() == "0:protocol:BadChunkSize", r.results)
    check("malformed chunk: data discarded", content("badchunk") == b"")
    r = run([("bighead", 1 << 20, False, [f"{m1}/bigheaders"])], what="oversized headers")
    check("oversized headers: error", r.failure() == "0:protocol:HeadTooLarge", r.results)
    r = run([("smuggle", 1 << 20, False, [f"{m1}/smuggle"])], what="Content-Length with chunked")
    check("Content-Length with chunked: refused", r.failure() == "0:protocol:ContentLengthWithTransferEncoding", r.results)

    # Time limits.
    r = run([("stall", 1 << 20, False, [f"{m1}/stall/10000"])], idle=500, what="stalled body")
    check("stalled body: idle limit", r.failure() == "0:idle-timeout", r.results)
    check("stalled body: fires before the server gives up", r.elapsed < 4.0, r.elapsed)
    check("stalled body: prefix kept for resume", content("stall") == body(5000))
    r = run([("silent", 1 << 20, False, [f"{m1}/silent"])], idle=500, what="silent server")
    check("silent server: idle limit", r.failure() == "0:idle-timeout" and r.elapsed < 4.0, (r.results, r.elapsed))
    r = run([("drip", 1 << 20, False, [f"{m1}/drip/100"])], idle=1000, total=1500, what="dripping server")
    check("dripping server: total limit", r.failure() == "0:total-timeout" and r.elapsed < 4.0, (r.results, r.elapsed))

    # Redirects: 5 are followed, the 6th is refused; loops; HTTPS; no Location.
    r = run([("redir5", 1 << 20, False, [f"{m1}/redirect/5/3000"])], what="5 redirects")
    check("5 redirects: ok", r.ok() and content("redir5") == body(3000), r.results)
    check("5 redirects: final URL", r.ok() and r.results[0][3] == f"{m1}/redirect/0/3000", r.results)
    check("5 redirects: reported", len(r.events_of("redirect")) == 5, r.events)
    r = run([("redir6", 1 << 20, False, [f"{m1}/redirect/6/3000"])], what="6 redirects")
    check("6 redirects: refused", r.failure() == "0:too-many-redirects", r.results)
    r = run([("loop", 1 << 20, False, [f"{m1}/loop/a"])], what="redirect loop")
    check("redirect loop: refused", r.failure() == "0:redirect-loop", r.results)
    r = run([("https", 1 << 20, False, [f"{m1}/tohttps"])], what="redirect to https")
    check("redirect to https: not supported yet", r.failure() == "0:https-unsupported", r.results)
    r = run([("noloc", 1 << 20, False, [f"{m1}/nolocation"])], what="redirect without Location")
    check("redirect without Location: refused", r.failure() == "0:missing-location", r.results)

    # Mirrors, in order.
    for code in (404, 500):
        r = run([(f"mirror{code}", 1 << 20, False, [f"{m1}/status/{code}", f"{m2}/plain/2000"])], what=f"mirror after {code}")
        check(f"{code} then second mirror: ok", r.ok() and r.results[0][2] == "1" and content(f"mirror{code}") == body(2000), r.results)
        check(f"{code} then second mirror: first failure reported",
              r.events_of("failed") == [["failed", "0", "0", f"status:{code}"]], r.events)
    dead = closed_port()
    r = run([("allfail", 1 << 20, False, [f"http://127.0.0.1:{dead}/x", f"{m1}/status/500", f"{m2}/tohttps"])],
            what="all mirrors failing")
    check("all mirrors failing: each attempt reported",
          r.failure() == "0:connect:111,1:status:500,2:https-unsupported", r.results)

    # Resume.
    n = 90000
    fx.clear()
    r = run([("cut", 1 << 20, False, [f"{m1}/cut/{n}", f"{m2}/range/{n}"])], what="resume after a cut")
    check("resume after a cut: ok from the second mirror", r.ok() and r.results[0][2] == "1" and content("cut") == body(n), r.results)
    second = fx.requests(p2)
    check("resume after a cut: Range asks for the rest",
          len(second) == 1 and f"Range: bytes={n // 3}-\r\n".encode() in second[0], second)
    prefill("resume", body(1234))
    fx.clear()
    r = run([("resume", 1 << 20, True, [f"{m1}/range/{n}"])], what="resume a partial file")
    check("resume a partial file: ok", r.ok() and content("resume") == body(n), r.results)
    check("resume a partial file: Range", b"Range: bytes=1234-\r\n" in b"".join(fx.requests()), fx.requests())
    prefill("restart", b"\xff" * 1234)
    r = run([("restart", 1 << 20, True, [f"{m1}/ignore-range/{n}"])], what="resume answered with 200")
    check("resume answered with 200: restarted from zero", r.ok() and content("restart") == body(n), r.results)
    prefill("badrange", body(1234))
    r = run([("badrange", 1 << 20, True, [f"{m1}/bad-range/{n}"])], what="bad Content-Range")
    check("bad Content-Range: refused", r.failure() == "0:bad-content-range", r.results)
    check("bad Content-Range: partial file unchanged", content("badrange") == body(1234))
    prefill("complete", body(n))
    r = run([("complete", 1 << 20, True, [f"{m1}/range/{n}"])], what="416 for a complete file")
    check("416 for a complete file: done", r.ok() and content("complete") == body(n), r.results)
    prefill("toolong", b"\xee" * (n + 7))
    fx.clear()
    r = run([("toolong", 1 << 20, True, [f"{m1}/range/{n}"])], what="416 for a longer file")
    check("416 for a longer file: fetched whole", r.ok() and content("toolong") == body(n), r.results)
    reqs = fx.requests()
    check("416 for a longer file: second request without Range",
          len(reqs) == 2 and b"Range:" in reqs[0] and b"Range:" not in reqs[1], reqs)
    prefill("oversink", b"\xdd" * 2000)
    fx.clear()
    r = run([("oversink", 1000, True, [f"{m1}/plain/1000"])], what="sink above the bound")
    check("sink above the bound: truncated and fetched whole",
          r.ok() and content("oversink") == body(1000) and b"Range:" not in b"".join(fx.requests()), r.results)

    # Parallel downloads: the limit is what the server sees.
    for limit, count in ((3, 8), (1, 3)):
        fx.clear()
        jobs = [(f"par{limit}-{i}", 1 << 20, False, [f"{m1 if i % 2 else m2}/slow/{2000 + i}"]) for i in range(count)]
        r = run(jobs, concurrency=limit, what=f"{count} downloads, {limit} at a time")
        check(f"parallel {limit}: all ok", all(r.ok(i) for i in range(count)), r.results)
        check(f"parallel {limit}: contents", all(content(f"par{limit}-{i}") == body(2000 + i) for i in range(count)))
        with fx.lock:
            peak = fx.peak.get("slow")
        check(f"parallel {limit}: server saw at most and at least {limit} at once", peak == limit, peak)

    # A name from a hosts file; the Host field carries it.
    hosts = SCRATCH / "hosts"
    hosts.write_text("127.0.0.1 mirror.test\n")
    hosts.chmod(0o644)
    fx.clear()
    r = run([("named", 1 << 20, False, [f"http://mirror.test:{p1}/plain/10"])], hosts=hosts, what="host name")
    check("host name: ok", r.ok() and content("named") == body(10), r.results)
    check("host name: Host field", f"Host: mirror.test:{p1}\r\n".encode() in b"".join(fx.requests()), fx.requests())

    # Invalid arguments are refused before anything happens.
    for bad in (0, 17):
        r = run([("bad", 100, False, [f"{m1}/plain/10"])], concurrency=bad, what=f"concurrency {bad}")
        check(f"concurrency {bad}: refused", r.error == "invalid" and not r.results, (r.error, r.results))


if __name__ == "__main__":
    status = main()
    stamp = time.strftime("%Y%m%dT%H%M%SZ", time.gmtime()) + f"-{os.getpid()}"
    reports = BUILD / "reports"
    reports.mkdir(parents=True, exist_ok=True)
    summary = f"{NAME}: {'PASS' if status == 0 else 'FAIL'} ({checks} checks" + (
        f", {failures} failed)" if failures else ")")
    report = reports / f"spam-http-{stamp}.txt"
    report.write_text("\n".join(["test: spam-http (Stage 8 #10, D-092: HTTP client on loopback)",
                                 f"when: {stamp}", f"result: {'PASS' if status == 0 else 'FAIL'}", *lines, summary]) + "\n")
    print(f"{summary}; report: {report}")
    sys.exit(status)
