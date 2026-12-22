#!/usr/bin/env python3
"""Stage 8 #13 part 6 (D-120): https:// repositories through the real `spam`.

The runner makes test certificates with the `openssl` command (a private P-256 CA,
an unrelated CA, a CA that has expired, and server certificates for 127.0.0.1 and
for DNS names, some expired, not yet valid or for the wrong name) and serves
repositories written by the test-only spam-repo-fixture with the fixture server
of tests/spam/httpfixture.py (`RepoServer`) behind Python's standard `ssl` module,
on 127.0.0.1, on free ports, for the duration of this run; nothing else is
contacted. DNS names resolve through a hosts file that only the test-only
spam-fault reads (SPAM_TEST_HOSTS); `spam` itself always uses /etc/hosts.

Covers, each over real TLS connections to the real `spam` (the server side of TLS
is Python's `ssl`, i.e. OpenSSL, on the test host only): repo add with --ca (an IP
literal and a DNS name); every refusal at add with one server (wrong CA, an expired,
not yet valid or wrong-name server certificate, an expired CA in the CA file, a TLS
1.2-only server); no connection at all without --ca; each certificate failure class
on the main URL failing the fetch without asking a mirror (owners' answer 170.b) and
on a mirror moving to the next mirror (one connection to the refused server per
file, a warning naming it) and every server refused (each server's own error);
--ca missing, twice, unsafe or unparseable; a CA file with skipped certificates
(warnings) and one with no usable certificate; mixed schemes refused at repo add and
at repo set-mirrors; what is stored (the CA copy, its mode, the list's `ca` object)
and that read-only commands and a cached install need neither the network nor the
CA file the user gave; update and install over HTTPS with a dependency, 5 parallel
archives, resume and mirrors (all https://), the stop after a failed archive, a
stale cached archive fetched again; redirects (to another name with a certificate
for it; https -> http refused on a multi-hop chain, the plain server never
contacted; cross-scheme redirects refused with mirror fallback); a stale first
server moving the update on, and the main server's 404 for the next root being
final; a server certificate from another CA between two updates; the server dropping
the connection at each stage; damaged or missing stored CA files (the repository is
damaged, nothing is fetched, never "unverified"); remove and add again resuming the
trusted state with the new CA file; set-mirrors with https://; two https://
repositories with different CAs in one install (and no second repository's run
after a failed archive); the stored CA copy of the second repository changed
while the first repository's archive is downloading; repo set-ca (owners'
answer 178.b) and its refusals; error
and SIGKILL at every checkpoint of repo add, repo remove, the re-add of a removed
repository and repo set-ca (afterwards one more command leaves
exactly the files the list names); PR #129's one limit per metadata file over
every server and pass, over TLS; the user scope; and acceptance criterion 9 run from a
local directory, over http:// and over https://, with the stored result codes of
every case compared across the three transports. No connection ever reaches a TLS
port in plain HTTP.

Every write is under BUILD/test/spam-https-repo; HOME points there. As uid 0 every
command names its own --root or uses --user, never /var/lib/spam. OpenSSL is a
declared dependency (DEPENDENCIES.md): without it the suite fails, it never skips.
"""
import datetime
import fcntl
import hashlib
import re
import json
import os
import pty
import runpy
import shutil
import ssl
import struct
import subprocess
import sys
import termios
import time
from pathlib import Path

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "spam"))
import httpfixture  # noqa: E402

build = Path(os.environ.get("BUILD", root / "build")).resolve()
cli = build / "bin/spam"
fault = build / "bin/spam-fault"
fixture = build / "bin/spam-core-fixture"
scratch = build / "test/spam-https-repo"
if scratch.exists():
    shutil.rmtree(scratch)
scratch.mkdir(parents=True, mode=0o700)
home = scratch / "home"
home.mkdir(mode=0o700)
env = dict(os.environ, HOME=str(home))
for name in ["http_proxy", "HTTP_PROXY", "https_proxy", "HTTPS_PROXY", "all_proxy", "ALL_PROXY", "no_proxy"]:
    env.pop(name, None)
reports = build / "reports"
reports.mkdir(parents=True, exist_ok=True)
stamp = time.strftime("%Y%m%dT%H%M%SZ", time.gmtime()) + f"-{os.getpid()}"
report = reports / f"spam-https-repo-{stamp}.txt"
ROOT = os.geteuid() == 0
checks = 0
matrix = []
servers = []


def invoke(args, *, executable=cli, status=0, environment=env, add_root=True, setup=None, stderr=None):
    global checks
    command = [str(executable), *map(str, args)]
    assert not add_root, "this suite always passes its own --root"
    if ROOT and not {"--root", "--user", "--help", "--version"} & set(command[1:]):
        raise AssertionError(f"as uid 0 a host test must pass --root or --user: {command}")
    result = subprocess.run(command, cwd=scratch, env=environment, capture_output=stderr is None,
                            stdout=subprocess.PIPE if stderr is not None else None, stderr=stderr,
                            timeout=120, preexec_fn=setup)
    checks += 1
    assert status is None or result.returncode == status, (command, result.returncode, result.stdout, result.stderr)
    return result


def snapshot(path):
    if not path.exists():
        return None
    entries = []
    for p in sorted(path.rglob("*")):
        rel = str(p.relative_to(path))
        if p.is_symlink():
            entries.append((rel, "link", os.readlink(p)))
        elif p.is_dir():
            entries.append((rel, "dir", p.stat().st_mode & 0o7777))
        else:
            entries.append((rel, "file", p.stat().st_mode & 0o7777, hashlib.sha256(p.read_bytes()).hexdigest()))
    return entries


# ------------------------------------------------------------------ certificates
CERTS = scratch / "certs"
CERTS.mkdir(mode=0o700)


def stamp_of(dt):
    return dt.strftime("%Y%m%d%H%M%SZ")


def openssl(*args):
    subprocess.run(("openssl",) + args, cwd=CERTS, check=True, capture_output=True, timeout=60)


NOW = datetime.datetime.now(datetime.timezone.utc).replace(microsecond=0)
DAYS = datetime.timedelta(days=1)
VALID = (NOW - DAYS, NOW + 30 * DAYS)
EC = ["-algorithm", "EC", "-pkeyopt", "ec_paramgen_curve:P-256"]


def make_ca(name, times=VALID):
    openssl("genpkey", *EC, "-out", name + ".key")
    (CERTS / (name + ".ext")).write_text("basicConstraints=critical,CA:TRUE\nkeyUsage=critical,keyCertSign,cRLSign\n"
                                         "subjectKeyIdentifier=hash\n")
    openssl("req", "-new", "-key", name + ".key", "-subj", "/CN=spam https repo test " + name, "-out", name + ".csr")
    openssl("x509", "-req", "-sha256", "-in", name + ".csr", "-key", name + ".key", "-not_before", stamp_of(times[0]),
            "-not_after", stamp_of(times[1]), "-extfile", name + ".ext", "-out", name + ".pem")
    (CERTS / (name + ".pem")).chmod(0o644)


def make_leaf(name, ca, san, times=VALID):
    openssl("genpkey", *EC, "-out", name + ".key")
    (CERTS / (name + ".ext")).write_text("basicConstraints=critical,CA:FALSE\nkeyUsage=critical,digitalSignature\n"
                                         f"extendedKeyUsage=serverAuth\nsubjectAltName={san}\nauthorityKeyIdentifier=keyid\n")
    openssl("req", "-new", "-key", name + ".key", "-subj", "/CN=" + name, "-out", name + ".csr")
    openssl("x509", "-req", "-sha256", "-in", name + ".csr", "-CA", ca + ".pem", "-CAkey", ca + ".key",
            "-not_before", stamp_of(times[0]), "-not_after", stamp_of(times[1]), "-extfile", name + ".ext",
            "-out", name + ".pem")


make_ca("ca")
make_ca("other-ca")
make_ca("old-ca", (NOW - 60 * DAYS, NOW - DAYS))
make_leaf("server", "ca", "IP:127.0.0.1,DNS:repo.test")
make_leaf("second", "ca", "DNS:second.test")
make_leaf("wrongname", "ca", "DNS:wrong.test")
make_leaf("expired", "ca", "IP:127.0.0.1,DNS:repo.test", (NOW - 30 * DAYS, NOW - DAYS))
make_leaf("future", "ca", "IP:127.0.0.1,DNS:repo.test", (NOW + DAYS, NOW + 30 * DAYS))
make_leaf("untrusted", "other-ca", "IP:127.0.0.1,DNS:repo.test")
make_leaf("by-old-ca", "old-ca", "IP:127.0.0.1")
make_leaf("server2", "other-ca", "IP:127.0.0.1,DNS:repo2.test")
# A CA certificate sloptls skips (serial number 0, D-115) next to the real CA.
openssl("req", "-new", "-x509", "-key", "other-ca.key", "-subj", "/CN=serial zero", "-set_serial", "0",
        "-days", "30", "-sha256", "-addext", "basicConstraints=critical,CA:TRUE",
        "-addext", "keyUsage=critical,keyCertSign", "-out", "zero.pem")
CA = CERTS / "ca.pem"
CA2 = CERTS / "other-ca.pem"
HOSTS = scratch / "hosts"
HOSTS.write_text("127.0.0.1 repo.test second.test wrong.test repo2.test\n")
dns = dict(env, SPAM_TEST_HOSTS=str(HOSTS))


def context(cert, tls12=False, alpn=True):
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    if tls12:
        ctx.minimum_version = ssl.TLSVersion.TLSv1_2
        ctx.maximum_version = ssl.TLSVersion.TLSv1_2
    else:
        ctx.minimum_version = ssl.TLSVersion.TLSv1_3
    ctx.load_cert_chain(CERTS / (cert + ".pem"), CERTS / (cert + ".key"))
    # sloptls refuses a server that does not confirm ALPN http/1.1 (D-117 T-3,
    # owners' answer 138.a).
    if alpn:
        ctx.set_alpn_protocols(["http/1.1"])
    return ctx


def oversized_block(bad):
    """A PEM CERTIFICATE block of 1,400 base64 lines (67,200 bytes, over sloptls's
    64 KiB certificate limit): skipped as too large when its base64 is valid; with
    `bad`, its final quartet is incomplete, which refuses the whole file at the END
    line, 1,402 (PR #123's maintainer review P3, through PR #127): 181.a's warning
    covers certificates SPAM cannot use, not a malformed encoding."""
    body = ["A" * 64] * 1400
    if bad:
        body[-1] = body[-1][:-1]
    return "-----BEGIN CERTIFICATE-----\n" + "\n".join(body) + "\n-----END CERTIFICATE-----\n"


def serve(directory, cert="server", tls12=False, alpn=True):
    server = httpfixture.RepoServer(directory, tls=context(cert, tls12, alpn) if cert else None)
    servers.append(server)
    return server


def wait_tls_settled(server, timeout=2.0):
    """Wait until the fixture's connection threads have counted every accepted
    TLS connection as a completed handshake or a refusal. `accepted` is
    incremented when a connection arrives, `handshakes`/`refused` only later in
    the connection's own thread (for a refusal, after handling the client's
    alert), which can be after `spam` has exited (issue #300). On a server whose
    connections are all refused this waits for `refused == accepted`."""
    deadline = time.monotonic() + timeout
    while server.accepted != server.handshakes + server.refused and time.monotonic() < deadline:
        time.sleep(0.01)
    assert server.accepted == server.handshakes + server.refused, \
        (server.port, server.accepted, server.handshakes, server.refused)


# ------------------------------------------------------------------ the suite
payload = (build / "bin/slophello").read_bytes()
made = subprocess.run([fixture, "key"], capture_output=True, timeout=10, check=True)
key = scratch / "key.pub"
key.write_bytes(made.stdout)
c = {"scratch": scratch, "build": build, "key": key, "fixture": fixture, "invoke": invoke, "cli": cli,
     "fault": fault, "env": env, "snapshot": snapshot, "ROOT": ROOT, "matrix": matrix, "root": root}
R = runpy.run_path(str(root / "scripts/tests/spam-repo-test.py"))
DAY = R["DAY"]


class Suite(R["Suite"]):
    """Stage 8 #9's test suite; with `server` set, every repository directory below
    the test base is given to spam as its URL on that server, and `repo add` of an
    https:// URL gets `--ca ca` unless the arguments name a CA file already. With
    `record`, every command's result is recorded for comparison across transports."""

    server = None
    ca = CA
    record = None

    def url(self, a):
        if self.server is not None and isinstance(a, Path) and a.is_dir() and self.base in a.parents:
            return f"{self.server.url}/{a.relative_to(self.base)}"
        return a

    def spam(self, state, *args, **kwargs):
        args = [self.url(a) for a in args]
        https = any(isinstance(a, str) and a.startswith("https://") for a in args)
        if args[:2] == ["repo", "add"] and https and "--ca" not in args:
            args += ["--ca", self.ca]
        result = super().spam(state, *args, **kwargs)
        if self.record is not None:
            self.record.append(self.outcome(state, args, result))
        return result

    def outcome(self, state, args, result):
        """What must be identical across transports: the command (repository
        locations as their directory names), its exit status, its error code, and
        the stored result fields of repo list and update."""
        def norm(a):
            text = str(a)
            for prefix in [f"{self.server.url}/" if self.server else None, f"{self.base}/"]:
                if prefix and text.startswith(prefix):
                    return "REPO:" + text[len(prefix):]
            if re.fullmatch("[0-9a-f]{64}", text):
                return "HEX"  # each transport's run publishes its own root files
            return "CA" if text == str(self.ca) else text
        shown = tuple(norm(a) for a in args if str(a) != "--ca" and str(a) != str(self.ca))
        out = {"args": shown, "status": result.returncode}
        if result.returncode != 0:
            try:
                out["code"] = json.loads(result.stderr)["error"]["code"]
            except (ValueError, KeyError, TypeError):
                out["code"] = "?"
        elif shown[:2] in (("repo", "list"), ("update",), ("repo", "update")) or shown[:1] == ("update",):
            rows = json.loads(result.stdout)
            out["rows"] = [(r["name"], r["status"], r["last_update"], r["reason"], r["versions"]) for r in rows]
        elif shown[:1] in (("list",),):
            out["names"] = sorted((p["name"], p["version"]) for p in json.loads(result.stdout))
        return out


s = Suite(c)
standard, add = R["standard"], R["add"]


def fault_error(result):
    return json.loads(result.stderr.decode().strip().splitlines()[-1])["error"]


def repositories(state):
    d = state / "repositories"
    return sorted(p.name for p in d.iterdir()) if d.exists() else []


def ca_files(state):
    return [n for n in repositories(state) if n.startswith("c-") and n.endswith(".pem")]


def no_plaintext():
    assert all(srv.plaintext == 0 for srv in servers), [(srv.port, srv.plaintext) for srv in servers]


# ------------------------------------------------------------------ basics
def basics():
    """An https:// repository through every consumer command."""
    directory, digest, packages = standard(s, "secure")
    server = serve(s.base)
    url = f"{server.url}/repo-secure"
    state = s.state("https-basic")
    added = s.value(state, "repo", "add", "secure", url, "--root-sha256", digest, "--ca", CA)
    row = added["repository"]
    ca_digest = hashlib.sha256(CA.read_bytes()).hexdigest()
    assert row["url"] == url and row["ca_sha256"] == ca_digest, row
    assert row["status"] == "ok" and row["packages"] == 3, row
    listed = json.loads((state / "repositories/list.json").read_text())
    entry = listed["repositories"][0]
    assert listed["format"] == 2 and entry["ca"]["sha256"] == ca_digest, listed
    stored = state / "repositories" / (entry["ca"]["file"] + ".pem")
    # The stored copy: exactly the given file's bytes, a plain single-link file of
    # the scope's owner and mode (the list's own mode).
    assert stored.read_bytes() == CA.read_bytes(), stored
    st, lst = stored.stat(), (state / "repositories/list.json").stat()
    assert st.st_nlink == 1 and st.st_uid == lst.st_uid and st.st_mode & 0o7777 == lst.st_mode & 0o7777, (oct(st.st_mode), oct(lst.st_mode))
    assert ca_files(state) == [stored.name]
    assert server.handshakes >= 5 and server.paths()[0] == "/repo-secure/metadata/root/1.json", server.paths()
    # Changing the CA file the user gave changes nothing: the stored copy is used.
    human = invoke(["repo", "list", "--root", state], add_root=False).stdout.decode()
    assert human.startswith(f"secure {url} (CA file sha256 {ca_digest}) ok"), human
    # Read-only commands use no network: no TLS connection reaches the server.
    server.clear()
    server.handshakes = 0
    assert [r["name"] for r in s.value(state, "repo", "list")] == ["secure"]
    assert [r["name"] for r in s.value(state, "search", "hello")["results"]] == ["hello"]
    assert s.value(state, "info", "hello")["version"] == "2.0.0"
    assert s.value(state, "check")["ok"]
    assert server.paths() == [] and server.handshakes == 0, server.paths()
    # Install a program and its dependency over HTTPS; run it. No server was
    # refused: install --json has an empty tls_warnings (owners' answer 184.b).
    installed = s.value(state, "install", "hello@1")
    assert installed["tls_warnings"] == [], installed
    assert s.names(state) == {("hello", "1.0.0"), ("libgreet", "1.0.0")}
    fetched = sorted(p for p in server.paths() if p.endswith(".slpkg"))
    assert fetched == ["/repo-secure/packages/hello-1.0.0.slpkg", "/repo-secure/packages/libgreet-1.0.0.slpkg"], fetched
    ran = subprocess.run([state / "profiles/default/current/tree/bin/hello"], capture_output=True, timeout=10)
    assert ran.returncode == 0 and b"Slopinux" in ran.stdout, ran
    s.value(state, "install", "hello")
    assert s.value(state, "current", "hello")["version"] == "2.0.0"
    assert [r["last_update"] for r in s.value(state, "update")] == ["ok"]
    # A cached install and the read-only commands work with the server stopped,
    # and with the CA file the user gave gone (the stored copy is not even parsed
    # by them).
    s.value(state, "remove", "hello@2.0.0")
    moved = CERTS / "ca.pem.away"
    CA.rename(moved)
    try:
        server.stop()
        s.value(state, "install", "hello@2")
        assert s.value(state, "repo", "list")[0]["status"] == "ok"
        assert s.value(state, "check")["ok"]
        error = s.error(state, "update")
        assert error["code"] == "repository" and f"127.0.0.1:{server.port}" in error["message"], error
        assert s.value(state, "repo", "list")[0]["last_update"] == "transport:root:net-connect"
    finally:
        moved.rename(CA)
    matrix.append("basics: add with --ca, stored copy and list entry, offline commands, install with a dependency, upgrade, cached install with the server and the given CA file gone")
    return directory, digest


def dns_name(digest):
    """A DNS name (resolved through the test hosts file by spam-fault)."""
    server = serve(s.base)
    url = f"https://repo.test:{server.port}/repo-secure"
    state = s.state("https-dns")
    out = invoke(["repo", "add", "secure", url, "--root-sha256", digest, "--ca", CA, "--json", "--root", state],
                 executable=fault, environment=dns, add_root=False)
    assert json.loads(out.stdout)["repository"]["url"] == url, out.stdout
    invoke(["install", "hello@1", "--json", "--root", state], executable=fault, environment=dns, add_root=False)
    assert s.names(state) == {("hello", "1.0.0"), ("libgreet", "1.0.0")}
    # The same server under a name its certificate does not list.
    state = s.state("https-dns-wrong")
    error = fault_error(invoke(["repo", "add", "secure", f"https://wrong.test:{server.port}/repo-secure", "--root-sha256",
                                digest, "--ca", CA, "--json", "--root", state], executable=fault, environment=dns,
                               add_root=False, status=1))
    assert error["code"] == "repository" and "does not match the host name" in error["message"], error
    assert not state.exists()
    matrix.append("DNS names: repo.test accepted, wrong.test refused (host name)")


# ------------------------------------------------------------------ refusals at repo add
def refusals(digest):
    """Every refusal at repo add creates nothing."""
    cases = [
        ("a server certificate from another CA", "untrusted", False, CA, 1, "repository", "unknown CA"),
        ("an expired server certificate", "expired", False, CA, 1, "repository", "has expired"),
        ("a server certificate not yet valid", "future", False, CA, 1, "repository", "not yet valid (check the system clock)"),
        ("a certificate for another name", "wrongname", False, CA, 1, "repository", "does not match the host name"),
        ("an expired CA in the CA file", "by-old-ca", False, CERTS / "old-ca.pem", 1, "repository", "CA certificate of the CA file has expired"),
        ("a TLS 1.2-only server", "server", True, CA, 1, "repository", "does not support TLS 1.3"),
        # D-117 T-3, owners' answer 138.a (through PR #127).
        ("a server that does not confirm ALPN http/1.1", "server", None, CA, 1, "repository",
         "did not agree to http/1.1 (ALPN)"),
    ]
    for what, cert, tls12, ca_file, status, code, text in cases:
        server = serve(s.base, cert, bool(tls12), alpn=tls12 is not None)
        state = s.state("refuse")
        error = s.error(state, "repo", "add", "secure", f"{server.url}/repo-secure", "--root-sha256", digest,
                        "--ca", ca_file, status=status)
        assert error["code"] == code and text in error["message"] and f"127.0.0.1:{server.port}" in error["message"], (what, error)
        assert not state.exists(), what
        assert server.paths() == [], (what, server.paths())  # no request was ever sent
        server.stop()
    server = serve(s.base)
    url = f"{server.url}/repo-secure"
    state = s.state("refuse")

    def refused(args, status, code, text, what):
        result = invoke([*map(str, args), "--json", "--root", state], add_root=False, status=status)
        error = json.loads(result.stderr)["error"]
        assert error["code"] == code and text in error["message"], (what, error)
        assert not state.exists(), what
    base = ["repo", "add", "secure", url, "--root-sha256", digest]
    refused(base, 2, "usage", "needs --ca FILE", "--ca missing")
    refused(["repo", "add", "web", "http://127.0.0.1:1/r", "--root-sha256", digest, "--ca", CA], 2, "usage",
            "--ca is only for an https://", "--ca with http://")
    refused(["repo", "add", "main", s.base / "repo-secure", "--root-sha256", digest, "--ca", CA], 2, "usage",
            "--ca is only for an https://", "--ca with a directory")
    refused(["repo", "list", "--ca", CA], 2, "usage", "--ca is only valid for repo add", "--ca with repo list")
    refused([*base, "--ca", CA, "--ca", CA], 2, "usage", "duplicate --ca", "--ca twice")
    refused([*base, "--ca", CA, "--mirror", "http://127.0.0.1:1/m"], 2, "usage", "must be an https:// URL",
            "an http:// mirror of an https:// repository")
    # Fix round 1 of PR #130 (R2): a host TLS cannot check a certificate for is
    # refused at the command line, naming it, as the URL and as a mirror.
    for host in ["127.000.000.001", "1.2.3.4.5", "0x7f.0.0.1"]:
        refused(["repo", "add", "secure", f"https://{host}/r", "--root-sha256", digest, "--ca", CA], 2, "usage",
                f"the host {host} ", f"https://{host}/r")
        refused([*base, "--ca", CA, "--mirror", f"https://{host}:9/m"], 2, "usage", f"the host {host} ",
                f"the mirror https://{host}:9/m")
    # Unsafe CA file paths and modes: the rules of a trusted --key file.
    unsafe = scratch / "unsafe"
    unsafe.mkdir(mode=0o700)
    (unsafe / "ca.pem").write_bytes(CA.read_bytes())
    os.chmod(unsafe / "ca.pem", 0o666)
    refused([*base, "--ca", unsafe / "ca.pem"], 1, "ca", "unsafe file owner or permissions", "a world-writable CA file")
    os.chmod(unsafe / "ca.pem", 0o644)
    open_dir = unsafe / "open"
    open_dir.mkdir(mode=0o777)
    os.chmod(open_dir, 0o777)
    (open_dir / "ca.pem").write_bytes(CA.read_bytes())
    refused([*base, "--ca", open_dir / "ca.pem"], 1, "ca", "unsafe", "a CA file in a world-writable directory")
    (unsafe / "link.pem").symlink_to(unsafe / "ca.pem")
    refused([*base, "--ca", unsafe / "link.pem"], 1, "ca", "cannot be used", "a symbolic link as the CA file")
    (unsafe / "dirlink").symlink_to(unsafe)
    refused([*base, "--ca", unsafe / "dirlink/ca.pem"], 1, "ca", "cannot be used", "a symbolic link in the CA file's path")
    os.link(unsafe / "ca.pem", unsafe / "hard.pem")
    refused([*base, "--ca", unsafe / "hard.pem"], 1, "ca", "single-link", "a hard-linked CA file")
    refused([*base, "--ca", unsafe], 1, "ca", "cannot be used", "a directory as the CA file")
    refused([*base, "--ca", unsafe / "missing.pem"], 1, "ca", "no such file", "a missing CA file")
    big = unsafe / "big.pem"
    big.write_bytes(b"#" * (4 * 1024 * 1024 + 1))
    refused([*base, "--ca", big], 1, "ca", "4 MiB", "a CA file above 4 MiB")
    # Files sloptls refuses as a whole, naming the line (D-115).
    lines = CA.read_text().splitlines()
    for name, text, expect in [
        ("garbage.pem", "\n".join(lines[:3] + ["!!!!"] + lines[3:]) + "\n", "line 4: invalid base64"),
        ("key.pem", (CERTS / "ca.key").read_text(), "line 1: trust-anchor file contains a private key"),
        ("empty.pem", "no certificate here\n", "contains no certificate"),
        ("only-bad.pem", "-----BEGIN CERTIFICATE-----\nMAMCAQA=\n-----END CERTIFICATE-----\n",
         "no certificate in the trust-anchor file can be used"),
        ("only-zero.pem", (CERTS / "zero.pem").read_text(), "no certificate in the trust-anchor file can be used"),
        ("oversized-bad.pem", oversized_block(True) + CA.read_text(), "line 1402: invalid base64"),
    ]:
        f = unsafe / name
        f.write_text(text)
        os.chmod(f, 0o644)
        refused([*base, "--ca", f], 1, "ca", expect, name)
    assert server.paths() == [] and server.accepted == 0, server.paths()
    matrix.append("refusals at repo add: another CA, expired, not yet valid, wrong name, expired CA, TLS 1.2, no ALPN; "
                  "--ca missing (no connection), twice, with http:// or a directory, mixed mirrors; 3 hosts TLS cannot check "
                  "(URL and mirror); 8 unsafe paths; "
                  "6 unusable files with lines (one an oversized block with a broken final quartet)")


def mirror_moves(digest):
    """Owners' answer of 2026-12-07: a refused certificate fails that server only;
    the next is tried (one connection to the refused server per file, a warning
    naming it); when every server is refused, each one's own error is shown.
    With owners' answer 170.b (PR #129, 2026-12-11) the main URL whose certificate
    is refused is down: a metadata fetch then fails with the refusal and no mirror
    is asked. So the moving is shown among the mirrors: the main URL answers every
    file with a 404 (it is not down, so the mirrors are asked), the first mirror's
    certificate is refused and the second mirror serves. Archives at install are
    not under 170.b: they are asked of the main URL, then each mirror."""
    good = serve(s.base)
    empty_dir = s.base / "empty-main"
    empty_dir.mkdir(exist_ok=True)
    empty = serve(empty_dir)
    for cert, text in [("untrusted", "unknown CA"), ("expired", "has expired"), ("future", "not yet valid"),
                       ("wrongname", "does not match the host name")]:
        bad = serve(s.base, cert)
        # 170.b: the main URL refused is down; the mirror is not asked, nothing added.
        state = s.state("move-main")
        error = s.error(state, "repo", "add", "secure", f"{bad.url}/repo-secure", "--root-sha256", digest,
                        "--ca", CA, "--mirror", f"{good.url}/repo-secure")
        assert f"127.0.0.1:{bad.port}" in error["message"] and text in error["message"] \
            and "mirrors are not asked while the main address is down" in error["message"], (cert, error)
        assert good.paths() == [] and bad.paths() == [] and not state.exists(), (cert, good.paths())
        wait_tls_settled(bad)
        bad.accepted = bad.refused = 0
        state = s.state("move")
        mirrors = ["--mirror", f"{bad.url}/repo-secure", "--mirror", f"{good.url}/repo-secure"]
        added = s.value(state, "repo", "add", "secure", f"{empty.url}/repo-secure", "--root-sha256", digest,
                        "--ca", CA, *mirrors)
        warnings = added["tls_warnings"]
        assert any(f"127.0.0.1:{bad.port}" in w and text in w for w in warnings), (cert, added)
        wait_tls_settled(bad)
        assert bad.paths() == [] and bad.handshakes == 0 and bad.accepted == bad.refused >= 1, (cert, bad.accepted, bad.refused)
        # One connection to the refused server per file fetched (the first try).
        files = len([p for p in good.paths()])
        wait_tls_settled(bad)
        assert bad.accepted == files, (cert, bad.accepted, files, good.paths())
        assert added["repository"]["last_update"] == "ok", added
        # Fix round 1 of PR #130 (R3): one warning per server and reason per
        # command, in --json and in text, however many files the server failed.
        assert files > 1 and len(warnings) == 1, (cert, files, warnings)
        if cert == "untrusted":
            again = s.state("move-text")
            shown = invoke(["repo", "add", "secure", f"{empty.url}/repo-secure", "--root-sha256", digest, "--ca", CA,
                            *mirrors, "--root", again], add_root=False)
            lines = [l for l in shown.stdout.decode().splitlines() + shown.stderr.decode().splitlines() if "warning:" in l]
            assert len(lines) == 1 and f"127.0.0.1:{bad.port}" in lines[0], lines
        wait_tls_settled(bad)
        bad.accepted = bad.refused = 0
        good.clear()
        [row] = s.value(state, "update")
        updated = len(good.paths())
        assert row["last_update"] == "ok" and len(row["tls_warnings"]) == 1 and updated >= 1, (cert, row, good.paths())
        wait_tls_settled(bad)
        assert bad.accepted == updated, (cert, bad.accepted, updated)
        wait_tls_settled(bad)
        bad.accepted = bad.refused = 0
        good.clear()
        shown = invoke(["update", "--root", state], add_root=False)
        lines = [l for l in shown.stdout.decode().splitlines() + shown.stderr.decode().splitlines() if "warning:" in l]
        assert len(lines) == 1 and f"127.0.0.1:{bad.port}" in lines[0], (cert, lines)
        # An install moves on the same way: the main URL's 404, the refused
        # mirror, then the serving one.
        bad.clear()
        wait_tls_settled(bad)
        bad.accepted = bad.refused = 0
        good.clear()
        result = invoke(["install", "hello@1", "--root", state], add_root=False)
        assert b"warning:" in result.stderr and text.encode() in result.stderr, (cert, result.stderr)
        # R3: two archives failed on the refused server, one warning.
        assert result.stderr.count(b"warning:") == 1, (cert, result.stderr)
        wait_tls_settled(bad)
        assert bad.accepted == 2 and sorted(good.paths()) == ["/repo-secure/packages/hello-1.0.0.slpkg",
                                                              "/repo-secure/packages/libgreet-1.0.0.slpkg"], (bad.accepted, good.paths())
        # Owners' answer 184.b: install --json carries the same warnings as the
        # text output, in tls_warnings ("REPOSITORY: server: reason"), one per
        # server and reason; standard error has no warning lines then.
        js = s.state("move-json")
        s.value(js, "repo", "add", "secure", f"{empty.url}/repo-secure", "--root-sha256", digest, "--ca", CA, *mirrors)
        result = invoke(["install", "hello@1", "--json", "--root", js], add_root=False)
        installed = json.loads(result.stdout)
        warned = installed["tls_warnings"]
        assert len(warned) == 1 and warned[0].startswith(f"secure: 127.0.0.1:{bad.port}: ") and text in warned[0] \
            and warned[0].endswith("(another server was used)"), (cert, installed)
        assert b"warning:" not in result.stderr, (cert, result.stderr)
        bad.stop()
        good.clear()
    # PR #127 (D-119, the maintainer's P2): a server whose certificate was refused is
    # not contacted again for the same file, also through a later mirror on it. Two
    # mirrors on the refused server: one connection to it per file, not two (the
    # pinned root aside, below); the skipped mirror is a failure with the same
    # refusal, so still one warning for the server (184.b); its class is the
    # refusal's (187.a).
    bad = serve(s.base, "untrusted")
    twice = ["--mirror", f"{bad.url}/repo-secure", "--mirror", f"{bad.url}/other", "--mirror", f"{good.url}/repo-secure"]
    good.clear()
    state = s.state("move-same-server")
    added = s.value(state, "repo", "add", "secure", f"{empty.url}/repo-secure", "--root-sha256", digest, "--ca", CA, *twice)
    files = len(good.paths())
    # One connection per file, except the pinned root: SPAM asks each server for it
    # in a download run of its own (to check each answer against the pin), and the
    # library's memory is per run's job, so the second mirror on the refused server
    # is asked once more there (D-120 S, the agent's choice awaiting the owners).
    wait_tls_settled(bad)
    assert added["repository"]["last_update"] == "ok" and files > 1 and bad.accepted == files + 1, \
        (bad.accepted, files, good.paths())
    assert len(added["tls_warnings"]) == 1 and f"127.0.0.1:{bad.port}: unknown CA" in added["tls_warnings"][0], added
    wait_tls_settled(bad)
    bad.accepted = bad.refused = 0
    good.clear()
    result = invoke(["install", "hello@1", "--json", "--root", state], add_root=False)
    warned = json.loads(result.stdout)["tls_warnings"]
    wait_tls_settled(bad)
    assert bad.accepted == 2 and len(warned) == 1 and warned[0].startswith(f"secure: 127.0.0.1:{bad.port}: "), \
        (bad.accepted, warned)
    bad.stop()
    # Every server refused: the add fails naming each server's own reason. The
    # main URL answers the root file with one over its bound (an answer, so it is
    # not down, and no 404, which would end the search for the pinned root as
    # "missing"), so both refused mirrors are asked.
    a, b = serve(s.base, "untrusted"), serve(s.base, "expired")
    big = serve(s.base)
    big.rule("/repo-secure/metadata/root/", "endless")
    state = s.state("move-all")
    error = s.error(state, "repo", "add", "secure", f"{big.url}/repo-secure", "--root-sha256", digest, "--ca", CA,
                    "--mirror", f"{a.url}/repo-secure", "--mirror", f"{b.url}/repo-secure")
    assert error["code"] == "repository" and f"127.0.0.1:{a.port}: unknown CA" in error["message"] \
        and f"127.0.0.1:{b.port}: the server's certificate has expired" in error["message"], error
    assert not state.exists() and a.paths() == [] and b.paths() == []
    matrix.append("refused certificate of the main URL: down, the mirror not asked (170.b, 4 classes); refused "
                  "certificate of a mirror moves to the next mirror (4 classes, add, update and install, one connection "
                  "per file, one warning per server and reason per command in text and --json, install --json's "
                  "tls_warnings by 184.b); two mirrors on one refused server: one connection per file, one warning "
                  "(PR #127); every server refused "
                  "lists each one's error")


def refused_redirect(digest):
    """Issue #194: two configured mirrors redirect to the same second name whose
    certificate is from another CA; the good mirror after them serves every file.
    The warning and its one-per-refused-server dedup key must name the redirect
    target, not either configured mirror, in repo add, update and install --json."""
    empty_dir = s.base / "empty-redirect"
    empty_dir.mkdir(exist_ok=True)
    main, redirector, redirector2, good = serve(empty_dir), serve(s.base), serve(s.base), serve(s.base)
    # `server2` is signed by other-ca for DNS:repo2.test, which the test hosts
    # file resolves to 127.0.0.1.
    wrong = serve(s.base, "server2")
    location = f"https://repo2.test:{wrong.port}/repo-secure/repository.json"
    redirector.rule("/repo-secure/", "redirect", location)
    redirector2.rule("/repo-secure/", "redirect", location)
    target = f"repo2.test:{wrong.port}"
    allowed = f"https://{target}/repo-secure"
    mirrors = ["--mirror", f"{redirector.url}/repo-secure", "--mirror", f"{redirector2.url}/repo-secure",
               "--mirror", f"{good.url}/repo-secure", "--mirror", allowed]
    configured = [f"127.0.0.1:{redirector.port}", f"127.0.0.1:{redirector2.port}"]
    for i, (server, source) in enumerate(zip((redirector, redirector2), configured)):
        failure = s.error(s.state(f"redirect-only-{i}"), "repo", "add", "secure", f"{server.url}/repo-secure",
                          "--root-sha256", digest, "--ca", CA, "--mirror", allowed, executable=fault, environment=dns)
        assert f"{target} (redirected from {source})" in failure["message"], failure
    state = s.state("refused-redirect")
    added = s.value(state, "repo", "add", "secure", f"{main.url}/repo-secure", "--root-sha256", digest,
                    "--ca", CA, *mirrors, executable=fault, environment=dns)
    warnings = added["tls_warnings"]
    assert len(warnings) == 1 and warnings[0].startswith(f"{target}: ") and "unknown CA" in warnings[0] \
        and all(c not in warnings[0] for c in configured), (warnings, target, configured)
    wait_tls_settled(wrong)
    assert wrong.accepted >= 1 and wrong.handshakes == 0 and good.paths(), (wrong.accepted, wrong.handshakes, good.paths())
    update = s.value(state, "update", executable=fault, environment=dns)
    warned = update[0]["tls_warnings"]
    assert len(warned) == 1 and warned[0].startswith(f"{target}: ") and "unknown CA" in warned[0] \
        and all(c not in warned[0] for c in configured), (update, target, configured)
    shown = invoke(["update", "--root", state], executable=fault, environment=dns, add_root=False)
    lines = [l for l in shown.stdout.decode().splitlines() + shown.stderr.decode().splitlines() if "warning:" in l]
    assert len(lines) == 1 and target in lines[0] and all(c not in lines[0] for c in configured), (lines, target, configured)
    installed = s.value(state, "install", "hello@1", executable=fault, environment=dns)
    warned = installed["tls_warnings"]
    assert len(warned) == 1 and warned[0].startswith(f"secure: {target}: ") and "unknown CA" in warned[0] \
        and all(c not in warned[0] for c in configured), (installed, target, configured)
    matrix.append("issue #194: two mirrors redirecting to the same name with a certificate from another CA name "
                  "the redirect target in repo add, update (text and --json) and install --json warnings, one per refused server")


def skipped_certificates(digest):
    """A CA file with a certificate sloptls skips: warnings at repo add naming the
    file and line; the stored copy is the whole file; later commands are silent
    about it (the warning was given once, D-120)."""
    server = serve(s.base)
    bundle = scratch / "bundle.pem"
    bundle.write_text((CERTS / "zero.pem").read_text() + CA.read_text())
    os.chmod(bundle, 0o644)
    state = s.state("skipped")
    result = invoke(["repo", "add", "secure", f"{server.url}/repo-secure", "--root-sha256", digest, "--ca", bundle,
                     "--root", state], add_root=False)
    human = result.stdout.decode()
    assert f"warning: {bundle}:1: certificate skipped: " in human, human
    state2 = s.state("skipped-json")
    added = s.value(state2, "repo", "add", "secure", f"{server.url}/repo-secure", "--root-sha256", digest, "--ca", bundle)
    assert len(added["ca_skipped"]) == 1 and added["ca_skipped"][0].startswith(f"{bundle}:1: certificate skipped:"), added
    [stored] = ca_files(state)
    assert (state / "repositories" / stored).read_bytes() == bundle.read_bytes()
    out = invoke(["update", "--root", state], add_root=False)
    assert b"skipped" not in out.stdout + out.stderr, out
    matrix.append("a CA file with a skipped certificate: warning FILE:LINE at add, silent later; no usable certificate refused")


# ------------------------------------------------------------------ transfers
def transfers(digest):
    """Mirrors (all https://), resume, redirects, parallel downloads."""
    fresh_dir = s.base / "secure-mirrors"
    if fresh_dir.exists():
        shutil.rmtree(fresh_dir)
    lib = s.archive("libgreet", "1.0.0", path="lib/greet", description="Greeting library")
    hello = s.archive("hello", "1.0.0", dependency="libgreet", description="Says Hello")
    pk = [(lib, "packages/libgreet.slpkg"), (hello, "packages/hello.slpkg")]
    anchor = s.publish(fresh_dir, "mir", roots=[s.root()], packages=pk)["1"]
    primary, mirror1, mirror2 = serve(fresh_dir), serve(fresh_dir), serve(fresh_dir)
    st = s.state("https-mirrors")
    added = s.value(st, "repo", "add", "mir", primary.url, "--root-sha256", anchor, "--ca", CA,
                    "--mirror", mirror1.url, "--mirror", mirror2.url)
    assert added["repository"]["mirrors"] == [mirror1.url + "/", mirror2.url + "/"], added
    # A dead primary: the first mirror serves everything, over TLS.
    primary.stop()
    s.value(st, "install", "hello")
    assert sorted(mirror1.paths()) == ["/packages/hello.slpkg", "/packages/libgreet.slpkg"], mirror1.paths()
    s.value(st, "remove", "hello@1.0.0")
    s.value(st, "autoremove")
    shutil.rmtree(st / "cache")
    # A cut on mirror 1 without close_notify: mirror 2 continues with Range.
    mirror1.clear()
    mirror2.clear()
    mirror1.rule("/packages/hello", "truncate", 700)
    s.value(st, "install", "hello")
    ranged = [r[1].get("range") for r in mirror2.requests() if r[0] == "/packages/hello.slpkg"]
    assert ranged == ["bytes=700-"], mirror2.requests()
    s.value(st, "remove", "hello@1.0.0")
    s.value(st, "autoremove")
    shutil.rmtree(st / "cache")
    # A wrong archive on every server: untrusted.
    mirror1.clear()
    mirror2.clear()
    mirror1.rule("/packages/hello", "tamper")
    mirror2.rule("/packages/hello", "tamper")
    before = snapshot(st)
    error = s.error(st, "install", "hello")
    assert error["code"] == "untrusted" and "SHA-256 differs" in error["message"], error
    assert snapshot(st) == before
    matrix.append("https mirrors: dead primary, resume with Range after a cut without close_notify, tampered on every server")
    # Redirects: https -> https to another name with a certificate for it.
    second = serve(fresh_dir, "second")
    target = serve(fresh_dir)
    sr = s.state("https-redirect")
    invoke(["repo", "add", "mir", target.url, "--root-sha256", anchor, "--ca", CA, "--json", "--root", sr],
           executable=fault, environment=dns, add_root=False)
    s.publish(fresh_dir, "mir", packages=pk, version=2)
    target.clear()
    # A valid certificate alone does not authorize this redirect.
    mirror = f"https://second.test:{second.port}"
    target.rule("/repository.json", "redirect", mirror + "/repository.json", times=1)
    error = fault_error(invoke(["update", "--json", "--root", sr], executable=fault, environment=dns, add_root=False, status=1))
    assert "unconfigured origin" in error["message"] and second.accepted == 0, (error, second.accepted)
    # Same port and resolved address as the primary, but a different host.
    target.rule("/repository.json", "redirect", f"https://second.test:{target.port}/other", times=1)
    error = fault_error(invoke(["update", "--json", "--root", sr], executable=fault, environment=dns, add_root=False, status=1))
    assert "unconfigured origin" in error["message"] and "/other" not in target.paths(), (error, target.paths())
    s.value(sr, "repo", "set-mirrors", "mir", "--mirror", mirror)
    target.rule("/repository.json", "redirect", f"https://second.test:{second.port}/repository.json", times=1)
    out = json.loads(invoke(["update", "--json", "--root", sr], executable=fault, environment=dns, add_root=False).stdout)
    assert out[0]["last_update"] == "ok" and second.paths() == ["/repository.json"], (out, second.paths())
    s.value(sr, "repo", "set-mirrors", "mir")
    # https -> http on the same server: refused as a downgrade; trusted state kept.
    s.publish(fresh_dir, "mir", packages=pk, version=3)
    target.clear()
    target.rule("/repository.json", "http-redirect")
    error = fault_error(invoke(["update", "--json", "--root", sr], executable=fault, environment=dns, add_root=False, status=1))
    row = s.value(sr, "repo", "list")[0]
    assert row["last_update"] == "transport:timestamp:net-tls-downgrade" and row["versions"]["timestamp"] == 2, (error, row)
    assert "https:// to http://" in error["message"], error
    # A multi-hop chain https -> https (another name) -> http: refused on the last
    # hop; the plain server is never contacted.
    plain_hop = serve(fresh_dir, None)
    target.clear()
    second.clear()
    s.value(sr, "repo", "set-mirrors", "mir", "--mirror", mirror)
    target.rule("/repository.json", "redirect", mirror + "/hop", times=2)
    second.rule("/hop", "redirect", f"{plain_hop.url}/repository.json", times=2)
    # Also refuse a downgrade when trying the configured mirror directly.
    second.rule("/repository.json", "redirect", f"{plain_hop.url}/repository.json", times=1)
    error = fault_error(invoke(["update", "--json", "--root", sr], executable=fault, environment=dns, add_root=False, status=1))
    row = s.value(sr, "repo", "list")[0]
    assert row["last_update"] == "transport:timestamp:net-tls-downgrade" and row["versions"]["timestamp"] == 2, (error, row)
    assert plain_hop.accepted == 0 and second.paths() == ["/hop", "/repository.json"], (plain_hop.accepted, second.paths())
    # The next attempt can use the healthy HTTPS mirror, never the HTTP target.
    second_before = len(second.paths())
    updated = json.loads(invoke(["update", "--json", "--root", sr], executable=fault, environment=dns, add_root=False).stdout)
    assert updated[0]["versions"]["timestamp"] == 3, updated
    assert second.paths()[second_before:second_before + 2] == ["/hop", "/repository.json"], second.paths()
    assert plain_hop.accepted == 0, plain_hop.accepted
    # An HTTP repository has no CA file. An unconfigured HTTPS origin
    # must still fail only this server, before any connection (#216).
    plain = serve(fresh_dir, None)
    fallback = serve(fresh_dir, None)
    outside = serve(fresh_dir)
    sp = s.state("http-to-https")
    s.value(sp, "repo", "add", "mir", plain.url, "--root-sha256", anchor, "--mirror", fallback.url)
    fallback.clear()
    plain.rule("/repository.json", "redirect", f"{outside.url}/repository.json")
    s.value(sp, "update")
    assert fallback.paths() == ["/repository.json"] and outside.accepted == 0, (fallback.paths(), outside.accepted)
    s.value(sp, "repo", "set-mirrors", "mir")
    s.error(sp, "update")
    assert s.value(sp, "repo", "list")[0]["last_update"] == "transport:timestamp:net-redirect-origin"
    assert outside.accepted == 0, outside.accepted
    target.clear()
    matrix.append("redirects: https -> https to another name, https -> http refused on one and on a multi-hop chain "
                  "(net-tls-downgrade, plain server never contacted), http -> https refused with mirror fallback")
    # Parallel downloads: 10 archives, at most 5 at once.
    d = s.base / "secure-wide"
    if d.exists():
        shutil.rmtree(d)
    libs = [(s.archive(f"lib{i}", "1.0.0", path=f"lib/l{i}", description=f"Library {i}"), f"p/lib{i}.slpkg") for i in range(9)]
    meta = s.archive("meta", "1.0.0", dependency=";".join(f"lib{i}" for i in range(9)), description="All")
    roots = s.publish(d, "wide", roots=[s.root()], packages=[*libs, (meta, "p/meta.slpkg")])
    wide = serve(d)
    sw = s.state("https-parallel")
    s.value(sw, "repo", "add", "wide", wide.url, "--root-sha256", roots["1"], "--ca", CA)
    wide.clear()
    wide.rule("/p/", "delay", 0.6)
    s.value(sw, "install", "meta")
    assert len(s.names(sw)) == 10 and 1 < wide.peak <= 5, wide.peak
    matrix.append(f"parallel downloads over TLS: 10 archives, peak {wide.peak} of at most 5")


# ------------------------------------------------------------------ server rules over TLS
def server_rules():
    """D-118's server rules over https://: a stale copy on the first server moves
    the update to the next; the first server's 404 for the next root is final; no
    archive download starts after one failed; a cached archive that fails its
    check is deleted and fetched again."""
    f_dir, s_dir = s.base / "rules-fresh", s.base / "rules-stale"
    for d in (f_dir, s_dir):
        if d.exists():
            shutil.rmtree(d)
    lib = s.archive("libgreet", "1.0.0", path="lib/greet", description="Greeting library")
    hello = s.archive("hello", "1.0.0", dependency="libgreet", description="Says Hello")
    pk = [(lib, "packages/libgreet.slpkg"), (hello, "packages/hello.slpkg")]
    anchor = s.publish(f_dir, "rules", roots=[s.root()], packages=pk)["1"]
    shutil.copytree(f_dir, s_dir)  # release 1
    s.publish(f_dir, "rules", packages=pk, version=2)
    a, b = serve(f_dir), serve(f_dir)
    st = s.state("https-rules")
    s.value(st, "repo", "add", "rules", a.url, "--root-sha256", anchor, "--ca", CA, "--mirror", b.url)
    assert s.value(st, "repo", "list")[0]["versions"]["timestamp"] == 2
    # The first server turns stale (release 1): refused as a rollback, the update
    # moves to the next server, which has release 3.
    a.root = os.path.realpath(s_dir)
    s.publish(f_dir, "rules", packages=pk, version=3)
    b.clear()
    rows = s.value(st, "update")
    assert rows[0]["last_update"] == "ok" and rows[0]["versions"]["timestamp"] == 3, rows
    assert "/repository.json" in b.paths(), b.paths()
    # The first server's 404 for the next root is final: root 2 exists on the
    # mirror, but is not looked for there.
    a.root = os.path.realpath(f_dir)
    s.publish(f_dir, "rules", roots=[s.root(2)], packages=pk, version=4)
    a.clear()
    b.clear()
    a.rule("/metadata/root/2.json", "status", 404)
    rows = s.value(st, "update")
    assert rows[0]["last_update"] == "ok" and rows[0]["versions"]["root"] == 1 and rows[0]["versions"]["timestamp"] == 4, rows
    assert "/metadata/root/2.json" not in b.paths(), b.paths()
    a.clear()
    rows = s.value(st, "update")
    assert rows[0]["versions"]["root"] == 2, rows
    # A stale cached archive: deleted and fetched again over TLS.
    s.value(st, "install", "hello")
    s.value(st, "remove", "hello@1.0.0")
    cached = st / "cache" / (hashlib.sha256(hello.read_bytes()).hexdigest() + ".slpkg")
    data = cached.read_bytes()
    cached.write_bytes(data[:-1] + bytes([data[-1] ^ 1]))
    a.clear()
    s.value(st, "install", "hello")
    assert "/packages/hello.slpkg" in a.paths() and cached.read_bytes() == data, a.paths()
    # No archive download starts after one failed (one at a time here).
    d = s.base / "rules-wide"
    if d.exists():
        shutil.rmtree(d)
    libs = [(s.archive(f"lib{i}", "1.0.0", path=f"lib/l{i}", description=f"Library {i}"), f"p/lib{i}.slpkg") for i in range(4)]
    meta = s.archive("meta", "1.0.0", dependency=";".join(f"lib{i}" for i in range(4)), description="All")
    roots = s.publish(d, "wide", roots=[s.root()], packages=[*libs, (meta, "p/meta.slpkg")])
    w = serve(d)
    sw = s.state("https-stop")
    s.value(sw, "repo", "add", "wide", w.url, "--root-sha256", roots["1"], "--ca", CA)
    w.clear()
    w.rule("/p/", "status", 500)
    one = dict(env, SPAM_TEST_CONCURRENCY="1")
    error = fault_error(s.spam(sw, "install", "meta", executable=fault, environment=one, status=1))
    archives = [p for p in w.paths() if p.startswith("/p/")]
    assert error["code"] == "fetch" and len(archives) == 1, (error, archives)
    matrix.append("server rules over TLS: stale first server moves on, first server's root 404 final, "
                  "stale cached archive fetched again, no download after a failed one")


# ------------------------------------------------------------------ lifecycle
def lifecycle(digest):
    """remove keeps the trusted state and deletes the CA copy; add again resumes
    with only the new CA file; set-mirrors with https:// and its refusals."""
    a, b = serve(s.base), serve(s.base)
    st = s.state("https-lifecycle")
    s.value(st, "repo", "add", "secure", f"{a.url}/repo-secure", "--root-sha256", digest, "--ca", CA)
    [old_ca] = ca_files(st)
    removed = s.value(st, "repo", "remove", "secure")
    assert removed["retained"] and ca_files(st) == [], (removed, repositories(st))
    human = invoke(["repo", "list", "--root", st], add_root=False).stdout.decode()
    assert "secure" not in human, human
    # Add again: the same name and root fingerprint resume; the CA file is the one
    # given now (another file with the same certificate here), under a new name.
    again = scratch / "ca-again.pem"
    again.write_bytes(CA.read_bytes() + b"\n# the same CA, given again\n")
    os.chmod(again, 0o644)
    added = s.value(st, "repo", "add", "secure", f"{a.url}/repo-secure", "--root-sha256", digest, "--ca", again)
    [new_ca] = ca_files(st)
    assert added["resumed"] and new_ca != old_ca, added
    assert added["repository"]["ca_sha256"] == hashlib.sha256(again.read_bytes()).hexdigest(), added
    # set-mirrors: https:// mirrors are accepted, an http:// one is refused, and so
    # is a mix; the trusted state and the CA file stay.
    before = s.value(st, "repo", "list")[0]
    out = s.value(st, "repo", "set-mirrors", "secure", "--mirror", f"{b.url}/repo-secure")
    assert out["repository"]["mirrors"] == [f"{b.url}/repo-secure"] and out["repository"]["versions"] == before["versions"], out
    assert ca_files(st) == [new_ca]
    a.stop()
    b.clear()
    s.value(st, "install", "hello@1")
    assert "/repo-secure/packages/hello-1.0.0.slpkg" in b.paths(), b.paths()
    snap = snapshot(st / "repositories")
    error = s.error(st, "repo", "set-mirrors", "secure", "--mirror", "http://127.0.0.1:1/r")
    assert error["code"] == "invalid" and "may not mix" in error["message"], error
    error = s.error(st, "repo", "set-mirrors", "secure", "--mirror", "http://127.0.0.1:1/r", "--mirror", f"{b.url}/x", status=2)
    assert error["code"] == "usage" and "may not mix" in error["message"], error
    # Fix round 1 of PR #130 (R2): a mirror host TLS cannot check a certificate
    # for is refused, naming it, and nothing is stored.
    for host in ["127.000.000.001", "1.2.3.4.5", "0x7f.0.0.1"]:
        error = s.error(st, "repo", "set-mirrors", "secure", "--mirror", f"https://{host}:9/m", status=2)
        assert error["code"] == "usage" and f"the host {host} " in error["message"], error
    assert snapshot(st / "repositories") == snap
    # repo remove --forget (owners' answer 166.b, from #124 through the base):
    # the configured https:// repository goes with its trusted state and its CA
    # copy, and the text says so as plain remove does; nothing of it is left.
    gone = invoke(["repo", "remove", "--forget", "secure", "--root", st], add_root=False).stdout.decode()
    listed = json.loads((st / "repositories/list.json").read_text())
    assert listed["repositories"] == [] and listed["retained"] == [], listed
    assert [n for n in repositories(st) if n != "list.json"] == [], repositories(st)
    assert "removed and forgotten" in gone and "its stored CA file is deleted" in gone, gone
    matrix.append("remove keeps the state and deletes the CA copy; add again resumes with the new CA file; "
                  "set-mirrors https:// accepted, http://, mixes and 3 hosts TLS cannot check refused; "
                  "remove --forget deletes the CA copy with the state")


# ------------------------------------------------------------------ owners: repo set-ca
def set_ca(digest):
    """Owners' answer 178.b (2026-12-11): `spam repo set-ca NAME FILE` replaces an
    https:// repository's CA file. The file is read as at `repo add --ca` (path
    rules, 4 MiB, a file with no usable certificate refused, skipped certificates
    warned about once, at this command); its bytes become the new stored copy
    (scope file mode, list entry {file, sha256}) in one list commit, and the old
    copy is deleted after the commit. The agent's conservative readings,
    awaiting the owners: no connection is made, the trusted state and the last
    update's result stay as they were (the next update uses the new file), only
    an https:// repository has a CA file to replace, --dry-run is refused like
    for every repository command, a damaged stored copy is replaced too."""
    server = serve(s.base)
    url = f"{server.url}/repo-secure"
    st = s.state("https-set-ca")
    s.value(st, "repo", "add", "secure", url, "--root-sha256", digest, "--ca", CA)
    [old_ca] = ca_files(st)
    # The server moves to a certificate of another CA: the update is refused.
    server.tls = context("untrusted")
    [row] = s.value(st, "update", status=1)
    assert row["last_update"] == "transport:root:net-tls-unknown-ca", row
    before = s.value(st, "repo", "list")[0]
    state_before = json.loads((st / "repositories/list.json").read_text())["repositories"][0]
    server.clear()
    wait_tls_settled(server)
    server.handshakes = server.accepted = server.refused = 0
    changed = s.value(st, "repo", "set-ca", "secure", CA2)
    new_digest = hashlib.sha256(CA2.read_bytes()).hexdigest()
    assert changed["ok"] and changed["changed"] and changed["ca_skipped"] == [], changed
    assert changed["repository"]["ca_sha256"] == new_digest, changed
    # Nothing but the CA file changed: no connection, same trusted state, same
    # last result.
    assert server.handshakes == 0 and server.accepted == 0 and server.paths() == [], server.paths()
    after = s.value(st, "repo", "list")[0]
    for k in ["url", "mirrors", "root_sha256", "versions", "last_update", "reason", "checked"]:
        assert after[k] == before[k], (k, before, after)
    entry = json.loads((st / "repositories/list.json").read_text())["repositories"][0]
    assert entry["state"] == state_before["state"] and entry["state_sha256"] == state_before["state_sha256"], entry
    assert entry["ca"]["sha256"] == new_digest and entry["ca"]["file"] + ".pem" != old_ca, entry
    [new_ca] = ca_files(st)
    stored = st / "repositories" / new_ca
    assert stored.read_bytes() == CA2.read_bytes() and new_ca == entry["ca"]["file"] + ".pem", new_ca
    assert stored.stat().st_mode & 0o7777 == (st / "repositories/list.json").stat().st_mode & 0o7777
    assert not (st / "repositories" / old_ca).exists()
    # The next update uses it.
    [row] = s.value(st, "update")
    assert row["last_update"] == "ok" and row["tls_warnings"] == [], row
    # The text output.
    shown = invoke(["repo", "set-ca", "secure", CA2, "--root", st], add_root=False).stdout.decode()
    assert shown.startswith("CA file of repository secure replaced: ") and "next update" in shown, shown
    # Skipped certificates: a warning at this command, ca_skipped in --json.
    mixed = scratch / "set-ca-mixed.pem"
    mixed.write_bytes((CERTS / "zero.pem").read_bytes() + CA2.read_bytes())
    os.chmod(mixed, 0o644)
    out = s.value(st, "repo", "set-ca", "secure", mixed)
    assert len(out["ca_skipped"]) == 1 and out["ca_skipped"][0].startswith(f"{mixed}:1: certificate skipped"), out
    shown = invoke(["repo", "set-ca", "secure", mixed, "--root", st], add_root=False)
    lines = [l for l in shown.stdout.decode().splitlines() + shown.stderr.decode().splitlines() if l.startswith("warning:")]
    assert len(lines) == 1 and "certificate skipped" in lines[0], lines
    s.value(st, "repo", "set-ca", "secure", CA2)
    assert len(ca_files(st)) == 1
    # Refusals: nothing changes.
    snap = snapshot(st / "repositories")
    empty = scratch / "set-ca-empty.pem"
    empty.write_bytes(b"# no certificate here\n")
    os.chmod(empty, 0o644)
    error = s.error(st, "repo", "set-ca", "secure", empty)
    assert error["code"] == "ca" and "no certificate" in error["message"], error
    # An oversized block: skipped with a warning when its base64 is valid, the whole
    # file refused at its END line when not (as at repo add).
    for bad in (False, True):
        big = scratch / f"set-ca-oversized-{int(bad)}.pem"
        big.write_text(oversized_block(bad) + CA2.read_text())
        os.chmod(big, 0o644)
        if bad:
            error = s.error(st, "repo", "set-ca", "secure", big)
            assert error["code"] == "ca" and "line 1402: invalid base64" in error["message"], error
        else:
            out = s.value(st, "repo", "set-ca", "secure", big)
            assert len(out["ca_skipped"]) == 1 and out["ca_skipped"][0].startswith(f"{big}:1: certificate skipped"), out
            s.value(st, "repo", "set-ca", "secure", CA2)
            snap = snapshot(st / "repositories")
    link = scratch / "set-ca-link.pem"
    if link.is_symlink() or link.exists():
        link.unlink()
    link.symlink_to(CA)
    error = s.error(st, "repo", "set-ca", "secure", link)
    assert error["code"] == "ca", error
    error = s.error(st, "repo", "set-ca", "missing", CA)
    assert error["code"] == "not-found", error
    for args in [["repo", "set-ca", "secure"], ["repo", "set-ca", "secure", CA, "--ca", CA],
                 ["repo", "set-ca", "secure", CA, "--dry-run"], ["repo", "set-ca", "secure", CA, "extra"]]:
        error = s.error(st, *args, status=2)
        assert error["code"] == "usage", (args, error)
    assert snapshot(st / "repositories") == snap
    # Only an https:// repository has a CA file: an http:// and a local one are
    # refused, unchanged.
    plain = serve(s.base, cert=None)
    for kind, location in [("http", f"{plain.url}/repo-secure"), ("local", s.base / "repo-secure")]:
        other = s.state(f"https-set-ca-{kind}")
        s.value(other, "repo", "add", "secure", location, "--root-sha256", digest)
        kept = snapshot(other / "repositories")
        error = s.error(other, "repo", "set-ca", "secure", CA)
        assert error["code"] == "invalid" and "not an https:// repository" in error["message"], (kind, error)
        assert snapshot(other / "repositories") == kept, kind
    # A damaged stored copy (missing, or replaced by a symbolic link): set-ca
    # replaces it, and the damage message names it as a remedy.
    [current] = ca_files(st)
    (st / "repositories" / current).unlink()
    row = s.value(st, "repo", "list")[0]
    assert row["status"] == "damaged" and "repo set-ca secure FILE" in row["message"], row
    s.value(st, "repo", "set-ca", "secure", CA2)
    assert s.value(st, "repo", "list")[0]["status"] == "ok" and len(ca_files(st)) == 1
    [current] = ca_files(st)
    target = st / "elsewhere.pem"
    target.write_bytes(CA2.read_bytes())
    (st / "repositories" / current).unlink()
    (st / "repositories" / current).symlink_to(target)
    assert s.value(st, "repo", "list")[0]["status"] == "damaged"
    s.value(st, "repo", "set-ca", "secure", CA2)
    assert s.value(st, "repo", "list")[0]["status"] == "ok" and len(ca_files(st)) == 1
    assert not (st / "repositories" / current).is_symlink() and target.exists()
    assert s.value(st, "check")["ok"]
    matrix.append("repo set-ca (178.b): replaces the copy in one commit, the old copy deleted, no connection, state and "
                  "last result unchanged, the next update uses it; skipped certificates warned; no usable certificate, "
                  "a symbolic link, an unknown name, usage errors, http:// and local repositories refused unchanged; "
                  "a missing or symlinked copy replaced")


# ------------------------------------------------------------------ certificate change, drops
def certificate_change(digest):
    """A server whose certificate is replaced by one from another CA between two
    updates: refused, trusted state unchanged, no plain-HTTP retry; then the
    server dropping the connection at each stage."""
    # A repository of its own: later releases here publish no packages.
    _, digest, _ = standard(s, "change")
    server = serve(s.base)
    url = f"{server.url}/repo-change"
    st = s.state("https-change")
    s.value(st, "repo", "add", "change", url, "--root-sha256", digest, "--ca", CA)
    s.publish(s.base / "repo-change", "change", packages=[], version=2)
    state_before = repositories(st)
    rows_before = s.value(st, "repo", "list")
    server.tls = context("untrusted")
    server.clear()
    error = s.error(st, "update")
    row = s.value(st, "repo", "list")[0]
    assert row["last_update"] == "transport:root:net-tls-unknown-ca" and "unknown CA" in error["message"], (row, error)
    assert row["versions"] == rows_before[0]["versions"] and repositories(st) == state_before, row
    wait_tls_settled(server)
    assert server.paths() == [] and server.refused >= 1, server.paths()
    assert s.error(st, "install", "hello@1")["code"] == "unavailable"
    server.tls = context("server")
    assert [r["last_update"] for r in s.value(st, "update")] == ["ok"]
    assert s.value(st, "repo", "list")[0]["versions"]["timestamp"] == 2
    # Drops at each stage: during the handshake, after it, in the middle of the
    # body (no close_notify: a truncation), and a reset.
    cases = [
        # Every connection is cut, so the first file (the look for the next root) fails.
        ("cut-handshake", None, ("transport:root:net-tls-truncated",)),
        ("cut-after-handshake", None, ("transport:timestamp:net-tls-truncated",)),
        ("truncate", 10, ("transport:timestamp:net-tls-truncated",)),
        ("reset", 10, ("transport:timestamp:net-connection", "transport:timestamp:net-tls-other")),
        ("close", None, ("transport:timestamp:net-tls-truncated",)),
    ]
    version = 2
    for kind, arg, codes in cases:
        version += 1
        s.publish(s.base / "repo-change", "change", packages=[], version=version)
        server.clear()
        if kind == "cut-handshake":
            server.cut_handshake = True
        else:
            server.rule("/repo-change/repository.json", kind, arg)
        error = s.error(st, "update")
        server.cut_handshake = False
        row = s.value(st, "repo", "list")[0]
        assert row["last_update"] in codes and row["versions"]["timestamp"] == 2, (kind, row, error)
        assert "{" not in error["message"].replace("{}", ""), error
    server.clear()
    assert [r["last_update"] for r in s.value(st, "update")] == ["ok"]
    matrix.append("certificate replaced by another CA between updates (refused, state unchanged, then accepted again); "
                  f"{len(cases)} connection drops")


# ------------------------------------------------------------------ damaged CA
def damaged_ca(digest):
    """A stored CA file that is changed, missing, of another mode or replaced by
    a symbolic link makes the repository damaged: it blocks its names, nothing is
    fetched from it, check fails, and remove + add repairs it."""
    server = serve(s.base)
    url = f"{server.url}/repo-secure"
    st = s.state("https-damaged")
    s.value(st, "repo", "add", "secure", url, "--root-sha256", digest, "--ca", CA)
    s.value(st, "install", "hello@1")
    [name] = ca_files(st)
    stored = st / "repositories" / name
    good = stored.read_bytes()
    mode = stored.stat().st_mode & 0o7777

    def damage(kind):
        if stored.is_symlink() or stored.exists():
            stored.unlink()
        if kind == "changed":
            stored.write_bytes(good.replace(b"A", b"B", 1))
        elif kind == "other-ca":
            stored.write_bytes(CA2.read_bytes())
        elif kind == "mode":
            stored.write_bytes(good)
        elif kind == "symlink":
            (st / "elsewhere.pem").write_bytes(good)
            stored.symlink_to(st / "elsewhere.pem")
        if stored.exists() and not stored.is_symlink():
            os.chmod(stored, 0o666 if kind == "mode" else mode)

    def restore():
        if stored.is_symlink() or stored.exists():
            stored.unlink()
        stored.write_bytes(good)
        os.chmod(stored, mode)
    for kind in ["changed", "other-ca", "missing", "mode", "symlink"]:
        damage(kind)
        server.clear()
        server.handshakes = 0
        row = s.value(st, "repo", "list")[0]
        assert row["status"] == "damaged" and row["reason"] == "state" and "stored CA certificates" in row["message"] \
            and "--ca FILE" in row["message"], (kind, row)
        assert s.error(st, "install", "hello@2")["code"] == "unavailable", kind
        assert s.value(st, "search", "hello")["skipped"][0]["reason"] == "state", kind
        error = s.error(st, "update")
        assert "stored CA certificates" in error["message"], (kind, error)
        assert s.error(st, "check")["code"] == "invalid", kind
        assert server.handshakes == 0 and server.paths() == [], (kind, server.paths())
        restore()
        assert s.value(st, "repo", "list")[0]["status"] == "ok", kind
    # The remedy: remove (which deletes the stored copy) and add again.
    damage("changed")
    removed = s.value(st, "repo", "remove", "secure")
    assert removed["retained"] and ca_files(st) == [], (removed, repositories(st))
    again = s.value(st, "repo", "add", "secure", url, "--root-sha256", digest, "--ca", CA)
    # The trusted state was kept: a damaged CA copy costs no rollback protection.
    assert again["resumed"], again
    assert s.value(st, "repo", "list")[0]["status"] == "ok" and len(ca_files(st)) == 1
    # A CA file no list names (an interrupted add) is removed by check as a writer.
    stray = st / "repositories" / ("c-" + "ab" * 16 + ".pem")
    stray.write_bytes(good)
    os.chmod(stray, mode)
    assert "repositories/" + stray.name in s.value(st, "check")["removed"], repositories(st)
    assert not stray.exists()
    matrix.append("damaged stored CA (changed, another CA, missing, mode, symlink): damaged, blocks, no connection; remove + add repairs; check removes a stray CA file")


# ------------------------------------------------------------------ progress and a later CA failure
def progress_ca_failure():
    """#195: an install from two https:// repositories, the stored CA copy of
    the second repository changed while the first repository's archive is
    downloading. The second run's CA lookup fails with the repository-damaged
    error, the second server is never contacted, and the terminal progress of
    the first run is complete."""
    global checks
    a_dir, b_dir = s.base / "ca-progress-a", s.base / "ca-progress-b"
    for d in (a_dir, b_dir):
        if d.exists():
            shutil.rmtree(d)
    lib = s.archive("libgreet", "1.0.0", path="lib/greet", description="Greeting library")
    hello = s.archive("hello", "1.0.0", dependency="libgreet", description="Says Hello")
    ra = s.publish(a_dir, "a", roots=[s.root()], packages=[(hello, "p/hello.slpkg")])
    rb = s.publish(b_dir, "b", roots=[s.root()], packages=[(lib, "p/libgreet.slpkg")])
    sa, sb = serve(a_dir, "server"), serve(b_dir, "server2")
    st = s.state("https-progress-ca")
    s.value(st, "repo", "add", "a", sa.url, "--root-sha256", ra["1"], "--ca", CA)
    s.value(st, "repo", "add", "b", sb.url, "--root-sha256", rb["1"], "--ca", CA2)
    listed = json.loads((st / "repositories/list.json").read_text())
    ca_file = {e["name"]: st / "repositories" / (e["ca"]["file"] + ".pem") for e in listed["repositories"]}
    sa.clear()
    sb.clear()
    sa.handshakes = sb.handshakes = 0
    sa.rule("/p/", "delay", 2.0)
    sb.rule("/p/", "delay", 2.0)
    master, slave = pty.openpty()
    fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack("HHHH", 24, 80, 0, 0))
    proc = subprocess.Popen([str(cli), "install", "hello", "--root", str(st)], cwd=scratch, env=env,
                            stdout=subprocess.PIPE, stderr=slave)
    os.close(slave)
    try:
        deadline = time.monotonic() + 30
        first = second = first_name = second_name = None
        while time.monotonic() < deadline:
            a_paths = [p for p in sa.paths() if p.endswith(".slpkg")]
            b_paths = [p for p in sb.paths() if p.endswith(".slpkg")]
            if a_paths or b_paths:
                first, second, first_name, second_name = ((sa, sb, "a", "b") if a_paths
                                                          else (sb, sa, "b", "a"))
                break
            if proc.poll() is not None:
                break
            time.sleep(0.01)
        assert first is not None and proc.poll() is None, (sa.paths(), sb.paths(), proc.poll())
        assert [p for p in second.paths() if p.endswith(".slpkg")] == [], (first_name, second.paths())
        # The outside change to the stored CA copy between the snapshot and the
        # second run's download: the same bytes no longer have the recorded SHA-256.
        ca_file[second_name].write_bytes(b"not a CA file\n")
        proc.wait(timeout=30)
        shown = b""
        while True:
            try:
                chunk = os.read(master, 65536)
            except OSError:
                break
            if not chunk:
                break
            shown += chunk
    finally:
        os.close(master)
        if proc.poll() is None:
            proc.kill()
            proc.wait()
    checks += 1
    assert proc.returncode == 1, (proc.returncode, shown)
    assert b"stored CA certificates of repository " + second_name.encode() in shown \
        and b"repo set-ca " + second_name.encode() in shown, shown
    assert second.handshakes == 0 and second.paths() == [], (second.handshakes, second.paths())
    assert len([p for p in first.paths() if p.endswith(".slpkg")]) == 1, first.paths()
    assert s.names(st) == set(), s.names(st)
    # Earlier downloads already finish their lines today. Guard against leaving an updating line
    # (one starting with CR and ending with ESC[K but no newline) is left behind.
    clean = shown.replace(b"\r\n", b"\n")
    assert b"\rdownloaded " in clean and b"\x1b[K\n" in clean and clean.endswith(b"\n"), clean
    assert not clean.endswith(b"\x1b[K"), clean
    matrix.append("progress with a later run's CA failure (#195): the second stored CA copy changed during "
                  "the first archive download; error names the second repository, it is never contacted, "
                  "the terminal output is complete")


# ------------------------------------------------------------------ two CAs
def two_cas():
    """An install that needs archives from two https:// repositories with
    different CAs: each repository's downloads are verified with its own CA."""
    a_dir, b_dir = s.base / "ca-a", s.base / "ca-b"
    for d in (a_dir, b_dir):
        if d.exists():
            shutil.rmtree(d)
    lib = s.archive("libgreet", "1.0.0", path="lib/greet", description="Greeting library")
    hello = s.archive("hello", "1.0.0", dependency="libgreet", description="Says Hello")
    ra = s.publish(a_dir, "a", roots=[s.root()], packages=[(hello, "p/hello.slpkg")])
    rb = s.publish(b_dir, "b", roots=[s.root()], packages=[(lib, "p/libgreet.slpkg")])
    sa, sb = serve(a_dir, "server"), serve(b_dir, "server2")
    st = s.state("https-two-cas")
    s.value(st, "repo", "add", "a", sa.url, "--root-sha256", ra["1"], "--ca", CA)
    s.value(st, "repo", "add", "b", sb.url, "--root-sha256", rb["1"], "--ca", CA2)
    # Each CA verifies only its own server.
    wrong = s.state("https-two-cas-wrong")
    assert "unknown CA" in s.error(wrong, "repo", "add", "b", sb.url, "--root-sha256", rb["1"], "--ca", CA)["message"]
    sa.clear()
    sb.clear()
    s.value(st, "install", "hello")
    assert s.names(st) == {("hello", "1.0.0"), ("libgreet", "1.0.0")}
    assert sa.paths() == ["/p/hello.slpkg"] and sb.paths() == ["/p/libgreet.slpkg"], (sa.paths(), sb.paths())
    rows = s.value(st, "update")
    assert [r["last_update"] for r in rows] == ["ok", "ok"], rows
    # Fix round 1 of PR #130 (R4): after a run with a failed archive no further
    # run starts (D-118 O), also when the runs are two https:// repositories with
    # different CAs: both servers answer 500 for every archive and together see
    # exactly one archive request; nothing is installed or cached.
    stop = s.state("https-two-cas-stop")
    s.value(stop, "repo", "add", "a", sa.url, "--root-sha256", ra["1"], "--ca", CA)
    s.value(stop, "repo", "add", "b", sb.url, "--root-sha256", rb["1"], "--ca", CA2)
    sa.clear()
    sb.clear()
    sa.rule("/p/", "status", 500)
    sb.rule("/p/", "status", 500)
    error = s.error(stop, "install", "hello")
    seen = [p for p in sa.paths() + sb.paths() if p.startswith("/p/")]
    assert error["code"] == "fetch" and len(seen) == 1, (error, sa.paths(), sb.paths())
    assert s.names(stop) == set()
    sa.clear()
    sb.clear()
    matrix.append("two https:// repositories with different CAs in one install and one update; after a failed "
                  "archive no second repository's run starts (one archive request in all)")


# ------------------------------------------------------------------ per-file limit over TLS
def root_limits():
    """PR #129's one limit per metadata file over every server and pass
    (`root_limits` in spam-http-repo-servers.py), over https://, where each
    attempt also spends time in the TLS handshake: the pinned root at repo add
    asked of each server in turn, the next root, and the timestamp fetched again
    in each pass. Limits 3 s connect (it also bounds the handshake), 1 s idle, 8 s
    total, so one file over 3 servers gets 8 + 2 x (3 + 1) = 16 s in all; each
    server stays inside every per-attempt limit (6.5 s per attempt), so without the
    per-file limit 3 servers would take at least 19.5 s.
    Owners' answer 170.b (PR #129): a main URL that fails slowly is down and ends
    the fetch, so for the two root files the main URL answers at once with a root
    over its bound (not down, the mirrors are asked) and the two mirrors fail
    slowly; their total limit is 10 s (10 + 2 x (3 + 1) = 18 s per file) and each
    mirror takes 9.5 s, so without the per-file limit they would take 19 s."""
    limited = dict(env, SPAM_TEST_HTTP_LIMITS="3000,1000,8000")
    rooted = dict(env, SPAM_TEST_HTTP_LIMITS="3000,1000,10000")
    took = {}

    def fresh_dir(label):
        d = s.base / label
        if d.exists():
            shutil.rmtree(d)
        return d

    def tool(version="1.0.0"):
        return [(s.archive("tool", version, description=f"Tool {version}"), "p/tool.slpkg")]

    def row(st):
        return s.value(st, "repo", "list")[0]

    def timed(label, st, *args, environment=limited, window=(15, 19)):
        started = time.monotonic()
        error = fault_error(s.spam(st, *args, executable=fault, environment=environment, status=1))
        took[label] = time.monotonic() - started
        assert "overall limit" in error["message"] and window[0] < took[label] < window[1], (label, took, error)
        return error
    d = fresh_dir("tls-limit-pin")
    anchor = s.publish(d, "lp", roots=[s.root()], packages=tool())["1"]
    m0, m1, m2 = serve(d), serve(d), serve(d)
    m0.rule("/metadata/root/1.json", "endless")
    for m in (m1, m2):
        m.rule("/metadata/root/1.json", "dripcut", (0.5, 9.5))
    st = s.state("tls-limit-pin")
    timed("pinned root", st, "repo", "add", "lp", m0.url, "--root-sha256", anchor, "--ca", CA, "--mirror", m1.url,
          "--mirror", m2.url, environment=rooted, window=(17, 21))
    assert not st.exists()
    assert all(m.handshakes >= 1 for m in (m0, m1, m2)), [m.handshakes for m in (m0, m1, m2)]
    # The next root: the main URL answers with a root over its bound (not a 404,
    # not down), then each mirror fails slowly.
    for m in (m0, m1, m2):
        m.clear()
    st = s.state("tls-limit-next-root")
    s.value(st, "repo", "add", "lp", m0.url, "--root-sha256", anchor, "--ca", CA, "--mirror", m1.url,
            "--mirror", m2.url)
    s.publish(d, "lp", roots=[s.root(version=2)], packages=tool(), version=2)
    m0.rule("/metadata/root/2.json", "endless")
    for m in (m1, m2):
        m.rule("/metadata/root/2.json", "dripcut", (0.5, 9.5))
    timed("next root", st, "update", environment=rooted, window=(17, 21))
    assert row(st)["last_update"] == "transport:root:net-timeout", row(st)
    # The timestamp, fetched again in each pass: every server delivers a stale
    # copy in 6.5 s; the third pass has 3 s left of the file's 16 s.
    t = fresh_dir("tls-limit-passes")
    ta = s.publish(t, "lt", roots=[s.root()], packages=tool())["1"]
    old = fresh_dir("tls-limit-passes-r1")
    shutil.copytree(t, old)
    s.publish(t, "lt", packages=tool(), version=2)
    fresh, a, b, c = serve(t), serve(old), serve(old), serve(old)
    st = s.state("tls-limit-passes")
    s.value(st, "repo", "add", "lt", fresh.url, "--root-sha256", ta, "--ca", CA)
    s.value(st, "repo", "set-mirrors", "lt", "--mirror", b.url, "--mirror", c.url)
    fresh.root = a.root
    for m in (fresh, b, c):
        m.rule("/repository.json", "dripall", 6.5)
    timed("timestamp over passes", st, "update")
    assert row(st)["last_update"] == "transport:timestamp:net-timeout" and row(st)["versions"]["timestamp"] == 2, row(st)
    matrix.append("per-file limit over servers and passes over TLS (PR #129's root_limits): "
                  + ", ".join(f"{k} {v:.1f} s" for k, v in took.items()) + " (limits 18 s for the roots, 16 s for the timestamp)")


# ------------------------------------------------------------------ owners: certificate precedence
def certificate_precedence(digest):
    """Owners' answer 187.a (2026-12-11; D-120 K): a refused certificate outranks
    "could not be reached" (and every other network failure) whatever the order of
    the servers; a server's 404 still comes first. With 170.b a main URL that is
    down ends a metadata fetch on its own, so the order matters among the servers
    that are asked: here the main URL answers repository.json with a file over its
    bound (an answer: not down) and the two mirrors are asked; at install every
    server is asked for an archive (170.b does not apply there)."""
    observed = {}
    unknown_ca = "not issued by a CA of the repository's CA file (unknown CA)"
    for case in ["refused, unreachable", "unreachable, refused", "refused, 404"]:
        main, good, bad = serve(s.base), serve(s.base), serve(s.base, "untrusted")
        first, second = (good, bad) if case.startswith("unreachable") else (bad, good)
        st = s.state("precedence-" + case.replace(", ", "-"))
        s.value(st, "repo", "add", "secure", f"{main.url}/repo-secure", "--root-sha256", digest, "--ca", CA,
                "--mirror", f"{first.url}/repo-secure", "--mirror", f"{second.url}/repo-secure")
        main.rule("/repo-secure/repository.json", "endless")
        if case.endswith("404"):
            good.rule("/repo-secure/", "status", 404)
        else:
            good.stop()
        result = invoke(["update", "--json", "--root", st], add_root=False, status=None)
        [row] = json.loads(result.stdout)
        listed_row = s.value(st, "repo", "list")[0]
        human = invoke(["repo", "list", "--root", st], add_root=False).stdout.decode()
        error = json.loads(result.stderr)["error"]
        stored = {"refused, unreachable": "transport:timestamp:net-tls-unknown-ca",
                  "unreachable, refused": "transport:timestamp:net-tls-unknown-ca",
                  "refused, 404": "missing:timestamp"}[case]
        shown = {"refused, unreachable": unknown_ca,
                 "unreachable, refused": unknown_ca,
                 "refused, 404": "timestamp metadata is missing from the repository"}[case]
        assert result.returncode == 1 and error["code"] == "repository", (case, result)
        assert row["last_update"] == row["reason"] == stored and row["tls_warnings"] == [], (case, row)
        assert listed_row["last_update"] == listed_row["reason"] == stored, (case, listed_row)
        assert "unavailable: " in human and shown in human, (case, human)
        assert f"127.0.0.1:{bad.port}: unknown CA" in error["message"], (case, error)
        observed[case] = stored
        for srv in (main, good, bad):
            srv.stop()
    # Archives at install: the main URL and the mirror, in both orders.
    for case in ["refused, unreachable", "unreachable, refused"]:
        main, mirror = serve(s.base), serve(s.base)
        st = s.state("precedence-install-" + case.replace(", ", "-"))
        s.value(st, "repo", "add", "secure", f"{main.url}/repo-secure", "--root-sha256", digest, "--ca", CA,
                "--mirror", f"{mirror.url}/repo-secure")
        refused, gone = (main, mirror) if case.startswith("refused") else (mirror, main)
        refused.tls = context("untrusted")
        gone.stop()
        error = s.error(st, "install", "hello@1")
        assert error["code"] == "fetch" and error["message"].endswith(f"{unknown_ca}); nothing was installed"), (case, error)
        assert f"127.0.0.1:{refused.port}: unknown CA" in error["message"], (case, error)
        observed["install " + case] = "package-transport:net-tls-unknown-ca"
        refused.stop()
    matrix.append("187.a: a refused certificate outranks an unreachable server in either order, a 404 still first ("
                  + "; ".join(f"{k}: {v}" for k, v in observed.items()) + ")")


# ------------------------------------------------------------------ fault matrices
def faults(digest):
    """Error and SIGKILL at every checkpoint of repo add, repo remove, the
    re-add of a removed https:// repository (which resumes the retained state:
    it drops the retained entry, deletes the old state file and stores a new CA
    copy) and repo set-ca (178.b: a new copy before the commit, the old one
    deleted after it): afterwards the list loads and names only files that are there, at most
    one CA file no list names is left (between writing it and the commit, or the
    commit and deleting it), and one more successful command (the command again,
    or an update where it was committed) leaves exactly the files the list names
    besides .tmp- files of interrupted writes (and, for a remove interrupted
    after its commit, its CA copy), which spam check then removes."""
    server = serve(s.base)
    url = f"{server.url}/repo-secure"
    base = s.state("https-matrix-base")
    s.value(base, "repo", "add", "secure", url, "--root-sha256", digest, "--ca", CA)
    baseline = s.base / "https-matrix-baseline"
    if baseline.exists():
        shutil.rmtree(baseline)
    shutil.copytree(base, baseline, symlinks=True)
    s.value(base, "repo", "remove", "secure")
    removed = s.base / "https-matrix-removed"
    if removed.exists():
        shutil.rmtree(removed)
    shutil.copytree(base, removed, symlinks=True)
    assert ca_files(removed) == [] and json.loads((removed / "repositories/list.json").read_text())["retained"]
    # The re-add's CA file: other bytes than the first one (a new copy).
    again = scratch / "ca-matrix.pem"
    again.write_bytes(CA.read_bytes() + b"\n# given again\n")
    os.chmod(again, 0o644)
    work = s.base / "https-matrix-work"

    def reset(source):
        if work.exists():
            shutil.rmtree(work)
        if source is not None:
            shutil.copytree(source, work, symlinks=True)

    def listed():
        return [r["name"] for r in s.value(work, "repo", "list")]

    def named():
        if not (work / "repositories/list.json").exists():
            return set()  # a first add interrupted before its commit
        data = json.loads((work / "repositories/list.json").read_text())
        files = {"list.json"} | {e["state"] + ".json" for e in data["repositories"] + data.get("retained", [])}
        return files | {e["ca"]["file"] + ".pem" for e in data["repositories"] if e.get("ca")}

    def present():
        d = work / "repositories"
        return {p.name for p in d.iterdir()} if d.exists() else set()

    add_args = ["repo", "add", "secure", url, "--root-sha256", digest, "--ca", CA]
    readd_args = ["repo", "add", "secure", url, "--root-sha256", digest, "--ca", again]
    set_ca_args = ["repo", "set-ca", "secure", again]

    def readd_retry():
        if listed() == ["secure"]:
            assert s.value(work, "update")[0]["last_update"] == "ok"
        else:
            assert s.value(work, *readd_args)["resumed"]
    cases = [
        ("repo add", None, add_args, 7,
         lambda: listed() == ["secure"] and s.value(work, "update") or s.value(work, *add_args), "repo-ca-written"),
        ("repo remove", baseline, ["repo", "remove", "secure"], 6,
         lambda: listed() == [] or s.value(work, "repo", "remove", "secure"), "repo-ca-removed"),
        ("repo add of a removed repository", removed, readd_args, 8, readd_retry, "repo-ca-written"),
        # Owners' answer 178.b: the new copy is written before the commit, the old
        # one deleted after it; running set-ca again finishes either way.
        ("repo set-ca", baseline, set_ca_args, 7, lambda: s.value(work, *set_ca_args), "repo-ca-written"),
    ]
    lines = []
    for label, source, args, expected, retry, step in cases:
        reset(source)
        calibration = s.spam(work, *args, executable=fault)
        steps = [l for l in calibration.stderr.decode().splitlines() if l.startswith("fault-step:")]
        assert len(steps) == expected, (label, steps)
        assert any(l.endswith(" " + step) for l in steps), steps
        strays = 0
        for number in range(1, len(steps) + 1):
            for killed in [False, True]:
                reset(source)
                injected = dict(env, SPAM_TEST_STEP=str(number), SPAM_TEST_KILL="1" if killed else "0")
                s.spam(work, *args, executable=fault, status=-9 if killed else 1, environment=injected)
                if not work.exists():
                    continue
                names = listed()
                assert names in ([], ["secure"]), (label, number, killed, names)
                assert named() <= present(), (label, number, killed, named(), present())
                cas = ca_files(work)
                # At most one CA file no list names, and only between writing it
                # and the commit (add) or the commit and deleting it (remove).
                assert len(cas) - len(names) in (0, 1), (label, number, killed, cas)
                strays += len(cas) - len(names)
                if names:
                    assert s.value(work, "repo", "list")[0]["status"] == "ok", (label, number, killed)
                retry()
                # .tmp- files of interrupted writes stay for spam check (repos.rs);
                # so does the CA copy of a remove interrupted after its commit,
                # which has no further command (no repository is left to update).
                kept = {n for n in present() if not n.startswith(".tmp-")}
                assert kept == named() or (label == "repo remove" and len(kept - named()) == 1
                                           and ca_files(work)), (label, number, killed, present(), named())
                if label == "repo set-ca":
                    entry = json.loads((work / "repositories/list.json").read_text())["repositories"][0]
                    assert entry["ca"]["sha256"] == hashlib.sha256(again.read_bytes()).hexdigest(), entry
                checked = s.value(work, "check")
                assert checked["ok"] and present() == named(), (label, number, killed, checked)
                assert len(ca_files(work)) == len(listed())
                assert not [p for p in (work / "repositories").iterdir() if p.name.startswith(".tmp-")]
        after = "spam check" if label == "repo remove" else "one more command and spam check"
        lines.append(f"{label} (https://): {len(steps)} checkpoints ({' '.join(l.split()[-1] for l in steps)}), error and "
                     f"SIGKILL at each, {strays} stray CA files, exactly the named files after {after}")
    matrix.extend(lines)


# ------------------------------------------------------------------ scopes
def user_scope(digest):
    """The default user scope (HOME), and the system scope refused to a user."""
    server = serve(s.base)
    url = f"{server.url}/repo-secure"
    flags = ["--user"] if ROOT else []

    def run(*args, status=0):
        r = invoke([*map(str, args), *flags, "--json"], status=status, add_root=False)
        return json.loads(r.stdout) if status == 0 else json.loads(r.stderr)["error"]
    run("repo", "add", "secure", url, "--root-sha256", digest, "--ca", CA)
    run("install", "hello@1")
    ran = subprocess.run([home / ".local/bin/hello"], capture_output=True, timeout=10)
    assert ran.returncode == 0 and b"Slopinux" in ran.stdout, ran
    state = home / ".local/share/spam/repositories"
    [stored] = [p for p in state.iterdir() if p.name.startswith("c-")]
    assert stored.stat().st_mode & 0o077 == 0, oct(stored.stat().st_mode)  # private
    assert run("check")["ok"]
    if not ROOT:
        error = json.loads(invoke(["--system", "repo", "add", "secure", url, "--root-sha256", digest, "--ca", CA, "--json"],
                                  add_root=False, status=1).stderr)["error"]
        assert error["code"] == "permission", error
    matrix.append("user scope over HTTPS" + (" (--user as root)" if ROOT else " as an ordinary user; system scope refused"))


# ------------------------------------------------------------------ criterion 9, three transports
def three_transports():
    """Acceptance criterion 9 from a local directory, over http:// and over
    https://: the stored result codes of every case are identical."""
    plain = serve(s.base, None)
    secure = serve(s.base)
    records = {}
    for label, server in [("local", None), ("http", plain), ("https", secure)]:
        s.server = server
        s.record = []
        try:
            R["criterion9"](s)
        finally:
            records[label] = s.record
            s.record = None
            s.server = None
    (scratch / "criterion9-records.json").write_text(json.dumps(records, indent=1, default=list))
    assert records["local"] == records["http"], [(a, b) for a, b in zip(records["local"], records["http"]) if a != b][:3]
    assert records["local"] == records["https"], [(a, b) for a, b in zip(records["local"], records["https"]) if a != b][:3]
    stored = sorted({str(r.get("rows")) for r in records["https"] if r.get("rows")})
    codes = sorted({row[2] for r in records["https"] for row in r.get("rows", [])})
    assert len(records["https"]) >= 40 and {"binding:targets", "rollback:snapshot", "signature:targets",
                                            "signature:timestamp", "root-rotation"} <= set(codes), (len(records["https"]), codes)
    # The selection rules over HTTPS too.
    s.server = secure
    try:
        R["selection"](s)
    finally:
        s.server = None
    matrix.append(f"criterion 9: {len(records['https'])} commands with identical results and stored codes from a local "
                  f"directory, over http:// and over https:// ({len(stored)} distinct listings; codes {', '.join(codes)}); "
                  "selection over HTTPS")


try:
    outside = Path("/var/lib/spam")
    before_system = snapshot(outside) if os.access(outside, os.R_OK | os.X_OK) or not outside.exists() else "unreadable"
    # SPAM_HTTPS_REPO_SECTIONS=a,b runs only those sections after basics (for
    # mutation runs and iteration; make spam-https-repo-run runs all of them).
    only = [x for x in os.environ.get("SPAM_HTTPS_REPO_SECTIONS", "").split(",") if x]
    directory, digest = basics()
    sections = [("dns_name", lambda: dns_name(digest)), ("refusals", lambda: refusals(digest)),
                ("mirror_moves", lambda: mirror_moves(digest)), ("refused_redirect", lambda: refused_redirect(digest)),
                ("skipped_certificates", lambda: skipped_certificates(digest)),
                ("transfers", lambda: transfers(digest)), ("server_rules", server_rules), ("lifecycle", lambda: lifecycle(digest)),
                ("certificate_change", lambda: certificate_change(digest)), ("damaged_ca", lambda: damaged_ca(digest)),
                ("progress_ca_failure", progress_ca_failure), ("two_cas", two_cas),
                ("faults", lambda: faults(digest)), ("user_scope", lambda: user_scope(digest)),
                ("three_transports", three_transports), ("root_limits", root_limits),
                ("certificate_precedence", lambda: certificate_precedence(digest)), ("set_ca", lambda: set_ca(digest))]
    for name, section in sections:
        if not only or name in only:
            section()
    if only:
        matrix.append(f"only the sections {', '.join(only)} (SPAM_HTTPS_REPO_SECTIONS)")
    no_plaintext()
    after_system = snapshot(outside) if os.access(outside, os.R_OK | os.X_OK) or not outside.exists() else "unreadable"
    assert after_system == before_system, "the suite changed /var/lib/spam"
    matrix.append(f"no plain-HTTP connection reached any of the {len(servers)} TLS and plain servers' TLS ports")
    report.write_text(f"test: spam-https-repo\nresult: PASS\nchecks: {checks}\n" + "\n".join(matrix) + "\n")
    print(f"spam-https-repo: PASS ({checks} commands; {'; '.join(matrix)}); report: {report}")
except Exception as error:
    report.write_text(f"test: spam-https-repo\nresult: FAIL\nchecks: {checks}\nerror: {error!r}\n" + "\n".join(matrix) + "\n")
    raise
finally:
    for srv in servers:
        srv.stop()
