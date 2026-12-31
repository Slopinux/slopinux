# Dependencies

Every tool or component Slopinux uses, at build, test or run time.
"Verified" means its presence and version were checked on the build host and recorded here.

The optional publisher upload example in `docs/spam/LIVE-REPO.md` uses host
Bash, tar, cp and mv. These are publisher tools only.

The optional graphics image reuses the repository's Stage 6 login overlay. `slopgfx`
links only `sloplibc`; for a login it starts `slopuser`'s `/bin/login-verify` (D-239).
No external authentication library is used.

## Build host (inspected 2026-12-01)

| Item | Value |
|---|---|
| OS | Arch Linux (rolling) |
| Kernel | 7.3.5-zen1-1-zen |
| Architecture | x86_64 |
| CPU threads | 12 |
| RAM | 15 GiB |
| Free disk (repo filesystem) | 342 GiB |
| Test user | `make check` runs as a non-root user that has at least one supplementary group (`passwd-test`'s ownership check, D-083; `make check-env` enforces it). Root needs none (CI's root job, D-087), but `make check` as root is only for a throw-away container, never a developer host (AGENTS.md §7) |

## Base runtime (default Slopinux images)

| Name | Version | Purpose | Permitted | Verified |
|---|---|---|---|---|
| Linux `O_TMPFILE`, `linkat` and `/proc/self/fd` | kernel and destination filesystem | Atomic `spam export` (D-232) and `spam key generate` (D-233) | yes — kernel facilities | host regression 2026-12-22 |
| Linux kernel | 7.4 from kernel.org, built in [Slopinux/kernel](https://github.com/Slopinux/kernel), release v7.4-2, pinned by `scripts/kernel.lock` (D-257, D-283); each QEMU report records the booted version | The kernel | yes — the only pre-existing runtime component | yes, booted in QEMU 2026-12-28 |
| Linux kernel drivers `virtio_pci`, `virtio_net` and their module dependencies | built into the pinned kernel (D-283); with `KERNEL=FILE` copied from `/usr/lib/modules/RELEASE` of that kernel (D-071) | Network card driver in the network test and development images (D-098) | yes — part of the Linux kernel | yes, loaded in QEMU 2026-12-05 (7.3.6-zen1-2-zen) |
| Linux kernel `vgacon`/VT (`CONFIG_VT`, `VGA_CONSOLE`, `KEYBOARD_ATKBD`) | built into the booting kernel | VGA text console on `tty1` beside the serial console (D-123, D-124) | yes — part of the Linux kernel | yes, QEMU 2026-12-10 (kernel 7.3.7-zen1-1-zen), `run-test-vga` 11 checks |
| Linux kernel `bochs` DRM/fbdev driver and its module dependencies | built into the pinned kernel (D-283); with `KERNEL=FILE` copied from `/usr/lib/modules/RELEASE` of that kernel (D-071) | `/dev/fb0` + `/dev/dri/card0` for `slopgfx` in `gfx-initramfs` (D-126) | yes — part of the Linux kernel | yes, QEMU 2026-12-10 (kernel 7.3.7-zen1-1-zen), `run-test-gfx` 12 checks |
| Linux kernel `i8042`, `atkbd`, `evdev`, `psmouse` | built in or staged like `bochs` | relative PS/2 input for `slopgfx desktop` (D-174) | yes — kernel drivers | yes, QEMU 2026-12-16 (7.3.8-zen1-1-zen) |
| Linux UNIX98 PTYs and `devpts` | booting kernel | `slopgfx desktop terminal` in the graphics image (D-186) | yes — kernel facility | yes, QEMU 2026-12-17 (7.3.7-zen1-1-zen) |
| Linux `O_TMPFILE`, `linkat` and `/proc/self/fd` | kernel and output filesystem | atomic `spam fetch-recipe` publication (D-139) | yes — kernel facilities | host regression test `paired_recipes` |
| Rust `core` / `alloc` / `compiler_builtins` | the selected toolchain's prebuilt rlibs (Rust >= 1.96.0, D-099) | Language runtime for Rust components only (D-003, D-065) | yes, Rust components only | yes 2026-12-05 (`check-env`, ELF audit of `rust-test`) |
| Certificate `GTS Root R4` of Google Trust Services | SHA-256 fingerprint `34:9D:FA:40:58:C5:E2:63:12:3B:39:8A:E7:95:57:3C:4E:13:13:C8:3F:E6:8F:93:55:6C:D5:E8:03:1B:3C:7D`, valid until 2036-06-22, `config/slop/installed/gts-root-r4.pem` | `https` to the repository `core` on an installed system (D-291) | yes — public data and no program; owner decision D-291 | the same as <https://i.pki.goog/r4.pem>, 2026-12-29 |

Nothing else. Any other entry here is a rule violation (AGENTS.md §3).

## Optional packages

The optional `rust` SPAM package contains upstream `std`, `rustc`, the
target sysroot and necessary toolchain components under D-167 (R6, D-169).
Rust 1.96.0 is the documented minimum, while the verified R5/R6 opt-in builds
use the installed host Rust 1.100.1 and matching source archives. The R6
acceptance package is built only under `build/rust-native-toolchain/` with a deterministic test
signing key and is not a distributed release or a default-image input.

The pinned R5 archive supplies `hashbrown`, `cfg_if`, `rustc_demangle`,
`libc` (bindings) and `unwind` (metadata), alongside the Rust toolchain
crates. The guest map rejects native members from `libc` and `unwind`.
These inputs are restricted to D-167.

The opt-in R5 build additionally uses, only when `make run-test-rust-std` is
requested and never in a default image:

| Name | Version / digest | Purpose | Permitted | Verified |
|---|---|---|---|---|
| `rust-src` archive | `rust-src-1.100.1.tar.xz` from `https://static.rust-lang.org/dist/`; SHA-256 `7fa2b6310c255785f6567c5745b38a7c75070703f777d0c8c53a867019b31128` | Upstream `std`/`core`/`alloc` source tree for the opt-in Slopinux target; extracted only under `build/rust-port/` by `rust-port/build.py`, never vendored | yes for D-167 opt-in development; package review still required | yes 2026-12-15 (`run-test-rust-std` with local archive; hash checked by build script) |
| host `rustc` and `cargo` | 1.100.1 (Arch Rust package) | Build the separate target sysroot and guest; not placed in an image | yes, build-time only | yes 2026-12-15 (`rust-port/build.py`, `run-test-rust-std`) |

The opt-in R6 build additionally uses, only when `make rust-native-package` or
`make run-test-rust-native` is requested and never in a default image:

| Name | Version / digest | Purpose | Permitted | Verified |
|---|---|---|---|---|
| `rustc` source archive | `rustc-1.100.1-src.tar.xz` from `https://static.rust-lang.org/dist/`; SHA-256 `0478d9d8c0e462dfc51bc277c77dab80de8f93d83a39ad8f258bf92e6678a5ad` | Full upstream Rust compiler/std/vendor source tree including Cranelift 0.135.0; extracted only under `build/rust-native-toolchain/src` by `rust-port/compiler.py`, never vendored. Licences: Rust project MIT OR Apache-2.0, Cranelift Apache-2.0 WITH LLVM-exception; vendored crate licence files are in the archive (D-169) | yes for D-167/D-169 opt-in package development; production licence review still required before publication | yes 2026-12-15 (`rust-port/compiler.py` hash-checked extraction; `run-test-rust-native` PASS) |
| host `rustc`, `cargo` and `rustdoc` | 1.100.1 (Arch Rust package) | Bootstrap the R6 compiler and build the target sysroot/package; not placed in an image | yes, build-time only | yes 2026-12-15 (`rust-port/compiler.py`, `run-test-rust-native` PASS) |
| GNU `strip` (binutils) | 2.47 | Strip symbol tables from the packaged `rustc`/`rust-slopld` ELF executables after audit | yes, build-time only; binutils already required | yes 2026-12-15 (`rust-port/compiler.py`, `run-test-rust-native` PASS) |

The host compiler below is a separate build dependency.

## Build time

| Name | Version | Purpose | Required | Verified |
|---|---|---|---|---|
| GCC | 16.2.1 20260810 | C compiler | yes | yes 2026-12-01 |
| GNU ld | 2.47 (binutils) | Linker; the reference `slopld-diff` and `slopld-test` compare slopld with (D-141) | yes | yes 2026-12-01; as reference 2026-12-12 |
| GNU make | 4.4.1 | Build orchestration | yes | yes 2026-12-01 |
| GNU as | 2.47 (binutils) | Assembler of the GCC build (GCC's driver calls it); the reference `slopas-test` (`SLOPAS_TEST_GAS=1`), `slopas-diff` and `slopas-fuzz` compare slopas with (D-142) | yes | yes 2026-12-01; as reference 2026-12-12 |
| Python 3 | 3.14.10 | Build/test scripts | yes | yes 2026-12-01 |
| Python 3.10+ `socket`, `fcntl`, `os.memfd_create`, `concurrent.futures` | Linux host standard library | G8 socketpair lab in `make check` | host tests only | yes 2026-12-17 |
| `wayland-scanner`, stable `xdg-shell.xml`, host libwayland-client headers and library | installed Linux host tools | optional `make gfx-wayland-test` external client; generated files under `build/` | host test client only, never linked into Slopinux | yes 2026-12-17 |
| libxcb headers and library | installed Linux host | optional `make gfx-x11-test` external client | host test client only | yes 2026-12-17 |
| binutils (`ar`, `as`, `readelf`, `objdump`, `nm`, `strip`) | 2.47 | Host linker fixtures, static archives, ELF audit and stripping the opt-in package executables; slopld and sloparc tests (D-141): `as` assembles the `.s` inputs of `slopld-test`, `ar rcsD` is the byte reference of `sloparc-test` and `ar t`/`nm -s` read its archives back, `readelf` checks `slopld-fuzz` outputs | yes | yes 2026-12-01; tests 2026-12-12 |
| git | 2.56.1 | Version control, PR commit selection and trailer parsing (D-226), fetching and unpacking the components' pinned commits (`source-tree.py`, D-287), Stage 10 loader revision check (`ls-tree --format`) and offline regression | yes | yes 2026-12-01 |
| GNU coreutils (`timeout`, `sort`, `cp`, `date`, `realpath`, `truncate`, `mknod`, `mkfifo`, `sha256sum`, …) | 9.12 | Test runner, initramfs and disk-image assembly; `mkdir` is the one program of the slopcc build of sloplibc (`make slopcc-libc`, D-145) besides slopcc, slopas, sloparc and slopld: those five are that build's whole `PATH`, and GNU make and the record script's `sh` run it, started by Python 3 (`scripts/slopcc-build.py`), which also checks and replays it outside that `PATH` | yes | yes 2026-12-01 |
| OpenSSL `openssl` command (`s_server`, `req`, `x509`, `genpkey`, `version`) | OpenSSL 4.1.1 (the `slopinux-dev` image, see the Stage 9 build host row below; CI installs the Arch `openssl` package explicitly) | Peer of the TLS 1.3 interoperability suite `make sloptls-loopback-run` and of the HTTPS download suite `make spam-https-run` (Stage 8 #13 part 5, D-119: `s_server -HTTP` servers, and every test certificate); since part 6 (D-120) also the test certificates (`genpkey`, `req`, `x509`) of the HTTPS repository suites `make spam-https-repo-run` and `make run-test-spam-https`, and since Stage 8 #11 was merged with it the `https://` build-dependency case of `make spam-build-run` (generated at test time under `build/test/`, never in an image) (part of `make check`, Stage 8 #13 part 4, D-117): `scripts/tests/sloptls-loopback-test.py` makes test certificates and runs `openssl s_server` on 127.0.0.1; required by `check-env`, the suite fails (never skips) without it; never linked into Slopinux | yes, from Stage 8 #13 part 4 | yes 2026-12-07 |
| GNU awk (`awk`) | 5.4.1 | QEMU serial-line checks and disk-test reports | yes | yes 2026-12-04 |
| `mke2fs` (e2fsprogs) | 1.47.4 | Stage 6 ext4 probe and real root images (D-046, D-054; the root with the ext4 journal, D-080), Stage 10 Live test sentinel, the second disk of `run-test-stage6-packages` (D-243) | yes, from Stage 6 | yes 2026-12-05 |
| `debugfs` (e2fsprogs) | 1.47.4 | Reads `/etc/shadow`'s mode and owner back from each built tree-mode disk image; the build fails unless it is root:root with no group or other access (D-076); `stage6-packages-test` reads a program back from an image (D-237) and `image-report-test` all of its files (D-251) | yes | yes 2026-12-06 |
| `fakeroot` | 1.37.2 | `/dev/console`, root ownership and fixed test-account homes in the disk images without root (D-046, D-054) | yes, from Stage 6 | yes 2026-12-05 |
| `mkfs.fat` (dosfstools), `mmd` and `mcopy` (mtools) | 4.2, 4.0.50 | Stage 10 FAT32 ESP | yes, optional media targets | yes 2026-12-23 |
| [SlopBoot](https://github.com/Slopinux/slopboot) | Git submodule `slopboot`, c634b51 | Original x86-64 EFI bootloader for `image`, `iso` and `live-iso` (D-230, D-231); Live uses the same kernel modules as `gfx-initramfs` | yes, optional media targets | KVM/OVMF 2026-12-21 |
| Clang and `lld-link` (Arch packages `clang` and `lld`) | LLVM 23.1.7; 23.1.5 gives the same loader | Build SlopBoot as freestanding x86-64 PE32+ with no imports, Windows target ABI, no SDK | yes, optional media targets | yes 2026-12-23 |
| `xorriso` (libisoburn) | 1.5.8.2 | El Torito ISO, and reading its files back for the report and its test (D-251) | yes, `iso` and `live-iso` | yes 2026-12-23 |
| `OVMF.4m.fd` (edk2-ovmf) | 202611 | QEMU x86-64 UEFI firmware (`OVMF` override) | yes, `run-tests-media` | yes 2026-12-23 |
| GNU findutils (`find`) | 4.11.0 | Initramfs file list | yes | yes 2026-12-01 |
| GNU diffutils (`cmp`) | 3.12 | Exact-output and reproducibility tests | yes | yes 2026-12-01 |
| GNU grep | 3.12 | Test assertions; `scripts/check-no-test-hooks.sh` on the slopcc build's `slopuser`, `login`, `login-verify`, `passwd` and `libslopauth.a`, run outside that build's restricted `PATH` (Stage 8 #14j, D-149) | yes | yes 2026-12-01 |
| GNU sed | 4.10 | Test logs | yes | yes 2026-12-01 |
| GNU awk (`gawk`) | 5.4.1 | `passwd-test` shadow fixtures | yes | yes 2026-12-05 |
| `cpio` | 2.15 | `analyze-test` scratch-tree copy; initramfs images now use `scripts/mkcpio.py` (D-020) | yes | yes 2026-12-01 |
| qemu-system-x86_64 | 11.1.4 | Kernel/initramfs boot tests; `-accel kvm` where KVM starts, `-accel tcg` otherwise (`scripts/qemu-accel.sh`, D-081); QMP (`-qmp unix:`) for VGA keys and framebuffer screenshots; optional GTK/SDL display for `make run-vga`/`run-gfx` (D-123, D-126) | yes, from Stage 1 | yes 2026-12-01; with KVM 2026-12-06 in CI (runs 47644461746, 47646208347); QMP/`-display none` VGA and framebuffer tests 2026-12-10 |
| rustc and Clippy (rustup) | **stable 1.96.0 or newer**, with Clippy matching the selected compiler (D-099). Defaults use `~/.cargo/bin`; override `RUSTC`/`CLIPPY` to select another toolchain. CI installs the minimum 1.96.0. Cargo is not used (D-065) | Rust components: SPAM, from Stage 8 #1 | yes from Stage 8 #1 | yes 2026-12-05 (1.96.0); 2026-12-06 (1.99.1, D-099) |

Clang builds SlopBoot only; everything else is built with GCC (D-009).

### Stage 9 build host: Docker on an arm64 Mac (D-070)

Stage 9 was built and tested on an arm64 Mac, not on the host above.

| Name | Version | Purpose | Verified |
|---|---|---|---|
| Docker Desktop | 29.10.1 (Rosetta x86_64 emulation) | Runs the x86_64 `slopinux-dev` container | yes 2026-12-05 |
| `slopinux-dev` image (Arch Linux x86_64) | GCC 16.2.1 20260810, GNU make 4.4.1, Python 3.14.10, QEMU 11.1.4, kernel package 7.3.6-zen1-2-zen | Compiling, build-side checks and `make run-tests`; a QEMU guest booted from it runs the host suites | yes 2026-12-05 |
| `slopinux-dev:qemu-user` image | the image above plus `qemu-x86_64` (QEMU user mode) 11.1.4 | Running x86-64 test programs such as libc-test where Rosetta crashes them (Stage 8 #14f, #14i; its known artefacts, seven libc-test checks, are listed in [slopcc's README](https://github.com/Slopinux/slopcc/blob/main/docs/slopcc/README.md) §15). No suite here needs it; `slopcc`'s repository also counts instructions with it (D-151) | yes 2026-12-13 |

The image is defined by `scripts/dev-container/` on the `rust-rewrite` branch (D-047),
not on `main`.

### Continuous integration: GitHub Actions (D-085)

| Name | Version | Purpose | Verified |
|---|---|---|---|
| GitHub-hosted runner | `ubuntu-24.04`, x86_64 | Runs the CI container; `/dev/kvm` is passed in, and `make run-tests` requires QEMU to use it (`QEMU_ACCEL=kvm`, D-081) | yes 2026-12-05 (run 47577471456, `/dev/kvm` present) |
| `archlinux` container image | `base-20261129.0.632636` (Docker Hub) | Base of the CI build host | yes 2026-12-05 |
| Arch Linux Archive | snapshot 2026/12/05 | The only package source in CI: the versions in the build-host table above, plus `rustup` 1.29.3, and `linux-zen` 7.3.6-zen1-2 in `component.yml` only (D-283), for components with an SDK before number 5 (D-288). The job `make run-tests-media` alone adds `clang`, `lld`, `dosfstools`, `mtools`, `libisoburn` and `edk2-ovmf` (D-244); its log prints their versions | yes 2026-12-05 (snapshot databases, and `pacman -Q` in run 47577471456) |
| `qemu-x86_64` (Arch package `qemu-user`) | the snapshot's | `component.yml` installs it for `slopcc`'s CI, which counts instructions with it (D-151). Nothing in this repository runs it | yes 2026-12-28 (`slopcc`'s CI) |
| rustup toolchain | 1.96.0, profile `minimal`, `clippy` | Rust in CI (D-065) | yes 2026-12-05 (`check-env` in run 47577471456) |
| `actions/checkout`, `actions/cache`, `actions/upload-artifact` | v7, v6, v7 | Checkout, package and toolchain cache, report upload | yes 2026-12-05 |
| `gh` | the runner image's | `sdk-release.yml` publishes the SDK archive that CI tested (D-242) | no: it runs with the first `sdk-N` tag |
| `curl` | the snapshot's in CI; the host's elsewhere | Fetches the pinned release of `slopcc` that `slopcc-build/` uses, once per change of `slopcc-build/slopcc.lock` (D-278), the pinned kernel, once per change of `scripts/kernel.lock` (D-283), and the components' released programs, once per change of `releases/programs.lock` (D-286, D-287); in `component.yml` a component's Makefile fetches its pinned SDK (D-242) and, from SDK 5 on, the kernel that the SDK pins (D-288) | yes 2026-12-27 (`make slopcc-packages`, curl 8.24.0 on the host) |

CI builds/tests a copy of the repository under `/home/slop/slopinux` (D-088),
using the existing `cp`/`chown` tools. The shared `/__w` ancestors belong to uid
1001 while `slop` is uid 1000; their numeric ownership is logged before copying.
Reports/logs are uploaded from the copied checkout's `build/` directory.

## Test time

| Name | Version | Purpose | Required | Verified |
|---|---|---|---|---|
| qemu-system-x86_64 | 11.1.4 | Boot tests from Stage 1 | yes, from Stage 1 | yes 2026-12-01 |
| `cpio` | 2.15 | Copying the source tree for the `analyze-test` case (images use `scripts/mkcpio.py`) | yes | yes 2026-12-01 |
| Python `fcntl`, `resource`, `signal` | standard library, Python 3.14 | SPAM CLI lock and real-write-error tests; test-only process limits/signals | from Stage 8 #5 | yes 2026-12-06 |
| Python `zlib`, `gzip`, `tarfile`, `hashlib`, `json` | standard library (zlib runtime 1.4) | Independent SPAM gzip/DEFLATE, container layout and checksum cross-checks; slopgfx PNG and zlib host fixtures (D-207); hashlib/json also fingerprint network module build inputs (D-100); the SDK archive (D-240); never linked into an image | yes from Stage 8 #4 | yes 2026-12-06 |
| Python `socketserver`, `socket`, `threading` | standard library, Python 3.14 | Loopback HTTP fixture server for the SPAM HTTP client suite (`tests/spam/httpfixture.py`, `make spam-http-run`); bound to 127.0.0.1 only, never linked into an image | from Stage 8 #10 | yes 2026-12-06 |
| Python `ssl` (OpenSSL underneath), `resource` | standard library, Python 3.14 (its `ssl` module links the container's OpenSSL 3.5) | TLS 1.3 servers on 127.0.0.1 for the HTTPS download suite (`scripts/tests/spam-https-test.py`, `make spam-https-run`, Stage 8 #13 part 5, D-119) and, since part 6 (D-120), for the HTTPS repository suites (`tests/spam/httpfixture.py`'s `RepoServer(tls=…)`: `make spam-https-repo-run`, the test host's servers of `make run-test-spam-https` and, since Stage 8 #11 was merged with it, the `https://` build-dependency case of `make spam-build-run`; the guest's side of TLS is sloptls): the plain suite's fixture behind `ssl` (ranges, redirects, stalls, endings with and without close_notify) and a raw server on `ssl.MemoryBIO` that controls every TCP write; `resource` measures the client's CPU time (no busy loop). Chosen over `openssl s_server` alone because its HTTP mode cannot do ranges, redirects or controlled endings; no new tool. Never linked into an image | from Stage 8 #13 part 5 | yes 2026-12-07 |
| Python `compression.zstd` | standard library, Python 3.14 | `scripts/kernel-module.py` decompresses `.ko.zst` kernel modules (xz and gzip use `lzma`/`gzip`) | for the network and development images | yes 2026-12-05 |
| kernel module tree `/usr/lib/modules/RELEASE` | must match `KERNEL` | Source of driver modules and modules.dep/modules.builtin metadata (D-071, D-100) | only with `KERNEL=FILE`: the pinned kernel has every driver built in and brings its own lists (D-283) | yes 2026-12-05 |
| QEMU user networking (slirp) and `virtio-net-pci` | built into qemu-system-x86_64 | Network for `make run` and the QEMU network tests: guest 10.0.2.15, gateway 10.0.2.2 (the host's 127.0.0.1), DNS 10.0.2.3, built-in DHCP server; deterministic tests need no internet | for `make run` and the network tests | yes 2026-12-05 (QEMU 11.1.4) |
| static host C runtime | `crt1.o`, `libgcc.a`, `libc.a` via `$(CC) -static -print-file-name=…` | Builds the known-bad static binary for the audit self-test | yes | yes 2026-12-01 |
| host `/bin/sh` | POSIX shell interface | Build/test scripts; also slopsh's Phase 1 compatibility reference on the host | yes | yes 2026-12-03 |
| host devpts and procfs | Linux provided | slopsh and slopbox `cat` (#160) PTY tests and `/proc/self/fd` inheritance tests; `/proc/PID/smaps_rollup` for the optional RSS benchmark | yes for the PTY tests | yes 2026-12-03 |

## Optional development utilities

GitHub CLI (`gh`) 2.106.1 is an optional publishing tool for creating and inspecting
project PRs, issues and labels (verified 2026-12-07). It is not required to build or
run Slopinux and is never included in an image.

| Name | Version | Purpose | Verified |
|---|---|---|---|
| rustfmt | 1.9.0-stable (pinned rustc 1.96.0 toolchain) | Formatting Rust sources; not required by the build | yes 2026-12-06 |
| gdb | 18.1 | Debugging, including QEMU `-s` | yes 2026-12-01 |
| host glibc `libm.so.6` (through Python `ctypes`) | glibc 2.44 | Independent cross-check when regenerating the maths tables by hand (D-015, D-016, D-018); never linked into Slopinux, not used by `make` | yes 2026-12-03 |
| GCC `-fanalyzer` | 16.2.1 | Static analysis from Stage 2 | yes (part of GCC) |
| strace | 7.3 | Syscall tracing of host-run test binaries | yes 2026-12-03 |
| Python `cryptography` (OpenSSL underneath) | 50.0.2, OpenSSL 4.1.0 | Independent Ed25519 cross-check vectors when regenerating `tests/slopcrypto/ed25519-cases.h` by hand (Stage 8 #2, D-066); never linked into Slopinux, not used by `make` | yes 2026-12-05 |
| RFC 8032 text (`rfc8032.txt` from rfc-editor.org) | — | Input of `tests/slopcrypto/gen/extract-rfc8032.py` when regenerating `ed25519-rfc8032.h` by hand; not kept in the repository | yes 2026-12-05 |
| OpenSSL `libcrypto` (through Python `ctypes`), the `openssl kdf` command (OpenSSL's HKDF) and Python `hashlib`/`hmac` | OpenSSL 4.1.1 (the `slopinux-dev` image, see the Stage 9 build host row above) | Independent cross-check cases when regenerating `tests/slopcrypto/tls-cases.h` by hand with `tests/slopcrypto/gen/gen-tls-cases.py` (Stage 8 #13, D-094): libcrypto for the AEADs and X25519, `openssl kdf` for HKDF (checked against Python `hmac`), `hashlib` for SHA-384; never linked into Slopinux, not used by `make` | yes 2026-12-06 |
| The `openssl` command (version, genpkey, pkey, dgst, pkeyutl) and Python (`hashlib`, exact integers) | OpenSSL 4.1.1 (the `slopinux-dev` image, see the Stage 9 build host row above; the generator writes `openssl version` into the header) | Independent cross-check cases when regenerating `tests/slopcrypto/pubkey-cases.h` by hand with `tests/slopcrypto/gen/gen-pubkey-cases.py` (Stage 8 #13 part 2, D-110): OpenSSL for P-256 ECDH, ECDSA and RSA keys and signatures and, through `pkeyutl -verify`, as the oracle that must accept exactly the RSA rows expected valid (counted exceptions only); a Python exact-integer model for bignum results, ECDSA edge cases, RSA primes where OpenSSL's key comes out a bit short, and malformed RSA encodings; never linked into Slopinux, not used by `make` | yes 2026-12-07 |
| The `openssl` command (version, genpkey, pkey, dgst, pkeyutl, verify) and Python (`hashlib`, `ipaddress`) | OpenSSL 4.1.1 (the `slopinux-dev` image, see the Stage 9 build host row above; the generator writes `openssl version` into its output) | Test certificates when regenerating `tests/sloptls/x509-cases.rs` by hand with `tests/sloptls/gen/gen-x509-cases.py` (Stage 8 #13 part 3, D-115): keys, SubjectPublicKeyInfo and signatures from OpenSSL over tbsCertificates the script builds itself, and `openssl verify -x509_strict -purpose sslserver` as the oracle every chain verdict is checked against (named, counted exceptions only); never linked into Slopinux, not used by `make` | yes (build/test tool, AGENTS.md §3; listed 2026-12-07) |
| RFC 5280 and RFC 8448 texts (rfc-editor.org) | — | Input of `tests/sloptls/gen/extract-rfc-certs.py`, which re-encodes the certificates of RFC 5280 appendix C.1–C.3 from their dumpasn1 listings (checking every offset and length and C.1's and C.2's signatures with exact integers) and takes the certificates out of RFC 8448's Certificate messages, writing `tests/sloptls/rfc-certs.rs` (Stage 8 #13 part 3, D-115); read, not kept in the repository | yes (listed 2026-12-07) |
| RFC 8448 text (rfc-editor.org) and the `openssl` command | — / OpenSSL 4.1.1 | Inputs of `tests/sloptls/gen/extract-rfc8448.py` (the section 3 and 5 traces into `rfc8448-trace.rs`, transcribed mechanically, each value tagged with section and step) and `tests/sloptls/gen/gen-tls-certs.py` (the Ed25519 test chain `tls-certs.rs`, checked with `openssl verify`), run by hand (Stage 8 #13 part 4, D-117); the RFC text is not kept in the repository; never linked into Slopinux | yes 2026-12-07 |
| RFC 5903 and RFC 6979 texts (rfc-editor.org) | — | Input of `tests/slopcrypto/gen/extract-rfc-pubkey.py`, which prints the P-256/P-384 parameters of `slopcrypto/src/ecp.c` and the RFC 5903 8.1/8.2 and RFC 6979 A.2.5/A.2.6 vectors of `tests/slopcrypto/slopcrypto-test-pubkey-*.c` when regenerating them by hand (Stage 8 #13 part 2, D-110); read, not kept in the repository | yes 2026-12-07 |
| RFC 5869, 7748 and 8439 texts, FIPS 197, the GCM specification (McGrew–Viega) | — | Sources of the test vectors in `tests/slopcrypto/slopcrypto-test-tls*.c` (Stage 8 #13, D-094): typed in, except RFC 8439's hex dumps, which `tests/slopcrypto/gen/extract-rfc8439.py` lists as C strings from `rfc8439.txt` (rfc-editor.org) when regenerating them by hand; read, not kept in the repository | yes 2026-12-06 |
| cppcheck | — | Static analysis from Stage 2 | **not installed** |

Missing optional tools do not block the build; `make check-env` reports them.

### PR demonstration recording (optional, 2026-12-06)

The GIF presentation in PR #113 renders a fresh QEMU serial recording at its
original speed. Presentation media are not included in the proposed source tree.
These host tools produced the presentation and are never included in the guest:

| Tool | Version | Purpose | Verified |
|---|---|---|---|
| FFmpeg / ffprobe | 9.1 | Encode the animated GIF from recorded frames and inspect the media | yes 2026-12-06 |
| Python Pillow | 13.0.0 | Render the recorded terminal text and presentation captions | yes 2026-12-06 |
| Noto Sans Mono / fontconfig | installed host font | Monospace presentation text; locate the font | yes 2026-12-06 (rendered and visually inspected) |
