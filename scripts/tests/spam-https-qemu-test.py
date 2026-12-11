#!/usr/bin/env python3
"""QEMU test of HTTPS repositories (Stage 8 #13 part 6, D-120; ROADMAP criterion 11).

Makes, under BUILD/test/spam-https-qemu and for this run only: a private P-256 CA
and server certificates with the `openssl` command (all valid from one day before
now, so the guest's clock, which QEMU's RTC sets from the host, is never before
their start): one for `DNS:repo.test` and `IP:10.0.2.2` signed by the CA, one for
the same names from an unrelated CA, one for `DNS:wrong.test` only, and an expired
one; a signed repository with the publisher commands of the real `spam` (four role
keys, `repo create`, `repo publish` of libgreet, hello 1.0.0 and extra; hello 2.0.0
is published when the guest asks). It serves the repository over TLS 1.3 with
tests/spam/httpfixture.py's RepoServer behind Python's `ssl` module on four
unused ports of 127.0.0.1, one per certificate, plus a plain control port (see
tests/spam/spam-https-selftest.rs), and boots the spam-https image through
scripts/run-qemu.sh with a virtio card on QEMU user networking. The guest reaches
the host as 10.0.2.2; the ports and the root metadata's SHA-256 go on the kernel
command line. The CA certificate reaches the guest over the control port, so
nothing generated here is in the image (`repro-check` compares the image only).
Nothing needs internet; every server listens on loopback only.

Environment: BUILD, KERNEL, PYTHON, INITRAMFS, TIMEOUT as for run-qemu.sh.
Exit status: run-qemu.sh's, or 1 if the setup failed or the guest never fetched
the archives of its first install over TLS.
"""
import datetime
import json
import os
import shutil
import socketserver
import ssl
import subprocess
import sys
import threading
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tests" / "spam"))
import httpfixture  # noqa: E402

build = Path(os.environ.get("BUILD", ROOT / "build")).resolve()
spam = build / "bin/spam"
fixture = build / "bin/spam-core-fixture"
work = build / "test/spam-https-qemu"
certs = work / "certs"


def run(*args, stdin=None, cwd=None):
    result = subprocess.run([str(a) for a in args], input=stdin, capture_output=True, timeout=120, cwd=cwd)
    if result.returncode != 0:
        raise SystemExit(f"spam-https-qemu: {args[:3]} failed: {result.stderr.decode(errors='replace')}")
    return result.stdout


def date(days):
    t = datetime.datetime.now(datetime.timezone.utc) + datetime.timedelta(days=days)
    return t.strftime("%Y-%m-%dT%H:%M:%SZ")


def stamp(days):
    t = datetime.datetime.now(datetime.timezone.utc) + datetime.timedelta(days=days)
    return t.strftime("%Y%m%d%H%M%SZ")


def certificates():
    certs.mkdir(mode=0o700)
    ec = ["-algorithm", "EC", "-pkeyopt", "ec_paramgen_curve:P-256"]

    def ca(name):
        run("openssl", "genpkey", *ec, "-out", f"{name}.key", cwd=certs)
        (certs / f"{name}.ext").write_text("basicConstraints=critical,CA:TRUE\nkeyUsage=critical,keyCertSign,cRLSign\n"
                                          "subjectKeyIdentifier=hash\n")
        run("openssl", "req", "-new", "-key", f"{name}.key", "-subj", f"/CN=spam https qemu {name}", "-out", f"{name}.csr", cwd=certs)
        run("openssl", "x509", "-req", "-sha256", "-in", f"{name}.csr", "-key", f"{name}.key", "-not_before", stamp(-1),
            "-not_after", stamp(30), "-extfile", f"{name}.ext", "-out", f"{name}.pem", cwd=certs)

    def leaf(name, issuer, san, start=-1, end=30):
        run("openssl", "genpkey", *ec, "-out", f"{name}.key", cwd=certs)
        (certs / f"{name}.ext").write_text("basicConstraints=critical,CA:FALSE\nkeyUsage=critical,digitalSignature\n"
                                          f"extendedKeyUsage=serverAuth\nsubjectAltName={san}\nauthorityKeyIdentifier=keyid\n")
        run("openssl", "req", "-new", "-key", f"{name}.key", "-subj", f"/CN={name}", "-out", f"{name}.csr", cwd=certs)
        run("openssl", "x509", "-req", "-sha256", "-in", f"{name}.csr", "-CA", f"{issuer}.pem", "-CAkey", f"{issuer}.key",
            "-not_before", stamp(start), "-not_after", stamp(end), "-extfile", f"{name}.ext", "-out", f"{name}.pem", cwd=certs)
    ca("ca")
    ca("other-ca")
    leaf("good", "ca", "DNS:repo.test,IP:10.0.2.2")
    leaf("other", "other-ca", "DNS:repo.test,IP:10.0.2.2")
    leaf("wrong", "ca", "DNS:wrong.test")
    leaf("expired", "ca", "DNS:repo.test,IP:10.0.2.2", start=-30, end=-1)


def context(name):
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.minimum_version = ssl.TLSVersion.TLSv1_3
    ctx.load_cert_chain(certs / f"{name}.pem", certs / f"{name}.key")
    # sloptls refuses a server that does not confirm ALPN http/1.1 (D-117 T-3,
    # owners' answer 138.a).
    ctx.set_alpn_protocols(["http/1.1"])
    return ctx


def repository():
    """The repository directory, its root metadata's SHA-256 and a function that
    publishes release 2 (hello 2.0.0)."""
    keys = work / "keys"
    keys.mkdir(mode=0o700)
    roles = ["root", "timestamp", "snapshot", "targets"]
    for role in roles:
        run(spam, "key", "generate", keys / role)
    publisher = run(fixture, "key")
    (keys / "packages.pub").write_text(publisher.hex() + "\n")
    payload = (build / "bin/slophello").read_bytes()
    archives = {}
    for name, version, path, dependency in [("libgreet", "1.0.0", "lib/greet", ""), ("hello", "1.0.0", "bin/hello", "libgreet"),
                                            ("hello", "2.0.0", "bin/hello", "libgreet"), ("extra", "1.0.0", "bin/extra", "")]:
        data = run(fixture, "build", name, version, path, "", dependency, "x86_64", "755", "", "", "", f"{name} for the HTTPS test",
                   stdin=payload)
        archive = work / f"{name}-{version}.slpkg"
        archive.write_bytes(data)
        archives[(name, version)] = archive
    repo = work / "repo"
    created = json.loads(run(spam, "repo", "create", repo, "--name", "web", "--json",
                             *[a for r in roles for a in ("--role-key", f"{r}={keys / r}.pub")],
                             "--expires", f"root={date(365)}", "--expires", f"targets={date(30)}",
                             "--expires", f"snapshot={date(7)}", "--expires", f"timestamp={date(1)}",
                             *[a for r in roles for a in ("--signing-key", keys / r)]))
    digest = created["root_sha256"]

    def publish(*names):
        run(spam, "repo", "publish", repo, *[archives[n] for n in names], "--root-sha256", digest, "--json",
            "--publisher-key", keys / "packages.pub",
            "--expires", f"targets={date(30)}", "--expires", f"snapshot={date(7)}", "--expires", f"timestamp={date(1)}",
            *[a for r in ["targets", "snapshot", "timestamp"] for a in ("--signing-key", keys / r)])
    publish(("libgreet", "1.0.0"), ("hello", "1.0.0"), ("extra", "1.0.0"))
    return repo, digest, lambda: publish(("hello", "2.0.0"))


class Control:
    """The plain control channel on 127.0.0.1 (one line per connection)."""

    def __init__(self, ca_pem, publish2, good):
        outer = self
        self.log = []

        class Handler(socketserver.StreamRequestHandler):
            def handle(self):
                command = self.rfile.readline(64).decode(errors="replace").strip()
                outer.log.append(command)
                try:
                    if command == "ca":
                        self.wfile.write(ca_pem)
                    elif command == "publish":
                        publish2()
                        self.wfile.write(b"ok\n")
                    elif command == "tamper":
                        good.server.rule("/packages/", "tamper")
                        self.wfile.write(b"ok\n")
                    elif command == "clear":
                        # The rules only: the request log stays for the checks below.
                        with good.server.lock:
                            good.server.rules.clear()
                        self.wfile.write(b"ok\n")
                    else:
                        self.wfile.write(b"unknown\n")
                except SystemExit as error:
                    self.wfile.write(f"error {error}\n".encode())

        class Server(socketserver.ThreadingTCPServer):
            daemon_threads = True
            allow_reuse_address = True
        self.server = Server(("127.0.0.1", 0), Handler)
        self.port = self.server.server_address[1]
        threading.Thread(target=self.server.serve_forever, daemon=True).start()

    def stop(self):
        self.server.shutdown()
        self.server.server_close()


class Good:
    def __init__(self, repo):
        self.server = httpfixture.RepoServer(repo, tls=context("good"))


def main() -> int:
    if work.exists():
        shutil.rmtree(work)
    work.mkdir(parents=True, mode=0o700)
    certificates()
    repo, digest, publish2 = repository()
    good = Good(repo)
    others = [httpfixture.RepoServer(repo, tls=context(name)) for name in ("other", "wrong", "expired")]
    control = Control((certs / "ca.pem").read_bytes(), publish2, good)
    ports = ",".join(str(p) for p in [good.server.port, *[s.port for s in others]])
    env = dict(os.environ)
    env.update({
        "QEMU_NET": "-nic user,model=virtio-net-pci",
        "APPEND_EXTRA": f"SPAM_HTTPS_PORTS={ports} SPAM_HTTPS_CONTROL={control.port} SPAM_HTTPS_ROOT={digest}",
        "BANNER": "spam-https-selftest: PASS (",
    })
    env.setdefault("LABEL", "QEMU boot (spam-https)")
    try:
        status = subprocess.run(["sh", str(ROOT / "scripts" / "run-qemu.sh"), "test"], env=env).returncode
    finally:
        good.server.stop()
        for s in others:
            s.stop()
        control.stop()
    paths = good.server.paths()
    fetched = {p for p in paths if p.endswith(".slpkg")}
    refused = [s.refused for s in others]
    print(f"spam-https-qemu: {len(paths)} requests over TLS reached the good server ({good.server.handshakes} handshakes); "
          f"archives: {len(fetched)}; handshakes refused by the other-CA, wrong-name and expired servers' clients: {refused}; "
          f"plain connections to TLS ports: {sum(s.plaintext for s in [good.server, *others])}; control: {', '.join(control.log)}")
    if status == 0 and (len(fetched) < 3 or any(s.paths() for s in others)
                        or any(s.plaintext for s in [good.server, *others])):
        print("spam-https-qemu: FAIL: the guest did not fetch over TLS as expected", file=sys.stderr)
        return 1
    return status


if __name__ == "__main__":
    sys.exit(main())
