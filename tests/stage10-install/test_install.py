#!/usr/bin/env python3
"""What stage10-install refuses, and that it writes nothing before the answer, on the host.

The program itself is /init of the installation medium, writes to a disk and never runs here.
stage10-install-steps is its source with every function that reaches a file or the system
replaced (steps.c). Before it runs, its object file must not use any other function than those
below.

usage: test_install.py STEPS OBJECT
"""
import subprocess
import sys

# What steps.o may call in the C library: nothing that opens or changes a file.
HARMLESS = {"_exit", "fflush", "fprintf", "memcmp", "memcpy", "memset", "printf", "read",
            "stderr", "stdout", "strcmp"}
SIZE = 321 * 1024 * 1024
ANSWER = b"INSTALL vda\n"
ABORTED = "Installation aborted.\n"
checks = 0


def check(ok, what):
    global checks
    checks += 1
    if not ok:
        sys.exit(f"stage10-install-test: FAIL: {what}")


def run(text, failing="", pid=1):
    result = subprocess.run([STEPS, str(pid), failing], input=text, capture_output=True,
                            timeout=60)
    return result.returncode, result.stdout.decode().splitlines(), result.stderr.decode()


def main():
    symbols = subprocess.run(["readelf", "-sW", OBJECT], capture_output=True, text=True,
                             check=True, env={"LC_ALL": "C", "PATH": "/usr/bin:/bin"}).stdout
    used = {words[7] for words in map(str.split, symbols.splitlines())
            if len(words) == 8 and words[6] == "UND"}
    check(used and used <= HARMLESS, f"steps.c does not replace {sorted(used - HARMLESS)}")

    def ends(written, compared, *before):
        return ["mount /dev", *before, f"written {written}, compared {compared}", "power off"]

    status, steps, errors = run(ANSWER)
    check((status, steps) == (0, ends(SIZE, SIZE, "fsync"))
          and errors.endswith("Installation verified. Remove ISO and boot the disk.\n"),
          f"a good disk: {status} {steps} {errors}")

    # Refused before the question, although the answer is there.
    for failing, message in (
            ("mount", ""), ("no image", ""), ("no disk", ""),
            *((what, "Need a 321 MiB virtio disk with 512-byte sectors.\n") for what in (
                "image is a directory", "short image", "disk is a file", "large sectors",
                "small disk", "large disk")),
            *((what, "Disk not blank or unreadable; refusing install.\n") for what in (
                "first byte used", "last byte used", "unreadable disk"))):
        found = run(ANSWER, failing)
        check(found == (0, ends(0, 0), message + ABORTED), f"{failing}: {found}")

    for text in (b"", b"\n", b"INSTALL vda", b"install vda\n", b"INSTALL vdb\n", b"INSTALL  vda\n",
                 b"INSTALL vda \n", b"INSTALL vda\r\n", b" INSTALL vda\n", b"yes\n", b"INSTALL\n"):
        status, steps, errors = run(text)
        check((status, steps) == (0, ends(0, 0)) and "INSTALL vda to confirm" in errors
              and errors.endswith(ABORTED), f"answer {text}: {status} {steps} {errors}")

    # What goes wrong later must not be called an installation.
    last = SIZE - 65536
    for failing, steps in (("read image", ends(last, 0)), ("write", ends(last, 0)),
                           ("fsync", ends(SIZE, 0, "fsync")), ("flush", ends(SIZE, 0, "fsync")),
                           ("read back", ends(SIZE, SIZE, "fsync")),
                           ("close", ends(SIZE, SIZE, "fsync"))):
        found = run(ANSWER, failing)
        check(found[:2] == (0, steps) and found[2].endswith(ABORTED), f"{failing}: {found}")

    found = run(ANSWER, pid=7)
    check(found == (1, [], ""), f"not as PID 1: {found}")
    print(f"stage10-install-test: PASS ({checks} checks)")


if __name__ == "__main__":
    STEPS, OBJECT = sys.argv[1:]
    main()
