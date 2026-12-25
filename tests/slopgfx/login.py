"""Check slopgfx's side of the login (D-239): what it is built from, the wipes, the
login PATH, and what it does with a check program that is missing, breaks or lies.

Usage: login.py BUILD [-ubsan] [--slopcc]
"""
from pathlib import Path
import ast
import os
import re
import signal
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[2]
BUILD = Path(sys.argv[1]).absolute()
SUFFIX = "-ubsan" if "-ubsan" in sys.argv else ""
# slopcc writes no dependency files; its build compiles the same sources.
SLOPCC = "--slopcc" in sys.argv
BINARY = BUILD / "bin" / f"slopgfx-test{SUFFIX}"
checks = failures = 0


def check(condition, name):
    global checks, failures
    checks += 1
    if not condition:
        failures += 1
        print(f"slopgfx-login-test: FAIL: {name}", file=sys.stderr)


def check_inputs():
    """slopgfx moves to its own repository: only its own files and sloplibc, here or from
    the SDK (D-248)."""
    foreign = re.compile(r"slop(user|crypto)", re.I)
    for directory in ("slopgfx", "tests/slopgfx"):
        for path in sorted((ROOT / directory).iterdir()):
            if path.is_file():
                found = [f"{number}: {line.strip()}" for number, line in
                         enumerate(path.read_text().splitlines(), 1) if foreign.search(line)]
                check(not found, f"{path.relative_to(ROOT)}: " + "; ".join(found))
    objects = re.compile(r".*/(obj/(ubsan/)?(slopgfx|tests/slopgfx|sloplibc)/.*\.o"
                         r"|lib/libsloplibc(-ubsan)?\.a"
                         r"|sdk/(start\.o|libsloplibc\.a|test/libsloplibc-ubsan\.a))")
    for name in ("slopgfx", "slopgfx-test"):
        text = (BUILD / "bin" / f"{name}{SUFFIX}.map").read_text()
        inputs = re.findall(r"^LOAD (.+)$", text, re.M)
        check(any("/slopgfx/" in item for item in inputs), f"{name}{SUFFIX}: linker map")
        for item in inputs:
            check(objects.fullmatch(item), f"{name}{SUFFIX} links {item}")
    if SLOPCC:
        return
    source = re.compile(r"(slopgfx|tests/slopgfx|sloplibc/include|"
                        rf"sdk/include(?!/{foreign.pattern}))/.*")
    base = BUILD / "obj" / ("ubsan" if SUFFIX else "")
    files = [*(base / "slopgfx").glob("*.d"), *(base / "tests/slopgfx").glob("*.d")]
    check(files, "dependency files")
    for path in files:
        for item in path.read_text().replace("\\\n", " ").split()[1:]:
            # -MP style empty targets end in a colon.
            check(source.fullmatch(item.rstrip(":")), f"{path.name}: compiled with {item}")


def check_wipes():
    """Every function of slopgfx that holds the password calls the wipe (D-082)."""
    dump = subprocess.run(["objdump", "-d", "--no-show-raw-insn",
                           BUILD / "bin" / f"slopgfx{SUFFIX}"],
                          check=True, capture_output=True, text=True).stdout
    for function, least in (("prompt", 2), ("login_check", 1)):
        # GCC may split a function into NAME and NAME.part.0 or NAME.constprop.0.
        bodies = re.findall(rf"^[0-9a-f]+ <{function}(?:\.[^>]*)?>:\n(.*?)(?:\n\n|\Z)",
                            dump, re.M | re.S)
        calls = len(re.findall(r"\s(?:call|jmp)\s.*<gfx_wipe>", "\n".join(bodies)))
        check(calls >= least, f"{function} wipes {calls} time(s), expected {least}")


def check_paths(work):
    system = "/var/lib/spam/profiles/default/current/tree/bin:/bin"
    uid = os.getuid()
    home = work / "home"
    home.mkdir()
    (work / "a b").mkdir()
    (work / "a:b").mkdir()
    (work / "a\nb").mkdir()
    (work / "file").touch()
    (work / "link").symlink_to("home")
    own = f"{home}/.local/bin:{system}"
    for value, user, expected in (
            (str(home), uid, own), (f"{home}//", uid, own),
            (f"{work}/a b", uid, f"{work}/a b/.local/bin:{system}"),
            (str(home), uid + 1, system), (f"{work}/none", uid, system),
            (f"{work}/file", uid, system), (f"{work}/link", uid, system),
            (f"{work}/link/", uid, system), (f"{work}/a:b", uid, system),
            (f"{work}/a\nb", uid, system), ("/", os.stat("/").st_uid, system),
            ("//", os.stat("/").st_uid, system), ("home", uid, system),
            (".", uid, system), ("", uid, system), ("/" + "x" * 4096, uid, system)):
        result = subprocess.run([BINARY, "--path", value, str(user)], cwd=work,
                                capture_output=True, text=True)
        check(result.returncode == 0 and result.stdout == expected,
              f"login PATH for {value[:60]!r}: {result.stdout!r}")
    result = subprocess.run([BINARY, "--path", str(home), str(uid), "20"],
                            capture_output=True, text=True)
    check(result.returncode == 1 and not result.stdout, "a PATH that does not fit fails")


# The stand-in for the check program. It records what it was given, then runs BODY.
FAKE = """#!{python} -I
import os, signal, struct, sys, time
def raw(name):
    with open("/proc/self/" + name, "rb") as f:
        return f.read()
me = os.path.abspath(sys.argv[0])
fds = []
for fd in range(3, 64):
    try:
        os.fstat(fd)
        fds.append((fd, os.readlink("/proc/self/fd/%d" % fd)))
    except OSError:
        pass
def ids(uid, gid):
    os.write(1, struct.pack("=II", uid, gid))
def record():
    request = b""
    while True:
        part = os.read(0, 7)
        if not part:
            break
        request += part
    with open(me + ".seen", "w") as f:
        f.write(repr((request, raw("environ"), raw("cmdline"), fds)))
with open(me + ".pid", "w") as f:
    f.write(str(os.getpid()))
{body}
"""


def ask(program, timeout_ms=60000, parent=None):
    """Return (what slopgfx concluded, seconds). `parent` closes the supervisor's pipe
    after that many seconds."""
    # An inheritable descriptor that must not reach the program.
    read_end, write_end = os.pipe()
    started = time.monotonic()
    process = subprocess.Popen([BINARY, "--login", program, str(timeout_ms)],
                               stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                               stderr=subprocess.PIPE, text=True, pass_fds=(read_end,),
                               env={"SECRET": "environment"})
    if parent is not None:
        time.sleep(parent)
        process.stdin.close()
    output = process.stdout.read()
    process.wait(timeout=90)
    elapsed = time.monotonic() - started
    for stream in (process.stdin, process.stdout, process.stderr):
        stream.close()
    os.close(read_end)
    os.close(write_end)
    return output.strip(), elapsed


def gone(path):
    pid = int(Path(f"{path}.pid").read_text())
    try:
        return Path(f"/proc/{pid}/stat").read_text().rsplit(")", 1)[1].split()[0] == "Z"
    except OSError:
        return True


def check_programs(work):
    count = 0

    def fake(body):
        nonlocal count
        count += 1
        path = work / f"fake{count}"
        path.write_text(FAKE.format(python=sys.executable, body=body))
        path.chmod(0o755)
        return path

    path = fake("record(); ids(1000, 1001)")
    result, _ = ask(path)
    check(result == "wiped 1000 1001", f"an accepted login: {result}")
    request, environment, arguments, fds = ast.literal_eval(Path(f"{path}.seen").read_text())
    check(request == b"alice\0secret\0", f"the request: {request!r}")
    check(environment == b"", f"the program's environment: {environment!r}")
    check(b"alice" not in arguments and b"secret" not in arguments,
          f"the program's arguments: {arguments!r}")
    check(not [item for item in fds if item[1].startswith("pipe:")],
          f"inherited descriptors: {fds}")
    result, _ = ask(fake("os.write(1, b'\\xe8\\3\\0'); time.sleep(.2); "
                         "os.write(1, b'\\0\\xe9\\3\\0\\0')"))
    check(result == "wiped 1000 1001", f"an answer in two parts: {result}")
    result, elapsed = ask(fake("record(); ids(0, 0); time.sleep(.5); sys.exit(1)"))
    check(result == "wiped denied" and elapsed >= .5,
          f"a refused login waits for the program's delay: {result} {elapsed:.2f}")

    for name, body in (
            ("no answer", "record()"),
            ("no answer, status 1", "sys.exit(1)"),
            ("no answer, status 2", "record(); sys.exit(2)"),
            ("crash before the answer", "os.kill(os.getpid(), signal.SIGKILL)"),
            ("crash after the answer", "ids(1000, 1000); os.kill(os.getpid(), signal.SIGKILL)"),
            ("crash after a refusal", "ids(0, 0); os.kill(os.getpid(), signal.SIGKILL)"),
            ("accepted with status 1", "ids(1000, 1000); sys.exit(1)"),
            ("accepted with status 2", "ids(1000, 1000); sys.exit(2)"),
            ("refused with status 0", "ids(0, 0)"),
            ("short answer", "os.write(1, bytes(7))"),
            ("one byte too many", "os.write(1, b'\\xe8\\3\\0\\0\\xe8\\3\\0\\0x')"),
            ("two answers", "ids(1000, 1000); ids(1000, 1000)"),
            ("late extra byte", "ids(1000, 1000); time.sleep(.2); os.write(1, b'x')"),
            ("text", "os.write(1, b'1000 1000\\n')"),
            ("endless answer", "while True: os.write(1, b'x' * 4096)")):
        path = fake(body)
        result, _ = ask(path)
        check(result == "wiped failed" and gone(path), f"{name}: {result}")
    for name, path in (("missing program", work / "none"), ("directory", work),
                       ("no execute permission", work / "plain")):
        if path.name == "plain":
            path.write_text("#!/bin/sh\n")
        result, _ = ask(path)
        check(result == "wiped failed", f"{name}: {result}")
    for name, body in (("hangs without an answer", "time.sleep(60)"),
                       ("hangs in the middle", "os.write(1, b'123'); time.sleep(60)"),
                       ("hangs after accepting", "ids(1000, 1000); time.sleep(60)"),
                       ("closes its answer and hangs",
                        "ids(1000, 1000); os.close(1); time.sleep(60)"),
                       ("ignores signals",
                        "signal.signal(signal.SIGTERM, signal.SIG_IGN); time.sleep(60)"),
                       ("stops itself", "os.kill(os.getpid(), signal.SIGSTOP)")):
        path = fake(body)
        result, elapsed = ask(path, 3000)
        check(result == "wiped failed" and 2.9 <= elapsed < 30 and gone(path),
              f"{name}: {result} after {elapsed:.2f} s")
    path = fake("time.sleep(60)")
    result, elapsed = ask(path, parent=2)
    check(result == "wiped failed" and elapsed < 30 and gone(path),
          f"the supervisor ends during the check: {result} after {elapsed:.2f} s")


def main():
    check_inputs()
    check_wipes()
    with tempfile.TemporaryDirectory(dir=BUILD) as tmp:
        work = Path(tmp).resolve()
        check_paths(work)
        check_programs(work)
    if failures:
        print(f"slopgfx-login-test: FAIL ({failures} of {checks} checks)", file=sys.stderr)
        return 1
    print(f"slopgfx-login-test: PASS ({checks} checks)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
