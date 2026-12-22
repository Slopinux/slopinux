"""Exercise the package policy without building a compiler or installing anything."""
import gzip
from pathlib import Path
import runpy
import shutil
import struct
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[2]
policy = runpy.run_path(str(root / "scripts/rust-package-audit.py"))
build = Path(sys.argv[1]).resolve()
tmp = tempfile.TemporaryDirectory(dir=build)
work = Path(tmp.name)
tree = work / "payload"
lib = tree / policy["ABI_LIB"]
native = tree / policy["ABI_SELF"]
licenses = tree / policy["NOTICE_DIR"]
for d in (tree / "bin", native, licenses):
    d.mkdir(parents=True)
for d in tree.rglob("*"):
    d.chmod(0o755)
for tool in policy["TOOLS"]:
    shutil.copyfile(build / "bin/slophello", tree / "bin" / tool)
    (tree / "bin" / tool).chmod(0o755)
for name in policy["LICENSES"]:
    (licenses / name).write_text("fixture\n")
subprocess.run(["as", "-o", native / "start.o"], input=b".text\nret\n", check=True)
shutil.copyfile(native / "start.o", native / "platform.o")
subprocess.run(["ar", "rcs", native / "libsloplibc.a", native / "start.o"], check=True)
meta = work / "lib.rmeta"
link = work / "lib.rmeta-link"
subprocess.run(["as", "-o", meta], input=b'.section .rmeta\n.ascii "rust\\0\\0\\0"\n', check=True)
for crate in policy["STD_CRATES"]:
    stem = lib / f"lib{crate}-0123456789abcdef"
    unit = work / f"{stem.name[3:]}.{crate}.abc-cgu.0.rcgu.o"
    subprocess.run(["as", "-o", unit], input=b'.text\nret\n.ident "rustc version 1.100.1"\n',
                   check=True)
    subprocess.run(["as", "-o", link],
                   input=f'.section .rmeta-link\n.asciz "{unit.name}"\n'.encode(), check=True)
    members = [meta, link, unit]
    if crate == "compiler_builtins":
        for name in sorted(policy["BUILTINS_NATIVE"]):
            obj = work / f"0123456789abcdef-{name}.o"
            symbol = "__compilerrt_abort_impl" if name == "int_util" else f"__{name}"
            subprocess.run(["as", "-o", obj], check=True,
                           input=f".globl {symbol}\n{symbol}: ret\n".encode())
            members.append(obj)
    subprocess.run(["ar", "rcs", stem.with_suffix(".rlib"), *members], check=True)
    stem.with_suffix(".rmeta").write_bytes(gzip.compress(b"rust\0\0\0fixture"))
for d in (lib, native, licenses):
    for path in d.iterdir():
        if path.is_file():
            path.chmod(0o644)


def check(expected=None):
    errors = policy["Audit"](tree).run()
    if (expected is None and errors) or (expected and expected not in {e[0] for e in errors}):
        sys.exit(f"expected {expected}, got {errors}")


check()

archive = lib / "libstd-0123456789abcdef.rlib"
saved_archive = archive.read_bytes()
for name in ("libc-start.o", "0123456789abcdef-negdi2.o", "std-0123456789abcdef.std.abc-cgu.0.rcgu.o"):
    # Include a native object under a codegen unit's actual long name too.
    obj = work / name
    shutil.copyfile(native / "start.o", obj)
    subprocess.run(["ar", "rs", archive, obj], check=True)
    check("E_RLIB_MEMBER")
    archive.write_bytes(saved_archive)

archive = lib / "libcompiler_builtins-0123456789abcdef.rlib"
saved_archive = archive.read_bytes()
obj = work / "0123456789abcdef-negdi2.o"
subprocess.run(["as", "-o", obj], check=True, input=b".globl unrelated\nunrelated: ret\n")
subprocess.run(["ar", "rs", archive, obj], check=True)
check("E_RLIB_MEMBER")
archive.write_bytes(saved_archive)

def clone_of(path):
    return bytes(path.read_bytes())

def patch_phdr_type(path, old_type, new_type):
    data = bytearray(path.read_bytes())
    phoff = struct.unpack_from("<Q", data, 32)[0]
    phentsize = struct.unpack_from("<H", data, 54)[0]
    phnum = struct.unpack_from("<H", data, 56)[0]
    for i in range(phnum):
        off = phoff + i * phentsize
        if struct.unpack_from("<I", data, off)[0] == old_type:
            struct.pack_into("<I", data, off, new_type)
            path.write_bytes(data)
            return
    raise AssertionError(f"no program header type {old_type} in {path}")

# One negative fixture per package-audit rule (#243): each must keep its code.
rustc_path = tree / "bin/rustc"
original = clone_of(rustc_path)
# PT_INTERP: retag an existing program header as PT_INTERP.
patch_phdr_type(rustc_path, 4, 3)  # PT_NOTE -> PT_INTERP
check("E_INTERP")
rustc_path.write_bytes(original)
# PT_DYNAMIC: retag an existing PT_NOTE header as PT_DYNAMIC.
patch_phdr_type(rustc_path, 4, 2)  # PT_NOTE -> PT_DYNAMIC
check("E_DYNAMIC")
rustc_path.write_bytes(original)

# Symlink at an unexpected path.
link_path = tree / "bin/unexpected-link"
link_path.symlink_to("rustc")
check("E_SYMLINK")
link_path.unlink()

# Undefined symbol: clear the section index of one named symbol in .symtab.
original = clone_of(rustc_path)
data = bytearray(original)
shoff = struct.unpack_from("<Q", data, 40)[0]
shentsize = struct.unpack_from("<H", data, 58)[0]
shnum = struct.unpack_from("<H", data, 60)[0]
patched = False
for i in range(shnum):
    sh = shoff + i * shentsize
    if struct.unpack_from("<I", data, sh + 4)[0] != 2:  # SHT_SYMTAB
        continue
    sym_off = struct.unpack_from("<Q", data, sh + 24)[0]
    sym_size = struct.unpack_from("<Q", data, sh + 32)[0]
    str_off = struct.unpack_from("<Q", data, shoff + struct.unpack_from("<I", data, sh + 40)[0] * shentsize + 24)[0]
    for o in range(sym_off, sym_off + sym_size, 24):
        name_off = struct.unpack_from("<I", data, o)[0]
        shndx = struct.unpack_from("<H", data, o + 6)[0]
        if name_off and shndx:
            name = data[str_off + name_off:].split(b"\0", 1)[0]
            if name:
                struct.pack_into("<H", data, o + 6, 0)
                patched = True
                break
    break
if not patched:
    raise AssertionError("no named symbol to mark undefined")
rustc_path.write_bytes(data)
check("E_UNDEFINED")
rustc_path.write_bytes(original)

# Host loader string appended to an expected executable.
original = clone_of(rustc_path)
rustc_path.write_bytes(original + b"libc.so\0")
check("E_HOST_STRING")
rustc_path.write_bytes(original)

# Required file removed (licence file in the expected tree manifest).
notice = licenses / policy["LICENSES"][0]
notice_data = notice.read_bytes()
notice.unlink()
check("E_MISSING")
notice.write_bytes(notice_data)
notice.chmod(0o644)
check()

for path in ("bin/extra", "lib/libc.so.6", "lib/crt1.o", policy["ABI_LIB"] + "/libevil-0123456789abcdef.rlib"):
    shutil.copyfile(sys.executable, tree / path)
    check("E_PATH")
    (tree / path).unlink()
exe = tree / "bin/rustc"
exe.chmod(0o4755)
check("E_MODE")
exe.chmod(0o755)
target = policy["TARGET"]
bootstrap = work / "src/build/x86_64-unknown-linux-gnu"
cargo = bootstrap / "stage2-rustc" / target / "release/build"
tag = "0123456789abcdef"
compiler = cargo / "rustc-main" / tag / "out" / f"rustc_main-{tag}"
compiler.parent.mkdir(parents=True)
shutil.copyfile(exe, compiler)
inputs = [work / "lib/libsloplibc.a", work / "obj/sloplibc/arch/x86_64/start.o",
          work / "rust-port/platform.o", compiler.with_suffix(".unit.rcgu.o")]
crates = ("rustc_driver", "rustc_codegen_cranelift")
(work / "compiler-crates.txt").write_text("".join(f"{c}/{c}\n" for c in crates))
inputs.extend(cargo / c / tag / "out" / f"lib{c}-{tag}.rlib" for c in crates)
inputs.extend(bootstrap / "stage1" / policy["ABI_LIB"] / f"lib{c}-{tag}.rlib"
              for c in ("std", "core", "compiler_builtins"))
link_map = work / "rustc.map"
records = "".join(f"LOAD {p}\n" for p in inputs)
output = f"OUTPUT({compiler} elf64-x86-64)\n"
link_map.write_text(records + output)
policy["audit_link"](work, "rustc", exe)
for extra, reason in [("LOAD /usr/lib/libc.a\n", "forbidden link input"),
                      (f"LOAD {cargo}/bad/{tag}/out/libbad-{tag}.rlib\n", "forbidden link input"),
                      (f"OUTPUT({exe} elf64-x86-64)\n", "link map does not describe")]:
    link_map.write_text(records + extra + output)
    try:
        policy["audit_link"](work, "rustc", exe)
    except ValueError as exc:
        if reason not in str(exc):
            raise
    else:
        sys.exit(f"invalid link map accepted: {extra}")
print("rust-package policy: PASS")
