"""Host-only checks of the optional linker. Never execute its output."""
from pathlib import Path
import os
import resource
import signal
import struct
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[2]
build = Path(sys.argv[1]).resolve()
build.mkdir(parents=True, exist_ok=True)
tmp = tempfile.TemporaryDirectory(dir=build)
work = Path(tmp.name)


def run(*args, **kw):
    return subprocess.run(args, cwd=work, check=True, capture_output=True, **kw).stdout


def assemble(name, source):
    run("as", "-o", name, input=source.encode() + b"\n")


run(os.getenv("RUSTC", "rustc"), "--edition=2021", "-C", "overflow-checks=no",
    root / "rust-port/rust-slopld.rs", "-o", "link")
assemble("start.o", ".globl _start\n_start: ret\n.space 16")
assemble("request.o", ".globl requested\n.globl _start\n_start: ret")
assemble("member.o", ".globl requested\nrequested: ret")
run("ar", "rcs", "lib.a", "member.o")
for directory in ("first", "second"):
    (work / directory).mkdir()
    assemble("named.o", f".globl requested, {directory}\nrequested: ret\n{directory}: ret")
    run("ar", "rcs", f"{directory}/libnamed.a", "named.o")
assemble("common.o", ".data\n.byte 1\n.comm aligned,8,64")
assemble("wrap.o", ".globl inner\ninner: ret\n.data\n.quad inner")
assemble("large.o", ".balign 8192\n.byte 1")
assemble("tls.o", "call __tls_get_addr")
assemble("ifunc.o", ".globl indirect\n.type indirect,@gnu_indirect_function\nindirect: ret")
assemble("rel.o", ".quad _start")
assemble("bss.o", ".bss\n.space 8")


def corrupt(name, kind):
    path = work / name
    data = bytearray(path.read_bytes())
    off = struct.unpack_from("<Q", data, 40)[0]
    for i in range(struct.unpack_from("<H", data, 60)[0]):
        header = off + i * 64
        if struct.unpack_from("<I", data, header + 4)[0] == kind:
            if kind == 4:
                struct.pack_into("<Q", data, struct.unpack_from("<Q", data, header + 24)[0], 8)
            else:
                struct.pack_into("<Q", data, header + 32, 2**64 - 1)
            path.write_bytes(data)
            return
    raise AssertionError(name)


corrupt("rel.o", 4)
corrupt("bss.o", 8)
fail = []
for args in (["-T", "missing"], ["-r"], ["-shared"], ["--unknown"], ["--start-group"], ["-z", "execstack"],
             ["--build-id"], ["large.o"], ["tls.o"], ["ifunc.o"], ["rel.o"], ["bss.o"]):
    result = subprocess.run(["./link", "-o", "bad", "start.o", *args, "common.o"], cwd=work,
                            capture_output=True, timeout=5)
    if result.returncode != 1 or (work / "bad").exists() or b"panicked" in result.stderr:
        fail.append(args)
    (work / "bad").unlink(missing_ok=True)
run("./link", "-o", "good", "request.o", "lib.a", "common.o", umask=0o077)
symbols = run("nm", "good").decode().splitlines()
if not any(s.endswith(" requested") for s in symbols):
    fail.append("unrelocated archive request")
if next(int(s.split()[0], 16) for s in symbols if s.endswith(" aligned")) % 64:
    fail.append("common alignment")
if (work / "good").stat().st_mode & 0o777 != 0o700:
    fail.append("umask")


def small_file():
    signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
    resource.setrlimit(resource.RLIMIT_FSIZE, (512, 512))


original = (work / "good").read_bytes()
result = subprocess.run(["./link", "-o", "good", "start.o"], cwd=work,
                        preexec_fn=small_file, capture_output=True)
if result.returncode != 1 or (work / "good").read_bytes() != original or list(work.glob(".rust-slopld-*")):
    fail.append("partial write")
try:
    run("./link", "-o", "wrapped", "--wrap=inner", "start.o", "wrap.o")
except subprocess.CalledProcessError:
    fail.append("wrap within defining object")
# rustc puts -l before the user's -L. As in GNU ld, every -L serves every -l,
# in the order of the -L options; a library found nowhere is still an error.
for args in (["-lnamed", "-Lfirst", "-L", "second"], ["-l", "named", "-L", "first", "-Lsecond"],
             ["-Lfirst", "-lnamed", "-Lsecond"]):
    result = subprocess.run(["./link", "-o", "named", "request.o", *args], cwd=work,
                            capture_output=True, timeout=5)
    names = run("nm", "named").decode().split() if result.returncode == 0 else []
    if "first" not in names or "second" in names:
        fail.append(args)
    (work / "named").unlink(missing_ok=True)
result = subprocess.run(["./link", "-o", "named", "request.o", "-labsent", "-Lfirst"], cwd=work,
                        capture_output=True, timeout=5)
if result.returncode != 1 or b"cannot find -labsent" not in result.stderr or (work / "named").exists():
    fail.append("missing library")
if fail:
    sys.exit(f"rust-slopld failures: {fail}")
print("rust-slopld: PASS")
