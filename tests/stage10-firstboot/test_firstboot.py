#!/usr/bin/env python3
"""The input checks and the order of the steps of stage10-firstboot, on the host.

The program itself is /init of an installed disk and never runs here. stage10-firstboot-steps is
its source with every function that changes the system replaced by one that prints its name
(steps.c). Before it runs, its object file must not use any other function than those below.

usage: test_firstboot.py STEPS OBJECT
"""
import subprocess
import sys
import tempfile

# What steps.o may call in the C library: nothing that changes more than its own process.
HARMLESS = {"__errno_location", "_exit", "fork", "fprintf", "memcpy", "read", "stderr", "strcmp",
            "strcpy", "strlen", "waitpid", "write"}
FAILED = "Setup failed. Powering off; retry on next boot.\n"
OFF = ["sync", "power off"]
checks = 0


def check(ok, what):
    global checks
    checks += 1
    if not ok:
        sys.exit(f"stage10-firstboot-test: FAIL: {what}")


def run(text, user="none", failing="", pid=1):
    """(status, the steps, standard error, the input that was not read)"""
    with tempfile.TemporaryFile() as typed:
        typed.write(text)
        typed.seek(0)
        result = subprocess.run([STEPS, str(pid), user, failing], stdin=typed,
                                capture_output=True, text=True, timeout=60)
        # The program shares the file's position.
        return result.returncode, result.stdout.splitlines(), result.stderr, typed.read()


def main():
    symbols = subprocess.run(["readelf", "-sW", OBJECT], capture_output=True, text=True,
                             check=True, env={"LC_ALL": "C", "PATH": "/usr/bin:/bin"}).stdout
    used = {words[7] for words in map(str.split, symbols.splitlines())
            if len(words) == 8 and words[6] == "UND"}
    check(used and used <= HARMLESS, f"steps.c does not replace {sorted(used - HARMLESS)}")

    def steps(name, new=True):
        return [*([f"/bin/slopuser add {name}"] if new else []), f"/bin/passwd {name}",
                "/bin/passwd root", "sync", "rename /bin/slopinit /init", "sync", "/init"]

    for name in ("a", "alice", "a_9", "z" * 32):
        found = run(f"{name}\nsecret\n".encode())
        check(found[:2] == (0, steps(name)) and FAILED not in found[2], f"{name}: {found}")
        check(found[3] == b"secret\n", f"{name}: input for passwd was read: {found}")
    # An account of an earlier try is used again, and nothing is asked.
    for name in ("alice", "z" * 32):
        found = run(b"bob\n", name)
        check(found[:2] == (0, steps(name, new=False)) and "username" not in found[2]
              and found[3] == b"bob\n", f"existing {name}: {found}")

    refused = (b"", b"\n", b"alice", b"Alice\n", b"aLice\n", b"1a\n", b"_a\n", b"a-b\n", b"a b\n",
               b" a\n", b"a:0\n", b"a/b\n", b"../a\n", b"-r\n", b"a\r\n", b"a\0b\n", b"\xc4\x85\n",
               b"z" * 33 + b"\n")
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

    found = run(b"alice\n", pid=7)
    check(found == (1, [], "", b"alice\n"), f"not as PID 1: {found}")
    print(f"stage10-firstboot-test: PASS ({checks} checks)")


if __name__ == "__main__":
    STEPS, OBJECT = sys.argv[1:]
    main()
