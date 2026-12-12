#!/usr/bin/env python3
"""Stage 8 #13 part 5 (D-119): HTTPS in SPAM's download library on real sockets.

build/bin/spam-http-test calls spam::download::run with the jobs, limits and the CA
file (--ca) given on its command line. This runner makes test certificates with the
`openssl` command and serves HTTPS on 127.0.0.1 in three ways:

- `openssl s_server -HTTP` (an independent TLS 1.3 implementation; it serves files
  holding complete HTTP responses): a plain download, a 20 MiB body checked by size
  and SHA-256, a server without ALPN, a TLS 1.2-only server, and every certificate
  failure (wrong name, unknown CA, expired, SHA-1, a 1,024-bit RSA key);
- the HTTP fixture of the plain suite (tests/spam/httpfixture.py) behind Python's
  standard `ssl` module (OpenSSL underneath), for what s_server's HTTP mode cannot
  do: ranges and resume, redirects between http:// and https:// and between names,
  parallel transfers, stalls, and responses that end with or without close_notify;
- a raw TLS server on Python's `ssl.MemoryBIO`, which controls every TCP write: data
  and close_notify in one segment followed by the end of the connection, a damaged
  record after a complete response, a stall right after the ClientHello and a
  handshake kept alive with change_cipher_spec records.

Every case checks the result, the sink, the user's message where it matters and that
no descriptor is left open; stalls also check that the client did not spin (its CPU
time stays far below the time it waited). Nothing leaves loopback; nothing needs root;
files go to BUILD/test/spam-https. OpenSSL is a declared dependency (DEPENDENCIES.md):
without the `openssl` command the suite fails, it never skips.
"""

import datetime
import hashlib
import os
import resource
import shutil
import socket
import ssl
import struct
import subprocess
import sys
import threading
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tests" / "spam"))
import httpfixture  # noqa: E402  (tests/spam/httpfixture.py)
from httpfixture import body  # noqa: E402

BUILD = Path(os.environ.get("BUILD", ROOT / "build")).resolve()
BIN = BUILD / "bin" / "spam-http-test"
SCRATCH = BUILD / "test" / "spam-https"
CERTS = SCRATCH / "certs"
NAME = "spam-https"
NAMES = ("mirror.test", "second.test", "wrong.test")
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


# ---------------------------------------------------------------- certificates

def stamp(dt):
    return dt.strftime("%Y%m%d%H%M%SZ")


class Certs:
    """A P-256 CA (the anchor file), an unrelated CA, and server certificates."""

    def __init__(self, d):
        self.d = d
        now = datetime.datetime.now(datetime.timezone.utc).replace(microsecond=0)
        self.valid = (now - datetime.timedelta(days=1), now + datetime.timedelta(days=30))
        expired = (now - datetime.timedelta(days=30), now - datetime.timedelta(days=1))
        ec = ["-algorithm", "EC", "-pkeyopt", "ec_paramgen_curve:P-256"]
        self.ca("ca", ec)
        self.ca("other-ca", ec)
        self.leaf("mirror", ec, "ca", "DNS:mirror.test")
        self.leaf("second", ec, "ca", "DNS:second.test")
        self.leaf("wrongname", ec, "ca", "DNS:wrong.test")
        self.leaf("ip", ec, "ca", "IP:127.0.0.1")
        self.leaf("expired", ec, "ca", "DNS:mirror.test", times=expired)
        # OpenSSL serves a chain only if the client accepts the leaf's own signature
        # (signature_algorithms_cert), so SHA-1 signs the intermediate CA here.
        self.ca("sha1-int", ec, issuer="ca", digest="-sha1")
        self.leaf("sha1", ec, "sha1-int", "DNS:mirror.test", extra=["ca"])
        self.leaf("rsa1024", ["-algorithm", "RSA", "-pkeyopt", "rsa_keygen_bits:1024"], "ca", "DNS:mirror.test")
        self.leaf("untrusted", ec, "other-ca", "DNS:mirror.test")
        self.bad_signature("mirror", "badsig")
        shutil.copy(self.path("ca.pem"), self.path("anchors.pem"))

    def bad_signature(self, source, name):
        """A copy of `source`'s leaf whose signature's last byte is changed."""
        import base64
        pem = (self.d / (source + ".pem")).read_text()
        b64 = "".join(l for l in pem.splitlines() if l and not l.startswith("-----"))
        der = bytearray(base64.b64decode(b64))
        der[-1] ^= 1
        text = base64.b64encode(bytes(der)).decode()
        lines = [text[i:i + 64] for i in range(0, len(text), 64)]
        (self.d / (name + ".pem")).write_text("-----BEGIN CERTIFICATE-----\n" + "\n".join(lines)
                                              + "\n-----END CERTIFICATE-----\n")
        shutil.copy(self.path(source + ".key"), self.path(name + ".key"))
        ca = (self.d / "ca.pem").read_text()
        (self.d / (name + "-chain.pem")).write_text((self.d / (name + ".pem")).read_text() + ca)
        (self.d / (name + "-issuers.pem")).write_text(ca)

    def path(self, name):
        return str(self.d / name)

    def run(self, *args):
        subprocess.run(("openssl",) + args, cwd=self.d, check=True, capture_output=True)

    def ca(self, name, keyopts, issuer=None, digest="-sha256"):
        self.run("genpkey", *keyopts, "-out", name + ".key")
        (self.d / (name + ".ext")).write_text("basicConstraints=critical,CA:TRUE\nkeyUsage=critical,keyCertSign,cRLSign\n"
                                             "subjectKeyIdentifier=hash\n")
        self.run("req", "-new", "-key", name + ".key", "-subj", "/CN=spam https test " + name, "-out", name + ".csr")
        signer = ["-key", name + ".key"] if issuer is None else ["-CA", issuer + ".pem", "-CAkey", issuer + ".key"]
        self.run("x509", "-req", digest, "-in", name + ".csr", *signer, "-not_before",
                 stamp(self.valid[0]), "-not_after", stamp(self.valid[1]), "-extfile", name + ".ext", "-out", name + ".pem")

    def leaf(self, name, keyopts, ca, san, times=None, digest="-sha256", extra=()):
        times = times or self.valid
        self.run("genpkey", *keyopts, "-out", name + ".key")
        (self.d / (name + ".ext")).write_text("basicConstraints=critical,CA:FALSE\nkeyUsage=critical,digitalSignature\n"
                                             f"extendedKeyUsage=serverAuth\nsubjectAltName={san}\n"
                                             "authorityKeyIdentifier=keyid\n")
        self.run("req", "-new", "-key", name + ".key", "-subj", "/CN=" + name, "-out", name + ".csr")
        self.run("x509", "-req", digest, "-in", name + ".csr", "-CA", ca + ".pem", "-CAkey", ca + ".key",
                 "-not_before", stamp(times[0]), "-not_after", stamp(times[1]), "-extfile", name + ".ext",
                 "-out", name + ".pem")
        # name-chain.pem: leaf and issuers (Python's ssl); name-issuers.pem: the issuers
        # alone (s_server -cert_chain: its -cert sends only the first certificate).
        issuers = [ca + ".pem", *(e + ".pem" for e in extra)]
        with open(self.path(name + "-chain.pem"), "w") as out:
            for part in [name + ".pem"] + issuers:
                out.write((self.d / part).read_text())
        with open(self.path(name + "-issuers.pem"), "w") as out:
            for part in issuers:
                out.write((self.d / part).read_text())

    def context(self, name, tls12=False, alpn=True):
        ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        if tls12:
            ctx.maximum_version = ssl.TLSVersion.TLSv1_2
        else:
            ctx.minimum_version = ssl.TLSVersion.TLSv1_3
        ctx.load_cert_chain(self.path(name + "-chain.pem"), self.path(name + ".key"))
        if alpn:
            ctx.set_alpn_protocols(["http/1.1"])
        return ctx


# ---------------------------------------------------------------- servers

class TlsFixture(httpfixture.Fixture):
    """The plain suite's fixture behind TLS (ctx) or without it (ctx None), with a few
    more paths. A path that starts with /nonotify/ ends without close_notify; every
    other response is followed by close_notify (ssl unwrap)."""

    def __init__(self, ctx, servers=1):
        self.ctx = ctx
        self.local = threading.local()
        self.handshakes = 0
        self.connections = 0
        self.handshake_errors = []
        super().__init__(servers=servers)

    def serve(self, conn, port):
        self.local.ending = "notify"
        with self.lock:
            self.connections += 1
        if self.ctx is None:
            return super().serve(conn, port)
        conn.settimeout(10)
        try:
            tls = self.ctx.wrap_socket(conn, server_side=True)
        except (ssl.SSLError, OSError) as error:
            with self.lock:
                self.handshake_errors.append(str(error))
            return
        with self.lock:
            self.handshakes += 1
        super().serve(tls, port)
        if self.local.ending == "notify":
            try:
                tls.settimeout(3)
                tls.unwrap()
            except (ssl.SSLError, OSError):
                pass

    def respond(self, conn, port, path, headers):
        if path.startswith("/nonotify/"):
            self.local.ending = "close"
            path = path[len("/nonotify"):]
        parts = path.split("/")[1:]
        send = conn.sendall
        if parts[0] == "goto":
            # /goto/SCHEME/HOST/PORT/rest: a redirect to SCHEME://HOST:PORT/rest.
            location = f"{parts[1]}://{parts[2]}:{parts[3]}/" + "/".join(parts[4:])
            send(b"HTTP/1.1 302 Found\r\nLocation: %s\r\nContent-Length: 0\r\n\r\n" % location.encode())
        elif parts[0] == "short1":
            n = int(parts[1])
            send(b"HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n" % n + body(n - 1))
        elif parts[0] == "hold":
            n = int(parts[1])
            send(b"HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n" % n + body(n))
            self.local.ending = "close"
            time.sleep(5)
        else:
            super().respond(conn, port, path, headers)


class RawTls:
    """A TLS 1.3 server on ssl.MemoryBIO that controls every TCP write. `mode`:
    'segment'  response, close_notify and the end of the connection in one write;
    'segment-close' a close-delimited response the same way;
    'segment-open' response and close_notify in one write; the connection then stays
               open and nothing is read;
    'open-quiet' a complete response (Content-Length) without close_notify; the
               connection then stays open and nothing is read;
    'garbage'  a complete response, then a damaged record, then the end;
    'silent'   nothing at all after the ClientHello;
    'ccs-flood' change_cipher_spec records as fast as the socket takes them instead
               of a ServerHello: the client's socket is always readable;
    'cert-rst' the server's whole first flight (with its certificate), then a reset
               (SO_LINGER 0) before the client can send its alert;
    'ccs'      a change_cipher_spec record every 100 ms instead of a ServerHello."""

    def __init__(self, ctx, mode, n=1000):
        self.ctx, self.mode, self.n = ctx, mode, n
        self.listener = socket.socket()
        self.listener.bind(("127.0.0.1", 0))
        self.listener.listen(8)
        self.port = self.listener.getsockname()[1]
        self.stop = False
        self.requests = 0
        self.connections = 0
        self.thread = threading.Thread(target=self.loop, daemon=True)
        self.thread.start()

    def close(self):
        # Wake the accept thread and wait for it before the descriptor is closed:
        # otherwise a thread still in accept() can take a connection meant for a
        # listener opened later under the same descriptor number, and answer it in
        # its own mode.
        self.stop = True
        try:
            self.listener.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass
        self.thread.join(5)
        self.listener.close()

    def loop(self):
        while not self.stop:
            try:
                conn, _ = self.listener.accept()
            except OSError:
                return
            self.connections += 1
            threading.Thread(target=self.handle, args=(conn,), daemon=True).start()

    def handle(self, conn):
        conn.settimeout(10)
        try:
            self.session(conn)
        except (OSError, ssl.SSLError):
            pass
        finally:
            conn.close()

    def session(self, conn):
        if self.mode == "ccs-flood":
            conn.recv(65536)
            deadline = time.monotonic() + 8
            records = b"\x14\x03\x03\x00\x01\x01" * 2000
            while time.monotonic() < deadline and not self.stop:
                conn.sendall(records)
            return
        if self.mode == "cert-rst":
            incoming, outgoing = ssl.MemoryBIO(), ssl.MemoryBIO()
            tls = self.ctx.wrap_bio(incoming, outgoing, server_side=True)
            incoming.write(conn.recv(65536))
            try:
                tls.do_handshake()
            except ssl.SSLWantReadError:
                pass
            conn.sendall(outgoing.read())
            conn.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("ii", 1, 0))
            conn.close()
            return
        if self.mode in ("silent", "ccs"):
            conn.recv(65536)
            deadline = time.monotonic() + 8
            while time.monotonic() < deadline and not self.stop:
                if self.mode == "ccs":
                    conn.sendall(b"\x14\x03\x03\x00\x01\x01")
                time.sleep(0.1)
            return
        incoming, outgoing = ssl.MemoryBIO(), ssl.MemoryBIO()
        tls = self.ctx.wrap_bio(incoming, outgoing, server_side=True)
        while True:
            try:
                tls.do_handshake()
                break
            except ssl.SSLWantReadError:
                if outgoing.pending:
                    conn.sendall(outgoing.read())
                data = conn.recv(65536)
                if not data:
                    return
                incoming.write(data)
        if outgoing.pending:
            conn.sendall(outgoing.read())
        request = b""
        while b"\r\n\r\n" not in request:
            try:
                request += tls.read(65536)
            except ssl.SSLWantReadError:
                data = conn.recv(65536)
                if not data:
                    return
                incoming.write(data)
        self.requests += 1
        if self.mode == "segment-close":
            tls.write(b"HTTP/1.0 200 OK\r\n\r\n" + body(self.n))
        else:
            tls.write(b"HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n" % self.n + body(self.n))
        data = outgoing.read()
        if self.mode == "garbage":
            # A record header and 40 bytes that no key authenticates.
            data += b"\x17\x03\x03\x00\x28" + bytes(range(40))
        elif self.mode == "open-quiet":
            conn.sendall(data)
            time.sleep(5)
            return
        else:
            try:
                tls.unwrap()
            except ssl.SSLWantReadError:
                pass
            data += outgoing.read()
        if self.mode == "segment-open":
            conn.sendall(data)
            time.sleep(5)
            return
        # One write, then the end of the connection (a FIN after the data).
        conn.sendall(data)
        conn.shutdown(socket.SHUT_WR)
        time.sleep(0.5)


class SServer:
    """`openssl s_server -HTTP` serving the files of `docroot`."""

    def __init__(self, certs, cert, args, docroot):
        self.proc = subprocess.Popen(
            ["openssl", "s_server", "-accept", "127.0.0.1:0", "-HTTP", "-cert", certs.path(cert + ".pem"),
             "-cert_chain", certs.path(cert + "-issuers.pem"), "-key", certs.path(cert + ".key")] + args,
            cwd=docroot, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        self.port = None
        deadline = time.monotonic() + 30
        while self.port is None and time.monotonic() < deadline:
            line = self.proc.stdout.readline().decode(errors="replace")
            if not line:
                break
            if line.startswith("ACCEPT "):
                self.port = int(line.strip().rsplit(":", 1)[1])
        if self.port is None:
            self.close()
            raise RuntimeError("s_server did not start: " + " ".join(args))
        threading.Thread(target=self.drain, daemon=True).start()

    def drain(self):
        for _ in self.proc.stdout:
            pass

    def close(self):
        self.proc.kill()
        self.proc.wait()


# ---------------------------------------------------------------- the client

class Run:
    def __init__(self, stdout, elapsed, cpu, status, stderr):
        self.elapsed, self.cpu, self.status, self.stderr = elapsed, cpu, status, stderr
        self.events, self.results, self.messages = [], {}, []
        self.fds = None
        self.error = None
        for line in stdout.splitlines():
            words = line.split(" ")
            if words[0] == "event" and words[1] == "message":
                self.messages.append(" ".join(words[4:]))
            elif words[0] == "event":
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


def known(data):
    return f"sha256:{hashlib.sha256(data).hexdigest()}:{len(data)}"


def run(jobs, what, ca=True, concurrency=1, connect=3000, idle=1500, total=20000, hosts=True, job_limit=None):
    """jobs: (file name, SPEC, resume, [urls]); an int SPEC is `max:N`. `job_limit`:
    every job's overall limit in ms (`download::Job::limit_ms`, D-118)."""
    args = [str(BIN), "--concurrency", str(concurrency), "--connect", str(connect), "--idle", str(idle),
            "--total", str(total)]
    if job_limit is not None:
        args += ["--job-limit", str(job_limit)]
    if hosts:
        args += ["--hosts", str(SCRATCH / "hosts")]
    if ca:
        args += ["--ca", str(CERTS / "anchors.pem")]
    for name, spec, resume, urls in jobs:
        spec = f"max:{spec}" if isinstance(spec, int) else spec
        args += ["--job", str(SCRATCH / name), spec, "1" if resume else "0", str(len(urls)), *urls]
    before = resource.getrusage(resource.RUSAGE_CHILDREN)
    start = time.monotonic()
    try:
        result = subprocess.run(args, capture_output=True, timeout=120, cwd=SCRATCH)
    except subprocess.TimeoutExpired:
        check(f"{what}: finished within 120 s", False, "spam-http-test hung and was killed")
        return Run("", time.monotonic() - start, 0, -1, "")
    elapsed = time.monotonic() - start
    after = resource.getrusage(resource.RUSAGE_CHILDREN)
    cpu = (after.ru_utime - before.ru_utime) + (after.ru_stime - before.ru_stime)
    r = Run(result.stdout.decode(errors="replace"), elapsed, cpu, result.returncode,
            result.stderr.decode(errors="replace"))
    if result.returncode != 2:
        check(f"{what}: exit status 0", result.returncode == 0, r.stderr)
        check(f"{what}: no descriptor left open", r.fds is not None and r.fds[0] == r.fds[1], str(r.fds))
    return r


def content(name):
    path = SCRATCH / name
    return path.read_bytes() if path.exists() else None


def message_has(r, part):
    return any(part in m for m in r.messages)


def no_spin(what, r, waited):
    """A stalled connection must not keep the CPU busy: the client's CPU time stays
    under a third of the time it waited (a spinning loop would use all of it)."""
    check(f"{what}: no busy loop (CPU {r.cpu:.2f} s over {r.elapsed:.2f} s)", r.cpu < max(0.35 * r.elapsed, 0.3)
          and r.elapsed >= waited * 0.8, (r.cpu, r.elapsed))


# ---------------------------------------------------------------- cases

def s_server_cases(certs):
    docroot = SCRATCH / "docroot"
    docroot.mkdir()
    big = 20 * 1024 * 1024 + 12345
    (docroot / "plain").write_bytes(b"HTTP/1.1 200 OK\r\nContent-Length: 100000\r\n\r\n" + body(100000))
    big_body = body(big)
    (docroot / "big").write_bytes(b"HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n" % big + big_body)
    tls13 = ["-tls1_3", "-alpn", "http/1.1"]
    servers = []
    try:
        good = SServer(certs, "mirror", tls13, docroot)
        servers.append(good)
        url = f"https://mirror.test:{good.port}"
        r = run([("s-plain", 1 << 20, False, [f"{url}/plain"])], "s_server plain")
        check("s_server: plain download", r.ok() and content("s-plain") == body(100000), (r.results, r.messages))
        r = run([("s-big", known(big_body), False, [f"{url}/big"])], "s_server 20 MiB", total=110000, idle=20000)
        check(f"s_server: 20 MiB body, size and SHA-256 checked ({r.elapsed:.1f} s)",
              r.ok() and r.results[0][1] == str(big) and content("s-big") == big_body, (r.results, r.messages))
        del big_body

        # D-117 T-3 as answered on 2026-12-11 (question 138.a): a server that does not
        # confirm ALPN "http/1.1" is refused like any other TLS handshake refusal: that
        # mirror fails, the next one is used.
        noalpn = SServer(certs, "mirror", ["-tls1_3"], docroot)
        servers.append(noalpn)
        r = run([("s-noalpn", 1 << 20, False, [f"https://mirror.test:{noalpn.port}/plain", f"{url}/plain"])],
                "s_server without ALPN")
        check("s_server without ALPN: refused (no_application_protocol), next mirror used",
              r.ok() and r.results[0][2] == "1" and content("s-noalpn") == body(100000)
              and r.events_of("failed") == [["failed", "0", "0", "tls:Fatal(NoApplicationProtocol):handshake"]],
              (r.results, r.events))
        check("s_server without ALPN: message", message_has(r, "did not agree to http/1.1 (ALPN)"), r.messages)

        tls12 = SServer(certs, "mirror", ["-tls1_2", "-alpn", "http/1.1"], docroot)
        servers.append(tls12)
        r = run([("s-tls12", 1 << 20, False, [f"https://mirror.test:{tls12.port}/plain", f"{url}/plain"])],
                "TLS 1.2-only server")
        check("TLS 1.2-only server: refused, next mirror used",
              r.ok() and r.results[0][2] == "1" and r.events_of("failed") == [["failed", "0", "0", "tls:PeerAlert(70):handshake"]],
              (r.results, r.events))
        check("TLS 1.2-only server: message", message_has(r, "does not support TLS 1.3"), r.messages)

        bad = [
            ("wrongname", "HostNameMismatch", "does not match the host name"),
            ("untrusted", "UnknownIssuer", "unknown CA"),
            ("expired", "Expired", "has expired"),
            ("sha1", "Sha1Signature", "SHA-1"),
            ("rsa1024", "RsaKeyTooSmall", "under 2048 bits"),
            ("badsig", "BadSignature", "signature does not verify"),
        ]
        for cert, kind, text in bad:
            extra = ["-cipher", "DEFAULT@SECLEVEL=0"] if cert in ("rsa1024", "sha1") else []
            # The chain file of sha1 holds leaf, the SHA-1-signed intermediate and the root.
            s = SServer(certs, cert, tls13 + extra, docroot)
            servers.append(s)
            # Owners' answer of 2026-12-07 (D-119 question 1): a refused certificate
            # fails that mirror only; the next one is tried, and the failure stays
            # visible as what it is.
            r = run([(f"s-{cert}", 1 << 20, False, [f"https://mirror.test:{s.port}/plain", f"{url}/plain"])],
                    f"certificate {cert}")
            check(f"certificate {cert}: refused as {kind}, the next mirror used",
                  r.ok() and r.results[0][2] == "1"
                  and r.events_of("failed") == [["failed", "0", "0", f"tls-certificate:{kind}"]], (r.results, r.events))
            check(f"certificate {cert}: message mentions {text!r}", message_has(r, text), r.messages)
            check(f"certificate {cert}: the file comes from the second mirror", content(f"s-{cert}") == body(100000))
    finally:
        for s in servers:
            s.close()


def fixture_cases(certs):
    fx = TlsFixture(certs.context("mirror"), servers=2)
    sec = TlsFixture(certs.context("second"))
    imposter = TlsFixture(certs.context("mirror"))  # serves second.test with mirror.test's certificate
    plain = TlsFixture(None)
    plain2 = TlsFixture(None)  # the final hop of the multi-hop downgrades: must see nothing
    target = TlsFixture(certs.context("mirror"))  # must see no connection without trust anchors
    ipfx = TlsFixture(certs.context("ip"))
    expfx = TlsFixture(certs.context("expired"))  # a mirror with an expired certificate
    p1, p2 = fx.ports
    m1, m2 = f"https://mirror.test:{p1}", f"https://mirror.test:{p2}"
    ps, pi, pp, pip = sec.ports[0], imposter.ports[0], plain.ports[0], ipfx.ports[0]
    pp2, pt = plain2.ports[0], target.ports[0]
    try:
        # The request over TLS: exactly the bytes of a plain request, Host without
        # the default port.
        fx.clear()
        r = run([("f-plain", 1 << 20, False, [f"{m1}/plain/70000"])], "https plain")
        check("https: plain download", r.ok() and content("f-plain") == body(70000), (r.results, r.messages))
        expected = (f"GET /plain/70000 HTTP/1.1\r\nHost: mirror.test:{p1}\r\nUser-Agent: spam\r\n"
                    "Accept-Encoding: identity\r\nConnection: close\r\n\r\n").encode()
        check("https: request bytes", fx.requests() == [expected], fx.requests())
        r = run([("f-case", 1 << 20, False, [f"https://MIRROR.Test:{p1}/plain/10"])], "host name in capitals")
        check("https: a host name in capitals is the same name", r.ok() and content("f-case") == body(10), r.results)
        r = run([("f-dot", 1 << 20, False, [f"https://mirror.test.:{p1}/plain/10"])], "trailing dot")
        check("https: a host name with a trailing dot is refused before anything happens",
              r.status == 2 and "invalid host" in r.stderr, (r.status, r.stderr))

        # End of the response (owners' answer 1 of 2026-12-07, D-119).
        n = 30000
        ends = [
            ("length, close_notify", f"{m1}/plain/{n}", "ok", n),
            ("length, TCP close without close_notify", f"{m1}/nonotify/plain/{n}", "ok", n),
            ("chunked, close_notify", f"{m1}/chunked/{n}", "ok", n),
            ("chunked, TCP close without close_notify", f"{m1}/nonotify/chunked/{n}", "ok", n),
            ("length one byte short, TCP close", f"{m1}/nonotify/short1/{n}", "0:tls-truncated", n - 1),
            ("length one byte short, close_notify", f"{m1}/short1/{n}", "0:protocol:Truncated", n - 1),
            ("chunked cut, TCP close", f"{m1}/nonotify/chunked-cut/{n}", "0:tls-truncated", None),
            ("close-delimited, close_notify", f"{m1}/close/{n}", "ok", n),
            ("close-delimited, TCP close without close_notify", f"{m1}/nonotify/close/{n}", "0:tls-truncated", n),
        ]
        for i, (what, url, want, kept) in enumerate(ends):
            name = f"f-end{i}"
            r = run([(name, 1 << 20, False, [url])], what)
            got = "ok" if r.ok() else r.failure()
            check(f"end: {what}: {want}", got == want, (r.results, r.messages))
            data = content(name) or b""
            if kept is None:
                check(f"end: {what}: sink is an authenticated prefix", body(n).startswith(data), len(data))
            else:
                check(f"end: {what}: sink holds {kept} bytes", data == body(kept), len(data))
        r = run([("f-trunc-msg", 1 << 20, False, [f"{m1}/nonotify/close/100"])], "truncation message")
        check("end: truncation message", message_has(r, "possible truncation"), r.messages)
        # A close-delimited body cut without close_notify keeps its authenticated bytes
        # and the next mirror resumes with Range (and its 416 completes the file).
        fx.clear()
        r = run([("f-resume-close", known(body(n)), False, [f"{m1}/nonotify/close/{n}", f"{m2}/range/{n}"])],
                "close-delimited truncation resumed")
        check("end: close-delimited truncation resumed on the next mirror",
              r.ok() and r.results[0][2] == "1" and content("f-resume-close") == body(n)
              and any(f"Range: bytes={n}-".encode() in q for q in fx.requests(p2)), (r.results, fx.requests(p2)))

        # The server keeps the connection open after a complete response: the client
        # sends close_notify and stops waiting after the shorter of 2 s and the idle limit.
        r = run([("f-hold", 1 << 20, False, [f"{m1}/hold/5000"])], "server keeps the connection open", idle=1000)
        check(f"end: server keeps the connection open: done in {r.elapsed:.2f} s",
              r.ok() and content("f-hold") == body(5000) and r.elapsed < 4.0, (r.results, r.elapsed))
        # With a long idle limit the 2 s cap applies (TLS_CLOSE_WAIT_MS); the server
        # would close only after 5 s.
        r = run([("f-hold-cap", 1 << 20, False, [f"{m1}/hold/5000"])], "closing wait capped at 2 s", idle=10000)
        check(f"end: the closing wait is capped at 2 s with idle 10 s: done in {r.elapsed:.2f} s",
              r.ok() and content("f-hold-cap") == body(5000) and 1.5 < r.elapsed < 3.5, (r.results, r.elapsed))

        # Resume after a cut connection (with and without close_notify). The file is
        # pinned (known size and SHA-256): since PR #129's review (D-118) only such a
        # file is continued on another mirror; an unpinned one restarts from zero.
        for prefix, fail in (("/nonotify", "tls-truncated"), ("", "protocol:Truncated")):
            fx.clear()
            name = f"f-cut-{fail.replace(':', '-')}"
            r = run([(name, known(body(n)), False, [f"{m1}{prefix}/cut/{n}", f"{m2}/range/{n}"])], f"resume after a cut {fail}")
            second = fx.requests(p2)
            check(f"resume after a cut ({fail}): Range asks for the rest",
                  r.ok() and content(name) == body(n) and r.events_of("failed")[0][3] == fail
                  and len(second) == 1 and f"Range: bytes={n // 3}-\r\n".encode() in second[0], (r.results, second))

        # Five transfers at once over TLS.
        fx.clear()
        jobs = [(f"f-par{i}", known(body(3000 + i)), False, [f"{m1 if i % 2 else m2}/slow/{3000 + i}"]) for i in range(10)]
        r = run(jobs, "5 parallel https transfers", concurrency=5)
        check("parallel: all ok", all(r.ok(i) and content(f"f-par{i}") == body(3000 + i) for i in range(10)), r.results)
        with fx.lock:
            peak = fx.peak.get("slow")
        check("parallel: the server saw 5 at once", peak == 5, peak)
        check("parallel: at most 5 sockets besides the 10 sinks",
              r.fds is not None and r.fds[2] - r.fds[0] <= 15, r.fds)

        # Redirects.
        to_https = f"/goto/https/mirror.test/{p1}"
        # Several hops: the downgrade refusal holds on every hop, not only the first,
        # and the final http server is never contacted.
        for what, start in (("https -> https -> http", f"{m1}{to_https}"),
                            ("http -> https -> http", f"http://127.0.0.1:{pp}{to_https}")):
            before = plain2.connections
            r = run([(f"f-down2-{what[:4]}", 1 << 20, False, [f"{start}/goto/http/127.0.0.1/{pp2}/plain/10"])],
                    f"redirect {what}")
            check(f"redirect {what}: refused as a downgrade on the second hop", r.failure() == "0:https-downgrade",
                  (r.results, r.events))
            check(f"redirect {what}: the http server saw no connection", plain2.connections == before,
                  plain2.connections - before)
        # The redirect count runs across the scheme change: one http -> https hop and
        # four https hops are the five allowed; one more is refused.
        for hops, want in ((5, "ok"), (6, "0:too-many-redirects")):
            url = f"http://127.0.0.1:{pp}" + to_https * hops + "/plain/10"
            r = run([(f"f-hops{hops}", 1 << 20, False, [url])], f"{hops} redirects across schemes")
            got = "ok" if r.ok() else r.failure()
            check(f"{hops} redirects, the first from http to https: {want}",
                  got == want and len(r.events_of("redirect")) == min(hops, 5), (r.results, len(r.events_of("redirect"))))
        # A loop after the scheme change is still a loop (a loop back to the http URL
        # would be a downgrade first).
        r = run([("f-loop", 1 << 20, False, [f"http://127.0.0.1:{pp}{to_https}/loop/a"])], "loop after http -> https")
        check("redirect loop after http -> https: detected", r.failure() == "0:redirect-loop", r.results)
        r = run([("f-up", 1 << 20, False, [f"http://127.0.0.1:{pp}/goto/https/mirror.test/{p1}/plain/1000"])],
                "redirect http to https")
        check("redirect http -> https: followed with verification",
              r.ok() and content("f-up") == body(1000) and r.results[0][3] == f"https://mirror.test:{p1}/plain/1000", r.results)
        before = target.connections
        r = run([("f-up-noca", 1 << 20, False, [f"http://127.0.0.1:{pp}/goto/https/mirror.test/{pt}/plain/1000"])],
                "redirect http to https without trust anchors", ca=False)
        check("redirect http -> https without trust anchors: refused", r.failure() == "0:no-trust-anchors", r.results)
        check("redirect http -> https without trust anchors: the target saw no connection",
              target.connections == before, target.connections - before)
        r = run([("f-name", 1 << 20, False, [f"{m1}/goto/https/second.test/{ps}/plain/700"])], "redirect to another name")
        check("redirect https -> https to another name: its certificate is checked",
              r.ok() and content("f-name") == body(700) and sec.handshakes >= 1, (r.results, r.messages))
        r = run([("f-name-bad", 1 << 20, False, [f"{m1}/goto/https/second.test/{pi}/plain/700"])],
                "redirect to another name with the old name's certificate")
        check("redirect https -> https: the new name must match (old name's certificate refused)",
              r.failure() == "0:tls-certificate:HostNameMismatch", (r.results, r.messages))
        r = run([("f-down", 1 << 20, False, [f"{m1}/goto/http/127.0.0.1/{pp}/plain/10", f"{m2}/plain/10"])],
                "redirect https to http")
        check("redirect https -> http: refused as a downgrade, next mirror used",
              r.ok() and r.results[0][2] == "1" and r.events_of("failed")[0][3] == "https-downgrade", (r.results, r.events))
        check("redirect https -> http: nothing fetched over http", not any(q.startswith(b"GET /plain/10 ") for q in plain.requests()),
              plain.requests())

        # Owners' answer of 2026-12-07: a refused certificate fails that mirror only,
        # also on a redirect target; the refused server is not contacted again for
        # the file; if every mirror is refused, each mirror's certificate failure is
        # what the report names.
        pe = expfx.ports[0]
        r = run([("f-cert-next", 1 << 20, False, [f"https://mirror.test:{pe}/plain/10", f"{m1}/plain/10"])],
                "refused certificate, then a good mirror")
        check("refused certificate on the first mirror: the second is used, the failure reported",
              r.ok() and r.results[0][2] == "1" and content("f-cert-next") == body(10)
              and [e[3] for e in r.events_of("failed")] == ["tls-certificate:Expired"]
              and message_has(r, "has expired"), (r.results, r.events, r.messages))
        check("refused certificate on the first mirror: one connection to it", expfx.connections == 1,
              expfx.connections)
        r = run([("f-cert-redir", 1 << 20, False, [f"{m1}/goto/https/second.test/{pi}/plain/700", f"{m2}/plain/700"])],
                "refused certificate on a redirect target, then a good mirror")
        check("refused certificate on a redirect target: the next mirror is used",
              r.ok() and r.results[0][2] == "1" and content("f-cert-redir") == body(700)
              and [e[3] for e in r.events_of("failed")] == ["tls-certificate:HostNameMismatch"], (r.results, r.events))
        r = run([("f-cert-all", 1 << 20, False, [f"https://mirror.test:{pe}/plain/10", f"https://second.test:{pi}/plain/10"])],
                "every mirror's certificate refused")
        check("every mirror's certificate refused: each mirror's certificate failure is reported",
              r.failure() == "0:tls-certificate:Expired,1:tls-certificate:HostNameMismatch", r.results)
        # The maintainer's P2 of 2026-12-07 (D-119): an https:// authority (host and
        # port) whose certificate was refused is not contacted again for the same
        # file, whether a later mirror names it at another path or a later mirror
        # redirects to it. The later mirror fails with the same certificate error.
        # m1 and m2 are good; expfx serves mirror.test with an expired certificate.
        refused = f"https://mirror.test:{pe}"
        for name, what, urls in (
            ("f-auth-paths", "two mirrors on one refused authority at different paths",
             [f"{refused}/plain/10", f"{refused}/nonotify/plain/10", f"{m1}/plain/10"]),
            ("f-auth-redirects", "two mirrors that redirect to the same refused authority",
             [f"{m1}/goto/https/mirror.test/{pe}/plain/10", f"{m2}/goto/https/mirror.test/{pe}/nonotify/plain/10",
              f"{m1}/plain/10"]),
            ("f-auth-back", "a redirect back to the refused endpoint",
             [f"{refused}/plain/10", f"{m1}/goto/https/mirror.test/{pe}/plain/10", f"{m2}/plain/10"]),
            ("f-auth-redirect-then-direct", "a mirror naming a redirect target that was refused",
             [f"{m1}/goto/https/mirror.test/{pe}/plain/10", f"{refused}/plain/10", f"{m2}/plain/10"]),
        ):
            before = expfx.connections
            r = run([(name, 1 << 20, False, urls)], what)
            check(f"{what}: the refused server is contacted once", expfx.connections - before == 1,
                  expfx.connections - before)
            check(f"{what}: the third mirror is used, both earlier mirrors fail with the certificate error",
                  r.ok() and r.results[0][2] == "2" and content(name) == body(10)
                  and [e[2:] for e in r.events_of("failed")] == [["0", "tls-certificate:Expired"],
                                                                 ["1", "tls-certificate:Expired"]],
                  (r.results, r.events))
        # The set belongs to one file (owners' answer 144.a): the next file of the same
        # run tries the refused server again.
        before = expfx.connections
        r = run([("f-auth-job0", 1 << 20, False, [f"{refused}/plain/10", f"{m1}/plain/10"]),
                 ("f-auth-job1", 1 << 20, False, [f"{refused}/plain/10", f"{m2}/plain/10"])],
                "a refused server and the next file")
        check("a refused server is tried again for the next file of the same run (144.a)",
              r.ok(0) and r.ok(1) and expfx.connections - before == 2, (r.results, expfx.connections - before))
        # PR #111's edge cases (64-bit numbers) through TLS: the same fixed code path.
        for kind, resume, expected in (("range-max", True, "0:bad-content-range"),
                                       ("range-max-cl", True, "0:bad-content-range"),
                                       ("range-beyond", True, "0:bad-content-range"),
                                       ("cl-max", False, "0:too-large"),
                                       ("chunk-max", False, "0:too-large"),
                                       ("chunk-over", False, "0:protocol:BadChunkSize")):
            name = f"f-edge-{kind}"
            (SCRATCH / name).write_bytes(body(1000))
            (SCRATCH / name).chmod(0o600)
            r = run([(name, 1500, resume, [f"{m1}/{kind}/1000"])], f"https edge {kind}")
            check(f"https edge {kind}: {expected}", r.failure() == expected, r.results)
            kept = 1000 if resume else 0
            check(f"https edge {kind}: sink holds {kept} bytes", content(name) == body(kept), len(content(name) or b""))
        r = run([("f-same", 100, False, [f"{m1}/plain/10"]), ("f-same", 100, False, [f"{m1}/plain/10"])],
                "two https jobs writing one file")
        check("two https jobs writing one file: refused", r.error == "invalid:two-downloads-write-the-same-file", r.error)

        # Arguments refused before any connection.
        before = target.connections
        r = run([("f-noca", 1 << 20, False, [f"https://mirror.test:{pt}/plain/10"])], "https without trust anchors", ca=False)
        check("https without trust anchors: refused before any connection",
              r.error == "no-trust-anchors" and not r.results and target.connections == before,
              (r.error, r.results, target.connections - before))
        r = run([("f-mixed", 1 << 20, False, [f"http://127.0.0.1:{pp}/plain/10", f"{m1}/plain/10"])], "mixed mirror list")
        check("a mirror list mixing http:// and https:// is refused",
              r.error == "invalid:mirrors-mix-http://-and-https://", (r.error, r.results))

        # IP literals: the certificate needs an iPAddress entry (no server name is sent).
        r = run([("f-ip", 1 << 20, False, [f"https://127.0.0.1:{pip}/plain/10"])], "IP literal")
        check("IP literal: accepted with an iPAddress certificate", r.ok() and content("f-ip") == body(10), r.results)
        r = run([("f-ip-bad", 1 << 20, False, [f"https://127.0.0.1:{p1}/plain/10"])], "IP literal, DNS certificate")
        check("IP literal: a DNS-only certificate is refused", r.failure() == "0:tls-certificate:HostNameMismatch", r.results)

        # Stalls and time limits.
        r = run([("f-silent", 1 << 20, False, [f"{m1}/silent"])], "no response after the handshake", idle=1000)
        check("stall after the handshake: idle limit", r.failure() == "0:idle-timeout", r.results)
        no_spin("stall after the handshake", r, 1.0)
        r = run([("f-stall", 1 << 20, False, [f"{m1}/stall/{n}"])], "stall in the body", idle=1000)
        check("stall in the body: idle limit, authenticated prefix kept",
              r.failure() == "0:idle-timeout" and content("f-stall") == body(n // 2), r.results)
        no_spin("stall in the body", r, 1.0)
        r = run([("f-flood", 1 << 30, False, [f"{m1}/flood"])], "always readable", idle=1000, total=2000)
        check("a server that keeps the socket readable: total limit", r.failure() == "0:total-timeout" and r.elapsed < 8,
              (r.results, r.elapsed))
    finally:
        for f in (fx, sec, imposter, plain, plain2, target, ipfx, expfx):
            f.close()


def raw_cases(certs):
    ctx = certs.context("mirror")
    servers = []
    try:
        for mode, what, want in (("segment", "Content-Length, data and close_notify in one segment, then EOF", "ok"),
                                 ("segment-close", "close-delimited, data and close_notify in one segment, then EOF", "ok"),
                                 ("garbage", "a damaged record after a complete response", "0:tls:Fatal(BadRecordMac)")):
            s = RawTls(ctx, mode, n=20000)
            servers.append(s)
            r = run([(f"r-{mode}", 1 << 20, False, [f"https://mirror.test:{s.port}/x"])], what)
            got = "ok" if r.ok() else r.failure()
            check(f"{what}: {want}", got == want, (r.results, r.messages))
            if want == "ok":
                check(f"{what}: content", content(f"r-{mode}") == body(20000))
            else:
                # D-119: an authentication failure is an error even after a complete
                # response, and nothing of that attempt is kept.
                check(f"{what}: nothing kept", content(f"r-{mode}") == b"", len(content(f"r-{mode}") or b""))
        # The server's last data and close_notify in one write; it then keeps the
        # connection open and reads nothing: the client must take the close_notify it
        # already holds, not wait for the 2 s cap (idle limit 10 s).
        s = RawTls(ctx, "segment-open", n=20000)
        servers.append(s)
        r = run([("r-segment-open", 1 << 20, False, [f"https://mirror.test:{s.port}/x"])],
                "data and close_notify in one write, connection left open", idle=10000)
        check(f"data and close_notify in one write, connection left open: done at once ({r.elapsed:.2f} s)",
              r.ok() and content("r-segment-open") == body(20000) and r.elapsed < 1.2, (r.results, r.elapsed))
        # P2 of 2026-12-07 (connect deadline on the ready path): a handshake that
        # never completes while the socket is always readable must still end at the
        # connect limit (tolerance 0.5 s: one receive step after the limit and
        # process start-up under emulation). The timer path also ends it whenever the
        # socket is momentarily empty, so this case alone is not deterministic; the
        # seam harness's "ready after the connect limit" case is.
        s = RawTls(ctx, "ccs-flood")
        servers.append(s)
        r = run([("r-ccs-flood", 1 << 20, False, [f"https://mirror.test:{s.port}/x"])],
                "handshake flooded with change_cipher_spec", connect=1500, idle=1000, total=6000)
        check(f"handshake on an always-readable socket: ends at the connect limit ({r.elapsed:.2f} s)",
              r.failure() == "0:tls-handshake-timeout" and 1.4 < r.elapsed < 2.0, (r.results, r.elapsed))
        # P2 of 2026-12-07 (certificate failure kept when the alert cannot be sent):
        # the server sends its certificate and resets at once; the client's alert
        # meets the reset. The certificate failure must be what is reported, and the
        # next mirror is used (owners' answer of 2026-12-07).
        good = RawTls(ctx, "segment", n=3000)
        servers.append(good)
        for cert, kind in (("expired", "Expired"), ("wrongname", "HostNameMismatch"),
                           ("untrusted", "UnknownIssuer"), ("badsig", "BadSignature")):
            bad = RawTls(certs.context(cert), "cert-rst")
            servers.append(bad)
            r = run([(f"r-rst-{cert}", 1 << 20, False, [f"https://mirror.test:{bad.port}/x",
                                                        f"https://mirror.test:{good.port}/x"])],
                    f"certificate {cert} then a reset")
            check(f"certificate {cert} then a reset: reported as tls-certificate:{kind}, next mirror used",
                  r.ok() and r.results[0][2] == "1"
                  and [e[3] for e in r.events_of("failed")] == [f"tls-certificate:{kind}"], (r.results, r.events))
            check(f"certificate {cert} then a reset: one connection to the refused server", bad.connections == 1,
                  bad.connections)
        s = RawTls(ctx, "silent")
        servers.append(s)
        r = run([("r-silent", 1 << 20, False, [f"https://mirror.test:{s.port}/x"])], "silent after the ClientHello",
                connect=1500, idle=1000)
        check("stall after the ClientHello: handshake limit", r.failure() == "0:tls-handshake-timeout", r.results)
        no_spin("stall after the ClientHello", r, 1.0)
        s = RawTls(ctx, "ccs")
        servers.append(s)
        r = run([("r-ccs", 1 << 20, False, [f"https://mirror.test:{s.port}/x"])], "handshake kept alive with change_cipher_spec",
                connect=2000, idle=1000)
        check(f"handshake kept alive by change_cipher_spec: bounded by the connect limit ({r.elapsed:.2f} s)",
              r.failure() == "0:tls-handshake-timeout" and 1.6 < r.elapsed < 5, (r.results, r.elapsed))
        no_spin("handshake kept alive", r, 1.6)
    finally:
        for s in servers:
            s.close()


def deadline_cases(certs):
    """The job's overall deadline (D-118, PR #129's per-job limit) over TLS (D-120):
    the handshake and every TLS step end at it like the HTTP steps do, and a
    response that is complete by its own length is not failed by it while the
    client waits for close_notify (owners' answer 8 of D-120: a missing close_notify
    is no error after a complete response)."""
    ctx = certs.context("mirror")
    servers = []
    try:
        # A silent handshake: the job's deadline (1 s) comes long before the connect
        # limit (6 s), which also bounds the handshake.
        s = RawTls(ctx, "silent")
        servers.append(s)
        r = run([("d-silent", 1 << 20, False, [f"https://mirror.test:{s.port}/x"])], "deadline: silent handshake",
                connect=6000, idle=6000, total=20000, job_limit=1000)
        check(f"deadline: a silent handshake ends at the job's deadline ({r.elapsed:.2f} s)",
              r.failure() == "0:job-timeout" and r.elapsed < 2.5, (r.results, r.elapsed))
        # A handshake on an always-readable socket: one more step after the deadline,
        # then the job ends (the scheduler's rule, one call to on_ready).
        s = RawTls(ctx, "ccs-flood")
        servers.append(s)
        r = run([("d-ccs-flood", 1 << 20, False, [f"https://mirror.test:{s.port}/x"])],
                "deadline: handshake flooded", connect=6000, idle=6000, total=20000, job_limit=1000)
        check(f"deadline: a flooded handshake ends at the job's deadline ({r.elapsed:.2f} s)",
              r.failure() == "0:job-timeout" and r.elapsed < 2.5, (r.results, r.elapsed))
        # A complete response, no close_notify, the connection left open: without a
        # job limit the client waits at most 2 s for the end; with the deadline
        # inside that wait the file is complete at the deadline, not failed.
        s = RawTls(ctx, "open-quiet", n=20000)
        servers.append(s)
        r = run([("d-open-quiet", 1 << 20, False, [f"https://mirror.test:{s.port}/x"])],
                "deadline: complete response, no close_notify", connect=6000, idle=6000, total=20000, job_limit=1500)
        check(f"deadline: a complete response waiting for close_notify is done at the deadline ({r.elapsed:.2f} s)",
              r.ok() and content("d-open-quiet") == body(20000) and r.elapsed < 3.0, (r.results, r.messages, r.elapsed))
        known_file = body(20000)
        s = RawTls(ctx, "open-quiet", n=20000)
        servers.append(s)
        r = run([("d-open-quiet-known", known(known_file), False, [f"https://mirror.test:{s.port}/x"])],
                "deadline: complete known file, no close_notify", connect=6000, idle=6000, total=20000, job_limit=1500)
        check("deadline: a complete file of known SHA-256 waiting for close_notify is done at the deadline",
              r.ok() and content("d-open-quiet-known") == known_file, (r.results, r.messages, r.elapsed))
    finally:
        for s in servers:
            s.close()


def main():
    if not BIN.exists():
        print(f"{NAME}: FAIL: {BIN} is missing; run 'make spam-https-run'", file=sys.stderr)
        return 1
    if shutil.which("openssl") is None:
        print(f"{NAME}: FAIL: the openssl command is missing (docs/DEPENDENCIES.md)", file=sys.stderr)
        return 1
    if SCRATCH.exists():
        shutil.rmtree(SCRATCH)
    SCRATCH.mkdir(parents=True, mode=0o700)
    CERTS.mkdir(mode=0o700)
    hosts = SCRATCH / "hosts"
    hosts.write_text("".join(f"127.0.0.1 {n}\n" for n in NAMES))
    hosts.chmod(0o644)
    certs = Certs(CERTS)
    s_server_cases(certs)
    fixture_cases(certs)
    raw_cases(certs)
    deadline_cases(certs)
    return 0 if failures == 0 else 1


if __name__ == "__main__":
    status = main()
    stamp_text = time.strftime("%Y%m%dT%H%M%SZ", time.gmtime()) + f"-{os.getpid()}"
    reports = BUILD / "reports"
    reports.mkdir(parents=True, exist_ok=True)
    summary = f"{NAME}: {'PASS' if status == 0 else 'FAIL'} ({checks} checks" + (
        f", {failures} failed)" if failures else ")")
    report = reports / f"spam-https-{stamp_text}.txt"
    report.write_text("\n".join(["test: spam-https (Stage 8 #13 part 5, D-119: HTTPS in the download library on loopback)",
                                 f"when: {stamp_text}", f"result: {'PASS' if status == 0 else 'FAIL'}", *lines, summary]) + "\n")
    print(f"{summary}; report: {report}")
    sys.exit(status)
