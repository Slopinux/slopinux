# Dependencies

Every tool or component Slopinux uses, at build, test or run time.
"Verified" means its presence and version were checked on the build host and recorded here.

## Build host (inspected 2026-12-01)

| Item | Value |
|---|---|
| OS | Arch Linux (rolling) |
| Kernel | 7.3.5-zen1-1-zen |
| Architecture | x86_64 |
| CPU threads | 12 |
| RAM | 15 GiB |
| Free disk (repo filesystem) | 342 GiB |

## Runtime (inside a Slopinux image)

| Name | Version | Purpose | Permitted | Verified |
|---|---|---|---|---|
| Linux kernel | the host's Arch `linux-zen` via `/boot/vmlinuz-linux-zen` (7.3.6-zen1-2-zen on 2026-12-03); each QEMU report records the booted version | The kernel | yes — the only pre-existing runtime component | yes, booted in QEMU 2026-12-03 (D-010) |
| Rust `core`, `alloc`, `compiler_builtins` | the prebuilt libraries of the build's rustc (1.100.1), `lib/rustlib/x86_64-unknown-linux-gnu/lib/lib{core,alloc,compiler_builtins}-<hash>.rlib` | Language runtime of every Slopinux program (D-047). The allocator, the panic handler, `memcpy` & co., `rust_eh_personality` and `_Unwind_Resume` they need are Slopinux code | yes, these three files only; the ELF audit admits nothing else from the toolchain | yes, every binary audited 2026-12-04 |

Nothing else. Any other entry here is a rule violation (AGENTS.md §3).

## Build time

| Name | Version | Purpose | Required | Verified |
|---|---|---|---|---|
| rustc | 1.100.1 (Arch `rust` package, sysroot `/usr`). A rustup toolchain earlier in `PATH` is not used unless `RUSTC` names it; the audit takes the sysroot from `$(RUSTC) --print sysroot` | Compiler of all runtime code and test programs (D-047); called directly by `make`, Cargo is not used | yes | yes 2026-12-04 (development container) |
| clippy-driver | 0.1.100 (same package) | Static analysis, `make analyze` | yes | yes 2026-12-04 (development container) |
| GNU ld | 2.47 (binutils) | Linker, called by rustc as `ld` (D-047) | yes | yes 2026-12-01 |
| GNU make | 4.4.1 | Build orchestration | yes | yes 2026-12-01 |
| Python 3 | 3.14.10 | Build/test scripts | yes | yes 2026-12-01 |
| binutils (`readelf`) | 2.47 | ELF audit | yes | yes 2026-12-01 |
| git | 2.56.1 | Version control | yes | yes 2026-12-01 |
| GNU coreutils (`timeout`, `sort`, `cp`, `date`, `realpath`, …) | 9.12 | Test runner and initramfs assembly | yes | yes 2026-12-01 |
| GNU findutils (`find`) | 4.11.0 | Initramfs file list | yes | yes 2026-12-01 |
| GNU diffutils (`cmp`) | 3.12 | Exact-output and reproducibility tests | yes | yes 2026-12-01 |
| GNU grep | 3.12 | Test assertions | yes | yes 2026-12-01 |
| GNU sed | 4.10 | Test logs | yes | yes 2026-12-01 |
| `cpio` | 2.15 | `analyze-test` scratch-tree copy; initramfs images now use `scripts/mkcpio.py` (D-020) | yes | yes 2026-12-01 |
| qemu-system-x86_64 | 11.1.3 | Kernel/initramfs boot tests | yes, from Stage 1 | yes 2026-12-01 |

No C compiler is needed to build Slopinux. GCC is a test-time tool only (below).

## Test time

| Name | Version | Purpose | Required | Verified |
|---|---|---|---|---|
| qemu-system-x86_64 | 11.1.3 | Boot tests from Stage 1 | yes, from Stage 1 | yes 2026-12-01 |
| `cpio` | 2.15 | Copying the source tree for the `analyze-test` case (images use `scripts/mkcpio.py`) | yes | yes 2026-12-01 |
| GCC | 16.2.1 20260810 | Linker driver for the known-bad binaries of the audit self-test (`elf-audit-test`); never used for Slopinux code | yes, for `make check` | yes 2026-12-01 |
| static host C runtime and Rust `std` | `rcrt1.o`, `crti.o`, `libc.a`, `libgcc.a`, `libgcc_eh.a` via `$(CC) -print-file-name=…`; `libstd` in the rustc sysroot | The known-bad binaries of the audit self-test: a dynamic and a static program using Rust `std`, which the audit must reject | yes, for `make check` | yes 2026-12-04 (development container) |
| binutils (`objdump`) | 2.47 | `slopsh-fuzz` checks that the shell's lexer and parser contain overflow checks (D-041, D-047) | yes, for `make check` | yes 2026-12-04 (development container) |
| host `/bin/sh` | POSIX shell interface | Build/test scripts; also Slopsh's Phase 1 compatibility reference on the host | yes | yes 2026-12-03 |
| host devpts and procfs | Linux provided | Slopsh PTY and `/proc/self/fd` inheritance tests; `/proc/PID/smaps_rollup` for the optional RSS benchmark | yes for Slopsh tests | yes 2026-12-03 |

## Optional development utilities

| Name | Version | Purpose | Verified |
|---|---|---|---|
| gdb | 18.1 | Debugging, including QEMU `-s` | yes 2026-12-01 |
| host glibc `libm.so.6` (through Python `ctypes`) | glibc 2.44 | Independent cross-check when regenerating the maths tables by hand (D-015, D-016, D-018); never linked into Slopinux, not used by `make` | yes 2026-12-03 |
| binutils (`nm`) | 2.47 | Inspecting binaries by hand | yes 2026-12-01 |
| strace | 7.3 | Syscall tracing of host-run test binaries | yes 2026-12-03 |

Missing optional tools do not block the build; `make check-env` reports them.

## Development container (hosts that are not x86_64 Linux)

Optional; an x86_64 Arch Linux host needs none of this. Added on 2026-12-04 (D-047, owner
approved Docker on the development Mac) and used for every result of that date.

| Name | Version | Purpose | Verified |
|---|---|---|---|
| Docker | 29.10.1 (Docker Desktop, linux/amd64 emulation) | Runs the image built from `scripts/dev-container/Dockerfile`: `archlinux:latest` plus the packages in the tables above (gcc, binutils, make, python, git, cpio, diffutils, grep, sed, findutils, coreutils, rust, qemu-system-x86, strace, linux-zen) and e2fsprogs | yes 2026-12-04 |
| `linux-zen` package in the image | 7.3.6-zen1-2-zen | The kernel QEMU boots (D-010), for the boot tests and for the test VM | yes 2026-12-04 |
| e2fsprogs (`mke2fs`) | image's | Builds the test VM's root filesystem from the image's own userland at image build time | yes 2026-12-04 |
| QEMU guest ("test VM", `scripts/dev-container/vm-run.sh`) | qemu-system-x86_64 11.1.4, TCG | Runs the host test suites on a real x86_64 kernel, because the container's user-mode emulation is not a faithful Linux | yes 2026-12-04 |

Nothing from the image enters a Slopinux image except the kernel that QEMU loads.
