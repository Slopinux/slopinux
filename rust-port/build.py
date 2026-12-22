"""Build only the optional Slopinux Rust sysroot from a pinned rust-src archive."""
import hashlib
import json
import os
from pathlib import Path
import re
import runpy
import shutil
import subprocess
import sys
import tarfile

port = Path(__file__).resolve().parent
root = port.parent
target = "x86_64-unknown-slopinux"
spec = port / (target + ".json")
version = "1.100.1"
digest = "7fa2b6310c255785f6567c5745b38a7c75070703f777d0c8c53a867019b31128"
out = Path(sys.argv[1]).resolve()
out.relative_to((root / "build").resolve())
work = out / "rust-port"
work.mkdir(exist_ok=True, parents=True)
library = work / f"rust-src-{version}/rust-src/lib/rustlib/src/rust/library"
pal = library / "std/src/sys"
rustc = os.environ.get("RUSTC", "rustc")
env = dict(os.environ, RUSTC_BOOTSTRAP="1", CARGO_HOME=str(work / "cargo"),
           CARGO_TARGET_DIR=str(work / "target"), TMPDIR=str(work),
           RUSTFLAGS=f"-Zforce-unstable-if-unmarked --remap-path-prefix={root}=.")


def once(text, old, new):
    if text.count(old) != 1:
        sys.exit(f"expected exactly one Rust source marker: {old!r}")
    return text.replace(old, new)


def apply_adapters(library):
    """Inject rust-port adapters into an extracted rust-src library tree."""
    pal = library / "std/src/sys"
    # Select only our own target. In particular do not enable cfg(unix)
    # until the ABI assumptions of the Unix modules have been addressed.
    modules = [
        ("alloc", "alloc", "use slopinux as imp;"),
        ("io/error", "error", "pub use slopinux::*;"),
        ("stdio", "stdio", "pub use slopinux::*;"),
        ("thread", "thread", "pub use slopinux::*;"),
        ("random", "random", "pub use slopinux::fill_bytes;"),
        ("sync/futex", "futex", "pub use slopinux::*;"),
        ("thread_local/guard", "guard", "pub(crate) use slopinux::enable;"),
        ("fs", "fs", "use slopinux as imp;"),
        ("process", "process", "use slopinux as imp;"),
        ("net/connection", "net", "pub use slopinux::*;"),
        ("time", "time", "use slopinux as imp;"),
        ("args", "args", "pub use slopinux::*;"),
        ("env", "env", "pub use slopinux::*;"),
        ("paths", "paths", "use slopinux as imp;"),
        ("pipe", "pipe", "pub use slopinux::{Pipe, pipe};"),
        ("pal", "pal", "pub use slopinux::*;"),
    ]
    for folder, name, export in modules:
        dest = pal / folder
        shutil.copyfile(port / (name + ".rs"), dest / "slopinux.rs")
        mod = dest / "mod.rs"
        marker = "cfg_select! {"
        if name == "guard":
            mod = dest.parent / "mod.rs"
            marker = "pub(crate) mod guard {\n    cfg_select! {"
        text = mod.read_text()
        arm = '\n    target_os = "slopinux" => { mod slopinux; ' + export + ' }'
        suffix = '\n    any(target_family = "unix",' if name == "alloc" else ""
        text = once(text, marker + suffix, marker + arm + suffix)
        if name == "args":
            text = once(text,
                'all(target_family = "unix", not(any(target_os = "espidf", target_os = "vita"))),',
                'all(target_family = "unix", not(any(target_os = "espidf", target_os = "vita"))),\n    target_os = "slopinux",',
            )
        elif name == "env":
            text = once(text,
                '#[cfg(any(\n    target_family = "unix",',
                '#[cfg(any(\n    target_family = "unix",\n    target_os = "slopinux",',
            )
        mod.write_text(text)
    for name in ("mutex", "condvar", "once", "rwlock", "thread_parking"):
        mod = pal / "sync" / name / "mod.rs"
        mod.write_text(once(mod.read_text(), 'target_os = "linux",',
                            'target_os = "slopinux", target_os = "linux",'))
    constants = pal / "env_consts.rs"
    fallback = '#[else]\npub mod os {\n    pub const FAMILY: &str = "";\n    '
    constants.write_text(once(constants.read_text(), fallback + 'pub const OS: &str = "";',
                              fallback + 'pub const OS: &str = "slopinux";'))
    path_mod = pal / "path/unix.rs"
    text = path_mod.read_text()
    old = 'if cfg!(any(unix, target_os = "hermit", target_os = "wasi", target_os = "motor")) {'
    new = 'if cfg!(any(unix, target_os = "slopinux", target_os = "hermit", target_os = "wasi", target_os = "motor")) {'
    if old not in text:
        sys.exit("missing absolute path condition in sys/path/unix.rs")
    path_mod.write_text(once(text, old, new))
    exit_mod = pal / "exit.rs"
    text = exit_mod.read_text()
    needle = """        target_os = "linux" => unsafe {
            unique_thread_exit();
            libc::exit(code)
        },"""
    if needle not in text:
        sys.exit("missing exit selector in sys/exit.rs")
    text = once(text, needle, needle + '''
        target_os = "slopinux" => crate::sys::pal::exit(code),''')
    exit_mod.write_text(text)


def prepare(archive):
    if not archive.is_file():
        sys.exit(f"Set RUST_SRC_ARCHIVE to rust-src-{version}.tar.xz (see docs/DEPENDENCIES.md)")
    if hashlib.sha256(archive.read_bytes()).hexdigest() != digest:
        sys.exit(f"expected official rust-src-{version}.tar.xz")
    with tarfile.open(archive, "r:xz") as src:
        src.extractall(work, filter="data")
    library = work / f"rust-src-{version}/rust-src/lib/rustlib/src/rust/library"
    apply_adapters(library)
    return library


def compile_std():
    cmd = ["cargo", "build", "--frozen", "-Zjson-target-spec", "-p", "std",
           "--release", "--no-default-features", "--target", str(spec),
           "--message-format=json-render-diagnostics"]
    result = subprocess.run(cmd, env=env, cwd=library, stdout=subprocess.PIPE, text=True)
    result.check_returncode()
    archives = {}
    for line in result.stdout.splitlines():
        event = json.loads(line)
        if event["reason"] == "compiler-artifact":
            for path in event["filenames"]:
                if path.endswith(".rlib"):
                    archives[event["target"]["name"]] = Path(path)
    required = set("alloc cfg_if compiler_builtins core hashbrown libc panic_abort rustc_demangle "
                   "rustc_std_workspace_alloc rustc_std_workspace_core std std_detect unwind".split())
    if archives.keys() != required:
        sys.exit(f"unexpected sysroot crate set: {archives.keys() ^ required}")
    sysroot = work / "sysroot"
    lib = sysroot / "lib/rustlib" / target / "lib"
    lib.mkdir(parents=True, exist_ok=True)
    for archive in archives.values():
        archive.resolve().relative_to(work / "target" / target)
        shutil.copyfile(archive, lib / archive.name)
    return sysroot, {lib / p.name for p in archives.values()}


def guest(sysroot, archives):
    binary = work / "guest"
    link_map = work / "guest.map"
    native = [work / "init.o", work / "platform.o", out / "obj/sloplibc/arch/x86_64/start.o",
              out / "lib/libsloplibc.a"]
    cmd = [rustc, "-Zunstable-options", "--edition=2024", "--sysroot", sysroot,
           "--target", spec, "-Copt-level=2", "-Cpanic=abort", "-Coverflow-checks=yes",
           f"--remap-path-prefix={root}=.", f"-Clink-arg=-Map={link_map}", "-Clink-arg=--wrap=main",
           "-Clink-arg=--wrap=slop_std_next_dirent", "-Clink-arg=--wrap=slop_std_closedir",
           "-Clink-arg=--wrap=read", "-Clink-arg=--wrap=slop_std_spawn",
           *(f"-Clink-arg={p}" for p in native), "tests/rust/optional-std.rs", "-o", binary]
    subprocess.run(cmd, cwd=root, env=env, check=True)
    audit = root / "scripts/elf-audit.py"
    subprocess.run([sys.executable, audit, "--rust-std-guest", "--map", link_map, binary],
                   cwd=root, check=True)
    # D-167: constrain even inputs inside build/ to this guest's own artifacts.
    parse = runpy.run_path(str(audit))["read_map_inputs"]
    text = link_map.read_text()
    expected = set(native) | archives
    for item in parse(text):
        p = (root / item).resolve()
        if p in expected:
            expected.remove(p)
        elif p.parent == work and re.fullmatch(r"guest\.[\w.-]+\.rcgu\.o", p.name):
            continue
        elif p.parent.parent == work and p.parent.name.startswith("rustc") and p.name == "symbols.o":
            continue
        else:
            sys.exit(f"unexpected R5 link input: {item}")
    if expected:
        sys.exit(f"missing R5 link inputs: {expected}")
    # Rust's libc bindings and unwind metadata must not supply native code.
    if re.search(r"lib(?:libc|unwind)-[\da-f]+\.rlib\(", text):
        sys.exit("unexpected libc/unwind archive member")
    print("rust-std: native objects and 13 target archives verified")


def main():
    if subprocess.check_output([rustc, "--version"], text=True).split()[1] != version:
        sys.exit(f"R5 prototype requires rustc {version}")
    prepare(Path(sys.argv[2]))
    guest(*compile_std())


if __name__ == "__main__":
    main()
