#!/usr/bin/env python3
"""Unit tests for scripts/tests/hostcaps.py (issue #84).

Feeds the guard made-up /proc/PID/status texts: every capability bit alone in the
effective and in the ambient set, the other sets, root, and missing, repeated and
malformed fields, which must all count as "held". Then runs the command line. Nothing
here needs or uses a privilege.
"""

import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import hostcaps  # noqa: E402

NAME = "hostcaps-test"
SCRIPT = Path(__file__).resolve().parent / "hostcaps.py"
failures = 0
checks = 0


def check(name, condition, detail=""):
    global failures, checks
    checks += 1
    if not condition:
        failures += 1
        print(f"{NAME}: FAIL: {name}{': ' + detail if detail else ''}", file=sys.stderr)


def status(eff=0, amb=0, prm=0, inh=0, bnd=0):
    """A status text shaped like the kernel's (Documentation/filesystems/proc.rst)."""
    return ("Name:\tpython3\nUmask:\t0022\nState:\tR (running)\nUid:\t1000\t1000\t1000\t1000\n"
            f"CapInh:\t{inh:016x}\nCapPrm:\t{prm:016x}\nCapEff:\t{eff:016x}\n"
            f"CapBnd:\t{bnd:016x}\nCapAmb:\t{amb:016x}\nNoNewPrivs:\t0\n")


def main():
    all_caps = (1 << 41) - 1
    net_admin, sys_module = 1 << 12, 1 << 16
    both = ["net_admin", "sys_module"]

    check("the bit numbers are those of capabilities(7)",
          hostcaps.CAPABILITIES == {"net_admin": 12, "sys_module": 16})
    check("the sets are parsed as hexadecimal",
          hostcaps.capability_sets(status(eff=0x1000, amb=0xA0000001234)) ==
          {"CapEff": 0x1000, "CapAmb": 0xA0000001234})

    check("no capability: nothing is held",
          not hostcaps.holds(status(), "net_admin") and
          not hostcaps.holds(status(), "sys_module") and
          hostcaps.privilege(both, status(), euid=1000) is None)
    # Each bit of a 64-bit set alone: only bits 12 and 16 matter, each for its own name.
    for field in ("eff", "amb"):
        for bit in range(64):
            text = status(**{field: 1 << bit})
            check(f"bit {bit} alone in the {field} set",
                  hostcaps.holds(text, "net_admin") == (bit == 12) and
                  hostcaps.holds(text, "sys_module") == (bit == 16), text)
    for name, bit in (("net_admin", net_admin), ("sys_module", sys_module)):
        other = "sys_module" if name == "net_admin" else "net_admin"
        for field in ("eff", "amb"):
            text = status(**{field: bit})
            reason = hostcaps.privilege([name], text, euid=1000)
            check(f"CAP_{name.upper()} in the {field} set is reported",
                  reason is not None and f"CAP_{name.upper()}" in reason, repr(reason))
            check(f"CAP_{name.upper()} in the {field} set does not stand for the other one",
                  hostcaps.privilege([other], text, euid=1000) is None)
            check(f"CAP_{name.upper()} in the {field} set is found among several names",
                  hostcaps.privilege(both, text, euid=1000) is not None)
        check(f"every capability but CAP_{name.upper()} leaves it not held",
              not hostcaps.holds(status(eff=all_caps & ~bit, amb=all_caps & ~bit), name))
    check("every capability is held when all bits are set",
          hostcaps.holds(status(eff=all_caps), "net_admin") and
          hostcaps.holds(status(eff=all_caps), "sys_module"))
    check("the permitted, inheritable and bounding sets alone do not count",
          hostcaps.privilege(both, status(prm=all_caps, inh=all_caps, bnd=all_caps),
                             euid=1000) is None)

    check("root is privileged whatever the sets say",
          hostcaps.privilege(both, status(), euid=0) == "running as root")
    check("root is privileged with no status text",
          hostcaps.privilege(both, "", euid=0) == "running as root")

    # Anything that cannot be read with certainty counts as held.
    good = status()
    unknown = [
        ("an empty status text", ""),
        ("no CapEff line", good.replace("CapEff:", "CapXxx:")),
        ("no CapAmb line", good.replace("CapAmb:", "CapXxx:")),
        ("an empty CapEff value", good.replace(f"CapEff:\t{0:016x}", "CapEff:\t")),
        ("a CapEff value that is not hexadecimal",
         good.replace(f"CapEff:\t{0:016x}", "CapEff:\tzzzz")),
        ("a CapEff value with a 0x prefix",
         good.replace(f"CapEff:\t{0:016x}", "CapEff:\t0x0")),
        ("a CapEff value with a sign", good.replace(f"CapEff:\t{0:016x}", "CapEff:\t-0")),
        ("a CapAmb value with an underscore",
         good.replace(f"CapAmb:\t{0:016x}", "CapAmb:\t0_0")),
        ("a repeated CapEff line", good + f"CapEff:\t{0:016x}\n"),
    ]
    for what, text in unknown:
        check(f"{what} counts as held",
              hostcaps.holds(text, "net_admin") and hostcaps.holds(text, "sys_module") and
              hostcaps.privilege(["net_admin"], text, euid=1000) is not None, repr(text))
    check("a file that cannot be read gives an empty text",
          hostcaps.read_status("/nonexistent/status") == "")
    check("this process's own status has both sets",
          None not in hostcaps.capability_sets(hostcaps.read_status()).values(),
          repr(hostcaps.capability_sets(hostcaps.read_status())))

    # The command line the shell suites use: 0 only for "unprivileged".
    def run(*args):
        result = subprocess.run([sys.executable, str(SCRIPT), *args], stdout=subprocess.PIPE,
                                stderr=subprocess.PIPE, timeout=30)
        return result.returncode, result.stdout.decode(), result.stderr.decode()

    expected = hostcaps.privilege(both)
    code, out, err = run("net_admin", "sys_module")
    check("the command agrees with the function for this process",
          (code, out) == ((0, "") if expected is None else (1, expected + "\n")),
          f"{code} {out!r} {err!r} (function: {expected!r})")
    for args, what in [((), "no capability"), (("sys_admin",), "an unknown capability"),
                       (("net_admin", "bogus"), "an unknown second capability")]:
        code, out, err = run(*args)
        check(f"{what} is a usage error (exit 2)",
              code == 2 and out == "" and "usage:" in err, f"{code} {out!r} {err!r}")

    if failures:
        print(f"{NAME}: FAIL ({failures} of {checks} checks)", file=sys.stderr)
        return 1
    print(f"{NAME}: PASS ({checks} checks)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
