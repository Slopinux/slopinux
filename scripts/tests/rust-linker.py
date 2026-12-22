"""Host-only checks of the optional linker. Never execute its output."""
from pathlib import Path
import os
import resource
import signal
import stat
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
assemble("weak.o", ".data\n.weak aligned\naligned: .quad 1")
assemble("wx.o", '.section .mixed,"awx",@progbits\nret')
assemble("wrap.o", ".globl inner\ninner: ret\n.data\n.quad inner")
assemble("large.o", ".balign 8192\n.byte 1")
assemble("tls.o", "call __tls_get_addr")
assemble("ifunc.o", ".globl indirect\n.type indirect,@gnu_indirect_function\nindirect: ret")
assemble("rel.o", ".quad _start")
assemble("bss.o", ".bss\n.space 8")
assemble("code.o", ".text\n.globl code\ncode: ret")
assemble("duplicate1.o", ".globl _start, dup\n_start: ret\ndup: ret")
assemble("duplicate2.o", ".globl dup\ndup: ret")
assemble("pc32.o", ".globl use_far\nuse_far: lea far(%rip), %rax\nret")
assemble("absfar.o", ".globl far\n.set far, 0x100000000")
assemble("tlsdata.o", """
.section .tdata,\"awT\",@progbits
.balign 8
.globl tls_a
tls_a: .quad 0x1122334455667788
.globl tls_c
tls_c: .long 0xdeadbeef
.section .tbss,\"awT\",@nobits
.balign 16
.globl tls_b
tls_b: .zero 16
.data
.globl off_a
off_a: .quad tls_a@tpoff
.globl off_b
off_b: .quad tls_b@tpoff
.globl off_a32
off_a32: .long tls_a@tpoff
.globl off_b32
off_b32: .long tls_b@tpoff
""")
assemble("tlsgd.o", """
.section .tdata,\"awT\",@progbits
.globl tv
tv: .long 7
.text
.globl use_tls
use_tls:
    .byte 0x66, 0x48, 0x8d, 0x3d, 0, 0, 0, 0
    .byte 0x66, 0x66, 0x48, 0xe8, 0, 0, 0, 0
    ret
.reloc use_tls+4, R_X86_64_TLSGD, tv-4
.reloc use_tls+12, R_X86_64_PLT32, __tls_get_addr-4
""")
assemble("tlsgd_bad.o", """
.section .tdata,\"awT\",@progbits
.globl tv_bad
tv_bad: .long 7
.text
.globl bad_tls
bad_tls:
    .byte 0x66, 0x48, 0x8d, 0x3d, 0, 0, 0, 0
    .byte 0x66, 0x66, 0x48, 0xe8, 0, 0, 0, 0
    ret
.reloc bad_tls+4, R_X86_64_TLSGD, tv_bad-4
""")
assemble("relvalue.o", """
.globl get_ptr
.text
get_ptr:
    lea pointed(%rip), %rax
    ret
.data
.globl ptr
ptr: .quad pointed
""")
assemble("pointed.o", ".globl pointed\n.text\npointed: ret")
assemble("aftertext.o", ".text\n.globl tail\ntail: nop\nret")


def read_vaddr(path, address, size):
    data = path.read_bytes()
    phoff = struct.unpack_from("<Q", data, 32)[0]
    phentsize = struct.unpack_from("<H", data, 54)[0]
    phnum = struct.unpack_from("<H", data, 56)[0]
    for i in range(phnum):
        off = phoff + i * phentsize
        p_type, _flags = struct.unpack_from("<II", data, off)
        p_offset, p_vaddr, _paddr, p_filesz, _memsz, _align = struct.unpack_from(
            "<QQQQQQ", data, off + 8)
        if p_type == 1 and p_vaddr <= address and address + size <= p_vaddr + p_filesz:
            start = p_offset + address - p_vaddr
            return data[start:start + size]
    raise AssertionError(f"{address:#x}+{size} is not inside a PT_LOAD of {path}")


def symbols(path):
    out = {}
    for line in run("nm", path).decode().splitlines():
        parts = line.split()
        if len(parts) >= 3:
            out[parts[2]] = int(parts[0], 16)
    return out


def expect_reject(args, text, label):
    result = subprocess.run(["./link", "-o", "bad", *args], cwd=work,
                            capture_output=True, timeout=5)
    if (result.returncode != 1 or (work / "bad").exists() or
            text.encode() not in result.stderr or b"panicked" in result.stderr):
        fail.append(label)
    (work / "bad").unlink(missing_ok=True)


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
             ["--build-id"], ["large.o"], ["tls.o"], ["ifunc.o"], ["rel.o"], ["rel.o", "code.o"],
             ["bss.o"]):
    result = subprocess.run(["./link", "-o", "bad", "start.o", *args, "common.o"], cwd=work,
                            capture_output=True, timeout=5)
    if result.returncode != 1 or (work / "bad").exists() or b"panicked" in result.stderr:
        fail.append(args)
    (work / "bad").unlink(missing_ok=True)
expect_reject(["duplicate1.o", "duplicate2.o"], "duplicate definition of symbol `dup`",
              "duplicate symbol definition")
expect_reject(["start.o", "pc32.o", "absfar.o"], "PC32 relocation overflow",
              "PC32 relocation overflow")
expect_reject(["start.o", "tlsgd_bad.o"], "unpaired TLSGD", "unpaired TLSGD")
expect_reject(["start.o", "wx.o"], "writable and executable", "W+X")
for pair in (["weak.o", "common.o"], ["common.o", "weak.o"]):
    expect_reject(["start.o", *pair], "common and weak", pair)
for kind in (9, 20, 0x40000014):
    data = bytearray((work / "relvalue.o").read_bytes())
    off = struct.unpack_from("<Q", data, 40)[0]
    for i in range(struct.unpack_from("<H", data, 60)[0]):
        field = off + i * 64 + 4
        if struct.unpack_from("<I", data, field)[0] == 4:
            struct.pack_into("<I", data, field, kind)
            break
    else:
        raise AssertionError("no RELA fixture")
    (work / "unsupported.o").write_bytes(data)
    expect_reject(["start.o", "unsupported.o", "pointed.o"], "unsupported relocation section", kind)

for flag in ("--strip-all", "--strip-debug"):
    result = subprocess.run(["./link", "-o", "stripped", flag, "start.o"], cwd=work,
                            capture_output=True, timeout=5)
    if result.returncode:
        fail.append(flag)
        continue
    sections = run("readelf", "-SW", "stripped")
    if (b".text " not in sections or b".shstrtab " not in sections or
            any((s in sections) != (flag == "--strip-debug") for s in (b".symtab ", b".strtab ")) or
            (flag == "--strip-all" and b"_start" in (work / "stripped").read_bytes())):
        fail.append(f"sections {flag}")

os.mkfifo(work / "fifo")
(work / "link-out").symlink_to("start.o")
for path, kind in (("fifo", stat.S_ISFIFO), ("link-out", stat.S_ISLNK)):
    result = subprocess.run(["./link", "-o", path, "start.o"], cwd=work,
                            capture_output=True, timeout=5)
    if (result.returncode != 1 or b"non-regular" not in result.stderr
            or not kind((work / path).lstat().st_mode)):
        fail.append(path)

# A relocated value: check the written data, the PC32 displacement and a later
# code object after it (old linkers merged/dropped trailing code sections here).
run("./link", "-o", "relout", "start.o", "relvalue.o", "pointed.o", "aftertext.o")
rel = symbols("relout")
pointed_addr = rel.get("pointed")
ptr_addr = rel.get("ptr")
get_ptr_addr = rel.get("get_ptr")
if pointed_addr is None or ptr_addr is None or get_ptr_addr is None or "tail" not in rel:
    fail.append("relocated value symbols")
else:
    if read_vaddr(work / "relout", ptr_addr, 8) != struct.pack("<Q", pointed_addr):
        fail.append("R_X86_64_64 relocated value")
    code = read_vaddr(work / "relout", get_ptr_addr, 7)
    if len(code) != 7 or code[:3] != b"\x48\x8d\x05":
        fail.append("PC32 instruction bytes")
    else:
        disp = struct.unpack_from("<i", code, 3)[0]
        if get_ptr_addr + 7 + disp != pointed_addr:
            fail.append("R_X86_64_PC32 relocated value")
    if read_vaddr(work / "relout", rel["tail"], 2) != b"\x90\xc3":
        fail.append("trailing code object after relocations")

# TLS offsets: TPOFF32/64 data values, TLS symbol offsets and the TLSGD
# local-exec relaxation value.
run("./link", "-o", "tlsout", "start.o", "tlsdata.o")
tls_syms = symbols("tlsout")
if (tls_syms.get("tls_a"), tls_syms.get("tls_c"), tls_syms.get("tls_b")) != (0, 8, 16):
    fail.append("TLS symbol offsets")
for name, want in (("off_a", struct.pack("<q", -32)),
                   ("off_b", struct.pack("<q", -16)),
                   ("off_a32", struct.pack("<i", -32)),
                   ("off_b32", struct.pack("<i", -16))):
    if name not in tls_syms or read_vaddr(work / "tlsout", tls_syms[name],
                                           len(want)) != want:
        fail.append(f"TLS relocation {name}")
run("./link", "-o", "tlsgdout", "start.o", "tlsgd.o")
tlsgd_syms = symbols("tlsgdout")
want = bytes.fromhex("64488b042500000000488d80fcffffffc3")
if "use_tls" not in tlsgd_syms or read_vaddr(
        work / "tlsgdout", tlsgd_syms["use_tls"], len(want)) != want:
    fail.append("TLSGD relaxed value")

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
for args in (["-l:libnamed.a", "-Lfirst", "-Lsecond"], ["-Lfirst", "-l", ":libnamed.a"],
             ["-lnamed", "-Lfirst", "-L", "second"], ["-l", "named", "-L", "first", "-Lsecond"],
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
