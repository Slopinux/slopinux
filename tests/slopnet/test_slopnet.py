#!/usr/bin/env python3
"""Host tests for slopnet (Stage 9).

Read-only commands run against the host's own interfaces. Commands that would change
the network are tried only when not running as root, where the kernel refuses them
(AGENTS.md §7: the host's network configuration is never changed). Changing
interfaces, addresses and routes is tested in QEMU (run-test-slopnet).
"""

import os
import re
import subprocess
import sys
import time
from pathlib import Path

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


def main():
    if not SLOPNET.exists():
        print(f"{NAME}: FAIL: missing {SLOPNET}", file=sys.stderr)
        return 1
    test_dispatch()
    test_link()
    test_addr()
    test_route()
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
