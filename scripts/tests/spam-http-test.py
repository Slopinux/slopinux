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

import hashlib
import os
import shutil
import socket
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tests" / "spam"))
# In spam's own repository the shared scripts are in sdk/.
sys.path += [str(ROOT / "sdk"), str(ROOT / "scripts")]
import dnsserver  # noqa: E402  (scripts/dnsserver.py)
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
                self.fds = (int(words[1]), int(words[2]), int(words[3]))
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

    def errors(self, job=0):
        """Each failed attempt as MIRROR:ERROR, from the events."""
        return ",".join(f"{e[2]}:{e[3]}" for e in self.events_of("failed", job))

    def finished_at(self, job=0):
        """Seconds from the start of the run to the job's end, from its event."""
        done = self.events_of("finished", job)
        return int(done[0][2]) / 1000 if done else None


def known(n):
    """The SPEC of a job that must end as exactly body(n)."""
    return f"sha256:{hashlib.sha256(body(n)).hexdigest()}:{n}"


def run(jobs, concurrency=1, connect=2000, idle=1000, total=10000, hosts=None, resolv=None,
        dns_port=None, write_only=False, sink=None, what="", stop=False, job_limit=None, repo_batch=False):
    """jobs: (file name, SPEC, resume, [urls][, copies[, dup-of[, limit]]]); an int SPEC is
    `max:N`; limit is the job's own overall limit in ms or "none".
    Checks the exit status and that no descriptor is left open; a hang is a failure."""
    args = [str(BIN), "--concurrency", str(concurrency), "--connect", str(connect),
            "--idle", str(idle), "--total", str(total)]
    for flag, value in (("--hosts", hosts), ("--resolv", resolv), ("--dns-port", dns_port)):
        if value is not None:
            args += [flag, str(value)]
    if write_only:
        args.append("--write-only")
    if stop:
        args.append("--stop-after-failure")
    if job_limit is not None:
        args += ["--job-limit", str(job_limit)]
    if repo_batch:
        args.append("--repo-batch")
    for job in jobs:
        name, spec, resume, urls = job[:4]
        spec = f"max:{spec}" if isinstance(spec, int) else spec
        path = sink if sink is not None else str(SCRATCH / name)
        args += ["--job", path, spec, "1" if resume else "0", str(len(urls)), *urls]
        if len(job) > 4 and job[4] is not None:
            args += ["--copies", str(job[4])]
        if len(job) > 5 and job[5] is not None:
            args += ["--dup-of", str(job[5])]
        if len(job) > 6:
            args += ["--limit", str(job[6])]
    start = time.monotonic()
    try:
        result = subprocess.run(args, capture_output=True, timeout=60, cwd=SCRATCH)
    except subprocess.TimeoutExpired:
        check(f"{what}: finished within 60 s", False, "spam-http-test hung and was killed")
        return Run("", time.monotonic() - start)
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


def refusing_port():
    """A port bound but never listened on: connects are refused, and nothing else can
    take the port while the socket stays open (the caller keeps it)."""
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    return s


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
        deadline_cases(fx, m1, p1)
        verified_cases(fx, m1, m2, p1, p2)
        review_cases(fx, m1, m2, p1, p2)
        arithmetic_cases(fx, m1)
        scheduling_cases(fx, m1, p1)
        shared_file_cases(m1)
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
    # Stage 8 #13 part 5 (D-119): an https:// target is followed only with trust
    # anchors; this run passes none, so the redirect still fails that mirror.
    r = run([("https", 1 << 20, False, [f"{m1}/tohttps"])], what="redirect to https without trust anchors")
    check("redirect to https without trust anchors: refused", r.failure() == "0:no-trust-anchors", r.results)
    r = run([("noloc", 1 << 20, False, [f"{m1}/nolocation"])], what="redirect without Location")
    check("redirect without Location: refused", r.failure() == "0:missing-location", r.results)

    # Mirrors, in order.
    for code in (404, 500):
        r = run([(f"mirror{code}", 1 << 20, False, [f"{m1}/status/{code}", f"{m2}/plain/2000"])], what=f"mirror after {code}")
        check(f"{code} then second mirror: ok", r.ok() and r.results[0][2] == "1" and content(f"mirror{code}") == body(2000), r.results)
        check(f"{code} then second mirror: first failure reported",
              r.events_of("failed") == [["failed", "0", "0", f"status:{code}"]], r.events)
    dead_socket = refusing_port()
    dead = dead_socket.getsockname()[1]
    r = run([("allfail", 1 << 20, False, [f"http://127.0.0.1:{dead}/x", f"{m1}/status/500", f"{m2}/tohttps"])],
            what="all mirrors failing")
    check("all mirrors failing: each attempt reported",
          r.failure() == "0:connect:111,1:status:500,2:no-trust-anchors", r.results)
    dead_socket.close()

    # Resume.
    n = 90000
    fx.clear()
    # A file with a known SHA-256 continues on the next mirror; one without starts
    # there from zero, since nothing could detect a splice (D-118).
    r = run([("cut", known(n), False, [f"{m1}/cut/{n}", f"{m2}/range/{n}"])], what="resume after a cut")
    check("resume after a cut: ok from the second mirror", r.ok() and r.results[0][2] == "1" and content("cut") == body(n), r.results)
    second = fx.requests(p2)
    check("resume after a cut: Range asks for the rest",
          len(second) == 1 and f"Range: bytes={n // 3}-\r\n".encode() in second[0], second)
    fx.clear()
    r = run([("cut-b", 1 << 20, False, [f"{m1}/cut/{n}", f"{m2}/range/{n}"])], what="unpinned file cut")
    check("unpinned file cut: ok from the second mirror",
          r.ok() and r.results[0][2] == "1" and content("cut-b") == body(n), r.results)
    second = fx.requests(p2)
    check("unpinned file cut: second mirror asked for the whole file",
          len(second) == 1 and b"Range:" not in second[0], second)
    check("unpinned file cut: progress reports the restart",
          [e for e in r.events_of("progress") if e[2] == "0"] != [], r.events_of("progress")[-3:])
    fx.clear()
    r = run([("cut-c", 1 << 20, False, [f"{m1}/cut/{n}", f"{m2}/cut/{n}"])], what="unpinned file cut twice")
    check("unpinned file cut twice: the last mirror's own prefix kept",
          r.failure() == "0:protocol:Truncated,1:protocol:Truncated" and content("cut-c") == body(n // 3),
          (r.results, len(content("cut-c") or b"")))
    prefill("resume", body(1234))
    fx.clear()
    r = run([("resume", 1 << 20, True, [f"{m1}/range/{n}"])], what="resume a partial file")
    check("resume a partial file: ok", r.ok() and content("resume") == body(n), r.results)
    check("resume a partial file: Range", b"Range: bytes=1234-\r\n" in b"".join(fx.requests()), fx.requests())
    prefill("restart", b"\xff" * (n + 5000))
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
    for limit, count in ((3, 8), (1, 3), (16, 16)):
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
        check(f"concurrency {bad}: refused", r.error == "invalid:concurrency-out-of-range" and not r.results,
              (r.error, r.results))



def last_progress(r, job=0):
    progress = r.events_of("progress", job)
    return progress[-1][2] if progress else None


def verified_cases(fx, m1, m2, p1, p2):
    """D-092 owner answer 1: a job with a known size and SHA-256 succeeds only with
    exactly that file; a wrong file fails that mirror, empties the sink and the next
    mirror starts from zero."""
    n = 60000
    r = run([("v-plain", known(n), False, [f"{m1}/plain/{n}"])], what="verified plain")
    check("verified plain: ok", r.ok() and content("v-plain") == body(n), r.results)
    r = run([("v-chunked", known(n), False, [f"{m1}/chunked/{n}"])], what="verified chunked")
    check("verified chunked: ok", r.ok() and content("v-chunked") == body(n), r.results)
    # Wrong bytes, then a cut; an honest mirror resumes the wrong prefix; the result
    # is caught and, since the mismatch says nothing about that mirror, the same
    # mirror is asked once more for the whole file (D-118); the third is not needed.
    fx.clear()
    r = run([("v-mixed", known(n), False, [f"{m1}/wrongcut/{n}", f"{m2}/range/{n}", f"{m1}/range/{n}"])],
            what="wrong prefix resumed")
    check("wrong prefix resumed: caught, second mirror ok from zero",
          r.ok() and r.results[0][2] == "1" and content("v-mixed") == body(n), r.results)
    check("wrong prefix resumed: failures reported",
          [e[3] for e in r.events_of("failed")] == ["protocol:Truncated", "mismatch"], r.events_of("failed"))
    reqs = fx.requests(p2)
    check("wrong prefix resumed: second mirror asked again for the whole file",
          len(reqs) == 2 and b"Range:" in reqs[0] and b"Range:" not in reqs[1], reqs)
    check("wrong prefix resumed: third mirror not asked", len(fx.requests(p1)) == 1, fx.requests(p1))
    # A mirror that is itself wrong after the retry: the next mirror, from zero.
    fx.clear()
    r = run([("v-mixed2", known(n), False, [f"{m1}/wrongcut/{n}", f"{m2}/wrong-range/{n}", f"{m1}/range/{n}"])],
            what="wrong prefix then wrong mirror")
    check("wrong prefix then wrong mirror: third mirror ok",
          r.ok() and r.results[0][2] == "2" and content("v-mixed2") == body(n), r.results)
    check("wrong prefix then wrong mirror: one retry only",
          [e[2:] for e in r.events_of("failed")]
          == [["0", "protocol:Truncated"], ["1", "mismatch"], ["1", "mismatch"]], r.events_of("failed"))
    check("wrong prefix then wrong mirror: the retry asks for the whole file",
          [b"Range:" in q for q in fx.requests(p2)] == [True, False], fx.requests(p2))
    # A whole (200) answer to a Range request is that server's own file: a mismatch
    # there is not retried.
    fx.clear()
    r = run([("v-mixed3", known(n), False, [f"{m1}/wrongcut/{n}", f"{m2}/wrong/{n}", f"{m1}/range/{n}"])],
            what="wrong prefix then whole wrong file")
    check("wrong prefix then whole wrong file: no retry, third mirror ok",
          r.ok() and r.results[0][2] == "2" and [e[3] for e in r.events_of("failed")] == ["protocol:Truncated", "mismatch"]
          and len(fx.requests(p2)) == 1, (r.results, r.events_of("failed")))
    # Exactly `size` wrong bytes under Content-Length: size + 1 and a cut: refused at
    # the head now (size bound), so the next mirror's answer is the whole file.
    r = run([("v-overlen", known(n), False, [f"{m1}/overlen-wrong/{n}", f"{m2}/range/{n}"])],
            what="over-long wrong file")
    check("over-long wrong file: refused, second mirror ok",
          r.ok() and r.results[0][2] == "1" and content("v-overlen") == body(n)
          and [e[3] for e in r.events_of("failed")] == ["too-large"], (r.results, r.events_of("failed")))
    # A wrong complete partial file and "416 bytes */size": verified, refused, refetched.
    prefill("v-416", httpfixture.wrong(n))
    r = run([("v-416", known(n), True, [f"{m1}/range/{n}", f"{m2}/plain/{n}"])], what="416 over a wrong file")
    check("416 over a wrong file: mismatch, same mirror ok from zero",
          r.ok() and r.results[0][2] == "0" and content("v-416") == body(n)
          and [e[3] for e in r.events_of("failed")] == ["mismatch"], (r.results, r.events_of("failed")))
    # A wrong file outright.
    r = run([("v-wrong", known(n), False, [f"{m1}/wrong/{n}", f"{m2}/plain/{n}"])], what="wrong file")
    check("wrong file: mismatch, second mirror ok",
          r.ok() and r.results[0][2] == "1" and content("v-wrong") == body(n), r.results)
    # Every mirror wrong: a defined failure, the sink left empty.
    r = run([("v-allwrong", known(n), False, [f"{m1}/wrong/{n}", f"{m2}/wrong/{n}"])], what="all mirrors wrong")
    check("all mirrors wrong: failure", r.failure() == "0:mismatch,1:mismatch", r.results)
    check("all mirrors wrong: sink empty", content("v-allwrong") == b"")
    check("all mirrors wrong: progress reports the cut", last_progress(r) == "0", r.events_of("progress")[-2:])
    # A 200 answer to a Range request is verified too.
    prefill("v-restart", b"\xff" * (n + 5000))
    r = run([("v-restart", known(n + 5000 + 1), True, [f"{m1}/ignore-range/{n}"])], what="verified 200 restart")
    check("verified 200 restart: wrong size is a mismatch", r.failure() == "0:mismatch", r.results)
    prefill("v-restart2", b"\xff" * 5000)
    r = run([("v-restart2", known(n), True, [f"{m1}/ignore-range/{n}"])], what="verified 200 restart ok")
    check("verified 200 restart ok", r.ok() and content("v-restart2") == body(n), r.results)
    # A verified job needs a sink it can read back.
    r = run([("v-wo", known(10), False, [f"{m1}/plain/10"])], write_only=True, what="write-only verified sink")
    check("write-only verified sink: refused",
          r.error == "invalid:sink-must-be-open-for-reading-and-writing", (r.error, r.results))


def blackhole(address, port):
    """A listener whose accept queue is full, so new SYNs are dropped and a connect
    hangs; None if the kernel does not behave so here."""
    lst = socket.socket()
    try:
        lst.bind((address, port))
        lst.listen(0)
    except OSError:
        lst.close()
        return None
    fillers = []
    for _ in range(4):
        c = socket.socket()
        c.setblocking(False)
        c.connect_ex((address, port))
        fillers.append(c)
    probe = socket.socket()
    probe.settimeout(0.5)
    try:
        probe.connect((address, port))
        hangs = False
    except socket.timeout:
        hangs = True
    except OSError:
        hangs = False
    probe.close()
    if not hangs:
        for c in fillers:
            c.close()
        lst.close()
        return None
    return [lst, *fillers]


def review_cases(fx, m1, m2, p1, p2):
    n = 40000
    # A: a peer that keeps the socket readable cannot outlive the total limit.
    r = run([("flood", 1 << 30, False, [f"{m1}/flood"])], idle=1000, total=1500, what="flooding server")
    check("flooding server: total limit", r.failure() == "0:total-timeout", r.results)
    check("flooding server: ends in bounded time", r.elapsed < 6.0, r.elapsed)

    # C: a lookup gets no more than the total time left.
    silent = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    silent.bind(("127.0.0.1", 0))
    resolv = SCRATCH / "resolv-silent"
    resolv.write_text("nameserver 127.0.0.1\n")
    resolv.chmod(0o644)
    empty_hosts = SCRATCH / "hosts-empty"
    empty_hosts.write_text("")
    empty_hosts.chmod(0o644)
    r = run([("slowdns", 1000, False, [f"http://silent.test:{p1}/plain/10"])], connect=5000, total=600,
            hosts=empty_hosts, resolv=resolv, dns_port=silent.getsockname()[1], what="lookup past the total")
    # The lookup ends at the total limit; which of the two errors is reported depends
    # on whether it returns just before or just after that moment.
    check("lookup past the total: stopped", r.failure() in ("0:total-timeout", "0:resolve"), r.results)
    # Numbers that other programs read as 127.0.0.1 are names here (D-118 K): each
    # is looked up in DNS (the silent server receives the query) and nothing
    # connects to the fixture on 127.0.0.1.
    silent.setblocking(False)
    for name in ("0x7f.1", "2130706433", "127.000.000.001"):
        try:
            while True:
                silent.recv(4096)
        except BlockingIOError:
            pass
        fx.clear()
        r = run([("numeric", 1000, False, [f"http://{name}:{p1}/plain/10"])], connect=5000, total=600,
                hosts=empty_hosts, resolv=resolv, dns_port=silent.getsockname()[1], what=f"numeric name {name}")
        queries = []
        try:
            while True:
                queries.append(silent.recv(4096))
        except BlockingIOError:
            pass
        labels = b"".join(bytes([len(part)]) + part.encode() for part in name.split("."))
        check(f"numeric name {name}: looked up in DNS", any(labels in q for q in queries), queries)
        check(f"numeric name {name}: no connection", fx.requests() == [] and not r.ok(), (r.results, fx.requests()))
    silent.setblocking(True)
    check("lookup past the total: bounded by the total", r.elapsed < 3.0, r.elapsed)
    silent.close()

    # D: a local resolver failure (an unsafe hosts file) is final and reported once.
    unsafe = SCRATCH / "hosts-unsafe"
    unsafe.write_text(f"127.0.0.1 local.test\n")
    unsafe.chmod(0o666)
    r = run([("localerr", 1000, False, [f"http://local.test:{p1}/plain/10", f"{m2}/plain/10"])],
            hosts=unsafe, what="unsafe hosts file")
    check("unsafe hosts file: one final local error",
          r.failure() is not None and r.failure().startswith("0:local:") and "," not in r.failure(), r.results)

    # E: the observer learns the cut-back length after a failed attempt.
    r = run([("rollback", 1 << 20, False, [f"{m1}/badchunk"])], what="rollback event")
    check("rollback event: progress back to 0 after the failure",
          r.events_of("failed") and last_progress(r) == "0", r.events_of("progress"))

    # F: a close-delimited 206 cut short keeps its bytes like a cut Content-Length
    # body; a chunked 206 that ends early contradicts its Content-Range.
    for kind, expected, kept in (("range-close-short", "0:protocol:Truncated", n - 5),
                                 ("range-chunked-short", "0:length-mismatch", 1000),
                                 ("range-close-long", "0:length-mismatch", 1000),
                                 ("range-cl-long", "0:bad-content-range", 1000),
                                 ("range-total", "0:bad-content-range", 1000)):
        prefill(kind, body(1000))
        r = run([(kind, 1 << 20, True, [f"{m1}/{kind}/{n}"])], what=kind)
        check(f"{kind}: {expected}", r.failure() == expected, r.results)
        check(f"{kind}: sink holds {kept} bytes", content(kind) == body(kept), len(content(kind) or b""))
    prefill("star", body(1000))
    r = run([("star", known(n), True, [f"{m1}/range-star/{n}"])], what="206 with an unknown total")
    check("206 with an unknown total: ok", r.ok() and content("star") == body(n), r.results)

    # H: further cases.
    r = run([("gz", 1 << 20, False, [f"{m1}/gzipped/100"])], what="Content-Encoding")
    check("Content-Encoding: refused", r.failure() == "0:content-coding", r.results)
    r = run([("unasked", 1 << 20, False, [f"{m1}/partial-always/100"])], what="206 without Range")
    check("206 without Range: refused", r.failure() == "0:unexpected-partial", r.results)
    prefill("redir-range", body(777))
    fx.clear()
    r = run([("redir-range", known(n), True, [f"{m1}/redirect-range/{n}"])], what="redirect after a resume")
    check("redirect after a resume: ok", r.ok() and content("redir-range") == body(n), r.results)
    reqs = fx.requests()
    check("redirect after a resume: Range carried", len(reqs) == 2 and all(b"Range: bytes=777-\r\n" in q for q in reqs), reqs)
    fx.clear()
    r = run([("redir-port", known(50), False, [f"{m1}/redirect-port/50/{p2}"])], what="redirect to another port")
    check("redirect to another port: ok", r.ok() and content("redir-port") == body(50)
          and len(fx.requests(p2)) == 1, (r.results, fx.requests()))
    r = run([("fdpeak", 1 << 20, False, [f"{m1}/plain/100000"])], what="descriptor peak")
    check("descriptor peak: the socket was seen during the run",
          r.fds is not None and r.fds[2] > r.fds[0], r.fds)

    # Connect time-out and the per-address share (a full accept queue drops SYNs).
    holes = blackhole("127.0.0.3", p1)
    if holes is None:
        skip_line("connect time-out and per-address share: SYNs to a full queue are not dropped here")
    else:
        r = run([("cto", 1000, False, [f"http://127.0.0.3:{p1}/plain/10"])], connect=1000, what="connect time-out")
        check("connect time-out: error", r.failure() == "0:connect-timeout", r.results)
        check("connect time-out: about the limit", 0.8 < r.elapsed < 3.0, r.elapsed)
        hosts = SCRATCH / "hosts-share"
        hosts.write_text("127.0.0.3 share.test\n127.0.0.1 share.test\n")
        hosts.chmod(0o644)
        r = run([("share", known(10), False, [f"http://share.test:{p1}/plain/10"])], connect=2000, hosts=hosts,
                what="per-address share")
        check("per-address share: second address used", r.ok() and content("share") == body(10), r.results)
        check("per-address share: first address got half", 0.8 < r.elapsed < 1.9, r.elapsed)
        for sock in holes:
            sock.close()

    # An IPv6 literal on loopback.
    try:
        fx6 = httpfixture.Fixture(servers=1, ipv6=True)
    except OSError as error:
        skip_line(f"IPv6 literal: no ::1 here ({error})")
    else:
        r = run([("v6", known(10), False, [f"http://[::1]:{fx6.ports[0]}/plain/10"])], what="IPv6 literal")
        check("IPv6 literal: ok", r.ok() and content("v6") == body(10), r.results)
        check("IPv6 literal: Host field", f"Host: [::1]:{fx6.ports[0]}\r\n".encode() in b"".join(fx6.requests()),
              fx6.requests())
        fx6.close()

    # Argument bounds.
    urls16 = [f"{m1}/status/404"] * 15 + [f"{m2}/plain/10"]
    r = run([("m16", known(10), False, urls16)], what="16 mirrors")
    check("16 mirrors: the 16th is used", r.ok() and r.results[0][2] == "15", r.results)
    r = run([("m17", known(10), False, urls16 + [f"{m2}/plain/10"])], what="17 mirrors")
    check("17 mirrors: refused", r.error == "invalid:mirror-count-out-of-range", r.error)
    r = run([("jobs", 10, False, [f"{m1}/plain/10"], 4097)], what="4097 jobs")
    check("4097 jobs: refused", r.error == "invalid:too-many-downloads", r.error)
    r = run([("shared", 10, False, [f"{m1}/plain/10"], 2)], what="shared sink")
    check("shared sink: refused", r.error == "invalid:two-downloads-share-a-sink", r.error)
    r = run([("devnull", 10, False, [f"{m1}/plain/10"])], sink="/dev/null", what="non-regular sink")
    check("non-regular sink: refused", r.error == "invalid:sink-is-not-a-regular-file", r.error)



def scheduling_cases(fx, m1, p1):
    """D-118: `stop_after_failure` starts no job after one has failed (running ones
    finish, queued ones fail with no attempt); `job_limit_ms` bounds a job over all
    its mirrors, while each attempt stays inside its own limits."""
    n = 3000
    fx.clear()
    r = run([("s1-a", n, False, [f"{m1}/status/404"]), ("s1-b", n, False, [f"{m1}/plain/{n}"]),
             ("s1-c", n, False, [f"{m1}/plain/{n}"])], stop=True, what="stop after failure, one at a time")
    check("stop after failure, one at a time: first fails",
          r.failure(0) == "0:status:404" and r.failure(1) == "" and r.failure(2) == "", r.results)
    check("stop after failure, one at a time: one request", len(fx.requests(p1)) == 1, fx.requests(p1))
    check("stop after failure, one at a time: queued sinks untouched",
          content("s1-b") == b"" and content("s1-c") == b"", (content("s1-b"), content("s1-c")))
    fx.clear()
    r = run([("s2-a", n, False, [f"{m1}/slow/{n}"]), ("s2-b", n, False, [f"{m1}/status/404"]),
             ("s2-c", n, False, [f"{m1}/plain/{n}"]), ("s2-d", n, False, [f"{m1}/plain/{n}"])],
            concurrency=2, stop=True, what="stop after failure, two at a time")
    check("stop after failure, two at a time: the running job finishes",
          r.ok(0) and content("s2-a") == body(n), r.results)
    check("stop after failure, two at a time: queued jobs not started",
          r.failure(1) == "0:status:404" and r.failure(2) == "" and r.failure(3) == "", r.results)
    check("stop after failure, two at a time: two requests", len(fx.requests(p1)) == 2, fx.requests(p1))
    fx.clear()
    r = run([("s3-a", n, False, [f"{m1}/status/404"]), ("s3-b", n, False, [f"{m1}/plain/{n}"]),
             ("s3-c", n, False, [f"{m1}/plain/{n}"])], what="no stop without the option")
    check("no stop without the option: every job runs",
          r.ok(1) and r.ok(2) and len(fx.requests(p1)) == 3, (r.results, len(fx.requests(p1))))
    # Each attempt stays inside its own limits (idle 1 s, total 10 s); the job's own
    # limit of 1.5 s ends it on the second mirror, and the third is never asked.
    fx.clear()
    r = run([("jl", 1 << 20, False, [f"{m1}/stall/10000", f"{m1}/drip/100", f"{m1}/plain/100"])],
            idle=1000, total=10000, job_limit=1500, what="job limit")
    check("job limit: ends with job-timeout", r.failure() == "0:idle-timeout,1:job-timeout", r.results)
    check("job limit: on time", 1.4 < r.elapsed < 3.0, r.elapsed)
    check("job limit: third mirror not asked", len(fx.requests(p1)) == 2, fx.requests(p1))
    fx.clear()
    r = run([("jl2", 1 << 20, False, [f"{m1}/plain/100"])], job_limit=1500, what="job limit not reached")
    check("job limit not reached: ok", r.ok() and content("jl2") == body(100), r.results)


def deadline_cases(fx, m1, p1):
    """PR #129 review, second round (D-118): the file's one deadline holds on a socket
    that is always readable and during name lookups (the first and one after a
    redirect), and in a batch of archives each file's deadline comes from its own
    number of servers. Each case first spends 1 s of a 1.5 s limit on a stalled
    server, so the second attempt has 0.5 s left; it must end at the deadline."""
    silent = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    silent.bind(("127.0.0.1", 0))
    resolv = SCRATCH / "resolv-silent-deadline"
    resolv.write_text("nameserver 127.0.0.1\n")
    resolv.chmod(0o644)
    hosts = SCRATCH / "hosts-empty-deadline"
    hosts.write_text("")
    hosts.chmod(0o644)
    dns = dict(hosts=hosts, resolv=resolv, dns_port=silent.getsockname()[1])
    stall = f"{m1}/stall/10000"
    for what, second, extra in (
            ("job limit on a readable socket", f"{m1}/flood", {}),
            ("job limit during a lookup", f"http://silent.test:{p1}/plain/10", dns),
            ("job limit during a lookup after a redirect", f"{m1}/redirect-host/silent.test/10", dns)):
        r = run([("dl", 1 << 30, False, [stall, second])], connect=5000, idle=1000, total=10000, job_limit=1500,
                what=what, **extra)
        check(f"{what}: ends with job-timeout", r.failure() == "0:idle-timeout,1:job-timeout", r.results)
        check(f"{what}: at the deadline of 1.5 s (took {r.elapsed:.2f} s)", 1.4 < r.elapsed < 3.0, r.elapsed)
    # Bytes that reached the socket before the deadline while another job's lookup
    # blocked the loop are still taken (third review of PR #129): job 0's second
    # server drips its 6 bytes from 1 s to about 2 s, its deadline is 3 s; job 1
    # ends at about 1.2 s and job 2 then looks up a name until job 0's deadline
    # (owners' answer 192.b: every lookup is cut at the earliest limit of the
    # running downloads), so the loop sees job 0's bytes only at that deadline.
    r = run([("late-a", 1 << 20, False, [stall, f"{m1}/drip/6"]), ("late-b", 1 << 20, False, [f"{m1}/drip/7"]),
             ("late-c", 1 << 20, False, [f"http://silent.test:{p1}/plain/10"])],
            concurrency=2, connect=5000, idle=1000, total=10000, job_limit=3000, what="bytes in time", **dns)
    check(f"bytes in time: the file completes (at {r.finished_at(0)} s, deadline 3 s)",
          r.ok(0) and content("late-a") == body(6), (r.results, r.finished_at(0)))
    check("bytes in time: the lookup is cut at the other file's limit", r.failure(2) == "0:resolve", r.results)
    # Past the deadline one read, and only one, and the file ends in that same
    # pass (third review of PR #129). Since 192.b a lookup can no longer hold the
    # loop past a running file's deadline, so the step that would delay a further
    # pass is another file's hashing (not counted: 191.a). Job 0 (deadline 3 s)
    # drips until about 4 s; job 2 ends at about 2 s, and job 3's lookup at a
    # silent name server then blocks the loop until job 0's deadline, while job
    # 1's large file (a known SHA-256) receives its last byte at 2.4 s. At 3 s
    # both sockets are ready in one pass: job 0 reads once, does not finish and
    # must end there, before job 1's file is hashed; a job 0 kept for a further
    # pass would end only after that hash.
    big = 32 << 20
    big_spec = f"sha256:{hashlib.sha256(httpfixture.fill(big)).hexdigest()}:{big}"
    r = run([("once-a", 1 << 20, False, [f"{m1}/drip/20"], None, None, 3000),
             ("once-b", big_spec, False, [f"{m1}/held/{big}/2400"], None, None, "none"),
             ("once-c", 1 << 20, False, [f"{m1}/drip/10"], None, None, "none"),
             ("once-d", 1 << 20, False, [f"http://silent.test:{p1}/plain/10"], None, None, "none")],
            concurrency=3, connect=2000, idle=3000, total=10000, what="one read past the deadline", **dns)
    check("one read past the deadline: ends with job-timeout", r.failure(0) == "0:job-timeout", r.results)
    check("one read past the deadline: the large file completes", r.ok(1), r.results)
    check("one read past the deadline: the lookup that blocked the loop was cut at the deadline",
          r.failure(3) == "0:resolve", r.results)
    check(f"one read past the deadline: ends in that pass, before the other file's hashing "
          f"(at {r.finished_at(0)} s, the hashed file at {r.finished_at(1)} s)",
          r.finished_at(0) is not None and r.finished_at(1) is not None and r.finished_at(0) < r.finished_at(1)
          and r.finished_at(0) < 3.6, (r.results, r.finished_at(0), r.finished_at(1)))
    # No file runs over its limit because of another file's lookup (owners' answer
    # 192.b, 2026-12-11): job 0 (limit 1.5 s) waits on a stalled server; job 2
    # starts when job 1 ends (about 1 s) and looks its first server's name up on a
    # silent name server. The lookup is cut at job 0's limit, job 0 ends on time,
    # and job 2 goes on with its second server. Jobs 1 and 2 have no overall limit.
    r = run([("cut-a", 1 << 20, False, [stall], None, None, 1500),
             ("cut-b", 1 << 20, False, [f"{m1}/drip/5"], None, None, "none"),
             ("cut-c", 1 << 20, False, [f"http://silent.test:{p1}/plain/10", f"{m1}/plain/10"], None, None, "none")],
            concurrency=2, connect=5000, idle=3000, total=10000, what="lookup cut at another file's limit", **dns)
    check("lookup cut at another file's limit: the waiting file ends with job-timeout", r.failure(0) == "0:job-timeout",
          r.results)
    check(f"lookup cut at another file's limit: on time (at {r.finished_at(0)} s, limit 1.5 s)",
          r.finished_at(0) is not None and r.finished_at(0) < 2.0, (r.results, r.finished_at(0)))
    check("lookup cut at another file's limit: the looking file uses its next server",
          r.ok(2) and r.events_of("failed", 2)[:1] == [["failed", "2", "0", "resolve"]] and content("cut-c") == body(10),
          (r.results, r.events_of("failed", 2)))
    check(f"lookup cut at another file's limit: its lookup ended there (at {r.finished_at(2)} s)",
          r.finished_at(2) is not None and r.finished_at(2) < 2.5, r.finished_at(2))
    # Issue #191: one silent lookup reaches job 0's deadline. Exercise both
    # a new queued job and a second mirror within the same start() call.
    def delayed_answer(server, transport, qid, name, qtype, question):
        if name == "local.test":
            time.sleep(0.65)
        return dnsserver.answer_for(server, transport, qid, name, qtype, question)
    reply_dns = dnsserver.DnsServer(("127.0.0.1",), script=delayed_answer)
    try:
        r = run([("past-a", 1 << 20, False, [stall], None, None, 1500),
                 ("past-b", 1 << 20, False, [f"http://silent.test:{p1}/plain/10"], None, None, "none"),
                 ("past-c", 1 << 20, False, [f"http://local.test:{p1}/plain/10"], None, None, "none")],
                concurrency=2, connect=5000, idle=3000, total=10000,
                what="queued lookup after another file's deadline", hosts=hosts, resolv=resolv,
                dns_port=reply_dns.port)
        mirrors = run([("mirror-a", 1 << 20, False, [stall], None, None, 1500),
                       ("mirror-b", 1 << 20, False, [f"http://silent.test:{p1}/plain/10",
                                                     f"http://local.test:{p1}/plain/10"], None, None, "none")],
                      concurrency=2, connect=2000, idle=3000, total=10000,
                      what="second mirror after another file's deadline", hosts=hosts, resolv=resolv,
                      dns_port=reply_dns.port)
    finally:
        reply_dns.close()
    check("second mirror: the expired file ends with job-timeout",
          mirrors.failure(0) == "0:job-timeout", mirrors.results)
    check("second mirror: DNS succeeds after the first lookup hits another file's limit",
          mirrors.ok(1) and mirrors.events_of("failed", 1) == [["failed", "1", "0", "resolve"]]
          and content("mirror-b") == body(10), (mirrors.results, mirrors.events))
    check("queued lookup after another file's deadline: the waiting file ends with job-timeout",
          r.failure(0) == "0:job-timeout", r.results)
    check("queued lookup after another file's deadline: the DNS-named job completes",
          r.ok(2) and content("past-c") == body(10), (r.results, r.events))
    # The deadline wakes the loop by itself: a silent server, an idle limit far
    # beyond the job's limit, nothing else running.
    r = run([("quiet", 1 << 20, False, [stall])], connect=2000, idle=5000, total=10000, job_limit=1500,
            what="job limit on a silent server")
    check("job limit on a silent server: ends with job-timeout", r.failure() == "0:job-timeout", r.results)
    check(f"job limit on a silent server: at the deadline of 1.5 s (took {r.elapsed:.2f} s)",
          1.4 < r.elapsed < 3.0, r.elapsed)
    silent.close()
    # Per-attempt limits connect 0.1 s, idle 0.5 s, total 1 s: two servers allow
    # 1 + 1 x 0.6 = 1.6 s, nine allow 1 + 8 x 0.6 = 5.8 s (`repo_http::job_limit_ms`).
    # Every server sends one byte each 0.05 s, so each attempt runs into its total
    # (0.45 s of margin against the idle limit for a slow fixture thread).
    trickle = f"{m1}/trickle/100"
    r = run([("two", 1 << 20, False, [trickle] * 2), ("nine", 1 << 20, False, [trickle] * 9)], concurrency=2,
            connect=100, idle=500, total=1000, repo_batch=True, what="mixed batch")
    for job, servers, limit in ((0, 2, 1.6), (1, 9, 5.8)):
        errors = r.errors(job).split(",")
        at = r.finished_at(job)
        check(f"mixed batch: {servers} servers end with job-timeout", errors[-1:] == [f"{len(errors) - 1}:job-timeout"]
              and all(e.endswith(":total-timeout") for e in errors[:-1]), r.errors(job))
        check(f"mixed batch: {servers} servers end at {limit} s (took {at} s)",
              at is not None and limit - 0.1 < at < limit + 0.35, at)


def arithmetic_cases(fx, m1):
    """PR #111 review (P1): numbers at the edge of 64 bits from a hostile server end
    the attempt with an error; the test program must never abort."""
    for kind, resume, expected in (("range-max", True, "0:bad-content-range"),
                                   ("range-max-cl", True, "0:bad-content-range"),
                                   ("range-beyond", True, "0:bad-content-range"),
                                   ("cl-max", False, "0:too-large"),
                                   ("chunk-max", False, "0:too-large"),
                                   ("chunk-over", False, "0:protocol:BadChunkSize")):
        prefill(f"edge-{kind}", body(1000))
        r = run([(f"edge-{kind}", 1500, resume, [f"{m1}/{kind}/1000"])], what=f"edge {kind}")
        check(f"edge {kind}: {expected}", r.failure() == expected, r.results)
        kept = 1000 if resume else 0
        check(f"edge {kind}: sink holds {kept} bytes", content(f"edge-{kind}") == body(kept),
              len(content(f"edge-{kind}") or b""))


def shared_file_cases(m1):
    """PR #111 review (P2): two jobs must never write the same file, however their
    descriptors were obtained. The run is refused before any sink is touched."""
    url = [f"{m1}/plain/10"]
    old = b"old content that must survive"

    def refused(what, jobs, files):
        for name in files:
            prefill(name, old)
        r = run(jobs, what=what)
        check(f"{what}: refused", r.error == "invalid:two-downloads-write-the-same-file" and not r.results,
              (r.error, r.results))
        check(f"{what}: no file touched", all(content(name) == old for name in files),
              [content(name) for name in files])

    refused("one path opened twice", [("same", 100, False, url), ("same", 100, False, url)], ["same"])
    prefill("hl-a", old)
    (SCRATCH / "hl-b").unlink(missing_ok=True)
    os.link(SCRATCH / "hl-a", SCRATCH / "hl-b")
    refused("a hard link", [("hl-a", 100, False, url), ("hl-b", 100, False, url)], ["hl-a"])
    refused("a duplicated descriptor", [("dup", 100, False, url), ("dup-ignored", 100, False, url, None, 0)], ["dup"])
    refused("first and third job", [("c3-a", 100, False, url), ("c3-b", 100, False, url), ("c3-a", 100, False, url)],
            ["c3-a", "c3-b"])
    r = run([("dist-a", known(10), False, url), ("dist-b", known(10), False, url)], what="distinct files")
    check("distinct files: both ok", r.ok(0) and r.ok(1) and content("dist-a") == body(10)
          and content("dist-b") == body(10), r.results)

def skip_line(what):
    line = f"{NAME}: SKIP: {what}"
    print(line)
    lines.append(line)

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
