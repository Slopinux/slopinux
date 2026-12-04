# Architecture

Status of this document: **draft**. Sections marked *proposed* have not been verified yet;
verify them in the stage noted and then remove the marker.

## 1. Boundaries

```
 ┌──────────────────────────────────────────────┐
 │ Slopinux userspace (all original code)        │
 │  slopinit · sloplog · slopsh · slopbox ·      │
 │  sloppkg · slopnet · slopcrypto · …            │
 │  └── sloplibc (Rust no_std, on core + alloc)  │
 ├──────────────────── syscall ABI ──────────────┤
 │ Linux kernel (stock, only pre-existing part)  │
 ├───────────────────────────────────────────────┤
 │ Bootloader (existing, allowed) / QEMU -kernel │
 └───────────────────────────────────────────────┘
```

The only interface between Slopinux and the kernel is the x86_64 Linux syscall ABI plus the
initial process state the kernel sets up (stack with argc, argv, envp, auxv).

## 2. Boot flow

- **Stages 1–9 (development):** QEMU loads the kernel directly (`-kernel`, `-initrd`),
  kernel unpacks the initramfs, runs `/init` (slopinit). Serial console on `ttyS0`.
- **Stage 10:** disk image / ISO with an existing bootloader (GRUB, Limine or similar —
  to be decided), root filesystem on disk, initramfs optional.

Sequence: firmware → bootloader → kernel → `/init` (PID 1, slopinit) → mount `/proc` `/sys`
`/dev` `/run` `/tmp` → open `/dev/console` and set the environment → start enabled units in
`after`/`requires` order → sloplogd receives service output → Slopsh or login. Today
`make run` (also `make run-slopsh`) boots an image whose `shell`
unit (`console = interactive`, D-025) gives a Slopsh prompt on the console; login comes
in Stage 6.
`slopctl` controls services and shutdown at runtime; `sloplog` queries the volatile
journal.

## 3. Kernel

*Decided in Stage 0 (D-010):* development boots use the build host's installed Arch
`linux-zen` kernel, loaded by QEMU with `-kernel -initrd`. It was verified to boot a cpio
initramfs to `/init` with a serial console and without modules. The Makefile takes the
path from `KERNEL`. Its default is `/boot/vmlinuz-linux-zen`, the stable name that
survives package upgrades (Stage 2 #7). Because the file behind that name changes, every
QEMU report records the booted version, read from the bzImage header by
`scripts/kernel-version.py`. A missing or unset kernel fails with a message naming
`KERNEL=`. Later, Slopinux builds its own kernel from upstream
source with a small config stored in `kernel/` (the source itself is never committed;
fetching it needs owner approval).

## 4. Toolchain

*D-047 (supersedes D-009).* Everything is Rust, compiled by `rustc` and linked by GNU
ld, both called by `make` (no Cargo, no compiler driver at link time):

```
compile: --edition 2021 --target x86_64-unknown-linux-gnu -C opt-level=2
         -C panic=abort -C relocation-model=static -C codegen-units=1
         -C overflow-checks=on -C debuginfo=0 -C force-unwind-tables=no
         --remap-path-prefix=<repo>=. -D warnings
link:    -C linker=ld -C linker-flavor=ld -C link-arg=-static -C link-arg=-nostdlib
         -C link-arg=--undefined=rust_eh_personality -C link-arg=-Map=<binary>.map
```

- Every crate is `#![no_std]`; programs are `#![no_main]` and start at sloplibc's own
  `_start`. No crates.io code. The only code that is not Slopinux's is the toolchain's
  prebuilt `core`, `alloc` and `compiler_builtins` (the Rust language runtime, D-047).
- sloplibc provides what that runtime expects from its environment: the allocator, the
  panic handler, `memcpy`/`memmove`/`memset`/`memcmp`/`bcmp`/`strlen`, and
  `rust_eh_personality` and `_Unwind_Resume` (both abort: nothing unwinds).
- Overflow checks stay on in production builds. A panic prints
  `sloplibc: panic at FILE:LINE:COL: MESSAGE` on standard error and raises SIGABRT.
- Static non-PIE first; static-PIE can be considered later (needs self-relocation in `_start`).
- A probe (`tests/toolchain/probe.rs`: its own `_start`, raw `write`/`exit` system calls,
  no sloplibc) is built with these exact flags; `make check` proves they still produce an
  audited, dependency-free binary on the current host.
- The debug allocator and the fault-injection hooks are conditional compilation
  (`--cfg slop_malloc_debug`, `--cfg slop_fault_injection`), used only by test binaries.

### 4.1 ELF audit (required for every runtime binary)

*Implemented in Stage 0 (`scripts/elf-audit.py`, D-008); every finding fails the build.*
The build fails unless every runtime binary passes all of these checks:

1. **Linker map allowlist (primary check):** every binary is linked with `-Map=…`.
   GNU ld prints one `LOAD <path>` line per input object or archive; the rest of the line
   is the path (spaces and any suffix included) and it must resolve inside the Slopinux
   `build/` directory (relative paths are resolved from the repository root, where `make`
   runs), with one exception: when the caller passes `--rust-sysroot DIR`, exactly the
   files `DIR/lib/rustlib/x86_64-unknown-linux-gnu/lib/lib{core,alloc,compiler_builtins}-<hash>.rlib`
   are admitted (D-047). Any other host file (`crt*.o`, `libgcc*.a`, `libc*`, `libstd-*`,
   `liblibc-*`, `libpanic_unwind-*`, `libclang_rt*`, …) → reject. A
   map with no `LOAD` lines, an empty `LOAD` line or a malformed `LOAD` line is an error;
   an unreadable map or a path that cannot be resolved (for example one containing NUL)
   is a finding.
   Section and archive-member lines are not used for the allowlist: their
   whitespace-separated fields cannot represent paths containing spaces, and every input
   object/archive already has a `LOAD` line. Linker scripts, response files, version
   scripts and linker plugins never get a `LOAD` line; they are build-time inputs outside
   this check. Slopinux uses none of them today; any future linker script must live in the
   repository and is reviewed as source, because a script can inject bytes with
   `BYTE`/`FILL`.
2. **Program headers:** no `PT_INTERP`, no `PT_DYNAMIC`; `e_machine` is x86_64; `e_type`
   is `ET_EXEC` (or `ET_DYN` only once static-PIE is an accepted decision).
3. **Dynamic and relocation sections:** none present — no `.interp`, `.dynamic`, `.dynsym`,
   `.dynstr`, `.gnu.hash`/`.hash`, and no relocation section (any `.rel.*`, `.rela.*`,
   `.relr.*`); therefore no `DT_NEEDED`, `DT_RPATH`, `DT_RUNPATH`. A relocation section in a
   static `ET_EXEC` would need self-relocation that Slopinux does not implement.
4. **Symbols:** no undefined symbols, including weak undefined ones
   (e.g. `__gmon_start__`, `_ITM_*`, `__cxa_finalize`).
5. **Known foreign-runtime symbols and sections:** undefined names such as `__libc_*`,
   `__glibc_*`, `__libc_csu_*`, `__stack_chk_fail`, `__udivti3`-style helpers are reported
   by name; a *defined* foreign-named symbol is accepted only when check 1 proves every
   input came from Slopinux code. Version-needed sections (`.gnu.version_r`) and `.interp`
   are rejected.
6. **Strings sanity:** no embedded paths to host libraries or loaders
   (`ld-linux`, `libc.so`, `ld-musl`).
7. **Compiler helpers:** every definition of `memcpy`, `memmove`, `memset`, `memcmp`,
   `bcmp` and `strlen` in the binary must be attributed by the linker map, at the
   symbol's address, to an input under `build/`. A helper that the map attributes to
   anything else (for example `compiler_builtins`) or does not list at all is a finding
   (D-047).

The audit is itself tested by `make check`: `scripts/tests/map-parser-test.py` unit-tests
the map and symbol parsers (dotted paths, repeated slashes, archive members, linker script
patterns, hex sizes, malformed lines, section lines in every form GNU ld prints, which
toolchain files count as the Rust runtime), and `scripts/tests/elf-audit-test.sh` must
accept the toolchain probe and slophello while rejecting (a) a dynamically linked program
that uses Rust `std`, (b) a static one, which pulls in `libstd`, CRT objects, `libc.a`
and libgcc, both even with `--rust-sysroot`, (c) a binary whose map is missing,
unreadable or has no `LOAD` lines, (d) a static `ET_EXEC` carrying relocation sections,
(e) maps whose foreign inputs use dotted, repeated-slash, unknown-suffix or
space-containing paths, contain an empty or malformed `LOAD` line or an unresolvable path,
(f) a defined host-runtime symbol whose size readelf prints in hex, and (g) helpers that
are missing from the map, file-local, duplicated or attributed to a foreign input. It
must also accept a legitimate input path containing a space.

## 5. Syscall layer

- Lives in `sloplibc/src/arch/x86_64.rs`, the only architecture-specific file.
- Raw entry `syscall0`…`syscall6` (inline assembly): arguments in `rdi rsi rdx r10 r8 r9`,
  number in `rax`, `rcx` and `r11` clobbered.
- Return values in `-4095..-1` are errors. `errno::check` turns the raw value into
  `Result<usize, Errno>`; every wrapper above it returns `Result`, and there is no global
  `errno`.
- `_start` captures `argc`, `argv` and `envp` from the initial stack and calls the Rust
  start function, which records the arguments, the environment and the auxiliary vector
  and calls the program's `main` (declared with `sloplibc::entry!`). Returning from
  `main`, or calling `rt::exit`, runs the `atexit` handlers, flushes the open streams
  (D-015, D-016) and ends the process.
- Syscall numbers and kernel structures are defined by Slopinux itself (no UAPI headers),
  in one table per architecture, each with a reference to the kernel documentation.

## 6. Slopinux System Interface (SSI) — draft conventions

Common conventions every component follows. Expanded as components appear.

- **Exit codes:** 0 success, 1 general failure, 2 usage error, 126 cannot execute,
  127 not found, 128+N killed by signal N.
- **Diagnostics:** to stderr as `program: message`, or `program: path: message` for file
  errors. Usage errors print a short usage line.
- **Options:** short options `-x`; `--` ends options; `--help` prints usage and exits 0.
- **Environment:** `PATH`, `HOME`, `USER`, `SHELL`, `TERM`, `PWD` set by slopinit/login.
- **Configuration:** plain text under `/etc/slop/<component>/`; format `key = value`,
  `#` comments. Target: one documented parser in sloplibc used by every component. Not
  built yet; slopinit parses its unit files (`slopinit/src/service.rs`) and Slopsh reads
  per-user editor preferences from `$HOME/.slopsh.conf` (D-042).
- **Runtime state:** `/run/slop/<component>/`. **Persistent state:** `/var/lib/slop/<component>/`.
- **Logging:** slopinit captures each service's stdout/stderr through non-blocking pipes
  and sends framed records to `sloplogd` over `/run/slop/log.sock`. Each record carries a
  timestamp, pid, service name and stream. `sloplog` queries `/run/slop/logq.sock` and
  supports service filtering, the last N records and follow mode. `sloplogd` is an
  ordinary service; if it is absent or dies, PID 1 never blocks: it queues up to 64 KiB
  of records, drops and counts the rest, and still echoes the output of `console = yes`
  units to the console. The journal is volatile until a disk image exists (D-019).
- **Process conventions:** programs never assume fds 0–2 are open (slopinit guarantees them
  for its children; others check). Children inherit only intended fds (`O_CLOEXEC` by
  default). `SIGTERM` means clean shutdown; `SIGHUP` means reload config for daemons.
  Daemons do not double-fork — slopinit supervises them in the foreground.
- **Component communication:** prefer plain mechanisms: exit codes, pipes, files in
  `/run/slop/`, and later Unix-domain sockets with a documented line-based text protocol.
  No custom binary IPC without a DECISIONS.md entry. *To be specified in Stage 6.*
- **Services (Stage 3):** one unit per file, `key = value`, under
  `/etc/slop/services/available/<name>.conf`. Every available unit is a definition; a
  symlink in `/etc/slop/services/enabled/<name>.conf` pointing at
  `../available/<name>.conf` selects it for boot. `slopctl enable`/`disable` manage that
  link through PID 1, which validates the target. Keys: `description`, `exec`, repeated
  `arg`, `type = simple|oneshot`, `restart = no|on-failure|always` (`oneshot` accepts
  only `no`), `restart_delay` (seconds), `stop_timeout` (seconds), `start_timeout`
  (seconds; oneshot only, default 30, `0` disables), `workdir` (absolute path),
  `console = yes|no|interactive` (`interactive`: the console's tty is the service's
  stdin/stdout/stderr and controlling terminal, output is not journaled; simple units
  only, D-025),
  `after` and `requires` (space-separated names). `after` orders startup; `requires`
  also gates it.
  PID 1 starts enabled units in topological order, treats a `oneshot` as started when it
  exits 0, restarts according to policy with exponential backoff, and stops a service's
  process group with SIGTERM then SIGKILL after `stop_timeout`. Readiness notification,
  socket activation, targets and per-service users are not implemented yet (D-019).
- **Control protocol:** `/run/slop/control.sock`, Unix stream, mode 0600. One line per
  request (`LIST`, `STATUS NAME`, `START NAME`, `STOP NAME`, `RESTART NAME`,
  `ENABLE NAME`, `DISABLE NAME`, `POWEROFF`, `REBOOT`); the response is `OK` plus a body
  ending in `END`, or `ERR message`. `slopctl` is the client.
- **Packages:** defined in Stage 8.

## 7. Filesystem layout (target)

```
/bin            all Slopinux executables (no /usr split); command names may be
                symlinks to the multi-call slopbox
/sbin -> bin
/lib            reserved (static binaries; nothing required here)
/etc/slop/      configuration
/etc/slop/services/available/  unit definitions
/etc/slop/services/enabled/    boot set (symlinks into available/)
/etc/localtime  the system time zone (TZif), used when TZ is unset (D-016)
/usr/share/zoneinfo  TZif zone files, the default TZDIR (D-016)
/dev            devtmpfs
/proc /sys      kernel filesystems
/run            tmpfs, runtime state
/run/slop/control.sock  slopinit control socket (0600)
/run/slop/log.sock      sloplogd ingest socket (0600)
/run/slop/logq.sock     sloplogd query socket (0600)
/tmp            tmpfs
/var/lib/slop/  persistent state (package database, …)
/var/log        logs
/home  /root    user homes
```

## 8. Build system

GNU make drives the build; Python 3 is used for helper scripts (ELF audit, newc writer,
kernel-version reader, several test drivers) and POSIX sh for wrappers and the QEMU
runner (`scripts/run-qemu.sh`). Targets, created as the stages need them:

| Target | Does | Stage |
|---|---|---|
| `make check-env` | Verify required tools, name missing ones | 0 |
| `make` / `make all` | Build all components in dependency order (sloplibc first), audit every binary | 0–1 |
| `make check` | Host-safe tests (TESTING.md): `make check-build`, then `make host-tests` | 0–1 |
| `make check-build` / `make host-tests` | The two halves of `make check`: build, audit and the checks that run no Slopinux code / the suites that run Slopinux binaries on the host | 2 |
| `scripts/dev-container/check.sh` | The whole test run on a machine that is not x86_64 Linux: container, test VM, QEMU (D-047) | 2 |
| `make analyze` / `make clippy-NAME` | Clippy, warnings as errors, on every crate / on one (part of `make check`) | 2 |
| `make libc-test-debug` | Build and audit the libc test suite against the debug allocator (run by `make check`) | 2 |
| `make malloc-debug` / `make malloc-debug-run` | Build and audit / run the allocator debug-mode probes (run by `make check`) | 2 |
| `make panic-probe` / `make panic-probe-run` | Build and audit / run the panic probes that replace the UBSan trap build, D-047 (run by `make check`) | 2 |
| `make math-consts-check` | Regenerate the maths constant tables and compare with the committed file, D-018 (run by `make check`) | 2 |
| `make initramfs` | Assemble the slophello `/init` test image | 1 |
| `make slopinit-initramfs` | Assemble the Stage 3 image (slopinit, tools, units, `/dev/console`) | 3 |
| `make slopinit-initramfs-test` | Inspect the Stage 3 archive: entries, modes, device, symlinks | 3 |
| `make slopinit-nolog-initramfs` / `run-test-slopinit-nolog` | Boot without `sloplogd`: missing-logger restart loop, journal-queue overflow, control socket and `sloplog` failure | 3 |
| `make slopinit-reboot-initramfs` / `-sigterm-` / `-sigint-` | Variants that exercise `slopctl reboot`, SIGTERM and SIGINT | 3 |
| `make slopinit-test-run` / `sloplog-test` | Host unit tests for units and the journal | 3 |
| `make slopbox` / `slopbox-test` / `slopbox-guard-test` / `slopbox-ps-race-test` | Build/audit slopbox; run its host command suite, the rm path-guard unit test and the ps exit-race unit test | 4 |
| `make slopsh` / `slopsh-test` / `slopsh-bench` | Build/audit Slopsh; run its host suite (with the fault-injection test shell); optional host benchmark | 5 |
| `make slopsh-fuzz` | Run the bounded lexer/parser corpus against the shell (D-041; one of the host suites; no UBSan shells since D-047) | 5 |
| `make logfwd-test-run` / `mkcpio-test` / `run-qemu-test` | Host tests for the journal forwarder, the newc writer and the QEMU runner (part of `make check`) | 3 |
| `make slopsh-initramfs` | Assemble the interactive image: journal plus a `console = interactive` Slopsh unit | 5 |
| `make run` / `make run-slopsh` | Boot slopinit with an interactive Slopsh prompt on the console (quit with `slopctl poweroff` or Ctrl-A X) | 5 |
| `make run-slophello` | Boot the Stage 1 image interactively | 1 |
| `make run-test` | Boot the slophello image and check the serial result | 1 |
| `make run-test-libc` | Boot the sloplibc test suite as `/init` in QEMU | 2 |
| `make run-test-slopinit` / `-reboot` / `-sigterm` / `-sigint` / `-nolog` | Boot slopinit and check service, journal, poweroff/reboot, signal and no-journal paths | 3 |
| `make run-test-slopsh` | Drive the `run-slopsh` image over the serial console: prompt, commands, Ctrl-C, trap, job control, `slopctl poweroff` | 5 |
| `make run-tests` | Run every QEMU suite; fails if any suite fails | 2 |
| `make image` | Bootable disk image | 9 |
| `make iso` | Bootable ISO | 9 |
| `make clean` | Remove `build/` | 0 |

Implemented from Stage 1: `sloplibc/` is compiled to `build/lib/libsloplibc.rlib`, which
holds the original `_start`; `build/lib/debug/libsloplibc.rlib` is the same crate with the
allocator in debug mode (`--cfg slop_malloc_debug`, D-013), used only by test
binaries; `build/bin/slophello` is the first runtime binary; `make initramfs` writes an
uncompressed newc cpio (`build/slopinux-initramfs.cpio`) whose only file is `/init`.
Stage 3 adds `slopinit`, `slopctl`, `sloplogd` and `sloplog`; Stage 4 adds the
multi-call `slopbox` (filesystem, text, system, process, disk and kernel-log commands)
and command symlinks in `/bin`; Stage 5 adds `slopsh` and the interactive
`slopsh-initramfs.cpio` image. `scripts/make-slopinit-initramfs.sh`
assembles the test root filesystem; the device node `/dev/console` is written directly by
`scripts/mkcpio.py`, so the build does not need root. `scripts/run-qemu.sh` boots an archive and writes
`build/reports/qemu-test-*.txt`. `make check` runs the host suites (each writes a report),
builds twice through `scripts/tests/repro-test.sh` with different `BUILD=` directories and
compares every runtime/test binary and all eight initramfs archives byte for byte.

- All outputs under `build/` (`build/obj`, `build/bin`, `build/rootfs`, `build/reports`,
  `build/logs`). Nothing is written elsewhere.
- Every compile/link step goes through `scripts/build-step.sh`, which captures the step's
  output in `build/logs/` and, on failure, prints the command, the log path and the log
  before stopping the build (`V=1` shows logs of successful steps).
- `make check-env` is `scripts/check-env.sh`: it names every missing required tool and exits
  non-zero; optional tools are reported without failing. It honours `RUSTC`, `CLIPPY`,
  `CC` and `PYTHON` from make (including command arguments), checks that the compiler's
  sysroot holds the `core`, `alloc` and `compiler_builtins` libraries, and also verifies
  the host files (Rust `std`, the static C runtime) that `make check` needs to build its
  known-bad audit fixtures.
- Stage 0 `make` builds the toolchain probe under `build/bin/`; Stage 1 adds slophello, the
  initramfs and the QEMU runners. `BUILD=` may point at `build/` or a subdirectory of it
  (used by the reproducibility test); anything else is rejected.
- Reproducibility is implemented: `--remap-path-prefix`, one codegen unit, no build-time
  values, sorted
  inputs, and `scripts/mkcpio.py` writing sorted newc entries with fixed inode order,
  mtimes from `SOURCE_DATE_EPOCH` (0) and uid/gid 0. `make check` builds twice into
  different `BUILD=` directories and requires every compared binary and all nine
  initramfs archives to be byte-identical.

## 9. Security model

*Draft — refined as components appear.*

- **Threats considered:** malformed or hostile input to any tool (files, archives, network,
  environment, argv); tampered packages and repositories; local unprivileged users trying to
  gain root; bugs in AI-written code (treated as likely, not hypothetical).
- **Out of scope for now:** physical attacks, kernel vulnerabilities, side channels,
  a malicious build host.
- **Privilege boundaries:** the kernel enforces them; Slopinux must not weaken them.
  PID 1 runs as root and stays minimal. Services run as root in Stage 3; they move to
  dedicated users once users exist (Stage 6). No setuid binaries except a login/privilege
  tool with its own decision record.
- **Init sockets:** `/run/slop/control.sock`, `/run/slop/log.sock` and
  `/run/slop/logq.sock` are created mode 0600 under `/run/slop` (0755). The enabled-unit
  symlink is validated to point at `../available/<name>.conf`; a wrong target is reported
  and does not enable the unit. Unit files are trusted root-owned input for now; the
  package manager will own them in Stage 8.
- **Packages:** sloppkg refuses unsigned or badly signed packages by default; signature is
  checked before any file is extracted; paths in archives are validated (no `..`, absolute
  paths or symlink escapes).
- **Network:** no listening services by default. Any listener needs a security review entry
  in DECISIONS.md.
- **Crypto:** standard algorithms only, verified against official test vectors, randomness
  from the kernel (`getrandom`). Not independently reviewed — documented as such.
- **Testing:** all development and system testing happens inside QEMU, isolated from the host.

## 10. Repository layout

Directories are created when first needed (git does not keep empty directories).

```
AGENTS.md  README.md  LICENSE  Makefile
docs/        project documentation
scripts/     build helpers: environment check, ELF audit, initramfs, QEMU runner
sloplibc/    runtime library + syscall layer (src/; gen/ holds the table generators)
slopinit/  slopsh/  slopbox/  sloppkg/  slopcrypto/  slopnet/  sloplog/
tests/       cross-component and system (QEMU) tests
kernel/      kernel config and notes (no kernel source)
config/      files installed into the image's /etc: unit sets under config/slop/ (services/
             for the self-test images, services-nolog/ without sloplogd,
              services-shell/ for make run)
assets/      project artwork (logo SVGs and the avatar PNG); never part of an image
build/       all build output (ignored)
```
