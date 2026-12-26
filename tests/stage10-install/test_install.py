#!/usr/bin/env python3
"""What stage10-install refuses, and that it writes nothing before the answer, on the host.

The program itself is /init of the installation medium, writes to a disk and never runs here.
stage10-install-steps is its source with every function that reaches a file or the system
replaced (steps.c). Before it runs, its object file must not use any other function than those
below, nor call the kernel itself.

usage: test_install.py STEPS OBJECT CC
"""
import os
import re
import shlex
import subprocess
import sys
import tempfile

# What steps.o may call in the C library: nothing that opens or changes a file.
HARMLESS = {"_exit", "fflush", "memcmp", "memcpy", "memset", "printf", "read",
            "stderr", "stdout", "strcmp",
            "strlen", "strncmp", "vfprintf"}
# The instructions that call the kernel, as objdump writes them.
KERNEL = re.compile(r"\b(?:syscall|sysenter)\b|\bint +\$0x80")
SIZE = 321 * 1024 * 1024
ANSWER = b"INSTALL vda\n"
ABORTED = "Installation aborted.\n"
checks = 0


def check(ok, what):
    global checks
    checks += 1
    if not ok:
        sys.exit(f"stage10-install-test: FAIL: {what}")


def reaches(path):
    """What an object file has that could reach the host: other functions of the C library, and
    instructions that call the kernel without one."""
    def output(*command):
        return subprocess.run([*command, path], capture_output=True, text=True, check=True,
                              env={"LC_ALL": "C", "PATH": "/usr/bin:/bin"}).stdout

    used = {words[7] for words in map(str.split, output("readelf", "-sW").splitlines())
            if len(words) == 8 and words[6] == "UND"}
    return sorted(used - HARMLESS) + sorted(set(KERNEL.findall(output("objdump", "-d"))))


def test_reaches():
    """Programs that must be refused. They are only compiled, never linked or started."""
    with tempfile.TemporaryDirectory() as directory:
        source, compiled = (os.path.join(directory, name) for name in ("bad.c", "bad.o"))
        for body, found in (
                ('__asm__("syscall");', "syscall"), ('__asm__("sysenter");', "sysenter"),
                ('__asm__("int $0x80");', "int    $0x80"),
                ("int unlink(const char *); unlink(\"/x\");", "unlink"),
                ("int strcmp(const char *, const char *); value = strcmp(argv[0], argv[1]);", None)):
            with open(source, "w") as file:
                file.write(f"int value;\nint main(int argc, char *argv[]);\n"
                           f"int main(int argc, char *argv[]) {{ {body} return argc; }}\n")
            subprocess.run([*shlex.split(CC), "-ffreestanding", "-c", "-o", compiled, source],
                           check=True)
            check(reaches(compiled) == ([found] if found else []),
                  f"{body} is found as {reaches(compiled)}")


def run(text, failing="", pid=1):
    result = subprocess.run([STEPS, str(pid), failing], input=text, capture_output=True,
                            timeout=60)
    return result.returncode, result.stdout.decode().splitlines(), result.stderr.decode()


def main():
    test_reaches()
    found = reaches(OBJECT)
    check(not found, f"steps.c does not replace {found}")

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
                "image is a directory", "short image", "large image", "image unknown",
                "disk is a file", "disk unknown", "large sectors", "small sectors",
                "sectors unknown", "small disk", "large disk", "disk size unknown")),
            *((what, "Disk not blank or unreadable; refusing install.\n") for what in (
                "first byte used", "last byte used", "unreadable disk", "short disk")),
            ("message Slopinux installer", "")):
        found = run(ANSWER, failing)
        check(found == (0, ends(0, 0), message + ABORTED), f"{failing}: {found}")

    for text in (b"", b"\n", b"INSTALL vda", b"install vda\n", b"INSTALL vdb\n", b"INSTALL  vda\n",
                 b"INSTALL vda \n", b"INSTALL vda\r\n", b" INSTALL vda\n", b"yes\n", b"INSTALL\n"):
        status, steps, errors = run(text)
        check((status, steps) == (0, ends(0, 0)) and "INSTALL vda to confirm" in errors
              and errors.endswith(ABORTED), f"answer {text}: {status} {steps} {errors}")

    found = run(b"INSTALL vda", "read answer")
    check(found[:2] == (0, ends(0, 0)) and found[2].endswith(ABORTED), f"no answer: {found}")

    # What goes wrong later must not be called an installation.
    last = SIZE - 65536
    for failing, steps in (("read image", ends(last, 0)), ("write", ends(last, 0)),
                           ("fsync", ends(SIZE, 0, "fsync")), ("flush", ends(SIZE, 0, "fsync")),
                           *((f"seek 1{how}", ends(0, 0)) for how in ("", " elsewhere")),
                           *((f"seek {number}{how}", ends(SIZE, 0, "fsync"))
                             for number in (2, 3) for how in ("", " elsewhere")),
                           ("reread image", ends(SIZE, last, "fsync")),
                           ("short read back", ends(SIZE, SIZE, "fsync")),
                           ("read back", ends(SIZE, SIZE, "fsync")),
                           ("close image", ends(SIZE, SIZE, "fsync")),
                           ("close", ends(SIZE, SIZE, "fsync"))):
        found = run(ANSWER, failing)
        check(found[:2] == (0, steps) and found[2].endswith(ABORTED), f"{failing}: {found}")

    found = run(b"", "power off")
    check(found == (0, [*ends(0, 0), "sleep"], found[2])
          and found[2].endswith(f"{ABORTED}Poweroff failed\n"), f"no power off: {found}")
    found = run(ANSWER, pid=7)
    check(found == (1, [], ""), f"not as PID 1: {found}")
    print(f"stage10-install-test: PASS ({checks} checks)")


if __name__ == "__main__":
    STEPS, OBJECT, CC = sys.argv[1:]
    main()
