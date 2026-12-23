#!/usr/bin/env python3
"""Host tests for sloplibc's resolver and TCP connect (slopresolv.h; Stage 9, D-074).

`resolv-test lookup` and `resolv-test connect` call slop_resolve() and
slop_tcp_connect() directly. They run against a scripted DNS server
(dnsserver.py of the shared scripts) on 127.0.0.1 and 127.0.0.2 and TCP servers on loopback:
answers, CNAME chains, NXDOMAIN, SERVFAIL, wrong ID, source or question (ignored),
compression loops, timeouts with retry to the next server, TC completed over TCP,
/etc/hosts first, the overall time limit, refused hosts and resolv.conf files, and
connections over every address in order. Nothing leaves loopback; nothing needs root.
"""

import os
import socket
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

# In sloplibc's own repository the shared scripts are in sdk/.
sys.path += [str(Path(__file__).resolve().parents[2] / name) for name in ("sdk", "scripts")]
import dnsserver  # noqa: E402  (scripts/dnsserver.py)

ROOT = Path(__file__).resolve().parents[2]
BUILD = Path(os.environ.get("BUILD", ROOT / "build"))
RESOLV_TEST = BUILD / "bin" / "resolv-test"
NAME = "resolv-host-test"
failures = 0
checks = 0
log_lines = []


def check(name, condition, detail=""):
    global failures, checks
    checks += 1
    if condition:
        line = f"{NAME}: PASS: {name}"
        print(line)
    else:
        failures += 1
        line = f"{NAME}: FAIL: {name}{': ' + detail if detail else ''}"
        print(line, file=sys.stderr)
    log_lines.append(line)


def skip(what):
    line = f"{NAME}: SKIP: {what}"
    print(line)
    log_lines.append(line)


def run(*args, timeout=30):
    start = time.monotonic()
    result = subprocess.run([str(RESOLV_TEST), *args], stdout=subprocess.PIPE,
                            stderr=subprocess.PIPE, timeout=timeout)
    return (result.returncode, result.stdout.decode(errors="replace"),
            result.stderr.decode(errors="replace"), time.monotonic() - start)


def write_conf(directory, name, text, mode=0o644):
    path = Path(directory) / name
    path.write_bytes(text if isinstance(text, bytes) else text.encode())
    path.chmod(mode)
    return path


def have_ipv6_loopback():
    try:
        with socket.socket(socket.AF_INET6, socket.SOCK_STREAM) as s:
            s.bind(("::1", 0))
        return True
    except OSError:
        return False


def closed_udp_port():
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def lookup_cases(server, tmp):
    port = str(server.port)
    resolv = write_conf(tmp, "resolv.conf",
                        "# test servers\nsearch example.org\nnameserver 127.0.0.1\n"
                        "nameserver 127.0.0.2\noptions ndots:1 timeout:1 attempts:2\n")
    hosts = write_conf(tmp, "hosts",
                       "# comment\n192.0.2.77 hosted.test a.test # trailing\n"
                       "2001:db8::77\tHOSTED.test.\nnot-an-address skipped.test\n"
                       "fe80::1%lo scoped.test\n" + "#" * 2000 + "\n"
                       "192.0.2.78 after-long-line.test")
    empty = write_conf(tmp, "empty", "")
    none = str(Path(tmp) / "missing")

    def lookup(*args, hosts_file=None, resolv_file=None):
        return run("lookup", "-c", str(resolv_file or resolv), "-H", str(hosts_file or empty),
                   "-p", port, *args)

    def expect_lookup(args, lines, name, **kw):
        code, out, err, _ = lookup(*args, **kw)
        check(name, code == 0 and out.splitlines() == lines, f"{code} {out!r} {err!r}")

    expect_lookup(["a.test"], ["a.test inet 192.0.2.1", "a.test inet6 2001:db8::1"],
                  "A and AAAA answers")
    expect_lookup(["-4", "a.test"], ["a.test inet 192.0.2.1"], "AF_INET asks only for A")
    before = len(server.queries("a.test"))
    expect_lookup(["-6", "a.test"], ["a.test inet6 2001:db8::1"], "AF_INET6 asks only for AAAA")
    check("AF_INET6 sent no A query",
          [q[3] for q in server.queries("a.test")[before:]] == [dnsserver.AAAA],
          repr(server.queries("a.test")))
    expect_lookup(["multi.test"], ["multi.test inet 192.0.2.10", "multi.test inet 192.0.2.11"],
                  "every address is returned")
    expect_lookup(["v4only.test"], ["v4only.test inet 192.0.2.12"],
                  "a name with only an IPv4 address")
    expect_lookup(["A.TeSt."], ["A.TeSt. inet 192.0.2.1", "A.TeSt. inet6 2001:db8::1"],
                  "names compare without case and with a final dot")
    expect_lookup(["alias.test"], ["alias.test cname a.test", "alias.test inet 192.0.2.1",
                                   "alias.test inet6 2001:db8::1"],
                  "a compressed CNAME chain is followed")
    expect_lookup(["order.test"], ["order.test cname a.test", "order.test inet 192.0.2.1",
                                   "order.test inet6 2001:db8::1"],
                  "a CNAME listed after its target is followed")
    expect_lookup(["servfail.test"], ["servfail.test inet 192.0.2.20"],
                  "SERVFAIL from the first server moves to the second")
    expect_lookup(["refused.test"], ["refused.test inet 192.0.2.24"],
                  "a question-less REFUSED moves to the second server")
    code, out, err, took = lookup("-4", "slow.test")
    check("a silent first server times out and the second answers",
          code == 0 and out == "slow.test inet 192.0.2.21\n" and 0.9 <= took < 4,
          f"{code} {out!r} {err!r} {took:.2f} s")
    expect_lookup(["-4", "badid.test"], ["badid.test inet 192.0.2.22"],
                  "a reply with the wrong ID is ignored")
    expect_lookup(["-4", "spoof.test"], ["spoof.test inet 192.0.2.23"],
                  "a reply from the wrong source port is ignored")
    expect_lookup(["-4", "wrongq.test"], ["wrongq.test inet 192.0.2.25"],
                  "a reply to another question is ignored")
    expect_lookup(["-4", "trunc.test"],
                  ["trunc.test inet 192.0.2.30", "trunc.test inet 192.0.2.31",
                   "trunc.test inet 192.0.2.32"], "a truncated reply is completed over TCP")
    check("the truncated query was repeated over TCP",
          [q[1] for q in server.queries("trunc.test")] == ["udp", "tcp"],
          repr(server.queries("trunc.test")))
    code, out, err, _ = lookup("-4", "big.test")
    check("a large TCP reply gives the first 8 addresses",
          code == 0 and out.splitlines() == [f"big.test inet 192.0.2.{100 + i}"
                                             for i in range(8)], f"{code} {out!r} {err!r}")

    for args, message, name in [
        (["nx.test"], "no such name", "NXDOMAIN is 'no such name'"),
        (["nodata.test"], "no address of that family", "an empty answer is 'no data'"),
        (["-6", "v4only.test"], "no address of that family",
         "AF_INET6 of an IPv4-only name is 'no data'"),
        (["allfail.test"], "failed to answer", "SERVFAIL from every server is a server failure"),
        (["-4", "loop.test"], "failed to answer", "a compression loop is a server failure"),
        (["-4", "fwdptr.test"], "failed to answer", "a forward pointer is a server failure"),
        (["-4", "short.test"], "failed to answer", "an A record of 2 bytes is a server failure"),
        (["-4", "cnameloop.test"], "failed to answer", "a CNAME loop is a server failure"),
    ]:
        code, out, err, _ = lookup(*args)
        check(name, code == 1 and out == "" and message in err, f"{code} {out!r} {err!r}")
    nx_queries = server.queries("nx.test")
    check("NXDOMAIN for A skips the AAAA query",
          [q[3] for q in nx_queries] == [dnsserver.A], repr(nx_queries))
    before = len(server.queries("silent.test"))
    code, out, err, took = lookup("-4", "silent.test")
    tried = server.queries("silent.test")[before:]
    check("no reply from any server fails after every attempt",
          code == 1 and "no reply" in err and 3.5 <= took < 8, f"{code} {err!r} {took:.2f} s")
    check("timeouts try each server on each attempt",
          [q[0] for q in tried] == [0, 1, 0, 1], repr(tried))

    # The time limit argument bounds the whole call, below resolv.conf's 4 s here.
    code, out, err, took = lookup("-t", "1500", "-4", "silent.test")
    check("a 1.5 s limit ends a lookup that resolv.conf would let run 4 s",
          code == 1 and "no reply" in err and 1.3 <= took < 3, f"{code} {err!r} {took:.2f} s")
    code, out, err, took = lookup("-t", "500", "-4", "slow.test")
    check("a limit shorter than the first server's timeout leaves no time for the second",
          code == 1 and "no reply" in err and took < 1.5, f"{code} {err!r} {took:.2f} s")
    code, out, err, took = lookup("-t", "3000", "-4", "slow.test")
    check("a limit that covers the first timeout still reaches the second server",
          code == 0 and out == "slow.test inet 192.0.2.21\n", f"{code} {out!r} {err!r}")

    before = len(server.queries())
    expect_lookup(["a.test"], ["a.test inet 192.0.2.77"], "hosts wins over DNS",
                  hosts_file=hosts)
    check("a hosts match sends no DNS query", len(server.queries()) == before,
          repr(server.queries()[before:]))
    expect_lookup(["hosted.test"], ["hosted.test inet 192.0.2.77",
                                     "hosted.test inet6 2001:db8::77"],
                  "hosts entries match without case and final dot", hosts_file=hosts)
    expect_lookup(["-6", "hosted.test"], ["hosted.test inet6 2001:db8::77"],
                  "hosts entries are filtered by family", hosts_file=hosts)
    expect_lookup(["after-long-line.test"], ["after-long-line.test inet 192.0.2.78"],
                  "an over-long hosts line is skipped, the rest still read", hosts_file=hosts)
    code, out, err, _ = lookup("skipped.test", hosts_file=hosts)
    check("hosts lines with a bad address are skipped", code == 1, f"{code} {out!r}")
    expect_lookup(["192.0.2.5"], ["192.0.2.5 inet 192.0.2.5"], "a numeric name needs no lookup")
    expect_lookup(["2001:db8::5"], ["2001:db8::5 inet6 2001:db8::5"],
                  "a numeric IPv6 name needs no lookup")
    code, out, err, _ = lookup("-6", "192.0.2.5")
    check("AF_INET6 of an IPv4 literal fails", code == 1 and out == "", f"{code} {out!r}")
    code, out, err, _ = lookup("a.test", resolv_file=empty)
    check("no nameservers fails", code == 1 and "no nameservers" in err, f"{code} {err!r}")
    code, out, err, _ = lookup("a.test", resolv_file=none, hosts_file=none)
    check("a missing resolv.conf means no nameservers",
          code == 1 and "no nameservers" in err, f"{code} {err!r}")
    refused = closed_udp_port()
    code, out, err, took = run("lookup", "-4", "-c", str(resolv), "-H", str(empty),
                               "-p", str(refused), "a.test")
    check("a closed DNS port fails quickly", code == 1 and took < 3,
          f"{code} {err!r} {took:.2f} s")
    for args, what in [
        (["lookup"], "no name"),
        (["lookup", "a..test"], "an empty label"),
        (["lookup", ".a.test"], "a leading dot"),
        (["lookup", "a" * 64 + ".test"], "a label over 63 bytes"),
        (["lookup", ".".join(["abcdefghi"] * 26)], "a name over 255 bytes"),
        (["lookup", "bad name.test"], "a space in a name"),
    ]:
        code, out, err, _ = run(*args)
        check(f"{what} is a bad name (exit 2)", code == 2 and out == "", f"{code} {err!r}")


def file_cases(server, tmp):
    """Hosts and resolv.conf files a caller must not trust are refused (D-074). Every
    file here is named by the caller; the system's own /etc files, which may have any
    owner (D-084), are tested in QEMU, where the suite may replace them."""
    port = str(server.port)
    good = write_conf(tmp, "good.conf", "nameserver 127.0.0.1\noptions timeout:1\n")
    empty = write_conf(tmp, "empty-hosts", "")

    def lookup(hosts_file, resolv_file):
        return run("lookup", "-4", "-c", str(resolv_file), "-H", str(hosts_file), "-p", port,
                   "a.test", timeout=10)

    code, out, err, _ = lookup(empty, good)
    check("a 0644 resolv.conf owned by the caller is used",
          code == 0 and out == "a.test inet 192.0.2.1\n", f"{code} {out!r} {err!r}")
    for mode, what in [(0o664, "group-writable"), (0o646, "world-writable")]:
        bad = write_conf(tmp, f"resolv-{mode:o}", "nameserver 127.0.0.1\n", mode)
        code, out, err, _ = lookup(empty, bad)
        check(f"a {what} resolv.conf is refused",
              code == 1 and "local error: Permission denied" in err, f"{code} {err!r}")
        bad_hosts = write_conf(tmp, f"hosts-{mode:o}", "192.0.2.99 a.test\n", mode)
        code, out, err, _ = lookup(bad_hosts, good)
        check(f"a {what} hosts file is refused",
              code == 1 and "local error: Permission denied" in err and out == "",
              f"{code} {out!r} {err!r}")
    fifo = Path(tmp) / "fifo"
    os.mkfifo(fifo, 0o644)
    code, out, err, took = lookup(fifo, good)
    check("a FIFO as the hosts file is refused without waiting for a writer",
          code == 1 and "Invalid argument" in err and took < 5, f"{code} {err!r} {took:.2f} s")
    code, out, err, _ = lookup(Path(tmp), good)
    check("a directory as resolv.conf is refused",
          code == 1 and "Invalid argument" in err, f"{code} {err!r}")
    big = write_conf(tmp, "big-hosts", "# filler line for the size limit\n" * 2100)
    code, out, err, _ = lookup(big, good)
    check("a hosts file over 64 KiB is refused",
          code == 1 and "File too large" in err, f"{code} {err!r}")
    link = Path(tmp) / "link.conf"
    link.symlink_to(good)
    code, out, err, _ = lookup(empty, link)
    check("a symlink to a trusted resolv.conf is followed",
          code == 0 and out == "a.test inet 192.0.2.1\n", f"{code} {out!r} {err!r}")
    if os.geteuid() == 0:
        foreign = write_conf(tmp, "foreign.conf", "nameserver 127.0.0.1\n")
        os.chown(foreign, 65534, 65534)
        code, out, err, _ = lookup(empty, foreign)
        check("running as root, a named resolv.conf owned by another user is refused",
              code == 1 and "Permission denied" in err, f"{code} {err!r}")
    else:
        skip("the foreign-owner check needs root to create the file (the QEMU suite "
             "checks named and system files of another owner, as root and as a user)")


class OneShotServer:
    """A TCP server that sends PAYLOAD to one client, then closes."""

    def __init__(self, family, host, payload, port=0):
        self.sock = socket.socket(family, socket.SOCK_STREAM)
        self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.sock.bind((host, port))
        self.sock.listen(4)
        self.sock.settimeout(20)
        self.port = self.sock.getsockname()[1]
        self.payload = payload
        self.thread = threading.Thread(target=self.serve, daemon=True)
        self.thread.start()

    def serve(self):
        try:
            conn, _ = self.sock.accept()
        except OSError:
            return
        with conn:
            try:
                conn.sendall(self.payload)
            except OSError:
                pass

    def close(self):
        self.sock.close()
        self.thread.join(timeout=25)


class BlackHole:
    """A listener whose accept queue is full, so further SYNs are dropped unanswered."""

    def __init__(self, host, port=0):
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.sock.bind((host, port))
        self.sock.listen(0)
        self.port = self.sock.getsockname()[1]
        self.fillers = []
        for _ in range(3):
            c = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
            c.setblocking(False)
            c.connect_ex((host, self.port))
            self.fillers.append(c)
        time.sleep(0.3)

    def close(self):
        for c in self.fillers:
            c.close()
        self.sock.close()


def closed_tcp_port(host):
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        s.bind((host, 0))
        return s.getsockname()[1]


def connect_cases(server, tmp):
    dns_port = str(server.port)
    resolv = write_conf(tmp, "connect-resolv.conf", "nameserver 127.0.0.1\noptions timeout:1\n")
    hosts = write_conf(tmp, "connect-hosts", "127.0.0.1 tcp.test\n::1 both.test\n"
                       "127.0.0.1 both.test\n")
    empty = write_conf(tmp, "connect-empty", "")

    def connect(host, port, ms, hosts_file=None):
        return run("connect", "-c", str(resolv), "-H", str(hosts_file or empty), "-p", dns_port,
                   host, str(port), str(ms))

    srv = OneShotServer(socket.AF_INET, "127.0.0.1", b"resolv-connect-ok\n")
    code, out, err, _ = connect("127.0.0.1", srv.port, 3000)
    srv.close()
    check("a numeric address connects and gives a blocking close-on-exec socket",
          code == 0 and out == "connected blocking cloexec\nresolv-connect-ok\n",
          f"{code} {out!r} {err!r}")
    srv = OneShotServer(socket.AF_INET, "127.0.0.1", b"by-hosts\n")
    code, out, err, _ = connect("tcp.test", srv.port, 3000, hosts_file=hosts)
    srv.close()
    check("a name from the hosts file connects", code == 0 and out.endswith("by-hosts\n"),
          f"{code} {out!r} {err!r}")
    srv = OneShotServer(socket.AF_INET, "127.0.0.1", b"by-dns\n")
    code, out, err, _ = connect("local.test", srv.port, 5000)
    srv.close()
    check("a name from DNS connects",
          code == 0 and out.endswith("by-dns\n"), f"{code} {out!r} {err!r}")
    srv = OneShotServer(socket.AF_INET, "127.0.0.1", b"second\n")
    code, out, err, _ = connect("both.test", srv.port, 3000, hosts_file=hosts)
    srv.close()
    check("the next address is tried when the first (::1) fails",
          code == 0 and out.endswith("second\n"), f"{code} {out!r} {err!r}")
    if have_ipv6_loopback():
        srv = OneShotServer(socket.AF_INET6, "::1", b"over-ipv6\n")
        code, out, err, _ = connect("::1", srv.port, 3000)
        srv.close()
        check("an IPv6 address connects", code == 0 and out.endswith("over-ipv6\n"),
              f"{code} {out!r} {err!r}")
    else:
        skip("IPv6 connect (no ::1 here)")
    port = closed_tcp_port("127.0.0.1")
    code, out, err, _ = connect("127.0.0.1", port, 3000)
    check("a closed port is ECONNREFUSED", code == 1 and "Connection refused" in err,
          f"{code} {err!r}")
    code, out, err, _ = connect("nx.test", 80, 3000)
    check("an unknown name is ENOENT with the resolver's reason",
          code == 1 and "No such file or directory (resolve: no such name)" in err,
          f"{code} {err!r}")
    hole = BlackHole("127.0.0.1")
    code, out, err, took = connect("127.0.0.1", hole.port, 1000)
    hole.close()
    check("a connection that is never answered times out at the limit",
          code == 1 and "timed out" in err and 0.8 <= took < 3, f"{code} {err!r} {took:.2f} s")
    hole = BlackHole("127.0.0.2")
    try:
        srv = OneShotServer(socket.AF_INET, "127.0.0.1", b"shared\n", port=hole.port)
    except OSError as exc:
        hole.close()
        check("bind a server on 127.0.0.1 at the black hole's port", False, str(exc))
        return
    share_hosts = write_conf(tmp, "share-hosts", "127.0.0.2 share.test\n127.0.0.1 share.test\n")
    code, out, err, took = connect("share.test", hole.port, 2000, hosts_file=share_hosts)
    srv.close()
    hole.close()
    check("a silent first address gets only its share of the time (about half)",
          code == 0 and out.endswith("shared\n") and 0.8 <= took < 1.9,
          f"{code} {out!r} {err!r} {took:.2f} s")
    for args, what in [
        (["connect", "127.0.0.1", "80"], "a missing time limit"),
        (["connect", "127.0.0.1", "x", "1000"], "a port name"),
        (["connect", "-x", "127.0.0.1", "80", "1000"], "an unknown option"),
    ]:
        code, out, err, _ = run(*args)
        check(f"connect rejects {what}", code == 2, f"{code} {err!r}")
    code, out, err, _ = run("connect", "127.0.0.1", "0", "1000")
    check("connect to port 0 is EINVAL", code == 1 and "Invalid argument" in err,
          f"{code} {err!r}")


def main():
    if not RESOLV_TEST.exists():
        print(f"{NAME}: FAIL: missing {RESOLV_TEST}", file=sys.stderr)
        return 1
    try:
        server = dnsserver.DnsServer(("127.0.0.1", "127.0.0.2"))
    except OSError as exc:
        check("start the scripted DNS server on 127.0.0.1 and 127.0.0.2", False, str(exc))
        return 1
    try:
        with tempfile.TemporaryDirectory() as tmp:
            os.chmod(tmp, 0o755)
            lookup_cases(server, tmp)
            file_cases(server, tmp)
            connect_cases(server, tmp)
    finally:
        server.close()
    reports = BUILD / "reports"
    reports.mkdir(parents=True, exist_ok=True)
    stamp = time.strftime("%Y%m%dT%H%M%SZ", time.gmtime())
    report = reports / f"resolv-host-test-{stamp}-{os.getpid()}.txt"
    report.write_text(
        f"test: sloplibc resolver and TCP connect host suite\nwhen: {stamp}\n"
        f"binary: {RESOLV_TEST}\nuid: {os.geteuid()}\nchecks: {checks}\nfailures: {failures}\n"
        f"result: {'FAIL' if failures else 'PASS'}\n" + "\n".join(log_lines) + "\n")
    if failures:
        print(f"{NAME}: FAIL ({failures} of {checks} checks); report: {report}",
              file=sys.stderr)
        return 1
    print(f"{NAME}: PASS ({checks} checks); report: {report}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
