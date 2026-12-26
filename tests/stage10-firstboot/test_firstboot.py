#!/usr/bin/env python3
"""The input checks and the order of the steps of stage10-firstboot, on the host.

The program itself is /init of an installed disk and never runs here. stage10-firstboot-steps is
its source with every function that changes the system replaced by one that prints its name
(steps.c). Before it runs, its object file must not use any other function than those
below, nor call the kernel itself.

usage: test_firstboot.py STEPS OBJECT CC
"""
import os
import re
import resource
import shlex
import subprocess
import sys
import tempfile

# What steps.o may call in the C library: nothing that changes more than its own process.
HARMLESS = {"__errno_location", "_exit", "fork", "memcpy", "read", "stderr", "strcmp",
            "strcpy", "strlen", "strncmp", "vfprintf", "waitpid", "write"}
# The instructions that call the kernel, as objdump writes them.
KERNEL = re.compile(r"\b(?:syscall|sysenter)\b|\bint +\$0x80")
FAILED = "Setup failed. Powering off; retry on next boot.\n"
OFF = ["sync", "power off"]
checks = 0


def check(ok, what):
    global checks
    checks += 1
    if not ok:
        sys.exit(f"stage10-firstboot-test: FAIL: {what}")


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


def run(text, user="none", failing="", pid=1):
    """(status, the steps, standard error, the input that was not read)"""
    with tempfile.TemporaryFile() as typed:
        typed.write(text)
        typed.seek(0)
        result = subprocess.run([STEPS, str(pid), user, failing],
                                stdin=typed,
                                capture_output=True, text=True, timeout=60)
        # The program shares the file's position.
        return result.returncode, result.stdout.splitlines(), result.stderr, typed.read()


def main():
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))  # one case ends with a signal
    test_reaches()
    found = reaches(OBJECT)
    check(not found, f"steps.c does not replace {found}")

    def steps(name, new=True):
        return [*([f"/bin/slopuser add {name}"] if new else []), f"/bin/passwd {name}",
                "/bin/passwd root", "sync", "rename /bin/slopinit /init", "sync", "/init"]

    for name in ("a", "alice", "a_9", "a0z", "z" * 32):
        found = run(f"{name}\nsecret\n".encode())
        check(found[:2] == (0, steps(name)) and FAILED not in found[2], f"{name}: {found}")
        check(found[3] == b"secret\n", f"{name}: input for passwd was read: {found}")
    # An account of an earlier try is used again, and nothing is asked.
    for name in ("alice", "z" * 32):
        found = run(b"bob\n", name)
        check(found[:2] == (0, steps(name, new=False)) and "username" not in found[2]
              and found[3] == b"bob\n", f"existing {name}: {found}")
    # Nothing more is there after the name, or it cannot be read.
    for failing in ("", "read"):
        found = run(b"alice", failing=failing)
        check(found[:2] == (0, OFF) and found[2].endswith(FAILED), f"no line end {failing}: {found}")

    refused = (b"", b"\n", b"alice", b"Alice\n", b"aLice\n", b"1a\n", b"_a\n", b"a-b\n", b"a b\n",
               b" a\n", b"a:0\n", b"a/b\n", b"../a\n", b"-r\n", b"a\r\n", b"a\0b\n", b"\xc4\x85\n",
               b"z" * 33 + b"\n",
               b"`\n", b"{\n", b"a`\n", b"a{\n")  # beside a and z
    for text in refused:
        found = run(text)
        check(found[:2] == (0, OFF) and found[2].endswith(FAILED), f"{text}: {found}")
    for user in ("broken", "z" * 33):
        found = run(b"alice\n", user)
        check(found[:2] == (0, OFF) and found[2].endswith(FAILED), f"account {user}: {found}")

    # A step that fails is the last one: slopinit becomes /init only after both passwords.
    done = steps("alice")
    for number, failing in enumerate(done):
        if failing != "sync":
            found = run(b"alice\n", failing=failing)
            check(found[:2] == (0, done[:number + 1] + OFF) and found[2].endswith(FAILED),
                  f"{failing} fails: {found}")
    for number, program in enumerate(done[:3]):
        # It is killed by a signal, is not there, cannot be started or is lost.
        for how, steps_done in (("killed", number + 1), ("missing", number + 1), ("no fork", number),
                                ("no waitpid", number + 1)):
            found = run(b"alice\n", failing=f"{how} {program}")
            check(found[:2] == (0, done[:steps_done] + OFF) and found[2].endswith(FAILED),
                  f"{how} {program}: {found}")
    # A question or message that cannot be written stops everything after it.
    for message, before in (("Slopinux setup", 0), ("Set password for %s", 1),
                            ("Set password for root", 2)):
        found = run(b"alice\n", failing=f"message {message}")
        check(found[:2] == (0, done[:before] + OFF) and found[2].endswith(FAILED),
              f"no message '{message}': {found}")
    found = run(b"", failing="power off")
    check(found[:2] == (0, [*OFF, "sleep"]) and found[2].endswith(f"{FAILED}Poweroff failed\n"),
          f"no power off: {found}")

    found = run(b"alice\n", pid=7)
    check(found == (1, [], "", b"alice\n"), f"not as PID 1: {found}")
    print(f"stage10-firstboot-test: PASS ({checks} checks)")


if __name__ == "__main__":
    STEPS, OBJECT, CC = sys.argv[1:]
    main()
