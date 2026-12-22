"""Scripted HTTP/1.1 fixture server for SPAM's HTTP client tests (Stage 8 #10, D-092).

Test tooling only, Python standard library only: it runs on the build host (or the
test VM), bound to 127.0.0.1 on a free port, while scripts/tests/spam-http-test.py
runs. Each response is written by hand so that broken framing, stalls, cut
connections and redirects can be produced on purpose. What it answers is decided by
the request path (see `Fixture.respond`). Every request head is logged with the port
it arrived on, and the server records the largest number of `/slow/` requests it was
handling at the same time.
"""

from __future__ import annotations

import os
import re
import socket
import socketserver
import ssl
import struct
import threading
import time

MAX_REQUEST = 64 * 1024


def body(n: int) -> bytes:
    """Deterministic content of length n; every prefix is the shorter body."""
    return bytes(((i * 31) ^ (i >> 7)) & 0xFF for i in range(n))


def fill(n: int) -> bytes:
    """Content of length n built fast (a repeated pattern), for large files."""
    return (b"0123456789abcdef" * (n // 16 + 1))[:n]


def wrong(n: int) -> bytes:
    """Content of length n that differs from body(n) in every byte."""
    return bytes(b ^ 0x55 for b in body(n))


def chunked(data: bytes) -> bytes:
    sizes = [1, 7, 4096, 13, 1000]
    out = []
    i = 0
    k = 0
    while i < len(data):
        n = min(sizes[k % len(sizes)], len(data) - i)
        ext = ';ext="v w"' if k == 0 else ""
        out.append(b"%x%s\r\n" % (n, ext.encode()) + data[i:i + n] + b"\r\n")
        i += n
        k += 1
    out.append(b"0\r\nX-Checksum: none\r\n\r\n")
    return b"".join(out)


def answered_status(message: str, code: int) -> bool:
    """Whether a SPAM error message reports that a server answered HTTP status code.

    SPAM writes "server answered 404" (spam/src/http.rs), "the server answered HTTP
    status 404" (spam/src/repo_config.rs) or the stale short detail "HTTP 404".
    Messages also carry addresses, paths such as .../404/... and ports such as
    127.0.0.1:40487, so the code alone must never be looked for as a substring.
    """
    return re.search(r"\b(?:answered (?:HTTP status )?|HTTP )%d(?!\d)" % code, message) is not None


class _Server(socketserver.ThreadingTCPServer):
    daemon_threads = True
    allow_reuse_address = True
    request_queue_size = 64


class _Server6(_Server):
    address_family = socket.AF_INET6


class Fixture:
    def __init__(self, servers: int = 2, ipv6: bool = False):
        self.lock = threading.Lock()
        self.log: list[tuple[int, bytes]] = []
        self.active: dict[str, int] = {}
        self.peak: dict[str, int] = {}
        self.servers = []
        fixture = self

        class Handler(socketserver.BaseRequestHandler):
            def handle(self):
                fixture.serve(self.request, self.server.server_address[1])

        for i in range(servers):
            if ipv6 and i == servers - 1:
                server = _Server6(("::1", 0), Handler)
            else:
                server = _Server(("127.0.0.1", 0), Handler)
            threading.Thread(target=server.serve_forever, daemon=True).start()
            self.servers.append(server)
        self.ports = [s.server_address[1] for s in self.servers]

    def close(self):
        for server in self.servers:
            server.shutdown()
            server.server_close()

    def requests(self, port: int | None = None) -> list[bytes]:
        with self.lock:
            return [head for p, head in self.log if port is None or p == port]

    def clear(self):
        with self.lock:
            self.log.clear()
            self.peak.clear()

    def serve(self, conn: socket.socket, port: int):
        conn.settimeout(10)
        head = b""
        try:
            while b"\r\n\r\n" not in head and len(head) < MAX_REQUEST:
                data = conn.recv(4096)
                if not data:
                    return
                head += data
        except OSError:
            return
        head = head.split(b"\r\n\r\n", 1)[0] + b"\r\n\r\n"
        with self.lock:
            self.log.append((port, head))
        lines = head.decode("latin-1").split("\r\n")
        path = lines[0].split(" ")[1] if len(lines[0].split(" ")) == 3 else "/"
        headers = {}
        for line in lines[1:]:
            if ":" in line:
                name, value = line.split(":", 1)
                headers[name.strip().lower()] = value.strip()
        try:
            self.respond(conn, port, path, headers)
        except OSError:
            pass

    def respond(self, conn: socket.socket, port: int, path: str, headers: dict):
        parts = path.split("/")[1:]
        kind = parts[0]
        arg = int(parts[1]) if len(parts) > 1 and parts[1].isdigit() else 0
        send = conn.sendall
        rng = headers.get("range", "")
        start = int(rng[6:-1]) if rng.startswith("bytes=") and rng.endswith("-") else None
        k = start or 0
        partial = b"HTTP/1.1 206 Partial Content\r\nContent-Range: bytes %d-%d/%s\r\n"
        if kind == "plain":
            send(b"HTTP/1.1 200 OK\r\nContent-Length: %d\r\nContent-Type: application/octet-stream\r\n\r\n" % arg + body(arg))
        elif kind == "chunked":
            send(b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n" + chunked(body(arg)))
        elif kind == "chunked-cut":
            data = chunked(body(arg))
            send(b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n" + data[:len(data) // 2])
        elif kind == "close":
            send(b"HTTP/1.0 200 OK\r\n\r\n" + body(arg))
        elif kind == "short-length":
            send(b"HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n" % arg + body(arg // 2))
        elif kind == "long-length":
            send(b"HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n" % arg + body(arg + 100))
        elif kind == "badchunk":
            send(b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhello\r\nzz\r\n")
        elif kind == "bigheaders":
            fields = b"".join(b"X-Filler-%03d: %s\r\n" % (i, b"f" * 64) for i in range(300))
            send(b"HTTP/1.1 200 OK\r\n" + fields + b"Content-Length: 1\r\n\r\nx")
        elif kind == "smuggle":
            send(b"HTTP/1.1 200 OK\r\nContent-Length: 5\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhello\r\n0\r\n\r\n")
        elif kind == "stall":
            send(b"HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n" % arg + body(arg // 2))
            time.sleep(5)
        elif kind == "silent":
            time.sleep(5)
        elif kind == "drip":
            send(b"HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n" % arg)
            for b in body(arg):
                send(bytes([b]))
                time.sleep(0.2)
        elif kind == "held":
            # /held/N/MS: fill(N) but its last byte only MS milliseconds after the
            # request (a large file that completes at a known time).
            started = time.monotonic()
            data = fill(arg)
            send(b"HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n" % arg + data[:-1])
            time.sleep(max(0.0, started + int(parts[2]) / 1000 - time.monotonic()))
            send(data[-1:])
        elif kind == "trickle":
            # Like drip, one byte every 0.05 s: far inside a short idle limit.
            send(b"HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n" % arg)
            for b in body(arg):
                send(bytes([b]))
                time.sleep(0.05)
        elif kind == "redirect":
            if arg == 0:
                total = int(parts[2])
                send(b"HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n" % total + body(total))
                return
            nxt = arg - 1
            # Absolute, path-absolute and relative Location forms in turn.
            if arg % 3 == 0:
                location = f"../{nxt}/{parts[2]}"
            elif arg % 3 == 1:
                location = f"/redirect/{nxt}/{parts[2]}"
            else:
                location = f"http://127.0.0.1:{port}/redirect/{nxt}/{parts[2]}"
            code = [301, 302, 303, 307, 308][arg % 5]
            send(b"HTTP/1.1 %d Moved\r\nLocation: %s\r\nContent-Length: 3\r\n\r\nabc" % (code, location.encode()))
        elif kind == "loop":
            other = "b" if parts[1] == "a" else "a"
            send(b"HTTP/1.1 301 Moved\r\nLocation: /loop/%s\r\nContent-Length: 0\r\n\r\n" % other.encode())
        elif kind == "tohttps":
            send(b"HTTP/1.1 302 Found\r\nLocation: https://127.0.0.1:%d/plain/10\r\nContent-Length: 0\r\n\r\n" % port)
        elif kind == "nolocation":
            send(b"HTTP/1.1 302 Found\r\nContent-Length: 0\r\n\r\n")
        elif kind == "status":
            send(b"HTTP/1.1 %d Error\r\nContent-Length: 5\r\n\r\nerror" % arg)
        elif kind == "range":
            if start is None:
                send(b"HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n" % arg + body(arg))
            elif start >= arg:
                send(b"HTTP/1.1 416 Range Not Satisfiable\r\nContent-Range: bytes */%d\r\nContent-Length: 0\r\n\r\n" % arg)
            else:
                send(b"HTTP/1.1 206 Partial Content\r\nContent-Range: bytes %d-%d/%d\r\nContent-Length: %d\r\n\r\n"
                     % (start, arg - 1, arg, arg - start) + body(arg)[start:])
        elif kind == "ignore-range":
            send(b"HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n" % arg + body(arg))
        elif kind == "bad-range":
            if start is None:
                send(b"HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n" % arg + body(arg))
            else:
                send(b"HTTP/1.1 206 Partial Content\r\nContent-Range: bytes %d-%d/%d\r\nContent-Length: %d\r\n\r\n"
                     % (start + 1, arg - 1, arg, arg - start - 1) + body(arg)[start + 1:])
        elif kind == "wrong":
            send(b"HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n" % arg + wrong(arg))
        elif kind == "wrong-range":
            # Wrong bytes both ways: 206 with the rest of a wrong file, or all of it.
            if start is None or start >= arg:
                send(b"HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n" % arg + wrong(arg))
            else:
                send(b"HTTP/1.1 206 Partial Content\r\nContent-Range: bytes %d-%d/%d\r\nContent-Length: %d\r\n\r\n"
                     % (start, arg - 1, arg, arg - start) + wrong(arg)[start:])
        elif kind == "wrongcut":
            send(b"HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n" % arg + wrong(arg // 3))
        elif kind == "overlen-wrong":
            send(b"HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n" % (arg + 1) + wrong(arg))
        elif kind == "flood":
            # Endless 1-byte chunks behind 1,000-byte extensions: always readable.
            send(b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n")
            piece = b"1;x=" + b"y" * 1000 + b"\r\nz\r\n"
            stop = time.monotonic() + 30
            while time.monotonic() < stop:
                send(piece * 32)
        elif kind == "gzipped":
            send(b"HTTP/1.1 200 OK\r\nContent-Encoding: gzip\r\nContent-Length: %d\r\n\r\n" % arg + body(arg))
        elif kind == "partial-always":
            send(partial % (0, arg - 1, b"%d" % arg) + b"Content-Length: %d\r\n\r\n" % arg + body(arg))
        elif kind == "range-cl-long":
            send(partial % (k, arg - 1, b"%d" % arg) + b"Content-Length: %d\r\n\r\n" % (arg - k + 1) + body(arg + 1)[k:])
        elif kind == "range-close-long":
            send(partial % (k, arg - 1, b"%d" % arg) + b"\r\n" + body(arg + 5)[k:])
        elif kind == "range-close-short":
            send(partial % (k, arg - 1, b"%d" % arg) + b"\r\n" + body(arg - 5)[k:])
        elif kind == "range-chunked-short":
            send(partial % (k, arg - 1, b"%d" % arg) + b"Transfer-Encoding: chunked\r\n\r\n" + chunked(body(arg - 5)[k:]))
        elif kind == "range-star":
            send(partial % (k, arg - 1, b"*") + b"Content-Length: %d\r\n\r\n" % (arg - k) + body(arg)[k:])
        elif kind == "range-total":
            send(partial % (k, arg - 1, b"%d" % (arg + 10)) + b"Content-Length: %d\r\n\r\n" % (arg - k) + body(arg)[k:])
        elif kind == "range-max":
            # PR #111 review (P1): an inclusive last byte of 2^64-1 and an unknown total,
            # close-delimited ("range-max") or with a Content-Length ("range-max-cl").
            send(partial % (k, 2**64 - 1, b"*") + b"\r\n" + body(100))
        elif kind == "range-max-cl":
            send(partial % (k, 2**64 - 1, b"*") + b"Content-Length: %d\r\n\r\n" % (2**64 - k) + body(100))
        elif kind == "range-beyond":
            send(partial % (k, k + 5, b"%d" % k) + b"Content-Length: 6\r\n\r\n" + body(6))
        elif kind == "cl-max":
            send(b"HTTP/1.1 200 OK\r\nContent-Length: 18446744073709551615\r\n\r\n" + body(100))
        elif kind == "chunk-max":
            send(b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nffffffffffffffff\r\n" + body(2000))
        elif kind == "chunk-over":
            send(b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n10000000000000000\r\n" + body(10))
        elif kind == "redirect-range":
            send(b"HTTP/1.1 302 Found\r\nLocation: /range/%d\r\nContent-Length: 0\r\n\r\n" % arg)
        elif kind == "redirect-port":
            other = int(parts[2])
            send(b"HTTP/1.1 307 Moved\r\nLocation: http://127.0.0.1:%d/plain/%d\r\nContent-Length: 0\r\n\r\n" % (other, arg))
        elif kind == "redirect-host":
            # /redirect-host/NAME/N: to /plain/N on host NAME at this port.
            send(b"HTTP/1.1 302 Found\r\nLocation: http://%s:%d/plain/%s\r\nContent-Length: 0\r\n\r\n"
                 % (parts[1].encode(), port, parts[2].encode()))
        elif kind == "cut":
            send(b"HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n" % arg + body(arg // 3))
        elif kind == "slow":
            # Counted from the request until just before the answer, so a request
            # that follows a finished download can never overlap it in the count.
            with self.lock:
                self.active[kind] = self.active.get(kind, 0) + 1
                self.peak[kind] = max(self.peak.get(kind, 0), self.active[kind])
            time.sleep(0.4)
            with self.lock:
                self.active[kind] -= 1
            send(b"HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n" % arg + body(arg))
        else:
            send(b"HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n")


class RepoServer:
    """A repository served from a directory over HTTP/1.1 on 127.0.0.1 (Stage 8 #10
    part 2, D-118), which misbehaves on request. Test tooling only, standard library
    only, bound to loopback on a free port.

    `GET /PATH` answers the file ROOT/PATH (no symbolic links outside ROOT, no
    directories; 404 otherwise), honouring `Range: bytes=N-` with 206. A rule set
    with `rule(prefix, kind, arg)` changes the answer for every request whose path
    starts with `prefix` (the first matching rule wins; `times` limits how often it
    applies). Kinds:

    status N, redirect URL (Location as given), loop (to itself), https (Location
    https://...), drip SECONDS (one byte at a time), silent (accept, never answer),
    truncate K (full Content-Length, K bytes, close), reset K (K bytes, then a TCP
    reset), long-length K (Content-Length K more than sent, close), short-length
    (Content-Length too small: the client reads that many), ignore-range (200 with
    the whole file), bad-range (206 starting one byte late), endless (no length, an
    endless stream), close (HTTP/1.0 without a length), chunked, gzip
    (Content-Encoding: gzip), delay SECONDS (then the normal answer), tamper
    (one byte flipped, same length), serve PATH (another file's bytes), junkprefix K
    (the file's full Content-Length, K junk bytes, close), junk N (200 with N junk
    bytes, whatever the path), dripcut (SECONDS, CUT[, PATH]) (the full Content-Length of
    the file (or of PATH's file),
    then one byte every SECONDS, closed after CUT seconds: each attempt stays
    inside the idle and total limits), dripall SECONDS (the whole file in 20
    pieces over SECONDS).

    Every request (path and headers) is logged; `peak` is the largest number of
    `delay` requests waiting at the same time (from the request until just before
    the answer), `connections` how many requests arrived.

    With `tls` (Stage 8 #13 part 6, D-120) every connection is first a TLS server
    handshake with that `ssl.SSLContext` (Python's standard `ssl` module, OpenSSL
    underneath); `tls` may be replaced while the server runs (a new certificate for
    the next connection). Every rule above then happens inside TLS; after a normal
    answer the server sends close_notify. `handshakes` counts completed handshakes
    and `refused` the failed ones. More kinds for TLS: http-redirect PATH (302 to
    `http://` on the same host and port), cut-handshake (close the TCP connection
    after reading the ClientHello, without TLS), cut-after-handshake (complete
    the handshake, then close without an answer and without close_notify).
    `plaintext` counts connections whose first byte is not a TLS handshake record
    (a client speaking plain HTTP to the TLS port); they are closed unanswered.
    `accepted` counts every TCP connection, with or without TLS.
    """

    def __init__(self, root, tls=None):
        self.root = os.path.realpath(root)
        self.tls = tls
        self.handshakes = 0
        self.refused = 0
        self.plaintext = 0
        self.accepted = 0
        self.cut_handshake = False
        self.lock = threading.Lock()
        self.rules = []
        self.log = []
        self.active = 0
        self.peak = 0
        self.connections = 0
        fixture = self

        class Handler(socketserver.BaseRequestHandler):
            def handle(self):
                fixture.serve(self.request)

        self.server = _Server(("127.0.0.1", 0), Handler)
        self.port = self.server.server_address[1]
        self.thread = threading.Thread(target=self.server.serve_forever, daemon=True)
        self.thread.start()
        self.running = True

    @property
    def url(self):
        return f"{'https' if self.tls else 'http'}://127.0.0.1:{self.port}"

    def stop(self):
        """Stop listening: connections are refused from now on (the port stays
        unused while this object lives, so nothing else answers there)."""
        if self.running:
            self.server.shutdown()
            self.server.server_close()
            self.running = False

    def rule(self, prefix, kind, arg=None, times=None):
        with self.lock:
            self.rules.append([prefix, kind, arg, times])

    def clear(self):
        with self.lock:
            self.rules.clear()
            self.log.clear()
            self.peak = 0
            self.connections = 0

    def requests(self):
        with self.lock:
            return list(self.log)

    def paths(self):
        return [r[0] for r in self.requests()]

    def _rule(self, path):
        with self.lock:
            for r in self.rules:
                if path.startswith(r[0]) and (r[3] is None or r[3] > 0):
                    if r[3] is not None:
                        r[3] -= 1
                    return r[1], r[2]
        return None, None

    def _file(self, path):
        target = os.path.realpath(os.path.join(self.root, path.lstrip("/")))
        if not target.startswith(self.root + os.sep) or not os.path.isfile(target):
            return None
        with open(target, "rb") as f:
            return f.read()

    def serve(self, conn):
        conn.settimeout(30)
        with self.lock:
            self.accepted += 1
        if self.tls is not None:
            try:
                first = conn.recv(1, socket.MSG_PEEK)
            except OSError:
                return
            if first == b"":
                return
            if first != b"\x16":
                with self.lock:
                    self.plaintext += 1
                return
            if self.cut_handshake:
                try:
                    conn.recv(4096)
                except OSError:
                    pass
                return
            try:
                conn = self.tls.wrap_socket(conn, server_side=True)
            except (ssl.SSLError, OSError):
                with self.lock:
                    self.refused += 1
                return
            with self.lock:
                self.handshakes += 1
        head = b""
        try:
            while b"\r\n\r\n" not in head and len(head) < MAX_REQUEST:
                data = conn.recv(4096)
                if not data:
                    return
                head += data
        except OSError:
            return
        lines = head.split(b"\r\n\r\n", 1)[0].decode("latin-1").split("\r\n")
        parts = lines[0].split(" ")
        path = parts[1] if len(parts) == 3 else "/"
        headers = {}
        for line in lines[1:]:
            if ":" in line:
                name, value = line.split(":", 1)
                headers[name.strip().lower()] = value.strip()
        with self.lock:
            self.log.append((path, headers))
            self.connections += 1
        try:
            kind = self.answer(conn, path, headers)
        except OSError:
            return
        if self.tls is not None and kind not in ("truncate", "reset", "long-length", "close", "cut-after-handshake"):
            # A well-behaved TLS server ends with close_notify (the client sends its
            # own when it is done; at most 2 s are waited for it).
            try:
                conn.settimeout(2)
                conn.unwrap()
            except (ssl.SSLError, OSError, ValueError):
                pass

    def answer(self, conn, path, headers):
        """Answers one request; returns the rule kind that applied (None: none)."""
        kind, arg = self._rule(path)
        self._answer(conn, path, headers, kind, arg)
        return kind

    def _answer(self, conn, path, headers, kind, arg):
        send = conn.sendall
        if kind == "delay":
            # Counted from the request until just before the answer, so a request
            # that follows a finished download can never overlap it in the count.
            with self.lock:
                self.active += 1
                self.peak = max(self.peak, self.active)
            time.sleep(arg)
            with self.lock:
                self.active -= 1
            kind = None
        if kind == "status":
            send(b"HTTP/1.1 %d Error\r\nContent-Length: 5\r\n\r\nerror" % arg)
            return
        if kind == "redirect":
            send(b"HTTP/1.1 302 Found\r\nLocation: %s\r\nContent-Length: 0\r\n\r\n" % arg.encode())
            return
        if kind == "loop":
            send(b"HTTP/1.1 301 Moved\r\nLocation: %s\r\nContent-Length: 0\r\n\r\n" % path.encode())
            return
        if kind == "https":
            send(b"HTTP/1.1 302 Found\r\nLocation: https://127.0.0.1:%d%s\r\nContent-Length: 0\r\n\r\n"
                 % (self.port, path.encode()))
            return
        if kind == "http-redirect":
            send(b"HTTP/1.1 302 Found\r\nLocation: http://127.0.0.1:%d%s\r\nContent-Length: 0\r\n\r\n"
                 % (self.port, (arg or path).encode()))
            return
        if kind == "cut-after-handshake":
            return
        if kind == "silent":
            time.sleep(arg or 20)
            return
        if kind == "junk":
            send(b"HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n" % arg + b"J" * arg)
            return
        if kind == "endless":
            send(b"HTTP/1.0 200 OK\r\n\r\n")
            stop = time.monotonic() + 30
            while time.monotonic() < stop:
                send(b"\0" * 65536)
            return
        source = arg if kind == "serve" else arg[2] if kind == "dripcut" and len(arg) > 2 else path
        data = self._file(source)
        if data is None:
            send(b"HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n")
            return
        if kind == "junkprefix":
            send(b"HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n" % len(data) + b"J" * arg)
            return
        if kind == "dripcut":
            pause, cut = arg[0], arg[1]
            send(b"HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n" % len(data))
            stop = time.monotonic() + cut
            for b in data:
                if time.monotonic() + pause > stop:
                    break
                time.sleep(pause)
                send(bytes([b]))
            return
        if kind == "dripall":
            # The whole file in 20 pieces spread over `arg` seconds: delivered, slowly,
            # inside the idle limit.
            send(b"HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n" % len(data))
            step = max(1, -(-len(data) // 20))
            for at in range(0, len(data), step):
                time.sleep(arg / 20)
                send(data[at:at + step])
            return
        if kind == "tamper":
            data = data[:len(data) // 2] + bytes([data[len(data) // 2] ^ 1]) + data[len(data) // 2 + 1:]
        rng = headers.get("range", "")
        start = int(rng[6:-1]) if rng.startswith("bytes=") and rng.endswith("-") and rng[6:-1].isdigit() else None
        n = len(data)
        if start is not None and kind != "ignore-range":
            if start >= n:
                send(b"HTTP/1.1 416 Range Not Satisfiable\r\nContent-Range: bytes */%d\r\nContent-Length: 0\r\n\r\n" % n)
                return
            first = start + 1 if kind == "bad-range" else start
            send(b"HTTP/1.1 206 Partial Content\r\nContent-Range: bytes %d-%d/%d\r\nContent-Length: %d\r\n\r\n"
                 % (first, n - 1, n, n - first) + data[first:])
            return
        if kind == "truncate":
            send(b"HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n" % n + data[:arg])
            return
        if kind == "reset":
            send(b"HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n" % n + data[:arg])
            conn.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("ii", 1, 0))
            conn.close()
            return
        if kind == "long-length":
            send(b"HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n" % (n + arg) + data)
            return
        if kind == "short-length":
            send(b"HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n" % (n - 1) + data)
            return
        if kind == "drip":
            send(b"HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n" % n)
            for b in data:
                send(bytes([b]))
                time.sleep(arg)
            return
        if kind == "close":
            send(b"HTTP/1.0 200 OK\r\n\r\n" + data)
            return
        if kind == "chunked":
            send(b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n" + chunked(data))
            return
        if kind == "gzip":
            send(b"HTTP/1.1 200 OK\r\nContent-Encoding: gzip\r\nContent-Length: %d\r\n\r\n" % n + data)
            return
        send(b"HTTP/1.1 200 OK\r\nContent-Length: %d\r\nContent-Type: application/octet-stream\r\n\r\n" % n + data)
