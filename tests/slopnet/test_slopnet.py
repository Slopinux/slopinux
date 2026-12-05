#!/usr/bin/env python3
"""Host tests for slopnet (Stage 9).

Read-only commands run against the host's own interfaces. Commands that would change
the network are tried only when not running as root, where the kernel refuses them
(AGENTS.md §7: the host's network configuration is never changed). Changing
interfaces, addresses and routes is tested in QEMU (run-test-slopnet).
"""

import os
import re
import socket
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import dnsserver  # noqa: E402  (tests/slopnet/dnsserver.py)

ROOT = Path(__file__).resolve().parents[2]
BUILD = Path(os.environ.get("BUILD", ROOT / "build"))
SLOPNET = BUILD / "bin" / "slopnet"
NAME = "slopnet-test"
failures = 0
checks = 0
log_lines = []

LINK_LINE = re.compile(r"^[!-~]+ index=\d+ state=(up|down) carrier=(yes|no) mtu=\d+ "
                       r"mac=([0-9a-f]{2}(:[0-9a-f]{2})*|none) flags=[a-z_,]+$")
ADDR_LINE = re.compile(r"^[!-~]+ (inet [0-9.]+/\d+|inet6 [0-9a-f:.]+/\d+) "
                       r"scope=(global|site|link|host|\d+)$")
ROUTE_LINE = re.compile(r"^(inet|inet6) (default|[0-9a-f:.]+/\d+)( via=[0-9a-f:.]+)?"
                        r"( dev=[!-~]+)? proto=[a-z0-9]+ scope=[a-z0-9]+"
                        r"( src=[0-9a-f:.]+)?( metric=\d+)?$")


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


def run(*args, stdout=subprocess.PIPE):
    result = subprocess.run([str(SLOPNET), *args], stdout=stdout, stderr=subprocess.PIPE,
                            timeout=20)
    out = result.stdout.decode(errors="replace") if result.stdout is not None else ""
    return result.returncode, out, result.stderr.decode(errors="replace")


def expect_status(args, status, name, stderr_has=None):
    code, out, err = run(*args)
    ok = code == status and (stderr_has is None or stderr_has in err)
    check(name, ok, f"status {code}, stdout {out!r}, stderr {err!r}")
    return out


def test_dispatch():
    code, out, err = run()
    check("no command is a usage error", code == 2 and out == "" and "usage:" in err,
          f"{code} {out!r} {err!r}")
    code, out, err = run("--help")
    check("--help exits 0 with the command list", code == 0 and "slopnet link" in err)
    expect_status(["bogus"], 2, "an unknown command is a usage error", "unknown command")


def test_link():
    code, out, err = run("link")
    lines = out.splitlines()
    check("link lists interfaces", code == 0 and len(lines) >= 1, f"{code} {err!r}")
    bad = [line for line in lines if not LINK_LINE.match(line)]
    check("every link line has the documented format", not bad, repr(bad))
    lo = [line for line in lines if line.startswith("lo ")]
    check("link lists lo as a loopback interface",
          len(lo) == 1 and "loopback" in lo[0].split("flags=")[1], repr(lines))
    code, out, err = run("link", "show", "lo")
    check("link show lo prints only lo",
          code == 0 and len(out.splitlines()) == 1 and out.startswith("lo index="),
          f"{code} {out!r} {err!r}")
    check("link show agrees with link", out.splitlines() == lo, f"{out!r} {lo!r}")
    expect_status(["link", "show", "slop-none0"], 1, "link show of a missing interface fails",
                  "no such interface")
    expect_status(["link", "set", "lo", "sideways"], 2, "link set with a bad state is a usage error")
    expect_status(["link", "set"], 2, "link set without arguments is a usage error")
    expect_status(["link", "show", "lo", "extra"], 2, "link show with two names is a usage error")
    expect_status(["link", "flip"], 2, "an unknown link subcommand is a usage error")
    expect_status(["link", "set", "slop-none0", "up"], 1,
                  "link set of a missing interface fails", "no such interface")
    with open("/dev/full", "wb") as full:
        code, _, err = run("link", stdout=full)
    check("a failed write of the listing exits 1", code == 1 and "write" in err,
          f"{code} {err!r}")


def test_addr():
    code, out, err = run("addr")
    lines = out.splitlines()
    check("addr lists addresses", code == 0, f"{code} {err!r}")
    bad = [line for line in lines if not ADDR_LINE.match(line)]
    check("every addr line has the documented format", not bad, repr(bad))
    check("addr shows 127.0.0.1/8 on lo", "lo inet 127.0.0.1/8 scope=host" in lines,
          repr(lines))
    if Path("/proc/net/if_inet6").exists():
        check("addr shows ::1/128 on lo", "lo inet6 ::1/128 scope=host" in lines,
              repr(lines))
    code, out, err = run("addr", "show", "lo")
    check("addr show lo prints only lo",
          code == 0 and out != "" and all(line.startswith("lo ") for line in out.splitlines()),
          f"{code} {out!r}")
    expect_status(["addr", "show", "slop-none0"], 1, "addr show of a missing interface fails",
                  "no such interface")
    for args, what in [
        (["addr", "add", "10.9.0.1", "dev", "lo"], "an address without a length"),
        (["addr", "add", "10.9.0.1/33", "dev", "lo"], "an IPv4 length over 32"),
        (["addr", "add", "fd00::1/129", "dev", "lo"], "an IPv6 length over 128"),
        (["addr", "add", "10.9.0.256/24", "dev", "lo"], "a malformed address"),
        (["addr", "add", "default", "dev", "lo"], "default as an address"),
        (["addr", "add", "10.9.0.1/24", "lo"], "a missing dev keyword"),
        (["addr", "add", "10.9.0.1/024x", "dev", "lo"], "a malformed length"),
        (["addr", "flip"], "an unknown subcommand"),
        (["addr", "show", "lo", "extra"], "two interface names"),
    ]:
        expect_status(args, 2, f"addr rejects {what}")
    expect_status(["addr", "add", "10.9.0.1/24", "dev", "slop-none0"], 1,
                  "addr add on a missing interface fails", "no such interface")


def test_route():
    code, out, err = run("route")
    lines = out.splitlines()
    check("route lists the main table", code == 0, f"{code} {err!r}")
    bad = [line for line in lines if not ROUTE_LINE.match(line)]
    check("every route line has the documented format", not bad, repr(bad))
    code2, out2, _ = run("route", "show")
    check("route show equals route", code2 == 0 and out2 == out)
    for args, what in [
        (["route", "add", "10.0.0.1/8", "dev", "lo"], "host bits in the destination"),
        (["route", "add", "10.0.0.0/8"], "a route with neither via nor dev"),
        (["route", "add", "10.0.0.0/8", "via", "::1"], "a gateway of the other family"),
        (["route", "add", "10.0.0.0/8", "via", "10.0.0.1", "metric", "0"], "metric 0"),
        (["route", "add", "10.0.0.0/8", "via", "10.0.0.1", "metric", "4294967296"],
         "a metric over 32 bits"),
        (["route", "add", "10.0.0.0/8", "via"], "a keyword without a value"),
        (["route", "add", "10.0.0.0/8", "via", "x"], "a malformed gateway"),
        (["route", "add", "10.0.0.0/8", "dev", "lo", "dev", "lo"], "dev given twice"),
        (["route", "add", "10.0.0.0/8", "weight", "3"], "an unknown keyword"),
        (["route", "add", "nowhere", "dev", "lo"], "a malformed destination"),
        (["route", "add"], "no destination"),
        (["route", "show", "extra"], "show with an argument"),
    ]:
        expect_status(args, 2, f"route rejects {what}")
    expect_status(["route", "add", "10.0.0.0/8", "dev", "slop-none0"], 1,
                  "route add on a missing interface fails", "no such interface")


PING_REPLY = re.compile(r"^reply from (\S+): seq=(\d+) time=\d+\.\d{3} ms$")


def can_ping(family):
    """True if this process may send ICMP echo (ping socket or raw socket)."""
    proto = socket.IPPROTO_ICMP if family == socket.AF_INET else socket.IPPROTO_ICMPV6
    for kind in (socket.SOCK_DGRAM, socket.SOCK_RAW):
        try:
            socket.socket(family, kind, proto).close()
            return True
        except OSError:
            pass
    return False


def have_ipv6_loopback():
    try:
        with socket.socket(socket.AF_INET6, socket.SOCK_DGRAM) as s:
            s.bind(("::1", 0))
        return True
    except OSError:
        return False


def test_ping():
    for args, what in [
        (["ping"], "no host"),
        (["ping", "-c", "0", "127.0.0.1"], "a count of 0"),
        (["ping", "-c", "1001", "127.0.0.1"], "a count over 1000"),
        (["ping", "-c", "x", "127.0.0.1"], "a malformed count"),
        (["ping", "-W", "0", "127.0.0.1"], "a timeout of 0"),
        (["ping", "-W", "61", "127.0.0.1"], "a timeout over 60"),
        (["ping", "-q", "127.0.0.1"], "an unknown option"),
        (["ping", "-c"], "an option without a value"),
        (["ping", "127.0.0.1", "127.0.0.2"], "two hosts"),
    ]:
        expect_status(args, 2, f"ping rejects {what}")
    expect_status(["ping", "-c", "1", "not-an-address"], 1,
                  "ping of an unresolvable host fails", "not-an-address")
    targets = [(socket.AF_INET, "127.0.0.1")]
    if have_ipv6_loopback():
        targets.append((socket.AF_INET6, "::1"))
    for family, host in targets:
        if not can_ping(family):
            log_lines.append(f"{NAME}: SKIP: ping {host} (no ping or raw socket allowed)")
            print(log_lines[-1])
            continue
        start = time.monotonic()
        code, out, err = run("ping", "-c", "2", "-W", "2", host)
        took = time.monotonic() - start
        lines = out.splitlines()
        replies = [PING_REPLY.match(line) for line in lines[:2]]
        check(f"ping {host} gets two replies",
              code == 0 and len(lines) == 3 and all(replies) and
              [m.group(1) for m in replies] == [host, host] and
              [m.group(2) for m in replies] == ["1", "2"] and
              lines[2] == f"{host}: 2 sent, 2 received", f"{code} {out!r} {err!r}")
        check(f"ping {host} waits about a second between requests", 0.9 <= took < 5,
              f"{took:.2f} s")
    if can_ping(socket.AF_INET):
        # 192.0.2.0/24 is TEST-NET-1 (RFC 5737): nothing answers it.
        code, out, err = run("ping", "-c", "1", "-W", "1", "192.0.2.1")
        # With no route the send itself fails, so 0 requests count as sent.
        check("ping of an address that does not answer exits 1",
              code == 1 and re.search(r"(^|\n)192\.0\.2\.1: [01] sent, 0 received\n$", out),
              f"{code} {out!r} {err!r}")


class OneShotServer:
    """A TCP server on loopback that sends PAYLOAD to one client, then closes."""

    def __init__(self, family, host, payload, linger=0.0):
        self.sock = socket.socket(family, socket.SOCK_STREAM)
        self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.sock.bind((host, 0))
        self.sock.listen(1)
        self.sock.settimeout(20)
        self.port = self.sock.getsockname()[1]
        self.payload = payload
        self.linger = linger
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
                time.sleep(self.linger)
            except OSError:
                pass

    def close(self):
        self.sock.close()
        self.thread.join(timeout=25)


def closed_port(family, host):
    with socket.socket(family, socket.SOCK_STREAM) as s:
        s.bind((host, 0))
        return s.getsockname()[1]


def test_connect():
    for args, what in [
        (["connect"], "no arguments"),
        (["connect", "127.0.0.1"], "a missing port"),
        (["connect", "127.0.0.1", "0"], "port 0"),
        (["connect", "127.0.0.1", "65536"], "a port over 65535"),
        (["connect", "127.0.0.1", "http"], "a port name"),
        (["connect", "-W", "0", "127.0.0.1", "80"], "a timeout of 0"),
        (["connect", "127.0.0.1", "80", "extra"], "an extra argument"),
    ]:
        expect_status(args, 2, f"connect rejects {what}")
    families = [(socket.AF_INET, "127.0.0.1")]
    if have_ipv6_loopback():
        families.append((socket.AF_INET6, "::1"))
    for family, host in families:
        server = OneShotServer(family, host, b"slopnet-host-ok\n")
        code, out, err = run("connect", host, str(server.port))
        server.close()
        check(f"connect to {host} prints what the server sends",
              code == 0 and out == "slopnet-host-ok\n" and
              f"connected to {host} port {server.port}" in err, f"{code} {out!r} {err!r}")
        port = closed_port(family, host)
        expect_status(["connect", host, str(port)], 1,
                      f"connect to a closed port on {host} fails", "Connection refused")
    server = OneShotServer(socket.AF_INET, "127.0.0.1", bytes(range(256)) * 40)
    code, out_bytes, _ = run_bytes("connect", "127.0.0.1", str(server.port))
    server.close()
    check("connect copies at most 4096 bytes",
          code == 0 and out_bytes == (bytes(range(256)) * 16), f"{code} {len(out_bytes)}")
    server = OneShotServer(socket.AF_INET, "127.0.0.1", b"", linger=5)
    start = time.monotonic()
    code, out, err = run("connect", "-W", "1", "127.0.0.1", str(server.port))
    took = time.monotonic() - start
    server.close()
    check("connect to a silent server stops after the timeout",
          code == 0 and out == "" and took < 4, f"{code} {out!r} {took:.2f} s")


def run_bytes(*args):
    result = subprocess.run([str(SLOPNET), *args], stdout=subprocess.PIPE,
                            stderr=subprocess.PIPE, timeout=20)
    return result.returncode, result.stdout, result.stderr.decode(errors="replace")


def write_conf(directory, name, text, mode=0o644):
    path = Path(directory) / name
    path.write_bytes(text if isinstance(text, bytes) else text.encode())
    path.chmod(mode)
    return path


def test_up_plan():
    with tempfile.TemporaryDirectory() as tmp:
        code, out, err = run("up", "-n", "-d", tmp)
        check("up -n with no files plans only lo", code == 0 and out == "link lo up\n",
              f"{code} {out!r} {err!r}")
        code, out, err = run("up", "-n", "-d", str(Path(tmp) / "missing"))
        check("up -n with no directory plans only lo", code == 0 and out == "link lo up\n",
              f"{code} {out!r} {err!r}")
        write_conf(tmp, "eth1.conf", "method = dhcp\nnameserver = 9.9.9.9\n")
        write_conf(tmp, "eth0.conf",
                   "# static test\n  address = 10.0.2.15/24  \n"
                   "address=fd00:0:0:0::15/64\ngateway = 10.0.2.2\ngateway = fd00::2\r\n"
                   "\nnameserver = 10.0.2.3\n")
        write_conf(tmp, "notes.txt", "ignored = yes\n")
        write_conf(tmp, ".hidden.conf", "ignored = yes\n")
        code, out, err = run("up", "-n", "-d", tmp)
        expected = ("link lo up\n"
                    "link eth0 up\naddr add 10.0.2.15/24 dev eth0\naddr add fd00::15/64 dev eth0\n"
                    "route add default via 10.0.2.2 dev eth0\n"
                    "route add default via fd00::2 dev eth0\n"
                    "link eth1 up\ndhcp eth1\n"
                    "nameserver 10.0.2.3\nnameserver 9.9.9.9\n")
        check("up -n prints the plan in file-name order", code == 0 and out == expected,
              f"{code} {out!r} {err!r}")
    bad_files = [
        ("method = bootp\n", "method must be static or dhcp", "an unknown method"),
        ("address = 10.0.2.15\n", "expected ADDRESS/LENGTH", "an address without a length"),
        ("address = default\n", "expected ADDRESS/LENGTH", "default as an address"),
        ("address = 10.0.2.256/24\n", "expected ADDRESS/LENGTH", "a malformed address"),
        ("gateway = 10.0.2.2\ngateway = 10.0.2.3\n", "a second IPv4 gateway", "two IPv4 gateways"),
        ("gateway = 10.0.2.0/24\n", "not an address", "a gateway with a length"),
        ("nameserver = a.b.c.d\n", "not an address", "a malformed nameserver"),
        ("nameserver = 1.1.1.1\n" * 4, "more than 3 nameservers", "four nameservers"),
        ("address = 10.0.0.1/8\n" * 9, "more than 8 addresses", "nine addresses"),
        ("colour = blue\n", "unknown key", "an unknown key"),
        ("address 10.0.0.1/8\n", "expected key = value", "a line without '='"),
        ("method = dhcp\naddress = 10.0.0.1/8\n", "takes no address", "dhcp with an address"),
        ("# " + "x" * 300 + "\n", "longer than 256", "an over-long line"),
        (b"method = static\x00\n", "NUL byte", "a NUL byte"),
        ("#" * 9000, "larger than", "an over-large file"),
    ]
    for text, message, what in bad_files:
        with tempfile.TemporaryDirectory() as tmp:
            write_conf(tmp, "eth0.conf", text)
            expect_status(["up", "-n", "-d", tmp], 1, f"up rejects {what}", message)
    with tempfile.TemporaryDirectory() as tmp:
        target = write_conf(tmp, "real", "method = dhcp\n")
        (Path(tmp) / "eth0.conf").symlink_to(target)
        expect_status(["up", "-n", "-d", tmp], 1, "up refuses a symlinked file",
                      "Too many levels of symbolic links")
    with tempfile.TemporaryDirectory() as tmp:
        (Path(tmp) / "eth0.conf").mkdir()
        expect_status(["up", "-n", "-d", tmp], 1, "up refuses a directory named IFACE.conf")
    with tempfile.TemporaryDirectory() as tmp:
        for i in range(9):
            write_conf(tmp, f"eth{i}.conf", "method = dhcp\n")
        expect_status(["up", "-n", "-d", tmp], 1, "up refuses more than 8 interface files",
                      "more than 8 interface files")
    with tempfile.TemporaryDirectory() as tmp:
        write_conf(tmp, "abcdefghijklmnop.conf", "method = dhcp\n")
        write_conf(tmp, ".conf", "method = dhcp\n")
        expect_status(["up", "-n", "-d", tmp], 1, "up refuses an interface name over 15 bytes",
                      "IFACE.conf")
    for args, what in [(["up", "-d"], "-d without a directory"), (["up", "-x"], "an unknown option"),
                       (["up", "eth0"], "an operand")]:
        expect_status(args, 2, f"up rejects {what}")


def test_lookup():
    try:
        server = dnsserver.DnsServer(("127.0.0.1", "127.0.0.2"))
    except OSError as exc:
        check("start the scripted DNS server on 127.0.0.1 and 127.0.0.2", False, str(exc))
        return
    try:
        lookup_cases(server)
    finally:
        server.close()


def lookup_cases(server):
    port = str(server.port)
    with tempfile.TemporaryDirectory() as tmp:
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
        base = ["lookup", "-c", str(resolv), "-H", str(empty), "-p", port]

        def lookup(*args, hosts_file=None, resolv_file=None):
            argv = ["lookup", "-c", str(resolv_file or resolv), "-H", str(hosts_file or empty),
                    "-p", port, *args]
            start = time.monotonic()
            code, out, err = run(*argv)
            return code, out, err, time.monotonic() - start

        def expect_lookup(args, lines, name, **kw):
            code, out, err, _ = lookup(*args, **kw)
            check(name, code == 0 and out.splitlines() == lines, f"{code} {out!r} {err!r}")

        expect_lookup(["a.test"], ["a.test inet 192.0.2.1", "a.test inet6 2001:db8::1"],
                      "lookup returns A and AAAA answers")
        expect_lookup(["-4", "a.test"], ["a.test inet 192.0.2.1"], "lookup -4 asks only for A")
        before = len(server.queries("a.test"))
        expect_lookup(["-6", "a.test"], ["a.test inet6 2001:db8::1"],
                      "lookup -6 asks only for AAAA")
        check("lookup -6 sent no A query",
              [q[3] for q in server.queries("a.test")[before:]] == [dnsserver.AAAA],
              repr(server.queries("a.test")))
        expect_lookup(["multi.test"], ["multi.test inet 192.0.2.10", "multi.test inet 192.0.2.11"],
                      "lookup returns every address")
        expect_lookup(["v4only.test"], ["v4only.test inet 192.0.2.12"],
                      "a name with only an IPv4 address")
        expect_lookup(["A.TeSt."], ["A.TeSt. inet 192.0.2.1", "A.TeSt. inet6 2001:db8::1"],
                      "names compare without case and with a final dot")
        expect_lookup(["alias.test"], ["alias.test cname a.test", "alias.test inet 192.0.2.1",
                                       "alias.test inet6 2001:db8::1"],
                      "lookup follows a compressed CNAME chain")
        expect_lookup(["order.test"], ["order.test cname a.test", "order.test inet 192.0.2.1",
                                       "order.test inet6 2001:db8::1"],
                      "lookup follows a CNAME listed after its target")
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
            (["nx.test"], "no such name", "NXDOMAIN fails with 'no such name'"),
            (["nodata.test"], "no address of that family", "an empty answer fails"),
            (["-6", "v4only.test"], "no address of that family",
             "lookup -6 of an IPv4-only name fails"),
            (["allfail.test"], "failed to answer", "SERVFAIL from every server fails"),
            (["-4", "loop.test"], "malformed reply", "a compression loop is rejected"),
            (["-4", "fwdptr.test"], "malformed reply", "a forward pointer is rejected"),
            (["-4", "short.test"], "malformed reply", "an A record of 2 bytes is rejected"),
            (["-4", "cnameloop.test"], "malformed reply", "a CNAME loop is rejected"),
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

        before = len(server.queries())
        expect_lookup(["a.test"], ["a.test inet 192.0.2.77"], "/etc/hosts wins over DNS",
                      hosts_file=hosts)
        check("a hosts match sends no DNS query", len(server.queries()) == before,
              repr(server.queries()[before:]))
        expect_lookup(["hosted.test"], ["hosted.test inet 192.0.2.77",
                                         "hosted.test inet6 2001:db8::77"],
                      "hosts entries match without case and final dot", hosts_file=hosts)
        expect_lookup(["-6", "hosted.test"], ["hosted.test inet6 2001:db8::77"],
                      "hosts entries are filtered by family", hosts_file=hosts)
        expect_lookup(["after-long-line.test"], ["after-long-line.test inet 192.0.2.78"],
                      "an over-long hosts line is skipped, the rest still read",
                      hosts_file=hosts)
        code, out, err, _ = lookup("skipped.test", hosts_file=hosts)
        check("hosts lines with a bad address are skipped", code == 1, f"{code} {out!r}")
        expect_lookup(["192.0.2.5"], ["192.0.2.5 inet 192.0.2.5"],
                      "a numeric name needs no lookup")
        expect_lookup(["2001:db8::5"], ["2001:db8::5 inet6 2001:db8::5"],
                      "a numeric IPv6 name needs no lookup")
        code, out, err, _ = lookup("-6", "192.0.2.5")
        check("lookup -6 of an IPv4 literal fails", code == 1 and out == "", f"{code} {out!r}")
        code, out, err, _ = lookup("a.test", resolv_file=empty)
        check("no nameservers fails", code == 1 and "no nameservers" in err, f"{code} {err!r}")
        code, out, err, _ = lookup("a.test", resolv_file=none, hosts_file=none)
        check("a missing resolv.conf means no nameservers",
              code == 1 and "no nameservers" in err, f"{code} {err!r}")
        refused = closed_udp_port()
        code, out, err, took = run_timed(["lookup", "-4", "-c", str(resolv), "-H", str(empty),
                                          "-p", str(refused), "a.test"])
        check("a closed DNS port fails quickly", code == 1 and took < 3,
              f"{code} {err!r} {took:.2f} s")

        for args, what in [
            (["lookup"], "no name"),
            (["lookup", "a..test"], "an empty label"),
            (["lookup", ".a.test"], "a leading dot"),
            (["lookup", "a" * 64 + ".test"], "a label over 63 bytes"),
            (["lookup", ".".join(["abcdefghi"] * 26)], "a name over 255 bytes"),
            (["lookup", "bad name.test"], "a space in a name"),
            (["lookup", "-4", "-6", "a.test"], "-4 with -6"),
            (["lookup", "-p", "0", "a.test"], "port 0"),
            (["lookup", "-p", "65536", "a.test"], "a port over 65535"),
            (["lookup", "-x", "a.test"], "an unknown option"),
            (["lookup", "-c"], "-c without a file"),
            (["lookup", "a.test", "b.test"], "two names"),
        ]:
            expect_status(args, 2, f"lookup rejects {what}")
        code, out, err = run(*base, "-4", "nx.test")
        check("lookup output for a failure is empty", out == "", repr(out))


CHECK_LINE = re.compile(r"^links=(\d+)/(\d+) addresses=(\d+) default=(none|inet|inet6|inet,inet6) "
                        r"nameservers=(\d) result=(ok|problem( missing=[a-z,-]+)?)$")


def test_check():
    with tempfile.TemporaryDirectory() as tmp:
        with_ns = write_conf(tmp, "with", "nameserver 127.0.0.1\nnameserver ::1\n")
        without = write_conf(tmp, "without", "# nothing\n")
        code, out, err = run("check", "-c", str(with_ns))
        m = CHECK_LINE.match(out.rstrip("\n"))
        check("check prints one line in the documented format",
              m is not None and out.count("\n") == 1, f"{code} {out!r} {err!r}")
        if m:
            ok = m.group(6) == "ok"
            check("check exits 0 exactly when the result is ok", code == (0 if ok else 1),
                  f"{code} {out!r}")
            check("check counts the nameservers", m.group(5) == "2", out)
            links = [line for line in run("link")[1].splitlines()
                     if "loopback" not in line.split("flags=")[1]]
            up = [line for line in links if "state=up carrier=yes" in line]
            check("check counts the links like slopnet link",
                  (int(m.group(1)), int(m.group(2))) == (len(up), len(links)), out)
        code, out, err = run("check", "-c", str(without))
        check("check without nameservers reports them missing",
              code == 1 and out.rstrip("\n").endswith("nameserver") and "result=problem" in out,
              f"{code} {out!r}")
        with open("/dev/full", "wb") as full:
            code, _, err = run("check", "-c", str(with_ns), stdout=full)
        check("check exits 1 when its output cannot be written", code == 1, f"{code} {err!r}")
    expect_status(["check", "extra"], 2, "check rejects an operand")
    expect_status(["check", "-c"], 2, "check -c without a file is a usage error")


def closed_udp_port():
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def run_timed(args):
    start = time.monotonic()
    code, out, err = run(*args)
    return code, out, err, time.monotonic() - start


def test_dhcp_args():
    # Only argument and lookup errors: a DHCP client never runs on the host (§7).
    expect_status(["dhcp", "-x"], 2, "dhcp rejects an option")
    expect_status(["dhcp", "eth0", "eth1"], 2, "dhcp rejects two interfaces")
    expect_status(["dhcp", "slop-none0"], 1, "dhcp on a missing interface fails",
                  "no such interface")
    expect_status(["dhcp", "x" * 40], 1, "dhcp on an over-long name fails", "no such interface")
    if not Path("/etc/slop/slopnet").exists():
        expect_status(["dhcp"], 1, "dhcp without a configured interface fails",
                      "no interface has method = dhcp")


def test_unprivileged():
    if os.geteuid() == 0:
        log_lines.append(f"{NAME}: SKIP: permission checks (running as root; the host's "
                         "network is never changed)")
        print(log_lines[-1])
        return
    expect_status(["addr", "add", "10.9.0.1/24", "dev", "lo"], 1,
                  "addr add without privilege fails", "Operation not permitted")
    expect_status(["addr", "del", "127.0.0.1/8", "dev", "lo"], 1,
                  "addr del without privilege fails", "Operation not permitted")
    expect_status(["link", "set", "lo", "up"], 1,
                  "link set without privilege fails", "Operation not permitted")
    expect_status(["route", "add", "10.99.0.0/16", "dev", "lo"], 1,
                  "route add without privilege fails", "Operation not permitted")
    expect_status(["route", "del", "default"], 1, "route del without privilege fails",
                  "Operation not permitted")
    with tempfile.TemporaryDirectory() as tmp:
        expect_status(["up", "-d", tmp], 1, "up without privilege fails",
                      "Operation not permitted")


def main():
    if not SLOPNET.exists():
        print(f"{NAME}: FAIL: missing {SLOPNET}", file=sys.stderr)
        return 1
    test_dispatch()
    test_link()
    test_addr()
    test_route()
    test_ping()
    test_connect()
    test_up_plan()
    test_lookup()
    test_check()
    test_dhcp_args()
    test_unprivileged()
    reports = BUILD / "reports"
    reports.mkdir(parents=True, exist_ok=True)
    stamp = time.strftime("%Y%m%dT%H%M%SZ", time.gmtime())
    report = reports / f"slopnet-{stamp}-{os.getpid()}.txt"
    report.write_text(
        f"test: slopnet host suite\nwhen: {stamp}\nbinary: {SLOPNET}\n"
        f"checks: {checks}\nfailures: {failures}\n"
        f"result: {'FAIL' if failures else 'PASS'}\n" + "\n".join(log_lines) + "\n")
    if failures:
        print(f"{NAME}: FAIL ({failures} of {checks} checks); report: {report}",
              file=sys.stderr)
        return 1
    print(f"{NAME}: PASS ({checks} checks); report: {report}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
