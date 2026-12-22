# rust-port tests

Shared rules, deadlines and quality gates: [TESTING.md](../TESTING.md). Statements that cite
STATUS.md for a result from before 2026-12-22 mean [STATUS-ARCHIVE.md](../STATUS-ARCHIVE.md).

- `make run-test-rust-std` (opt-in only; **not** part of `make check` or
  `make run-tests`, D-167/168) — requires a local
  `RUST_SRC_ARCHIVE=/path/to/rust-src-1.100.1.tar.xz` (SHA-256 in
  DEPENDENCIES.md) and host Rust 1.100.1. `rust-port/build.py` extracts the
  official source under `build/rust-port/`, injects the `rust-port` adapters,
  builds the 13 target archives, compiles `tests/rust/optional-std.rs` with
  `rust-port/platform.c`, `tests/rust/optional-init.c`, sloplibc `start.o` and
  `libsloplibc.a`, and checks the link map against the expected inputs plus the normal ELF
  audit (7/7) with `--rust-std-guest`. The base audit rejects any input under
  `build/rust-port/` and `build/rust-native-toolchain/`; `--rust-std-guest` lifts that rejection
  only for a binary resolving to `rust-port/guest`. `make run-test-rust-std`
  then boots a dedicated initramfs where
  the wrapper creates `/dev/null`, brings up loopback, runs the Rust `std`
  guest in a child and compares its exact output. The guest checks `println!`,
  `thread::scope` with `Mutex`/`Barrier`, four worker TLS destructors,
  `std::io::pipe`, args/env/current_dir, filesystem operations, `Command`
  output/status/ENOENT, TCP echo with `ToSocketAddrs`, UDP loopback and the
  main TLS destructor. Issue #280 adds the review regressions: descriptors 0 to
  2 closed at exec start must be reserved with `/dev/null` before `main`; a
  signal storm during a full-backlog `connect_timeout` must keep its monotonic
  deadline; signals during `Command::output()` must not lose the pipe read
  (EINTR is retried); and a failed `ReadDir` must close once and return `None`
  on later calls (the guest link wraps `slop_std_next_dirent` and
  `slop_std_closedir` in the test fixture for the fault injection). #286 checks
  `ReadDir: Send + Sync`, four Linux error kinds, 1025-element reads and writes,
  failed exec after closing standard descriptors and large simultaneous stdout
  and stderr. The guest wraps `read` and `slop_std_spawn` to inject EIO and
  count threads. `waitpid` must report ECHILD after capture errors. Expected:
  `rust-std: PASS`. The base build and images never invoke or link this test.
  `tests/rust/optional-init.c` has a local `-Wanalyzer-fd-leak` suppression for
  the intentional redirected child standard descriptors; both C files pass
  `gcc -fanalyzer`.
- `make rust-linker-test` (part of `make check`) builds the linker with host
  rustc and checks archive selection, `-l`/`-L` search in either order, options,
  layout, relocation bounds, TLS, IFUNC, wrap, umask and failed writes. Since
  #280 it also rejects duplicate global definitions, PC32 overflow, unpaired
  TLSGD and corrupted relocation sections followed by another code object; it
  checks written R_X86_64_64/PC32 relocated values with a trailing code object,
  TLS symbol offsets and TPOFF32/64 data values, and the 16-byte TLSGD here-relaxed
  value. The synthetic package policy suite has one bad fixture per rule
  (PT_INTERP, PT_DYNAMIC, symlink, undefined symbol, host string and a missing
  required file), each checked for its exact error code. #286 adds W+X,
  REL/CREL, common/weak conflicts, non-regular outputs, verbatim `-l:`,
  both strip modes and native objects added to or substituted in an `.rlib`.
  A simulated `rustc -vV` change must invalidate both bootstrap caches.
  No guest needed.
- `make rust-native-package` (opt-in only; **not** part of `make check` or
  `make run-tests`, D-167/D-169) — requires the local
  `R6_SRC_ARCHIVE=.../rustc-1.100.1-src.tar.xz` (SHA-256 in DEPENDENCIES.md) and
  host Rust 1.100.1. `rust-port/compiler.py` extracts and patches the official
  source under `build/rust-native-toolchain/src`, builds the static-Cranelift native `rustc`,
  populates the public target `std` sysroot, builds the original
  `rust-port/rust-slopld.rs`, audits both link maps and unstripped
  executables, strips the two executables, gzip-compresses the
  standalone `.rmeta` files, runs `scripts/rust-package-audit.py` on the exact
  payload (static ELF checks, native objects, rlib archives, compressed
  metadata and the 256 MiB unpacked limit) and signs
  `build/rust-native-toolchain/rust-1.100.1-x86_64.slpkg` with the deterministic test-only key.
  Nothing is vendored or placed in a default image.
- `make run-test-rust-native` (opt-in only; **not** part of `make check` or
  `make run-tests`, D-169) — builds the package and initramfs, then boots
  `tests/rust/native-init.c` as PID 1 in QEMU (`QEMU_MEM=2048`,
  `RUST_NATIVE_TIMEOUT` default 600 s) with no toolchain installed. As uid 1000
  it first checks that `rustc`, `rust-slopld` and `~/.local/lib/rustlib` are
  absent, runs `spam install` and `spam verify` for the signed package, checks
  `rustc --version`, compiles and links `tests/rust/native-hello.rs` with the
  packaged `rustc`/`rust-slopld`, runs it and checks `native rustc: hello`,
  `threads ok` and `fs ok`, removes the package, checks that
  `~/.local/bin/rustc`, `~/.local/bin/rust-slopld` and `~/.local/lib/rustlib`
  disappeared and runs the base `slophello`. Expected:
  `rustc-native: PASS`. The guest needs `/proc/self/exe`, `/dev/null` and a
  writable home/tmp directory, which the fixture sets up. Limits: no proc
  macros, Cargo, self-hosting, unwinding or guest inline assembly (no assembler
  in the package).
