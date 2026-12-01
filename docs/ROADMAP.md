# Roadmap

Rule: before a stage starts, its acceptance criteria must be written here in measurable form.
A stage is complete only when every criterion has been checked by an actual test run, with
the result recorded in `docs/STATUS.md`.

## Stage 0 — Project foundation  *(complete 2026-12-01, evidence in STATUS.md)*

Objectives: inspect the build host, set up the repository and docs, choose and verify the
toolchain, create the build skeleton and the ELF audit.

Acceptance criteria:
1. Repository initialised with AGENTS.md, README, LICENSE and the `docs/` set; docs agree with each other.
2. Build host inspected; real tool versions recorded in `docs/DEPENDENCIES.md`
   (compiler, linker, make, Python, binutils/readelf, QEMU, git, Rust if present).
3. `make check-env` exits 0 when all required tools are present and otherwise names each
   missing tool and exits non-zero.
4. Toolchain approach recorded in DECISIONS.md and verified: the compiler's effective
   defaults (PIE, stack protector, fortify, CET) are inspected and recorded; a trivial
   freestanding C file with original `_start`, built with the chosen flags, produces a static
   x86_64 ELF whose linker map lists only Slopinux objects.
5. ELF audit script (all checks in ARCHITECTURE.md §4.1) is wired into the build so a
   failing binary fails `make`, and is itself tested: it **passes** the binary from (4) and
   **fails** (a) a normal dynamically linked host binary and (b) a static binary that pulls in
   host CRT or libgcc.
6. A kernel image to boot with in QEMU is chosen and recorded (path, version, how obtained).

## Stage 1 — First boot  *(complete 2026-12-01, evidence in STATUS.md)*

Objectives: minimal syscall wrappers, a freestanding program, a minimal initramfs, a real
kernel boot in QEMU.

Acceptance criteria:
1. `make` builds `build/bin/slophello`: static x86_64 ELF, passes the ELF audit.
2. Run on the host, it prints exactly the expected Slopinux banner to stdout and exits 0
   (checked by a test script, not by eye). A variant/flag that exits with a non-zero code
   is tested too, so exit-code handling is proven.
3. `make initramfs` produces a cpio archive whose `/init` is a Slopinux binary; its contents
   are listed and checked by the test script (only Slopinux files present).
4. `make run-test` boots QEMU (`-nographic`, serial console, timeout ≤ 60 s) with the chosen
   kernel and the initramfs. Pass condition: the serial log contains the banner printed by
   `/init`, `/init` powers the VM off via the `reboot` syscall, QEMU exits by itself, and the
   log contains no `Kernel panic`.
5. Each test run writes a report to `build/reports/` (what ran, pass/fail, log paths).

## Stage 2 — sloplibc foundation  *(current)*

Original startup code (`_start`, argv/envp/auxv parsing), syscall layer, and these
functions, each with unit and error-path tests run on the host and inside QEMU:

- **Memory:** `memcpy` `memmove` `memset` `memcmp` `malloc` `calloc` `realloc` `free`
  (allocator on `mmap`/`brk`)
- **Strings:** `strlen` `strcpy` `strncpy` `strcmp` `strncmp` `strcat` `strchr` `strstr` `strtok`
- **Standard I/O:** `printf` `fprintf` `snprintf` `sprintf` `puts` `putchar` `getchar`
  `fopen` `fclose` `fread` `fwrite`
- **Process and environment:** `getenv` `setenv` `unsetenv` `exit` `abort`
- **Other:** `errno`, character classification (`ctype.h`), basic maths, time interfaces,
  file operations (`open`/`read`/`write`/`close`/`lseek`/`stat` family wrappers)

More functions are added as later components need them. `docs/STATUS.md` keeps a per-function
list of implemented / partial / unsupported. No claim of POSIX or ISO C compliance without a
test suite demonstrating it.

Follow-ups from the Stage 1 review (PR #2), done in Stage 2:

- **Syscall error range:** the wrappers treat any negative return as an error, but
  ARCHITECTURE.md §5 says only `-4095..-1` are errors, and some raw syscalls return other
  negative values (e.g. `fcntl(F_GETOWN)`). Add one shared check in the syscall layer and
  use it in every wrapper, with a test.
- **Kernel path survives upgrades:** the default `KERNEL`
  (`/usr/lib/modules/7.3.6-zen1-2-zen/vmlinuz`) disappears when the host's `linux-zen`
  package is upgraded. Choose a stable default (e.g. `/boot/vmlinuz-linux-zen`) or keep the
  pinned one, record the choice in D-010, and make the "kernel not found" message name
  `KERNEL=`.
- **Types:** add `pid_t` (and the other POSIX types as functions need them); `getpid`
  returns `pid_t`.
- **Small fixes:** the `sys/reboot.h` comment should cite reboot(2) for the magic values,
  not `Documentation/ABI/testing/sysfs-kernel-reboot*`; include `start.d` in the Makefile's
  `-include` list.

## Stage 3 — slopinit

PID 1: mount `/proc`, `/sys`, `/dev` (devtmpfs), `/run`; environment; start a configured
program; reap orphans; handle signals; clean shutdown and reboot.

Before slopinit, from the Stage 1 review (PR #2): the initramfs must provide its own
`/dev/console` (character device 5:1). Today it holds only `/init`; the console most likely
comes from the kernel's built-in initramfs, which a project-built kernel may not have, and
without it PID 1 starts with no fds 0–2. GNU cpio cannot archive a device node without
creating it on disk (needs root), so this probably needs an original newc writer (D-011
lists that option). `initramfs-test` checks the node, and slopinit guarantees fds 0–2 to
its children (ARCHITECTURE.md §6).

## Stage 4 — slopbox

Filesystem, text, process and system-information commands from docs/VISION.md, each with tests.

## Stage 5 — slopshell

Interactive shell: parser, execution, pipes, redirection, env vars, builtins, background
jobs, history, signals, basic scripting. Boot target becomes a slopshell prompt.

## Stage 6 — System management

Users, groups, permissions, login, logging (sloplog), configuration, service management.

## Stage 7 — sloppkg and slopcrypto

`.slpkg` format, package builder, install/remove, dependency resolution, manifests and file
ownership, hashing and signature verification.

## Stage 8 — Networking

slopnet: interfaces, addresses, routes via netlink, DNS resolver, diagnostics.

## Stage 9 — Complete distribution

Disk image and ISO via `make image` / `make iso` (existing bootloader allowed), installer,
release docs, install testing, first stable release. Real x86_64 hardware is a long-term goal
after this.
