#!/usr/bin/env python3
"""Stage 8 #13 part 4 (D-117): the sloptls TLS 1.3 client against `openssl s_server`.

Interoperability with an independent TLS 1.3 implementation. For each scenario this
script starts `openssl s_server -tls1_3` (or `-tls1_2`) on 127.0.0.1 with a free port,
connects to it, and relays the bytes between that TCP connection and the standard
input/output of `build/bin/sloptls-loopback` (the client never opens a socket). It
drives the server through its standard input (data lines, `K`/`k` for a KeyUpdate,
`Q` to drop the connection) and checks what each side reports: the client's event lines on its
standard error, and the data and alerts s_server prints.

Certificates are made here with the `openssl` command in a temporary directory under
build/: an RSA-2048 CA and a P-256 CA (the anchor file), an unrelated P-256 CA, and
server certificates with RSA-2048, ECDSA P-256, ECDSA P-384 and Ed25519 keys for
DNS:loopback.test, each with extendedKeyUsage serverAuth and exactly leaf plus CA
sent. OpenSSL is a declared build/test dependency (docs/DEPENDENCIES.md): if the
`openssl` command is missing the test FAILS, it is never skipped.

Only local processes and the loopback interface are used; the client binary is a
harmless test program (AGENTS.md section 7). Writes go to build/ only.

Usage: sloptls-loopback-test.py BUILD-DIR
"""

import datetime
import os
import queue
import re
import shutil
import socket
import subprocess
import sys
import threading
import time

TIMEOUT = 60
HOST = "loopback.test"


def stamp(dt):
    return dt.strftime("%Y%m%d%H%M%SZ")


class Certs:
    def __init__(self, d):
        self.d = d
        now = datetime.datetime.now(datetime.timezone.utc).replace(microsecond=0)
        self.not_before = now - datetime.timedelta(days=1)
        self.not_after = now + datetime.timedelta(days=30)
        self.ca("rsa-ca", ["-algorithm", "RSA", "-pkeyopt", "rsa_keygen_bits:2048"])
        self.ca("ec-ca", ["-algorithm", "EC", "-pkeyopt", "ec_paramgen_curve:P-256"])
        self.ca("other-ca", ["-algorithm", "EC", "-pkeyopt", "ec_paramgen_curve:P-256"])
        self.leaf("rsa", ["-algorithm", "RSA", "-pkeyopt", "rsa_keygen_bits:2048"], "rsa-ca")
        self.leaf("p256", ["-algorithm", "EC", "-pkeyopt", "ec_paramgen_curve:P-256"], "ec-ca")
        self.leaf("p384", ["-algorithm", "EC", "-pkeyopt", "ec_paramgen_curve:P-384"], "ec-ca")
        self.leaf("ed25519", ["-algorithm", "ed25519"], "ec-ca")
        with open(self.path("anchors.pem"), "w") as out:
            for ca in ("rsa-ca", "ec-ca"):
                with open(self.path(ca + ".pem")) as f:
                    out.write(f.read())
        # The same anchors after a block that is not a certificate (a 5-byte SEQUENCE):
        # the client must load the rest and warn about it.
        with open(self.path("anchors.pem")) as f, open(self.path("anchors-skip.pem"), "w") as out:
            out.write("-----BEGIN CERTIFICATE-----\nMAMCAQA=\n-----END CERTIFICATE-----\n")
            out.write(f.read())

    def path(self, name):
        return os.path.join(self.d, name)

    def run(self, *args):
        subprocess.run(("openssl",) + args, cwd=self.d, check=True, capture_output=True)

    def ca(self, name, keyopts):
        self.run("genpkey", *keyopts, "-out", name + ".key")
        with open(self.path(name + ".ext"), "w") as f:
            f.write("basicConstraints=critical,CA:TRUE\nkeyUsage=critical,keyCertSign,cRLSign\n"
                    "subjectKeyIdentifier=hash\n")
        self.run("req", "-new", "-key", name + ".key", "-subj", "/CN=sloptls loopback " + name, "-out", name + ".csr")
        self.run("x509", "-req", "-sha256", "-in", name + ".csr", "-key", name + ".key", "-not_before",
                 stamp(self.not_before), "-not_after", stamp(self.not_after), "-extfile", name + ".ext",
                 "-out", name + ".pem")

    def leaf(self, name, keyopts, ca):
        self.run("genpkey", *keyopts, "-out", name + ".key")
        with open(self.path(name + ".ext"), "w") as f:
            f.write("basicConstraints=critical,CA:FALSE\nkeyUsage=critical,digitalSignature\n"
                    "extendedKeyUsage=serverAuth\nsubjectAltName=DNS:%s\nauthorityKeyIdentifier=keyid\n" % HOST)
        self.run("req", "-new", "-key", name + ".key", "-subj", "/CN=" + HOST, "-out", name + ".csr")
        self.run("x509", "-req", "-sha256", "-in", name + ".csr", "-CA", ca + ".pem", "-CAkey", ca + ".key",
                 "-not_before", stamp(self.not_before), "-not_after", stamp(self.not_after), "-extfile",
                 name + ".ext", "-out", name + ".pem")
        # The chain s_server sends: leaf and CA (the client accepts a copy of its anchor).
        with open(self.path(name + "-chain.pem"), "w") as out:
            for part in (name + ".pem", ca + ".pem"):
                with open(self.path(part)) as f:
                    out.write(f.read())


class Collector(threading.Thread):
    """Reads a stream to the end into a byte buffer."""

    def __init__(self, stream):
        super().__init__(daemon=True)
        self.stream, self.data, self.lock = stream, bytearray(), threading.Lock()
        self.start()

    def run(self):
        while True:
            chunk = self.stream.read1(65536) if hasattr(self.stream, "read1") else self.stream.read(65536)
            if not chunk:
                return
            with self.lock:
                self.data += chunk

    def text(self):
        with self.lock:
            return self.data.decode("latin-1")


def pump(src_read, dst_write, on_eof):
    def loop():
        try:
            while True:
                chunk = src_read(65536)
                if not chunk:
                    break
                dst_write(chunk)
        except OSError:
            pass
        on_eof()
    t = threading.Thread(target=loop, daemon=True)
    t.start()
    return t


class Run:
    """One s_server process, one client process, the relay between them."""

    def __init__(self, binary, certs, server_args, host=HOST, anchors="anchors.pem", now=None):
        self.server = subprocess.Popen(["openssl", "s_server", "-accept", "127.0.0.1:0", "-naccept", "1"] + server_args,
                                       cwd=certs.d, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                       stderr=subprocess.PIPE)
        self.server_out = Collector(self.server.stdout)
        self.server_err = Collector(self.server.stderr)
        port = self.wait(lambda: self.port(), "s_server ACCEPT line")
        self.sock = socket.create_connection(("127.0.0.1", port), timeout=TIMEOUT)
        self.sock.settimeout(None)
        now = int(time.time()) if now is None else now
        self.client = subprocess.Popen([binary, host, certs.path(anchors), str(now)], stdin=subprocess.PIPE,
                                       stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        self.events = queue.Queue()
        self.event_log = []

        def events():
            for line in self.client.stderr:
                text = line.decode("latin-1").rstrip("\n")
                self.event_log.append(text)
                self.events.put(text)
        threading.Thread(target=events, daemon=True).start()

        def close_client_stdin():
            try:
                self.client.stdin.close()
            except OSError:
                pass

        def shut_socket():
            try:
                self.sock.shutdown(socket.SHUT_WR)
            except OSError:
                pass
        pump(self.sock.recv, lambda b: (self.client.stdin.write(b), self.client.stdin.flush()), close_client_stdin)
        pump(self.client.stdout.read1, self.sock.sendall, shut_socket)

    def port(self):
        for line in self.server_out.text().splitlines():
            if line.startswith("ACCEPT "):
                return int(line.rsplit(":", 1)[1])
        return None

    def wait(self, cond, what, timeout=TIMEOUT):
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            v = cond()
            if v:
                return v
            time.sleep(0.02)
        raise Failure("timed out waiting for %s (client events %r; s_server said %r)"
                      % (what, getattr(self, "event_log", [])[-4:], self.server_text()[-600:]))

    def event(self, prefix, timeout=TIMEOUT):
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            try:
                e = self.events.get(timeout=0.1)
            except queue.Empty:
                continue
            if e.startswith(prefix):
                return e
            if e.startswith("ERROR") and not prefix.startswith("ERROR"):
                raise Failure("client: " + e)
        raise Failure("timed out waiting for client event " + prefix)

    def send(self, text):
        self.server.stdin.write(text.encode())
        self.server.stdin.flush()

    def server_text(self):
        return self.server_out.text() + self.server_err.text()

    def finish(self):
        """Waits for the client to exit; returns its status."""
        try:
            return self.client.wait(timeout=TIMEOUT)
        except subprocess.TimeoutExpired:
            raise Failure("client did not exit")

    def close(self):
        for p in (self.client, self.server):
            if p.poll() is None:
                p.kill()
            p.wait()
        try:
            self.sock.close()
        except OSError:
            pass


class Failure(Exception):
    pass


def fnv(data):
    h = 0xcbf29ce484222325
    for b in data:
        h ^= b
        h = (h * 0x100000001b3) & 0xffffffffffffffff
    return h


def key_update(r, command, msg):
    """s_server takes a command only as a line of its own read: pause around it. With
    -msg, wait for the KeyUpdate on the wire. Returns the number of KeyUpdates the
    client had sent: the client answers a requested one ("K") before its next
    application data (RFC 8446 4.6.3), so `answered` checks it after the next echo."""
    sent = r.server_out.text().count(">>> TLS 1.3, Handshake [length 0005], KeyUpdate")
    before = r.server_out.text().count("<<< TLS 1.3, Handshake [length 0005], KeyUpdate")
    time.sleep(1)
    r.send(command + "\n")
    if msg:
        r.wait(lambda: r.server_out.text().count(">>> TLS 1.3, Handshake [length 0005], KeyUpdate") > sent,
               "s_server's KeyUpdate")
    time.sleep(1)
    return before


def answered(r, msg, before):
    """With -msg: the client sent exactly one KeyUpdate since `before` (it answered
    the request once, with its next data)."""
    if msg:
        r.wait(lambda: r.server_out.text().count("<<< TLS 1.3, Handshake [length 0005], KeyUpdate") == before + 1,
               "the client's KeyUpdate answer")


def exchange(r, close_by_server, large=True, msg=False):
    """Application data both ways, KeyUpdates, and the close."""
    r.send("x-echo hello from openssl\n")
    r.wait(lambda: "echo hello from openssl" in r.server_out.text(), "echo")
    if not large:
        before = key_update(r, "K", msg)
        r.send("x-echo after requested key update\n")
        r.wait(lambda: "echo after requested key update" in r.server_out.text(), "echo after K")
        answered(r, msg, before)
        key_update(r, "k", msg)
        r.send("x-echo after key update\n")
        r.wait(lambda: "echo after key update\n" in r.server_out.text(), "echo after k")
        before = key_update(r, "K", msg)
        r.send("x-echo after a second requested key update\n")
        r.wait(lambda: "echo after a second requested key update" in r.server_out.text(), "echo after K 2")
        answered(r, msg, before)
        r.send("x-close\n")
        r.event("SERVER-CLOSED")
        r.event("DONE")
        if r.finish() != 0:
            raise Failure("client exit status")
        return
    big = 1 << 20
    pattern = "".join(chr(ord("a") + i % 26) for i in range(big))
    r.send("x-large %d\n" % big)
    r.wait(lambda: pattern in r.server_out.text(), "1 MiB from the client", timeout=120)
    r.send("x-tiny 200\n")
    r.wait(lambda: "0123456789" * 20 in r.server_out.text(), "200 one-byte writes")
    lines = "".join("d%06d %s\n" % (i, "z" * 100) for i in range(2000))
    r.send(lines)
    r.send("x-sum\n")
    data = lines.encode()
    expect = "SUM %d %016x" % (len(data), fnv(data))
    got = r.event("SUM", timeout=120)
    if got != expect:
        raise Failure("server data: client reports %r, expected %r" % (got, expect))
    r.wait(lambda: ("sum %d %016x" % (len(data), fnv(data))) in r.server_out.text(), "the client's sum line")
    # KeyUpdate requested by the server (K): the client must update both directions.
    before = key_update(r, "K", msg)
    r.send("x-echo after requested key update\n")
    r.wait(lambda: "echo after requested key update" in r.server_out.text(), "echo after K")
    answered(r, msg, before)
    key_update(r, "k", msg)
    r.send("x-echo after key update\n")
    r.wait(lambda: "echo after key update\n" in r.server_out.text(), "echo after k")
    if close_by_server:
        # s_server's "Q" shuts the TCP connection down before its close_notify can be
        # sent (seen with -msg): the client must report truncation (D-117 T-8).
        time.sleep(1)
        r.send("Q\n")
        line = r.event("ERROR Truncated")
        # The data before the end stays delivered and counted (D-117 T-8).
        m = re.search(r" delivered=(\d+):", line)
        if not m or int(m.group(1)) < len(data):
            raise Failure("truncation: delivered count missing or too small in %r" % line)
        if r.finish() != 1:
            raise Failure("client exit status")
        return
    r.send("x-close\n")
    r.event("SERVER-CLOSED")
    r.event("DONE")
    if r.finish() != 0:
        raise Failure("client exit status")


def valid_case(binary, certs, server_args, cert, expect, close_by_server=False, large=True, anchors="anchors.pem",
               warning=None):
    msg = "-msg" in server_args
    r = Run(binary, certs, server_args + ["-cert", cert + "-chain.pem", "-key", cert + ".key"], anchors=anchors)
    try:
        if warning:
            w = r.event("WARNING")
            if warning not in w:
                raise Failure("expected %r in %r" % (warning, w))
        line = r.event("CONNECTED")
        for k, v in expect.items():
            if "%s=%s" % (k, v) not in line.split():
                raise Failure("expected %s=%s in %r" % (k, v, line))
        exchange(r, close_by_server, large, msg)
        return line
    finally:
        r.close()


def failing_case(binary, certs, server_args, cert, alert, peer_sees=None, host=HOST, anchors="anchors.pem",
                 now=None, peer=None):
    r = Run(binary, certs, server_args + ["-cert", cert + "-chain.pem", "-key", cert + ".key"], host=host,
            anchors=anchors, now=now)
    try:
        line = r.event("ERROR")
        if alert and "alert-sent=%s " % alert not in line:
            raise Failure("expected alert-sent=%s in %r" % (alert, line))
        if peer and "peer-alert=%s " % peer not in line:
            raise Failure("expected peer-alert=%s in %r" % (peer, line))
        if r.finish() != 1:
            raise Failure("client exit status")
        if peer_sees is not None:
            r.wait(lambda: ("alert number %d" % peer_sees) in r.server_text(), "s_server reporting alert %d" % peer_sees)
        return line
    finally:
        r.close()


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    build = os.path.abspath(sys.argv[1])
    binary = os.path.join(build, "bin", "sloptls-loopback")
    results = []
    if shutil.which("openssl") is None:
        print("sloptls-loopback: FAIL: the openssl command is required (docs/DEPENDENCIES.md) but not found")
        return 1
    if not os.access(binary, os.X_OK):
        print("sloptls-loopback: FAIL: %s is missing" % binary)
        return 1
    version = subprocess.run(["openssl", "version"], capture_output=True, text=True).stdout.strip()
    work = os.path.join(build, "test", "sloptls-loopback")
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(work)
    certs = Certs(work)
    chacha = ["-tls1_3", "-ciphersuites", "TLS_CHACHA20_POLY1305_SHA256", "-alpn", "http/1.1"]
    aes = ["-tls1_3", "-ciphersuites", "TLS_AES_128_GCM_SHA256", "-alpn", "http/1.1"]
    x25519, p256 = ["-groups", "X25519"], ["-groups", "P-256"]
    suite_c, suite_a = "TLS_CHACHA20_POLY1305_SHA256", "TLS_AES_128_GCM_SHA256"
    cases = [
        ("ChaCha20-Poly1305, X25519, ECDSA P-256 certificate, client closes",
         lambda: valid_case(binary, certs, chacha + x25519, "p256",
                            {"suite": suite_c, "group": "x25519", "scheme": "0x0403", "alpn": "http/1.1", "hrr": "0"})),
        ("AES-128-GCM, X25519, RSA-2048 certificate (RSA-PSS), server drops TCP: Truncated",
         lambda: valid_case(binary, certs, aes + x25519, "rsa",
                            {"suite": suite_a, "group": "x25519", "hrr": "0"}, close_by_server=True)),
        ("ChaCha20-Poly1305, P-256 after HelloRetryRequest, ECDSA P-384 certificate",
         lambda: valid_case(binary, certs, chacha + p256, "p384",
                            {"suite": suite_c, "group": "secp256r1", "scheme": "0x0503", "hrr": "1"})),
        ("AES-128-GCM, P-256 after HelloRetryRequest, Ed25519 certificate, server drops TCP: Truncated",
         lambda: valid_case(binary, certs, aes + p256, "ed25519",
                            {"suite": suite_a, "group": "secp256r1", "scheme": "0x0807", "hrr": "1"}, close_by_server=True)),
        ("KeyUpdate on the wire (s_server -msg): requested ones answered, both directions rekeyed",
         lambda: valid_case(binary, certs, chacha + x25519 + ["-msg"], "p256", {"suite": suite_c}, large=False)),
        ("CertificateRequest (optional): empty Certificate, handshake completes",
         lambda: valid_case(binary, certs, chacha + x25519 + ["-verify", "1"], "p256", {"suite": suite_c})),
        ("CertificateRequest (required): the server refuses with certificate_required",
         lambda: failing_case(binary, certs, chacha + x25519 + ["-Verify", "1"], "p256", None, peer="certificate_required")),
        ("server without ALPN: accepted, no protocol confirmed (D-117 T-3), data both ways",
         lambda: valid_case(binary, certs, ["-tls1_3"], "p256", {"alpn": "not-confirmed"}, large=False)),
        ("anchor file with a block that is not a certificate: warning, then connected",
         lambda: valid_case(binary, certs, chacha + x25519, "p256", {"suite": suite_c}, large=False,
                            anchors="anchors-skip.pem", warning="certificate at line 1 skipped")),
        ("wrong host name: bad_certificate",
         lambda: failing_case(binary, certs, chacha, "p256", "bad_certificate", peer_sees=42, host="other.test")),
        ("untrusted CA: unknown_ca",
         lambda: failing_case(binary, certs, chacha, "p256", "unknown_ca", peer_sees=48, anchors="other-ca.pem")),
        ("expired certificate: certificate_expired",
         lambda: failing_case(binary, certs, chacha, "p256", "certificate_expired", peer_sees=45,
                              now=int(certs.not_after.timestamp()) + 86400)),
        ("TLS 1.2-only server: it refuses the TLS 1.3-only ClientHello with protocol_version",
         lambda: failing_case(binary, certs, ["-tls1_2", "-alpn", "http/1.1"], "p256", None, peer="protocol_version")),
    ]
    failures = 0
    for name, case in cases:
        try:
            detail = case()
            results.append("PASS: %s: %s" % (name, detail))
        except (Failure, OSError, subprocess.SubprocessError) as e:
            failures += 1
            results.append("FAIL: %s: %s" % (name, e))
    print("openssl: %s" % version)
    for r in results:
        print(r)
    print("sloptls-loopback: %s (%d of %d scenarios)" % ("PASS" if failures == 0 else "FAIL", len(cases) - failures, len(cases)))
    return 0 if failures == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
