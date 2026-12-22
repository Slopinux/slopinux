"""Build the opt-in native Slopinux Rust compiler package (R6, D-167/D-169).

Everything runs under BUILD/rust-native-toolchain. The upstream source archive is checked by
SHA-256 before it is extracted; no upstream source is stored in the repository.
The local sloplibc tree was patched in `rust-port/` by R5; the same adapters are
applied to the full rustc source tree, plus the R6 static-Cranelift patches.
"""
import filecmp
import hashlib
import inspect
import json
import os
import runpy
from pathlib import Path
import shutil
import subprocess
import sys
import tarfile

port = Path(__file__).resolve().parent
root = port.parent
version = "1.100.1"
archive_digest = "0478d9d8c0e462dfc51bc277c77dab80de8f93d83a39ad8f258bf92e6678a5ad"
target = "x86_64-unknown-slopinux"
build_triple = "x86_64-unknown-linux-gnu"

build = Path(sys.argv[1]).resolve()
build.relative_to((root / "build").resolve())
archive = Path(sys.argv[2]).resolve()
work = build / "rust-native-toolchain"
if work.is_symlink():
    sys.exit("R6 work directory must not be a symlink")
src = work / "src"
host_sysroot = work / "host-sysroot"
jobs = os.environ.get("JOBS", "8")


def run(cmd, **kwargs):
    print("compiler.py:", " ".join(str(x) for x in cmd), flush=True)
    return subprocess.run(cmd, check=True, **kwargs)


def write_if_changed(path, data):
    """Write only when the content differs, so Cargo fingerprints stay valid."""
    if isinstance(data, bytes):
        if path.is_file() and path.read_bytes() == data:
            return
        path.write_bytes(data)
    else:
        if path.is_file() and path.read_text() == data:
            return
        path.write_text(data)


def checked(text, old, new, count=1):
    if text.count(old) != count:
        sys.exit(f"expected {count} Rust source marker(s), found {text.count(old)}: {old[:120]!r}")
    return text.replace(old, new)


def replace_once(path, old, new, marker=None):
    text = path.read_text()
    if old in text:
        if marker is not None and marker in text:
            return
        write_if_changed(path, text.replace(old, new, 1))
        return
    if marker is not None and marker in text:
        return
    if new and new in text:
        return
    sys.exit(f"compiler.py: expected text not found in {path}:\n{old[:200]}")


def append_attr(path, old, attr):
    text = path.read_text()
    if attr in text:
        return
    if old not in text:
        sys.exit(f"compiler.py: expected anchor not found in {path}")
    write_if_changed(path, text.replace(old, old + attr, 1))


def verify_archive():
    if not archive.is_file():
        sys.exit(f"Set R6_SRC_ARCHIVE to rustc-{version}-src.tar.xz (see docs/DEPENDENCIES.md)")
    if archive.stat().st_size > 512 * 1024 * 1024:
        sys.exit("rustc source archive is unreasonably large")
    digest = hashlib.sha256()
    with archive.open("rb") as f:
        while True:
            chunk = f.read(1024 * 1024)
            if not chunk:
                break
            digest.update(chunk)
    if digest.hexdigest() != archive_digest:
        sys.exit(f"expected official rustc-{version}-src.tar.xz")


def host_version():
    return subprocess.check_output([os.environ.get("RUSTC", "rustc"), "-vV"])


def source_key():
    digest = hashlib.sha256(archive_digest.encode())
    digest.update(host_version())
    for fn in (apply_rust_source_patches, checked, replace_once, append_attr, write_bootstrap_toml):
        digest.update(inspect.getsource(fn).encode())
    inputs = [port / "build.py", *port.glob("*.json"),
              *(p for p in port.glob("*.rs") if p.name != "rust-slopld.rs"),
              work / "obj/sloplibc/arch/x86_64/start.o", work / "lib/libsloplibc.a",
              work / "rust-port/platform.o"]
    for path in sorted(inputs):
        if not path.is_file():
            return None
        digest.update(path.name.encode() + b"\0" + hashlib.sha256(path.read_bytes()).digest())
    return digest.hexdigest()


def compiler_maps():
    # Each bootstrap tool has its own output map (-Map=%); never race
    # rustc against the auxiliary tools that are built with the same flags.
    cargo = src / "build" / build_triple / "stage2-rustc" / target / "release/build"
    return list(cargo.glob("rustc-main/*/out/rustc_main-*.map"))


def prepare_source():
    # Cargo cannot track native objects supplied via link-arg. Check the
    # old key before rebuilding them, so a native-only change can relink
    # just rustc-main instead of bootstrapping the host compiler again.
    stamp = src / ".slopinux-inputs"
    previous = stamp.read_text() if stamp.is_file() else None
    target_file = src / "compiler/rustc_target/src/spec/targets/x86_64_unknown_slopinux.rs"
    reusable = previous is not None and previous == source_key() and target_file.is_file()
    ensure_native_objects()
    current = source_key()
    if not current:
        sys.exit("missing native Rust build input")
    if reusable:
        maps = compiler_maps()
        if previous != current or not maps:
            for path in maps:
                path.unlink()
            os.utime(src / "compiler/rustc/src/main.rs")
            stamp.write_text(current)
        return
    if src.exists():
        shutil.rmtree(src)
    work.mkdir(parents=True, exist_ok=True)
    tmp = work / "extract"
    if tmp.exists():
        shutil.rmtree(tmp)
    tmp.mkdir()
    print(f"compiler.py: extracting {archive.name}", flush=True)
    with tarfile.open(archive, "r:xz") as tf:
        tf.extractall(tmp, filter="data")
    tops = [p for p in tmp.iterdir() if p.is_dir()]
    if len(tops) != 1 or not (tops[0] / "Cargo.toml").is_file():
        sys.exit("rustc source archive has an unexpected layout")
    tops[0].rename(src)
    shutil.rmtree(tmp)
    apply_rust_source_patches()
    stamp.write_text(current)


def apply_rust_source_patches():
    # Apply the R5 std platform adapters to the full rustc source tree.
    library = src / "library"
    sys.path.insert(0, str(port))
    import build as r5build
    r5build.apply_adapters(library)

    # Native Slopinux OS is not a restricted/std-less target.
    replace_once(
        library / "std/build.rs",
        '        || target_os == "vexos"\n',
        '        || target_os == "vexos"\n        || target_os == "slopinux"\n',
        marker='|| target_os == "slopinux"\n',
    )

    # 1. Root workspace: stop excluding the Cranelift backend. Path
    # dependencies under the workspace root become members automatically.
    p = src / "Cargo.toml"
    text = p.read_text()
    text = checked(text,
        '  "build",\n  "compiler/rustc_codegen_cranelift",\n  "compiler/rustc_codegen_gcc",',
        '  "build",\n  "compiler/rustc_codegen_gcc",',
        1,
    )
    write_if_changed(p, text)

    # 2. Cranelift as a static rlib linked into rustc, x86_64 only, with in-tree deps.
    p = src / "compiler/rustc_codegen_cranelift/Cargo.toml"
    text = p.read_text()
    text = checked(text, 'crate-type = ["dylib"]', 'crate-type = ["rlib"]')
    text = checked(text,
        'features = ["std", "timing", "unwind", "all-native-arch"]',
        'features = ["std", "timing", "unwind", "x86"]',
    )
    if 'rustc_abi = { path = "../rustc_abi" }' not in text:
        needle = 'smallvec = "1.8.1"\n'
        if needle not in text:
            sys.exit("cranelift Cargo.toml layout changed")
        deps = '''smallvec = "1.8.1"

# In-tree rustc crates linked statically into the compiler.
rustc_abi = { path = "../rustc_abi" }
rustc_ast = { path = "../rustc_ast" }
rustc_codegen_ssa = { path = "../rustc_codegen_ssa" }
rustc_const_eval = { path = "../rustc_const_eval" }
rustc_data_structures = { path = "../rustc_data_structures" }
rustc_errors = { path = "../rustc_errors" }
rustc_hir = { path = "../rustc_hir" }
rustc_index = { path = "../rustc_index" }
rustc_log = { path = "../rustc_log" }
rustc_middle = { path = "../rustc_middle" }
rustc_session = { path = "../rustc_session" }
rustc_span = { path = "../rustc_span" }
rustc_symbol_mangling = { path = "../rustc_symbol_mangling" }
rustc_target = { path = "../rustc_target" }
'''
        text = text.replace(needle, deps, 1)
    write_if_changed(p, text)

    p = src / "compiler/rustc_codegen_cranelift/src/lib.rs"
    text = p.read_text()
    old = '''// This prevents duplicating functions and statics that are already part of the host rustc process.
#[allow(unused_extern_crates)]
extern crate rustc_driver;

'''
    text = checked(text, old, '')
    old = '    flags_builder.set("is_pic", if jit { "false" } else { "true" }).unwrap();'
    new = '    let is_static = sess.target.relocation_model == rustc_target::spec::RelocModel::Static;\n    flags_builder.set("is_pic", if jit || is_static { "false" } else { "true" }).unwrap();'
    text = checked(text, old, new)
    replace_once(
        src / "compiler/rustc_codegen_cranelift/src/toolchain.rs",
        '''pub(crate) fn get_toolchain_binary(sess: &Session, tool: &str) -> PathBuf {
    let (mut linker, _linker_flavor) = linker_and_flavor(sess);''',
        '''pub(crate) fn get_toolchain_binary(sess: &Session, tool: &str) -> PathBuf {
    if sess.target.os == rustc_target::spec::Os::Slopinux {
        // The native target has no compiler driver/CRT tools; assembly is
        // delegated to a host-style `as` name (absent on Slopinux itself).
        return PathBuf::from(tool);
    }
    let (mut linker, _linker_flavor) = linker_and_flavor(sess);''',
        marker="if sess.target.os == rustc_target::spec::Os::Slopinux {",
    )
    if '#![allow(unused_extern_crates)]' not in text:
        text = checked(text,
            '#![feature(rustc_private)]\n',
            '#![feature(rustc_private)]\n#![allow(unused_extern_crates)]\n#![allow(rustc::symbol_intern_string_literal)]\n',
            1,
        )
    write_if_changed(p, text)

    # 3. rustc_interface: static Cranelift dispatch and dependency.
    p = src / "compiler/rustc_interface/Cargo.toml"
    text = p.read_text()
    if 'rustc_codegen_cranelift = { path = "../rustc_codegen_cranelift" }' not in text:
        needle = 'rustc_codegen_llvm = { path = "../rustc_codegen_llvm", optional = true }\n'
        if needle not in text:
            sys.exit("rustc_interface Cargo.toml layout changed")
        text = text.replace(
            needle,
            'rustc_codegen_cranelift = { path = "../rustc_codegen_cranelift" }\n' + needle,
            1,
        )
        write_if_changed(p, text)

    replace_once(
        src / "compiler/rustc_interface/src/util.rs",
        '''            #[cfg(feature = "llvm")]
            "llvm" => rustc_codegen_llvm::LlvmCodegenBackend::new,
            backend_name => get_codegen_sysroot(early_dcx, sysroot, backend_name),''',
        '''            #[cfg(feature = "llvm")]
            "llvm" => rustc_codegen_llvm::LlvmCodegenBackend::new,
            "cranelift" => rustc_codegen_cranelift::__rustc_codegen_backend,
            backend_name => get_codegen_sysroot(early_dcx, sysroot, backend_name),''',
        marker='"cranelift" => rustc_codegen_cranelift::__rustc_codegen_backend,',
    )

    # 4. rustc_driver as a static rlib (no dynamic loader on Slopinux).
    p = src / "compiler/rustc_driver/Cargo.toml"
    text = p.read_text()
    write_if_changed(p, checked(text, 'crate-type = ["dylib"]', 'crate-type = ["rlib"]'))

    # 5. Bootstrap: never build/copy the Cranelift dylib.
    replace_once(
        src / "src/bootstrap/src/core/build_steps/compile.rs",
        '''                    CodegenBackendKind::Cranelift => {
                        let stamp = builder
                            .ensure(CraneliftCodegenBackend { compilers: prepare_compilers() });
                        copy_codegen_backends_to_sysroot(builder, stamp, target_compiler);
                    }''',
        '''                    CodegenBackendKind::Cranelift => {
                        // Slopinux statically links rustc_codegen_cranelift into rustc.
                    }''',
        marker='// Slopinux statically links rustc_codegen_cranelift into rustc.',
    )

    # 6. Sysroot location on Slopinux comes from the static executable path.
    replace_once(
        src / "compiler/rustc_session/src/filesearch.rs",
        '''#[cfg(target_os = "wasi")]
pub unsafe fn dll_path(_function: *mut std::ffi::c_void) -> Result<PathBuf, String> {
    Err("dll_path is not supported on WASI".to_string())
}''',
        '''#[cfg(target_os = "wasi")]
pub unsafe fn dll_path(_function: *mut std::ffi::c_void) -> Result<PathBuf, String> {
    Err("dll_path is not supported on WASI".to_string())
}

#[cfg(target_os = "slopinux")]
pub unsafe fn dll_path(_function: *mut std::ffi::c_void) -> Result<PathBuf, String> {
    // Slopinux uses static binaries; the executable path is the sysroot anchor.
    std::env::current_exe().map_err(|e| e.to_string())
}''',
        marker='#[cfg(target_os = "slopinux")]\npub unsafe fn dll_path',
    )

    # 7. No ctrlc signal helper crate on Slopinux.
    replace_once(
        src / "compiler/rustc_driver_impl/Cargo.toml",
        "[target.'cfg(not(target_family = \"wasm\"))'.dependencies]",
        "[target.'cfg(all(not(target_family = \"wasm\"), not(target_os = \"slopinux\")))'.dependencies]",
        marker='not(target_os = "slopinux")',
    )
    replace_once(
        src / "compiler/rustc_driver_impl/src/lib.rs",
        '#[cfg(all(not(miri), not(target_family = "wasm")))]\n    ctrlc::set_handler(',
        '#[cfg(all(not(miri), not(target_family = "wasm"), not(target_os = "slopinux")))]\n    ctrlc::set_handler(',
        marker='not(target_os = "slopinux")])]',
    )

    # 7b. rustc_data_structures uses an in-memory Vec instead of mmap on
    # Slopinux (memmap2 0.2.3 has no unknown-OS backend).
    replace_once(
        src / "compiler/rustc_data_structures/Cargo.toml",
        """[target.'cfg(not(target_arch = \"wasm32\"))'.dependencies]
# tidy-alphabetical-start
memmap2 = \"0.2.1\"""",
        """[target.'cfg(not(any(target_arch = \"wasm32\", target_os = \"slopinux\")))'.dependencies]
# tidy-alphabetical-start
memmap2 = \"0.2.1\"""",
        marker='target_os = "slopinux"',
    )
    p = src / "compiler/rustc_data_structures/src/memmap.rs"
    text = p.read_text()
    text = checked(text,
        '#[cfg(not(any(miri, target_arch = "wasm32")))]',
        '#[cfg(not(any(miri, target_arch = "wasm32", target_os = "slopinux")))]',
        4,
    )
    text = checked(text,
        '#[cfg(any(miri, target_arch = "wasm32"))]',
        '#[cfg(any(miri, target_arch = "wasm32", target_os = "slopinux"))]',
        4,
    )
    text = checked(text, 'let data = Vec::with_capacity(len);', 'let data = vec![0u8; len];')
    write_if_changed(p, text)

    # 7c. getrandom 0.3.x has no unknown-OS backend; bind it to sloplibc's
    # getrandom(2) wrapper (the same syscall std uses).
    p = src / "vendor/getrandom-0.3.3/src/backends.rs"
    text = p.read_text()
    if 'mod slopinux;' not in text:
        old = """    } else {
        compile_error!(concat!(
            \"target is not supported. You may need to define a custom backend see: \\
            https://docs.rs/getrandom/\", env!(\"CARGO_PKG_VERSION\"), \"/#custom-backend\"
        ));
    }"""
        new = """    } else if #[cfg(target_os = \"slopinux\")] {
        mod slopinux;
        pub use slopinux::*;
    } else {
        compile_error!(concat!(
            \"target is not supported. You may need to define a custom backend see: \\
            https://docs.rs/getrandom/\", env!(\"CARGO_PKG_VERSION\"), \"/#custom-backend\"
        ));
    }"""
        if old not in text:
            sys.exit("getrandom backends.rs layout changed")
        write_if_changed(p, text.replace(old, new, 1))
    write_if_changed((p.parent / "backends/slopinux.rs"), '''//! Implementation using Slopinux's sloplibc getrandom(2) wrapper.
use crate::Error;
use core::mem::MaybeUninit;

pub use crate::util::{inner_u32, inner_u64};

extern "C" {
    fn getrandom(buf: *mut u8, len: usize, flags: u32) -> isize;
    fn __errno_location() -> *mut i32;
}

#[inline]
pub fn fill_inner(dest: &mut [MaybeUninit<u8>]) -> Result<(), Error> {
    let mut done = 0usize;
    while done < dest.len() {
        let n = unsafe { getrandom(dest[done..].as_mut_ptr().cast(), dest.len() - done, 0) };
        if n > 0 {
            let n = n as usize;
            if n > dest.len() - done {
                return Err(Error::UNEXPECTED);
            }
            done += n;
        } else if n < 0 {
            let errno = unsafe { *__errno_location() };
            if errno == 4 {
                continue;
            }
            return Err(Error::from_neg_error_code(-errno));
        } else {
            return Err(Error::UNEXPECTED);
        }
    }
    Ok(())
}
''')

    # 7d. target-lexicon (Cranelift dependency) needs to parse the native
    # triple in build scripts and its generated host.rs.
    p = src / "vendor/target-lexicon-0.13.5/src/targets.rs"
    text = p.read_text()
    if "Slopinux," not in text:
        old = "    SolidAsp3,\n    TvOS(Option<DeploymentTarget>),"
        new = "    Slopinux,\n" + old
        if old not in text:
            sys.exit("target-lexicon OperatingSystem layout changed")
        text = text.replace(old, new, 1)
    if 'Slopinux => Cow::Borrowed("slopinux"),' not in text:
        old = '            SolidAsp3 => Cow::Borrowed("solid_asp3"),'
        new = '            Slopinux => Cow::Borrowed("slopinux"),\n' + old
        if old not in text:
            sys.exit("target-lexicon into_str layout changed")
        text = text.replace(old, new, 1)
    if '"slopinux" => Slopinux,' not in text:
        old = '            "solid_asp3" => SolidAsp3,'
        new = '            "slopinux" => Slopinux,\n' + old
        if old not in text:
            sys.exit("target-lexicon FromStr layout changed")
        text = text.replace(old, new, 1)
    write_if_changed(p, text)

    # Vendored sources are checksummed; update the directory manifests for the
    # getrandom backend and target-lexicon Slopinux triple support.
    import hashlib as _hashlib
    import json as _json
    for crate, rels in (
        (src / "vendor/getrandom-0.3.3",
         ("src/backends.rs", "src/backends/slopinux.rs")),
        (src / "vendor/target-lexicon-0.13.5", ("src/targets.rs",)),
    ):
        checksum_path = crate / ".cargo-checksum.json"
        checksum = _json.loads(checksum_path.read_text())
        for rel in rels:
            checksum["files"][rel] = _hashlib.sha256((crate / rel).read_bytes()).hexdigest()
        write_if_changed(checksum_path, _json.dumps(checksum, sort_keys=True, separators=(",", ":")))

    # 7e. Bootstrap's cc-based host-linker heuristics do not apply to the
    # direct GNU-flavor Slopinux linker; use the configured `ld` directly.
    replace_once(
        src / "src/bootstrap/src/utils/helpers.rs",
        """        || target.contains(\"switch\")
        || target.contains(\"l4re\"))""",
        """        || target.contains(\"switch\")
        || target.contains(\"l4re\")
        || target.contains(\"slopinux\"))""",
        marker='|| target.contains("slopinux"))',
    )

    # 7f. Optional package size: allow gzip-compressed standalone .rmeta
    # files (flate2 is already linked through object's compression feature).
    p = src / "compiler/rustc_metadata/Cargo.toml"
    text = p.read_text()
    if 'flate2 = "1.1.9"' not in text:
        old = 'bitflags = "2.4.1"\n'
        new = 'bitflags = "2.4.1"\nflate2 = "1.1.9"\n'
        if old not in text:
            sys.exit("rustc_metadata Cargo.toml layout changed")
        write_if_changed(p, text.replace(old, new, 1))
    p = src / "compiler/rustc_metadata/src/locator.rs"
    text = p.read_text()
    if 'let bytes = slice_owned(mmap, Deref::deref);' not in text:
        old = """    let mmap = mmap.map_err(|_| {
        MetadataError::LoadFailure(format!(
            \"failed to mmap rmeta metadata: '{}'\",
            filename.display()
        ))
    })?;

    Ok(slice_owned(mmap, Deref::deref))
}"""
        new = """    let mmap = mmap.map_err(|_| {
        MetadataError::LoadFailure(format!(
            \"failed to mmap rmeta metadata: '{}'\",
            filename.display()
        ))
    })?;
    let bytes = slice_owned(mmap, Deref::deref);
    if bytes.starts_with(&[0x1f, 0x8b]) {
        use std::io::Read;
        let mut decoder = flate2::read::GzDecoder::new(&bytes[..]);
        let mut out = Vec::new();
        decoder.read_to_end(&mut out).map_err(|e| {
            MetadataError::LoadFailure(format!(
                \"failed to decompress rmeta metadata: '{}': {e}\",
                filename.display()
            ))
        })?;
        return Ok(slice_owned(out, Deref::deref));
    }
    Ok(bytes)
}"""
        if old not in text:
            sys.exit("rustc_metadata locator.rs layout changed")
        write_if_changed(p, text.replace(old, new, 1))

    # 8. No dynamic proc-macro loading on Slopinux.
    p = src / "compiler/rustc_metadata/Cargo.toml"
    text = p.read_text()
    if "[target.'cfg(not(target_os = \"slopinux\"))'.dependencies]" not in text:
        if '\nlibloading = "0.9.0"\n' not in text:
            sys.exit("rustc_metadata Cargo.toml layout changed")
        text = text.replace('\nlibloading = "0.9.0"\n', '\n', 1)
        text += '''
[target.'cfg(not(target_os = "slopinux"))'.dependencies]
# tidy-alphabetical-start
libloading = "0.9.0"
# tidy-alphabetical-end
'''
        write_if_changed(p, text)
    p = src / "compiler/rustc_metadata/src/host_dylib.rs"
    text = p.read_text()
    if '#[cfg(not(target_os = "slopinux"))]\nfn attempt_load_dylib' not in text:
        text = checked(text,
            'fn attempt_load_dylib(path: &Path) -> Result<libloading::Library, libloading::Error> {',
            '#[cfg(not(target_os = "slopinux"))]\nfn attempt_load_dylib(path: &Path) -> Result<libloading::Library, libloading::Error> {',
            1,
        )
        text = checked(text,
            'fn load_dylib(path: &Path, max_attempts: usize) -> Result<libloading::Library, String> {',
            '#[cfg(not(target_os = "slopinux"))]\nfn load_dylib(path: &Path, max_attempts: usize) -> Result<libloading::Library, String> {',
            1,
        )
        needle = 'pub unsafe fn load_symbol_from_dylib<T: Copy>('
        if needle not in text:
            sys.exit("host_dylib.rs layout changed")
        text = text.replace(
            needle,
            '''#[cfg(target_os = "slopinux")]
pub unsafe fn load_symbol_from_dylib<T: Copy>(
    path: &Path,
    _sym_name: &str,
) -> Result<T, DylibError> {
    Err(DylibError::DlOpen(
        path.display().to_string(),
        "dynamic loading is not supported on Slopinux".to_string(),
    ))
}

#[cfg(not(target_os = "slopinux"))]
pub unsafe fn load_symbol_from_dylib<T: Copy>(''',
            1,
        )
        write_if_changed(p, text)

    # 9. Built-in x86_64-unknown-slopinux target.
    p = src / "compiler/rustc_target/src/spec/mod.rs"
    text = p.read_text()
    if 'Slopinux = "slopinux",' not in text:
        text = checked(text,
            '        Unknown = "unknown",\n    }\n    other_variant = Other;',
            '        Slopinux = "slopinux",\n        Unknown = "unknown",\n    }\n    other_variant = Other;',
            1,
        )
    if '("x86_64-unknown-slopinux", x86_64_unknown_slopinux),' not in text:
        old = '    ("x86_64-unknown-linux-none", x86_64_unknown_linux_none),\n'
        if old not in text:
            sys.exit("rustc_target target list layout changed")
        text = text.replace(
            old,
            old + '    ("x86_64-unknown-slopinux", x86_64_unknown_slopinux),\n',
            1,
        )
    write_if_changed(p, text)
    target_file = src / "compiler/rustc_target/src/spec/targets/x86_64_unknown_slopinux.rs"
    if not target_file.exists():
        write_if_changed(target_file, '''use crate::spec::{
    Arch, Cc, LinkerFlavor, Lld, PanicStrategy, RelocModel, StackProbeType, Target,
    TargetMetadata, TargetOptions, TlsModel,
};

pub(crate) fn target() -> Target {
    let opts = TargetOptions {
        os: crate::spec::Os::Slopinux,
        cpu: "x86-64".into(),
        max_atomic_width: Some(64),
        has_thread_local: true,
        tls_model: TlsModel::LocalExec,
        panic_strategy: PanicStrategy::Abort,
        relocation_model: RelocModel::Static,
        stack_probes: StackProbeType::Inline,
        linker_flavor: LinkerFlavor::Gnu(Cc::No, Lld::No),
        linker: Some("rust-slopld".into()),
        ..Default::default()
    };
    Target {
        llvm_target: "x86_64-unknown-linux-none".into(),
        metadata: TargetMetadata {
            description: Some("Slopinux x86_64".into()),
            tier: Some(3),
            host_tools: Some(false),
            std: Some(true),
        },
        pointer_width: 64,
        data_layout:
            "e-m:e-p270:32:32-p271:32:32-p272:64:64-i64:64-i128:128-f80:128-n8:16:32:64-S128".into(),
        arch: Arch::X86_64,
        options: opts,
    }
}
''')


def ensure_host_sysroot():
    stamp = host_sysroot / ".rustc-version"
    current = host_version()
    if (stamp.is_file() and stamp.read_bytes() == current
            and (host_sysroot / "bin/rustc").is_file()
            and (host_sysroot / "lib/rustlib" / build_triple / "lib").is_dir()):
        return
    stamp.unlink(missing_ok=True)
    host_sysroot.mkdir(parents=True, exist_ok=True)
    if (host_sysroot / "lib/rustlib").exists():
        shutil.rmtree(host_sysroot / "lib/rustlib")
    (host_sysroot / "bin").mkdir(parents=True, exist_ok=True)
    (host_sysroot / "lib").mkdir(parents=True, exist_ok=True)
    rustc = os.environ.get("RUSTC", "rustc")
    sysroot = Path(subprocess.check_output([rustc, "--print", "sysroot"], text=True).strip())
    cargo = os.environ.get("CARGO", "cargo")
    rustdoc = os.environ.get("RUSTDOC", "rustdoc")
    def find_tool(name, env_value):
        # Prefer the real toolchain binary over a rustup proxy when both exist.
        alt = sysroot / "bin" / name
        if alt.is_file():
            return alt
        resolved = shutil.which(env_value)
        candidate = Path(resolved).resolve() if resolved else Path(env_value).resolve()
        if candidate.is_file():
            return candidate
        sys.exit(f"compiler.py: host tool {name} not found")
    tools = {
        "rustc-real": find_tool("rustc", rustc),
        "cargo-real": find_tool("cargo", cargo),
        "rustdoc-real": find_tool("rustdoc", rustdoc),
    }
    for name, path in tools.items():
        shutil.copy2(path, host_sysroot / "bin" / name)
    # Copy only the target rustlib directory, not all of /usr/lib.
    source_rustlib = sysroot / "lib/rustlib"
    copied = False
    for entry in source_rustlib.iterdir():
        dest = host_sysroot / "lib/rustlib" / entry.name
        if entry.is_dir():
            shutil.copytree(entry, dest, symlinks=True, dirs_exist_ok=True)
            copied = True
        elif entry.name == "etc":
            shutil.copy2(entry, dest)
            copied = True
    if not (host_sysroot / "lib/rustlib" / build_triple / "lib").is_dir():
        # Some distributions keep rustlib under lib/rustlib/$triple directly.
        alt = sysroot / "lib/rustlib" / build_triple
        if alt.is_dir():
            shutil.copytree(alt, host_sysroot / "lib/rustlib" / build_triple, symlinks=True, dirs_exist_ok=True)
        else:
            sys.exit(f"compiler.py: no {build_triple} rustlib under {source_rustlib}")
    for osdir in (sysroot / "lib", sysroot / "lib/rustlib" / build_triple / "lib"):
        if osdir.is_dir():
            for so in osdir.glob("librustc_driver*.so*"):
                shutil.copy2(so, host_sysroot / "lib" / so.name)
    (host_sysroot / "lib").mkdir(exist_ok=True)
    libdir = host_sysroot / "lib"
    for name in ("rustc", "rustdoc"):
        wrapper = host_sysroot / "bin" / name
        wrapper.write_text(
            f'#!/bin/sh\nLD_LIBRARY_PATH="{libdir}${{LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}}" exec "{host_sysroot}/bin/{name}-real" "$@"\n'
        )
        wrapper.chmod(0o755)
    cargo_wrapper = host_sysroot / "bin/cargo"
    cargo_wrapper.write_text(
        f'#!/bin/sh\nexec "{host_sysroot}/bin/cargo-real" "$@"\n'
    )
    cargo_wrapper.chmod(0o755)
    stamp.write_bytes(current)


def update_lockfile():
    # Adding the Cranelift crate to the workspace changes Cargo.lock; update it
    # strictly offline from the archive's vendored crates before the --frozen build.
    env = dict(os.environ, CARGO_NET_OFFLINE="true", CARGO_HOME=str(work / "cargo-home"))
    log = work / "cargo-metadata.log"
    with log.open("wb") as out:
        result = subprocess.run(
            [str(host_sysroot / "bin/cargo"), "metadata", "--offline", "--format-version", "1"],
            cwd=src, env=env, stdout=subprocess.PIPE, stderr=out, check=True,
        )
    # Cargo package names can differ from library names (e.g. md-5 / md5).
    crates = {f"{p['name']}/{t['name']}" for p in json.loads(result.stdout)["packages"]
              for t in p["targets"] if {"lib", "rlib"} & set(t["crate_types"])}
    (work / "compiler-crates.txt").write_text("\n".join(sorted(crates)) + "\n")


def ensure_native_objects():
    lib = work / "lib/libsloplibc.a"
    start = work / "obj/sloplibc/arch/x86_64/start.o"
    platform = work / "rust-port/platform.o"
    run(["make", "-C", str(root), f"BUILD={work}", str(lib), str(start)])
    platform.parent.mkdir(parents=True, exist_ok=True)
    cc = os.environ.get("CC", "gcc")
    cflags = [
        "-std=c17", "-O2", "-ffreestanding", "-fno-builtin", "-nostdinc",
        f"-I{root}/sloplibc/include", f"-I{root}/sloplibc/arch/x86_64",
        f"-I{root}/slopinit", f"-I{root}/sloplog",
        "-fno-stack-protector", "-fno-pie", "-fno-asynchronous-unwind-tables",
        "-U_FORTIFY_SOURCE", "-Wall", "-Wextra", "-Werror",
        f"-ffile-prefix-map={root}=.",
        "-c", str(root / "rust-port/platform.c"), "-o", str(platform),
    ]
    run([cc, *cflags])


def write_bootstrap_toml():
    write_if_changed(src / "bootstrap.toml", f'''change-id = "ignore"

[build]
local-rebuild = true
build = "{build_triple}"
host = ["{target}"]
target = ["{target}"]
rustc = "{host_sysroot}/bin/rustc"
cargo = "{host_sysroot}/bin/cargo"
rustdoc = "{host_sysroot}/bin/rustdoc"

[rust]
deny-warnings = false
codegen-backends = ["cranelift"]
channel = "stable"
download-rustc = false

[llvm]
download-ci-llvm = false

[target.{target}]
no-std = false
linker = "ld"
rustflags = [
  "--remap-path-prefix={root}=.",
  "-Clink-arg=-Map=%",
  "-Clink-arg={work}/obj/sloplibc/arch/x86_64/start.o",
  "-Clink-arg={work}/rust-port/platform.o",
  "-Clink-arg={work}/lib/libsloplibc.a",
]
''')


def find_stage2_rustc():
    candidates = []
    for path in (src / "build").glob("*/stage2/bin/rustc"):
        if path.is_file() and "tmp-dry-run" not in path.parts:
            candidates.append(path)
    if len(candidates) != 1:
        sys.exit(f"compiler.py: expected one stage2 rustc, found {candidates}")
    return candidates[0]


audit = runpy.run_path(str(root / "scripts/rust-package-audit.py"))
STD_CRATES = audit["STD_CRATES"]


def populate_stage2_std(stage2_rustc):
    """Give the stage 2 compiler the std sysroot built for its target.

    `x.py build --stage 2 compiler/rustc` builds the target std with the stage 1
    compiler but leaves the new compiler's sysroot directory empty. The target
    libraries are already in the stage 1 host sysroot; copy only the public std
    crate set (never the compiler's private crates).
    """
    sysroot = stage2_rustc.parent.parent
    libdir = sysroot / "lib/rustlib" / target / "lib"
    libdir.mkdir(parents=True, exist_ok=True)
    candidates = []
    seen = set()
    for path in (src / "build").glob(f"*/stage1/lib/rustlib/{target}/lib"):
        if "tmp-dry-run" in path.parts or not list(path.glob("libstd-*.rlib")):
            continue
        resolved = path.resolve()
        if resolved not in seen:
            seen.add(resolved)
            candidates.append(path)
    if len(candidates) != 1:
        sys.exit(f"compiler.py: expected one stage1 target sysroot, found {candidates}")
    srcdir = candidates[0]
    for name in STD_CRATES:
        rlibs = sorted(srcdir.glob(f"lib{name}-*.rlib"))
        if len(rlibs) != 1:
            sys.exit(f"compiler.py: expected one lib{name} rlib in {srcdir}, found {rlibs}")
        rlib = rlibs[0]
        rmeta = rlib.with_suffix(".rmeta")
        if not rmeta.is_file():
            sys.exit(f"compiler.py: missing {rmeta}")
        shutil.copyfile(rlib, libdir / rlib.name)
        shutil.copyfile(rmeta, libdir / rmeta.name)
    return libdir


def build_slopld(stage2_rustc):
    slopld = work / "rust-port/rust-slopld"
    cmd = [
        str(stage2_rustc), "--edition=2021", "--crate-name", "rust_slopld",
        "--target", target, "-Copt-level=2", "-Cpanic=abort", "-Cdebuginfo=0",
        "-Clinker=ld", f"--remap-path-prefix={root}=.",
        f"-Clink-arg=-Map={work}/rust-slopld.map",
        f"-Clink-arg={work}/obj/sloplibc/arch/x86_64/start.o",
        f"-Clink-arg={work}/rust-port/platform.o",
        f"-Clink-arg={work}/lib/libsloplibc.a",
        str(port / "rust-slopld.rs"), "-o", str(slopld),
    ]
    run(cmd, cwd=root, env=dict(os.environ, TMPDIR=str(work)))
    return slopld


def build_package(stage2_rustc, slopld):
    sysroot = stage2_rustc.parent.parent
    libdir = sysroot / "lib/rustlib" / target / "lib"
    if not libdir.is_dir():
        sys.exit(f"compiler.py: stage2 sysroot library not found: {libdir}")
    pkg = work / "pkg"
    if pkg.exists():
        shutil.rmtree(pkg)
    payload = pkg / "payload"

    def install(src_path, rel):
        dest = payload / rel
        dest.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(src_path, dest)
        if rel.startswith("bin/"):
            dest.chmod(0o755)
        elif rel.endswith(".o"):
            dest.chmod(0o644)
        elif rel.endswith(".a"):
            dest.chmod(0o644)
        else:
            dest.chmod(0o644)

    for tool, binary in (("rustc", stage2_rustc), ("rust-slopld", slopld)):
        audit["audit_link"](work, tool, binary)
        install(binary, f"bin/{tool}")
        run(["strip", "--strip-all", str(payload / "bin" / tool)])
    for name, path in (("LICENSE-MIT", "LICENSE-MIT"), ("LICENSE-APACHE", "LICENSE-APACHE"),
                       ("LICENSE-Cranelift", "vendor/cranelift-codegen-0.135.0/LICENSE"),
                       ("LLVM-exception.txt", "LICENSES/LLVM-exception.txt")):
        install(src / path, f"share/licenses/rust/{name}")
    libs = sorted(list(libdir.glob("*.rlib")) + list(libdir.glob("*.rmeta")))
    rlibs = [p for p in libs if p.name.endswith(".rlib")]
    if not rlibs:
        sys.exit(f"compiler.py: no target rlibs in {libdir}")
    import gzip as _gzip
    for lib in libs:
        if lib.name.endswith(".rmeta"):
            dest = payload / f"lib/rustlib/{target}/lib/{lib.name}"
            dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_bytes(_gzip.compress(lib.read_bytes(), compresslevel=9, mtime=0))
            dest.chmod(0o644)
        else:
            install(lib, f"lib/rustlib/{target}/lib/{lib.name}")
    self_contained = f"lib/rustlib/{target}/lib/self-contained"
    for src_path, name in [
        (work / "obj/sloplibc/arch/x86_64/start.o", "start.o"),
        (work / "rust-port/platform.o", "platform.o"),
        (work / "lib/libsloplibc.a", "libsloplibc.a"),
    ]:
        install(src_path, f"{self_contained}/{name}")
    (pkg / "package.toml").write_text(f'''[package]
name = "rust"
version = "{version}"
description = "Native Rust compiler and std library for Slopinux"
license = "(MIT OR Apache-2.0) AND (Apache-2.0 WITH LLVM-exception)"
maintainer = "Slopinux contributors"
architecture = ["x86_64"]

[dependencies]
runtime = []
build = []
optional = []
''')
    for directory in payload.rglob("*"):
        if directory.is_dir():
            directory.chmod(0o755)
    run([sys.executable, str(root / "scripts/rust-package-audit.py"),
         str(payload), "--report", str(work / "package-audit.txt")], cwd=root)
    keys = work / "keys"
    keys.mkdir(parents=True, exist_ok=True)
    seed = bytes([0x4d]) * 32
    private = keys / "packages"
    public = keys / "packages.pub"
    private.write_bytes(seed.hex().encode() + b"\n")
    private.chmod(0o600)
    public.write_bytes(b"62a611b472d89b0e5fc93c069b9f700b4c552d55bc0e87b56008ef17b6b2bebe\n")
    public.chmod(0o644)
    spam = build / "bin/spam"
    if not spam.is_file():
        sys.exit("compiler.py: build/bin/spam is missing; run make build/bin/spam first")
    archive_out = work / f"rust-{version}-x86_64.slpkg"
    if archive_out.exists():
        archive_out.unlink()
    run([str(spam), "package", str(pkg), "--sign-key", str(private), "--output", str(work)],
        cwd=root, env=dict(os.environ))
    archive_out = work / f"rust-{version}-x86_64.slpkg"
    if not archive_out.is_file():
        sys.exit(f"compiler.py: expected package {archive_out} was not created")
    print(f"compiler.py: package built: {archive_out}")


def main():
    verify_archive()
    prepare_source()
    ensure_host_sysroot()
    update_lockfile()
    write_bootstrap_toml()
    env = dict(os.environ, RUST_TARGET_PATH=str(port), CG_CLIF_FORCE_GNU_AS="1", TMPDIR=str(work))
    run([sys.executable, "x.py", "build", "--stage", "2", "compiler/rustc", "-j", jobs],
        cwd=src, env=env)
    print("compiler.py: stage 2 rustc built")
    stage2_rustc = find_stage2_rustc()
    maps = [p for p in compiler_maps() if p.with_suffix("").is_file()
            and filecmp.cmp(p.with_suffix(""), stage2_rustc, shallow=False)]
    if len(maps) != 1:
        sys.exit(f"expected a unique map for stage2 rustc, found {maps}")
    shutil.copyfile(maps[0], work / "rustc.map")
    populate_stage2_std(stage2_rustc)
    slopld = build_slopld(stage2_rustc)
    build_package(stage2_rustc, slopld)


if __name__ == "__main__":
    main()
