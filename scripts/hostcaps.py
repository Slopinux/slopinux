#!/usr/bin/env python3
"""Guard for host test cases that expect the kernel to refuse a privileged call.

Some host suites run a command that would change the host (its network, its kernel
modules) and expect EPERM. That is only safe when the kernel really will refuse, so
those cases are skipped unless this guard says the process is unprivileged
(AGENTS.md §7; issue #84). Being a non-root user is not enough: a non-root process
can hold a capability, e.g. in a container started with extra capabilities.

A capability counts as held when its bit is set in CapEff (what this process may do
now) or CapAmb (what a non-root child keeps across exec) in /proc/self/status. If the
file cannot be read or a field is missing or malformed, the capability counts as
held: an unknown state must never run a case that could change the host.

The suites of slopbox and slopnet use it. It is scripts/hostcaps.py in the Slopinux
repository and sdk/hostcaps.py in a component's; the rules pass its absolute path as
HOSTCAPS.

Usage: hostcaps.py CAPABILITY...   (net_admin, sys_module)
Exit status: 0 if the process is not root and holds none of them; 1 with the reason
on stdout otherwise; 2 for a usage error. A caller runs the case only for 0, and skips it
only if there is a reason.
"""

import os
import string
import sys

# Bit numbers from capabilities(7).
CAPABILITIES = {"net_admin": 12, "sys_module": 16}
FIELDS = ("CapEff", "CapAmb")
STATUS_PATH = "/proc/self/status"


def capability_sets(status_text):
    """The FIELDS of a /proc/PID/status text as integers; None for a field that is
    missing, repeated or not a hexadecimal number."""
    found = {}
    for line in status_text.splitlines():
        name, colon, value = line.partition(":")
        if not colon or name not in FIELDS:
            continue
        value = value.strip()
        # int() alone would also take "0x10", "1_0" and a sign.
        valid = name not in found and value != "" and all(c in string.hexdigits
                                                          for c in value)
        found[name] = int(value, 16) if valid else None
    return {name: found.get(name) for name in FIELDS}


def holds(status_text, capability):
    """True if the capability is in an effective or ambient set, or cannot be ruled
    out."""
    bit = 1 << CAPABILITIES[capability]
    for value in capability_sets(status_text).values():
        if value is None or value & bit:
            return True
    return False


def read_status(path=STATUS_PATH):
    try:
        with open(path, encoding="ascii", errors="replace") as f:
            return f.read()
    except OSError:
        return ""


def privilege(capabilities, status_text=None, euid=None):
    """Why the kernel might not refuse a call that needs one of the capabilities:
    a short reason, or None if the process is not root and holds none of them."""
    if euid is None:
        euid = os.geteuid()
    if euid == 0:
        return "running as root"
    if status_text is None:
        status_text = read_status()
    for capability in capabilities:
        if holds(status_text, capability):
            return f"CAP_{capability.upper()} is held or could not be ruled out"
    return None


def main(argv):
    names = argv[1:]
    if not names or any(name not in CAPABILITIES for name in names):
        print(f"usage: hostcaps.py {{{'|'.join(CAPABILITIES)}}}...", file=sys.stderr)
        return 2
    reason = privilege(names)
    if reason is None:
        return 0
    print(reason)
    return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
