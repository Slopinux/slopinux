# Decisions

Numbered, never renumbered. To change a decision, add a new entry that supersedes the old
one and mark the old one `Superseded by D-NNN`.

---

## D-001 — Agent rules live in AGENTS.md

- **Date:** 2026-12-01 · **Status:** accepted (owner)
- **Problem:** several different AI tools work on the project; each looks for its own rules file.
- **Options:** per-tool files (CLAUDE.md, .cursorrules, …); one shared file.
- **Choice:** `AGENTS.md` holds all rules. `CLAUDE.md` contains only `@AGENTS.md` (an import),
  no rules of its own. Other tools get pointer files the same way if needed.
- **Why:** one source of truth; AGENTS.md is the most widely supported convention.

## D-002 — MIT license

- **Date:** 2026-12-01 · **Status:** accepted (owner)
- **Choice:** MIT, copyright "The Slopinux contributors".

## D-003 — C by default, Rust where it clearly fits better

- **Date:** 2026-12-01 · **Status:** accepted (owner)
- **Choice:** C17 freestanding is the default. Rust (`no_std`, `panic = "abort"`, only
  `core`/`alloc`, no crates.io runtime dependencies) for components where it clearly makes
  more sense — typically parsers of untrusted input, crypto, networking, package handling.
  Each Rust component needs its own decision entry giving the reason.
- **Consequence:** Rust's `core` and its `compiler_builtins` are toolchain-provided language
  runtime that cannot be avoided without rebuilding the standard library. They are accepted
  for Rust components and listed in DEPENDENCIES.md. Whether that also requires building
  `core` from source (`-Z build-std`) is decided with the first Rust component.

## D-004 — Smaller documentation set than the original brief

- **Date:** 2026-12-01 · **Status:** accepted
- **Problem:** the original project brief (not kept in the repository) asked for 19 root-level documents, many
  overlapping (goals/vision/readme; architecture/system design/SSI;
  status/roadmap/plan/known issues). With many agents editing, overlap causes drift.
- **Choice:** README, AGENTS.md and `docs/` {VISION, ROADMAP, ARCHITECTURE (incl. SSI and
  filesystem layout), STATUS (incl. known issues and next tasks), DECISIONS, DEPENDENCIES}.
  Git history replaces a hand-kept changelog until releases exist.
- **Consequence:** a topic gets its own file only when its section outgrows the parent doc.
  `docs/TESTING.md` was split out on the same day because test categories and quality gates
  are referenced by every component. Build system and security model live in
  ARCHITECTURE.md §8–9 instead of separate BUILD_SYSTEM.md / SECURITY.md files.

## D-005 — No libgcc / compiler-rt in C runtime binaries

- **Date:** 2026-12-01 · **Status:** accepted
- **Problem:** `-nostdlib` drops libgcc; some code makes the compiler emit calls into it,
  and the compiler emits `memcpy`/`memset`/`memmove`/`memcmp` calls even when freestanding.
- **Options:** link libgcc (third-party runtime code in every binary); avoid it and implement
  what is needed.
- **Choice:** do not link libgcc/compiler-rt. sloplibc provides the memory functions from
  Stage 1 onward and any other compiler helper the moment the ELF audit reports one undefined.
- **Why:** keeps the "only the kernel is pre-existing" rule literal for C code; the needed
  set on x86_64 is small.

## D-006 — No kernel UAPI headers

- **Date:** 2026-12-01 · **Status:** accepted
- **Choice:** Slopinux defines its own syscall numbers, constants and kernel structures,
  per architecture, citing kernel documentation. Compile with `-nostdinc`.
- **Why:** keeps the build independent of host headers and makes every ABI detail explicit
  and reviewable.

## D-008 — Mandatory automated ELF audit; flags are not proof

- **Date:** 2026-12-01 · **Status:** accepted (owner, relayed from the project's originator)
- **Problem:** `-ffreestanding` / `-nostdlib` do not guarantee independence. Compilers and
  linkers can silently add CRT objects, libgcc/compiler-rt helpers, stack-protector or PIE
  runtime requirements and libc calls.
- **Choice:** original `_start`; explicit `-nostdlib -nostartfiles -nodefaultlibs`; every
  runtime binary is inspected by an automated audit (ARCHITECTURE.md §4.1) whose primary
  check is that the linker map contains only Slopinux inputs. The build fails on any finding.
  Compiler-generated dependencies are never silently accepted: each is either removed via
  flags or implemented in Slopinux, with a DECISIONS.md entry.

## D-007 — Originality rule: implement from specifications

- **Date:** 2026-12-01 · **Status:** accepted
- **Problem:** "do not copy other projects" is fuzzy for models trained on musl, BusyBox, etc.
- **Choice:** no pasting, porting or line-by-line transliteration of external source; work
  from POSIX, man pages, RFCs, ABI and kernel documentation. No external source in the tree.

## D-009 — Toolchain flags verified on the build host

- **Date:** 2026-12-01 · **Status:** accepted (verified experimentally)
- **Problem:** distribution compilers and linkers enable defaults that silently add runtime
  dependencies, and `-ffreestanding -nostdlib` alone proves nothing (D-008).
- **Host defaults observed** (GCC 16.2.1 20260810, Arch Linux, `gcc -v`,
  `gcc -Q --help=common`, `gcc -dM -E`): `--enable-default-pie` (`-fPIE` on),
  `--enable-default-ssp` (`-fstack-protector-strong` on), `-fcf-protection=full`,
  `-fasynchronous-unwind-tables` and `-funwind-tables` on, `-fident` on;
  `_FORTIFY_SOURCE` is not predefined by the compiler.
- **Choice:** compile with
  `-std=c17 -O2 -ffreestanding -fno-builtin -nostdinc -fno-stack-protector -fno-pie
  -fno-asynchronous-unwind-tables -U_FORTIFY_SOURCE -Wall -Wextra -Werror
  -ffile-prefix-map=<repo>=.`
  and link with `-static -no-pie -nostdlib -nostartfiles -nodefaultlibs` plus
  `-Wl,-Map=<binary>.map`. `-O2` is the fixed optimization level so that every component
  and every reproducibility run uses the same codegen.
- **Notes:** `-fno-pie` cancels the default PIE; `-fno-stack-protector` cancels the default
  SSP; `-fno-asynchronous-unwind-tables` also disables `-funwind-tables` on this compiler
  (verified: a recursive function compiles with no `.eh_frame`); `-U_FORTIFY_SOURCE` guards
  against environments that define it. CET codegen from `-fcf-protection=full` is kept: it
  only adds `ENDBR64` instructions and a `GNU_PROPERTY` note, no runtime dependency, and the
  audit accepts it. `-fident` still embeds the compiler version string in `.comment`; that
  is not a dependency and two builds with the same toolchain stay identical.
- **Evidence:** `tests/toolchain/probe.c` + `tests/toolchain/start.S` (original `_start`,
  raw `write`/`exit` syscalls) built with these flags is `ELF64` `ET_EXEC` x86_64, has no
  `PT_INTERP`, no `PT_DYNAMIC`, two linker inputs, both under `build/`, no undefined
  symbols, and passes all six audit checks; `make check` reproduces this.
- **Consequence:** a toolchain update that changes defaults is caught by `make check`; the
  flags are never assumed, every binary is still audited (D-008).

## D-010 — Kernel image for QEMU boots

- **Date:** 2026-12-01 · **Status:** accepted; default path revised 2026-12-03 (Stage 2 #7,
  see *Update* below)
- **Problem:** Stages 1–8 boot in QEMU and need a kernel image; ARCHITECTURE.md §3 proposed
  starting with an image already on the build host.
- **Options:** use the host's installed kernel image; download an upstream image (needs
  owner approval and network); build our own kernel now (needs source and approval).
- **Choice:** `/usr/lib/modules/7.3.6-zen1-2-zen/vmlinuz`, version `7.3.6-zen1-2-zen`, from
  the Arch package `linux-zen 7.3.6.zen1-2`, already present on the build host. No download.
  The Makefile takes the path from a `KERNEL` variable whose default is this file.
- **Why:** available now, no owner approval, boots to an initramfs with a serial console and
  needs no modules for that.
- **Evidence (2026-12-01):** QEMU 11.1.3 with `-kernel`, `-nographic`, `-append "console=ttyS0
  panic=1"` printed the kernel log on serial; without an initramfs it panicked at
  `VFS: Unable to mount root fs`, as expected. With a test initramfs (newc cpio, a
  freestanding audited binary as `/init`) the kernel ran `/init` from the initramfs, the
  message appeared on serial, `/init` powered the VM off via `reboot(2)`, QEMU exited 0 and
  no modules were loaded. devtmpfs and `/proc` are exercised when slopinit mounts them
  (Stage 3); the image's embedded config could not be extracted with host tools, so nothing
  beyond the boot evidence is claimed.
- **Consequence:** the path is host-specific and not reproducible on another machine; a
  project-built kernel with a recorded config replaces it later (needs owner approval, §7).
  `make run-test` fails with a clear message when the image is missing; `check-env` cannot
  check `KERNEL` because the path is a make variable (default recorded above).
- **Update 2026-12-03 (Stage 2 #7, follow-up from the PR #2 review):**
  - **Problem:** the pinned default `/usr/lib/modules/7.3.6-zen1-2-zen/vmlinuz` disappears
    when the host's `linux-zen` package is upgraded, and every QEMU test then fails.
  - **Options:**
    1. Keep the pinned path and only improve the error message: every upgrade breaks
       `make run-tests` until someone edits the Makefile.
    2. Pick the newest directory under `/usr/lib/modules` automatically: more code, and the
       choice depends on directory order and leftover directories (this host has three).
    3. Use `/boot/vmlinuz-linux-zen`, the stable name mkinitcpio rewrites on every
       `linux-zen` install or upgrade.
  - **Choice:** option 3. The default `KERNEL` is now `/boot/vmlinuz-linux-zen`. On
    2026-12-03 it was byte-identical to the old pinned file, and all three QEMU suites
    passed with it. It is readable without root on this host. The Makefile holds the only
    default: `scripts/run-qemu.sh` no longer has its own fallback and refuses an unset
    `KERNEL`. Before this change, `run` mode with an empty `KERNEL` silently fell back to
    the pinned path.
  - **Recording what booted:** the kernel prints nothing about its version on the serial
    console here. So every QEMU report has a `kernel version:` line, read from the
    bzImage setup header by `scripts/kernel-version.py`:
    - the header must start with the `HdrS` magic at 0x202 and use boot protocol 2.00 or
      later;
    - `kernel_version` at 0x20E, plus 0x200, gives the string's offset;
    - every offset is bounds-checked, and the string must be printable ASCII.

    It reads `7.3.6-zen1-2-zen (linux-zen@archlinux) #1 ZEN SMP PREEMPT_DYNAMIC …`, the
    same version `file(1)` reports.
  - **Error messages:** a missing or unset kernel fails both runner modes with a message
    naming `KERNEL=` and an example (`make run-tests KERNEL=/boot/vmlinuz-linux`).
  - **Tests:** `scripts/tests/run-qemu-test.sh` (in `make check`, no boot) covers the
    missing and unset cases in both modes, the report's FAIL result and unknown version,
    the header parser's unit tests (`kernel-version-test.py`: valid header, short file, no
    magic, old protocol, zero or out-of-range pointer, missing NUL, overlong, empty,
    non-printable and non-ASCII strings), and reading the default kernel's version when it
    exists. Against the old runner the test reported 8 failures.
  - **PR #12 review fixes:**
    - `PYTHON` may carry arguments, as everywhere else in the build.
    - The reader exits 2 for a file that is unreadable or not a bzImage, and 1 for a
      malformed bzImage. `make check` skips the default kernel on exit 2 (a root-only
      `/boot/vmlinuz-*`, an ELF `vmlinux`), so it never needs a kernel file.
    - Test mode checks `KERNEL` before looking for QEMU, so the message is right on a
      host without QEMU.
    - The reader avoids Python 3.9 syntax.
    - `run-qemu-test` covers these cases: 14 cases, run with both `PYTHON=python3` and
      `PYTHON="python3 -X dev"`.
  - **Consequences:**
    - Test results can now silently change kernels after an upgrade. The report's
      `kernel version:` line is the record of which kernel a result belongs to.
    - The default is still specific to Arch with `linux-zen`. Other hosts set `KERNEL=`.
    - A project-built kernel (needs owner approval) remains the long-term replacement.

## D-011 — Initramfs is an uncompressed newc cpio built by GNU cpio

- **Date:** 2026-12-01 · **Status:** accepted; writer superseded by D-020 (format unchanged)
- **Problem:** Stage 1 needs an initramfs the kernel unpacks to `/init`, and ARCHITECTURE §8
  requires reproducible images.
- **Options:** GNU cpio; an original Python writer; a compressed (gzip) archive.
- **Choice:** uncompressed newc cpio assembled with
  `touch -d @0` on every rootfs entry (mtimes), then
  `find . -print0 | LC_ALL=C sort -z | cpio --null -o --format=newc --owner=0:0
  --reproducible`, one file per archive (`/init`): slophello for the boot image and
  libc-test for the QEMU libc suite. Rootfs modes are fixed at 0755 so the caller's
  umask cannot change the archive. `SOURCE_DATE_EPOCH` defaults to 0. `cpio` is a
  build-time dependency listed in DEPENDENCIES.md.
- **Why:** newc support is built into the kernel whenever `CONFIG_BLK_DEV_INITRD` is set
  (proven by the Stage 1 boot); `--reproducible` normalizes device numbers, inode numbers
  and link counts, and the explicit `touch` fixes mtimes, which cpio does **not** normalize;
  GNU cpio avoids maintaining a writer before the format needs more.
- **Evidence:** `scripts/tests/initramfs-test.sh` lists both archives, checks the newc
  magic, the executable mode and compares each `/init` with its built binary;
  `scripts/tests/repro-test.sh` builds twice into different `BUILD=` directories and
  compares both binaries and both archives byte for byte.
- **Consequence:** compression and ownership/path policy beyond `SOURCE_DATE_EPOCH` and
  `--reproducible` are deferred until an image needs them; switching to a Slopinux writer
  later replaces the tool, not the archive format.

## D-012 — libc-test doubles as the PID 1 QEMU fixture

- **Date:** 2026-12-01 · **Status:** accepted
- **Problem:** Stage 2 needs libc unit/error tests inside QEMU, but the image runs a single
  `/init` and there is no shell, test runner or exec wrapper yet.
- **Options:** a separate test init that runs the suite (needs exec or a link at build time);
  embedding a runner in the image; or letting the test binary detect PID 1.
- **Choice:** `libc-test` checks `getpid() == 1`; as PID 1 it skips the host-only sentinel
  and exact-environment assertions, keeps the argv/environ/auxv/syscall checks, prints
  `libc-test: PASS` and powers the VM off through `reboot(2)`. Failures also power off, so
  the QEMU runner fails on the missing PASS banner instead of a kernel panic.
- **Why:** smallest design that gives real in-VM coverage without a new component; the same
  binary stays harmless and audited on the host.
- **Consequence:** the heuristic requires both PID 1 and `argv[0] == "/init"`, so a test
  binary that merely happens to be PID 1 does not enter it. If it did in a non-initial PID
  namespace, `reboot(2)` would require `CAP_SYS_BOOT` in that namespace and at most end that
  namespace's init; the host is not at risk. Replace the fixture with a real test runner
  when one exists.

## D-013 — Single-threaded first-fit heap on brk(2)

- **Date:** 2026-12-01 · **Status:** accepted
- **Problem:** Stage 2 needs `malloc`/`calloc`/`realloc`/`free`; the kernel offers `brk` and
  `mmap`.
- **Options:** a `brk`-based arena; per-allocation `mmap`; a size-class/thread-cache design.
- **Choice:** one process-wide arena grown with `brk(2)` in 64 KiB chunks, a first-fit free
  list with 32-byte headers, 16-byte payload alignment, splitting and neighbour coalescing
  (the tests added with this decision cover split adjacency, odd-size alignment, forced
  realloc moves and shrinks, zeroing, ENOMEM and coalescing). Memory is never returned to
  the kernel. `malloc(0)` returns NULL; `free(NULL)` is a no-op; an invalid `free()` is a
  silent no-op in the default build.
- **Debug mode:** building `stdlib.c` with `-DSLOP_MALLOC_DEBUG=1` (targets
  `malloc-debug`, `libc-test-debug`) uses 48-byte headers that also store the exact
  requested size, so guard canaries cover the alignment slack as well as the bytes past the
  request. Freed payloads are poisoned, coalescing is skipped so each freed block keeps its
  poison, and calls scan free blocks for writes. A canary overwrite, a double free, a write
  into freed memory, a `realloc` of a freed pointer or an invalid free aborts with a
  diagnostic and status 134. `scripts/tests/malloc-debug-test.sh` proves every case, and the
  full `libc-test` suite runs against both allocator builds.
- **Why:** smallest auditable design that satisfies the Stage 2 API, needs one syscall and
  no address-space layout work, and behaves the same in the host test and in QEMU; the
  opt-in debug build keeps the default allocator small while making the failure modes
  testable.
- **Consequence:** neither mode is thread-safe and the heap never shrinks. The default
  build has no canaries or poisoning (only the opt-in debug mode detects corruption); a
  double free after the block has already been reused is still invisible, since a
  quarantine is not implemented. A size-class/`mmap` allocator with always-on checks is
  future work once threads or untrusted parsers need it.



## D-014 — Strings and ctype: "C" locale only, defined out-of-range behaviour

- **Date:** 2026-12-02 · **Status:** accepted
- **Problem:** Stage 2 #3 needs `<string.h>` string functions and `<ctype.h>`. The
  standard leaves several things to the implementation: locales, what the `is*` functions
  do with an argument that is neither `EOF` nor an `unsigned char` value (undefined
  behaviour in C17 7.4p1), and how `strtok` keeps its position.
- **Options (ctype):** a 257-entry lookup table indexed by `c + 1` (out-of-range values
  read outside the table unless checked); plain range comparisons; locale support.
- **Choice:**
  - Only the "C"/POSIX locale exists. Classification is ASCII; bytes 128–255 belong to no
    class. No `setlocale`, no `_l` variants.
  - The `is*` functions are range comparisons, return 1 for true and 0 for false, and
    return 0 for every argument outside `EOF` and 0..255; `tolower`/`toupper` return such
    an argument unchanged. Functions only, no macros.
  - String functions compare bytes as `unsigned char` (C17 7.24.4p1). `strstr` is the
    plain O(n·m) search. None of them can fail, so none sets `errno`; NULL arguments stay
    undefined behaviour, as in the standard, and are not checked.
  - `strtok` keeps its position in one static pointer: not thread-safe, not reentrant
    (two strings cannot be tokenised in interleaved calls). `strtok_r` is added when a
    component needs it.
- **Why:** range tests cannot index out of bounds, so the undefined case becomes a
  harmless defined one at no cost; no component needs a locale; the simplest search is
  enough until a component shows a hot path.
- **Evidence:** `tests/sloplibc/libc-test-ctype.c` checks all fourteen functions for every
  value from `EOF` to 255 against reference character lists taken from the standard (not
  code ranges) and checks seven out-of-range values; `tests/sloplibc/libc-test-string.c`
  covers each string function including guard bytes, unsigned comparison, the NUL in
  `strchr`, partial matches in `strstr`, and `strtok` state across calls and delimiter
  changes. Both run in `libc-test` on the host (both allocators) and as `/init` in QEMU.
- **Consequence:** byte-oriented ASCII only; UTF-8 text is handled as opaque bytes. Any
  future locale or wide-character support needs its own decision.

## D-015 — stdio: buffering rules, exact printf, close-on-exec streams

- **Date:** 2026-12-02 · **Status:** accepted. A first version left floating point out;
  the owner decided on PR #9 that printf must have it, exactly rounded, in the same PR.
- **Problem:** Stage 2 #4 needs `<stdio.h>` on top of the new file wrappers. C and POSIX
  leave the buffering of the standard streams, the flush at exit, `%p`/`%s(NULL)` output
  and the inheritance of descriptors to the implementation. Floating-point conversion
  must be exact, which a naive multiply-by-10 loop in `double` cannot achieve.
- **Choices:**
  - **Streams.** One `malloc` holds a stream and its `BUFSIZ` (4096) buffer; `fopen`
    allocates before opening, so a failed allocation leaves nothing to undo. `stdin` and
    `stdout` have static buffers; `stdout` is line buffered whether or not it is a
    terminal (no `isatty` yet), `stderr` is unbuffered, files are fully buffered.
    Refilling `stdin` first flushes pending `stdout`, so prompts appear. The EOF
    indicator is sticky until `clearerr` (C17 7.21.7.1). Switching an update stream
    from reading to writing seeks back over the read-ahead (unseekable streams drop it);
    writing to reading flushes. Pending output is dropped on a write error, with the
    error indicator set. Writes are retried on `EINTR` and short counts; a write that
    returns 0 is reported as `EIO` instead of looping.
  - **Exit flush.** After `main` returns, the startup code calls `slop_exit_flush`, a
    function pointer stdio sets the first time it buffers output or opens a stream.
    Binaries without stdio therefore do not link it (`slophello` stayed at 994 bytes
    of text). `_exit` never flushes. `exit()` (Stage 2 #5) must call the same hook.
  - **Close-on-exec.** Every `fopen` sets `O_CLOEXEC` (ARCHITECTURE.md §6: children
    inherit only intended fds). No `e` mode letter is needed. New files get
    `0666 & ~umask`, as C and POSIX require of `fopen`. Callers that need tighter
    permissions use `open` with an explicit mode.
  - **Modes.** `r`/`w`/`a`, then `+`, `b` (ignored) and `x` (with `w` only), each at
    most once and in any order; anything else fails with `EINVAL`.
  - **printf.** Supported: flags `-+ #0`, width and precision (digits or `*`),
    lengths `hh h l ll j z t`, conversions `d i u o x X c s p %` and, for `double`,
    `f F e E g G a A` (with `l` accepted and ignored, C17 7.21.6.1p7). Each call
    validates the whole format first, so an unsupported or malformed conversion fails
    with `EINVAL` before any byte is written. Each conversion's full length is known
    before it is written, so a width, precision or result above `INT_MAX` fails with
    `EOVERFLOW` before output (a stream never gets 2 GiB of padding first). `%s` of NULL
    prints `(null)`, and `%p` prints `0x` plus lowercase hex (`0x0` for NULL). The
    declarations carry GCC's `format` attribute, so callers get compile-time checks.
  - **Not supported, deliberately:**
    - `%n`: it writes through a pointer and is a classic format-string attack vector.
    - Wide characters (`%lc`, `%ls`): sloplibc has no wide-character support.
    - Flags on `%%`.
    - `L` (`long double`): the x87 80-bit format would need its own extraction and a
      big integer about sixteen times larger, and no component uses it. `L`, and any
      length other than `l` on a float conversion, fails with `EINVAL`.
    - **Owner decision, 2026-12-03:** these exclusions are accepted for now (Stage 2
      criterion 1). They are revisited if a component needs one of them.
  - **Floating point is exact.** A finite double is m x 2^e. Its decimal expansion is
    computed exactly: an integer part m x 2^e, and a fraction frac x 5^k / 10^k, which
    has exactly k digits. This uses a base-10^9 big integer of up to 90 limbs, built on
    64-bit arithmetic only (no `__int128`, so no libgcc helpers). The digit string is
    rounded once at the requested position, half to even on exact ties, the
    round-to-nearest rule glibc also follows. `%g` rounds to P significant digits
    once, and that result serves both its styles. `%a` rounds dropped mantissa bits
    half to even, prints the shortest exact form by default and prints subnormals as
    `0x0.xxxp-1022`. Infinity and NaN print `inf`/`nan` (upper case for `F E G A`),
    keep their sign and are never zero padded. No floating-point arithmetic is used
    anywhere.
  - **Deviation from glibc, following C17:** glibc's `%#g` drops the trailing zeros
    that `#` requires when rounding carries into a new digit. For example, 999999.5
    prints as `1.e+06` instead of `1.00000e+06`. Slopinux prints what C17 7.21.6.1
    specifies, which CPython also prints.
- **Why:** integers, strings and pointers cover what Stages 3–6 print; floating point is
  there because the owner requires a complete printf, and it is exact because anything
  else gives different output from every other C library for some inputs. Validating
  first means a format nobody supports can never produce half a line.
- **Evidence:** `tests/sloplibc/libc-test-printf.c` and `libc-test-stdio.c` run on the
  host (both allocators, plus the limited-memory run for `fopen` `ENOMEM`) and as `/init`
  in QEMU. `scripts/tests/libc-test.sh` feeds a fixed stdin, compares stdout byte for
  byte (line buffering, prompt flush, flush after `main`) and checks that stderr is
  unbuffered. `/dev/full` (`ENOSPC`) and `/proc/self/fdinfo` (`O_CLOEXEC`) are checked
  on the host only. `tests/sloplibc/libc-test-float.c` checks 10,561 generated cases
  (`printf-float-cases.h`, data only):
  - edge values against 77 formats;
  - precisions up to 1100;
  - every flag set, width and precision for each float conversion.

  The expected strings come from glibc, cross-checked against CPython for f/e/g; the
  4 marked cases are the `%#g` deviation above. A scratch differential run compared
  4.2 million random cases with glibc. Every mismatch was that `%#g` class, and CPython
  agreed with Slopinux on each. Mutation checks: of 30 injected bugs in streams and
  integer printf, 27 were caught (two equivalent survivors); a `%.Ns` over-read, the
  third survivor, is now caught by a guard page. All 17 genuine bugs injected into the
  float path were caught.
- **Consequences:** not thread-safe. `getchar` on a terminal sees whole lines (kernel
  canonical mode), as everywhere. No `fseek`/`ftell`, `setvbuf`, `fgets`, `ungetc`, `fileno`
  or `perror` yet: each arrives with the first component that needs it.

## D-016 — Environment, termination, exact maths and time with time zones

- **Date:** 2026-12-02 · **Status:** accepted. The owner set the scope of Stage 2 #5
  on 2026-12-02: "basic maths" means the functions with one exact result, and "time
  interfaces" means the full set, with time zones.
- **Environment.**
  - `getenv` matches whole names only.
  - The first `setenv` copies `environ`'s pointer array to the heap and records which
    strings it allocated; only those are ever freed.
  - If the program assigns `environ`, the next `setenv` copies the new array and
    keeps the old managed one, because the program may restore it. Freeing it made
    the debug-allocator run crash.
  - `unsetenv` removes every duplicate in place and never allocates.
  - An empty, NULL or `=`-containing name, or a NULL value, fails with `EINVAL`.
- **Termination.**
  - `exit` runs up to 32 `atexit` handlers (C17's minimum) in reverse order of
    registration, then the stdio flush hook (D-015), then `_exit`. A handler
    registered during `exit` is the newest, so it runs next (C17 7.22.4.4).
  - Returning from `main` goes through `exit` (C17 5.1.2.2.3).
  - `abort` unblocks SIGABRT and raises it with `tgkill`. If the process survives,
    it resets SIGABRT to `SIG_DFL` and raises it again. If the signal still cannot
    kill it (PID 1), it falls back to `_exit(127)`, which a parent can tell apart
    from a SIGABRT death (134).
  - `abort` does not flush stdio. It lives in its own object, so programs that never
    abort do not link it.
- **Maths (exact basics).**
  - `fabs copysign floor ceil trunc round fmod sqrt fmin fmax`, `abs labs llabs div
    ldiv lldiv`, and the classification macros and constants.
  - The functions work on the IEEE 754 bit pattern: `fmod` is exact integer long
    division of the mantissas, and `sqrt` is SSE2 `sqrtsd` (correctly rounded by
    IEEE 754).
  - `fmin`/`fmax` ignore a quiet NaN, return a quiet NaN for a signaling one (IEEE
    754-2008 minNum/maxNum), and order −0 below +0 (C17 F.10.9.2's ideal).
  - `math_errhandling` is 0: errno is never set; a domain error returns NaN.
  - Not provided: transcendental functions and `float`/`long double` variants. They
    come when a component needs them.
  - **Owner decision, 2026-12-03:** transcendental maths will be useful later, so it is
    not left out. It becomes Stage 2 #8, the next task after the Stage 2 #7 pull
    request merges. Its scope (which functions, which types, the accuracy target) is
    set when the task starts, in a new decision entry.
- **Time.**
  - **Functions:** `time clock clock_gettime nanosleep sleep difftime gmtime(_r)
    timegm localtime(_r) mktime strftime tzset` and `tzname`/`timezone`/`daylight`.
    `struct tm` has the POSIX.1-2024 `tm_gmtoff` and `tm_zone`. All state is static:
    single-threaded.
  - **Zone selection:** `TZ` unset reads `/etc/localtime`; `""` is UTC; `:name` is a
    file only; anything else is a file if one loads, else a POSIX TZ string.
    Anything that fails gives UTC, with `tzname` "UTC".
  - **Zone files:** absolute, or relative to `TZDIR` (default `/usr/share/zoneinfo`,
    the location tzdata tools expect, ARCHITECTURE.md §7). A relative name with a
    `..` component is refused.
  - **TZif files** (RFC 8536, versions 1–4) are hostile input:
    - every count, index, offset (within ±26 h), isdst/isstd/isut value,
      abbreviation and footer is validated;
    - leap-second ("right/") files are refused;
    - fixed tables are enforced: 256 types, 2,000 transitions, 512 abbreviation
      bytes, 64 KiB per file.

    They are parsed in C rather than Rust (AGENTS.md §4): the format is small and
    fixed-layout, and fuzz and limit tests cover it.
  - **POSIX TZ strings** allow quoted `<...>` names and RFC 8536's −167..167-hour
    rule times. A DST name without a rule uses `M3.2.0,M11.1.0`.
  - **Rules are evaluated as DST periods** (corrected after the PR #10 review). Each
    year k has one period:
    - [start_k, end_k) when the end comes after the start;
    - [start_k, end_k+1) when it comes before (southern hemisphere).

    t is in DST if any period covering years k−2..k+1 contains it. Overlapping or
    touching periods merge, so an end that runs past the next year's start cannot cut
    that year short, and RFC 8536's all-year DST stays DST. The first version took
    the latest start-or-end instant instead. With rules like `EST5EDT,0/0,J365/26`,
    that reported standard time for most of the year.
  - **`mktime`** collects every offset in effect within two days of the wall-clock
    time and keeps those that map back to it:
    - A `tm_isdst` hint picks among them. If none has that flag, the hint is presumed
      true: the nearest offset with that flag within 536 days, else an hour ahead
      (DST) or behind (standard).
    - Without a hint, a repeated time gives the earliest instant, and a skipped time
      uses the offset from before the gap.
  - **Caching:** an explicit `tzset()` always re-reads the zone. The implicit calls in
    `localtime`/`mktime` re-read only when `TZ` changes.
  - **`strftime`:** the C17 conversions plus POSIX `%s`, and E/O modifiers. Unknown
    conversions are copied literally. Out-of-range `tm_wday`/`tm_mon` print `?`.
    `gmtime` names its zone "UTC".
- **Where Slopinux follows the standards and glibc does not.** Each case is
  hand-tested:
  - all-year DST (RFC 8536 §3.3.1);
  - a footer with no transitions (the footer applies, §3.2);
  - time type 0 before the first transition (§3.2);
  - POSIX rules in years before 1970 (glibc does not apply them);
  - rule periods that cross 1 January, and rules whose start and end swap order
    between years: glibc evaluates each UTC calendar year on its own, so it reports
    standard time where a period that began earlier (or starts before 1 January)
    is still running;
  - `%C` for years below 1000 (two digits, C17 7.27.3.5);
  - `daylight` for a zone whose only DST type precedes its transitions;
  - `mktime` without a hint on repeated or skipped times. glibc's answer there
    depends on earlier calls; ours is deterministic.
- **Evidence:** `libc-test-env.c`, `libc-test-math.c` and `libc-test-time.c` run on the
  host against both allocators and in QEMU.
  - **Generated tables (data only):**
    - `math-cases.h`: 5,282 cases from glibc's libm;
    - `time-cases.h`: 24 zones with 1,168 `localtime`, 1,456 `mktime`, 324 `gmtime`
      and 261 `strftime` cases from glibc. Its TZif files were built from invented
      zone data, so no tzdata is copied.
  - **Script-checked host modes:** `exit`/`atexit`/return-from-main, and `abort` with
    SIGABRT normal, blocked and inherited-ignored.
  - **Scratch differential run:** 3 million random maths cases against glibc. The
    first pass found 22 `fmin`/`fmax` signaling-NaN mismatches, which were fixed;
    afterwards there were 0.
  - **Random POSIX rules** (scratch, after the PR #10 fix): 10,000 rules (M/J/n dates,
    rule times up to ±167 h) over 400,000 instants from 1971 to 2100 against glibc.
    822 differ, and every one is classified: 810 come from rules whose start and end
    swap order between years, and 12 lie within hours of 1 January. For the review's
    three rules, 8 of 15,000 instants differ, all at 1 January.
  - **Hostile input:** 19 targeted TZif corruptions, well-formed files one step past
    each table limit (and one inside), and a 4,200-file fuzz loop.
  - **Mutation checks:**
    - environment and termination: 12 bugs, 10 caught; the 2 survivors are leaks no
      test sees;
    - maths: 11 bugs, 9 caught; 2 equivalent;
    - time: 28 bugs, all caught; 7 more on the rule-period fix, all caught after two
      year-range tests were added.
- **Consequences:**
  - `EINTR` paths (`sleep`'s remaining time) are untested until signals exist.
  - Leap-second zones fall back to UTC.
  - The heap-exhausting tests must run last in `libc-test`: after them, the debug
    allocator re-checks every freed byte on each call.

## D-017 — UBSan trap build of sloplibc and its test suite

- **Date:** 2026-12-03 · **Status:** accepted.
- **Problem:** Stage 2 criterion 5a asks for the libc test suite to run with undefined-
  behaviour checks, without linking a sanitizer runtime (`libubsan` is a third-party
  runtime library and would fail the ELF audit).
- **Options:**
  1. Instrument only the test sources: cheap, but the code under test (sloplibc) would
     run unchecked.
  2. Rebuild sloplibc and the test suite with the checks, as a separate library and
     binary used only for testing.
  3. Provide Slopinux's own `__ubsan_handle_*` functions to print diagnostics: more
     useful messages, but more code in the libc for a test-only feature.
- **Choice:** option 2. Flags (`UBSAN_FLAGS` in the Makefile):
  `-fsanitize=undefined,float-cast-overflow -fsanitize-trap=all`. Every check becomes an
  inline `ud2`, so a hit ends the program with SIGILL (status 132) and no runtime is
  needed. `float-cast-overflow` is added because a double-to-integer conversion out of
  range is undefined in C17 and GCC's `undefined` group leaves it out.
  `float-divide-by-zero` is not enabled: Annex F defines it (infinity or NaN), and the
  maths code relies on that.
- **Outputs:** two instrumented libraries, one per allocator, so the debug allocator's
  `SLOP_MALLOC_DEBUG` code is checked too:
  - `build/lib/libsloplibc-ubsan.a` (default allocator): `build/bin/libc-test-ubsan`
    (same tests and script modes as `libc-test`), `build/bin/ubsan-trap` (one probe per
    kind of check) and `build/sloplibc-test-ubsan-initramfs.cpio`, booted by
    `make run-test-libc-ubsan`.
  - `build/lib/libsloplibc-ubsan-debug.a` (debug allocator): `build/bin/libc-test-ubsan-debug`
    (every `libc-test` script mode) and `build/bin/malloc-debug-ubsan` (the allocator
    corruption probes, which must still end in the allocator's own abort, 134, never in a
    trap). Like `libc-test-debug`, these run on the host only.

  All are audited and covered by `repro-check`. None goes into a runtime image.
- **Why the probe:** a passing instrumented suite proves nothing if the checks are
  silently missing. `ubsan-trap` performs signed overflow, an out-of-range shift,
  integer division by zero, an out-of-bounds index, a misaligned load, a null read, an
  out-of-range float conversion and `__builtin_unreachable`, and each must end with
  status 132. The same probe built without the flags was checked by hand on 2026-12-03:
  six modes exit 0, division gives SIGFPE (136) and the null read SIGSEGV (139), so 132
  can only come from the inserted trap.
- **Proving the library is instrumented (PR #11 review):** the probes above test only the
  probe's own code, and the test objects alone contain plenty of traps. So
  `ubsan-trap-test.sh` also:
  - runs `libc-abs`, which calls sloplibc's `abs(INT_MIN)` (the overflow happens inside
    `intmath.c`) and must end with 132;
  - requires `ud2` in both UBSan libraries (the plain libraries contain none);
  - requires every UBSan binary's linker map to load its UBSan library and no plain one;
  - checks `nm`'s exit status and output before trusting "no sanitizer symbols".

  On 2026-12-03, mutated builds were checked to fail: library objects compiled without
  the flags, the UBSan library built from the plain objects, `libc-test-ubsan` linked
  against the plain library, and a failing or silent `nm`.
- **Consequences:**
  - A trap gives no message saying which check fired; the faulting address must be
    looked up with `objdump -d` on the binary. Option 3 can be revisited if this becomes
    painful.
  - The first run found no undefined behaviour in sloplibc or its tests (761 trap sites
    in `libc-test-ubsan`).

## D-018 — Transcendental maths: scope, design and test oracle (Stage 2 #8)

- **Date:** 2026-12-03 · **Status:** accepted. The owner set the scope on 2026-12-03
  (follow-up to D-016).
- **Scope (owner decision):**
  - **Functions:** `exp exp2 expm1 log log2 log10 log1p pow sin cos tan asin acos atan
    atan2 sinh cosh tanh hypot cbrt`, and the exact helpers `frexp ldexp modf scalbn`.
  - **Types:** `double`, `float` (`…f`) and `long double` (`…l`, the x87 80-bit
    format: 64-bit significand, 15-bit exponent).
  - **Accuracy:** error below 1 ulp for every input. Equivalently, the result is one of
    the two representable numbers around the exact value. Where the exact value is
    representable (`exp(0)`, `log(1)`, `pow(2, 10)`, …), that value is returned.
  - Not in scope: the other C17 functions (`erf`, `tgamma`, `asinh`, `fma`, …), and
    `float`/`long double` variants of the D-016 basics. They come when a component
    needs them.
- **Errors and special values:** as in D-016, `math_errhandling` stays 0 and `errno`
  is never set. Special cases (infinities, NaN, signed zeros, overflow to
  `±HUGE_VAL`, underflow, `pow`'s table) follow C17 Annex F (F.10).
- **Design:**
  1. **One core per function, computed in extended pairs.** A value is an unevaluated
     sum `hi + lo` of two `long double`s, about 128 significant bits. It is built with
     error-free transformations: TwoSum (Knuth) and Dekker's product, with Veltkamp
     splitting at 2^32 + 1 for the 64-bit significand. The x87 has no FMA.
  2. **Rounding per type.** The `long double` result is the pair's rounded sum. `double`
     and `float` round that once more. Since the core's error is many orders of
     magnitude below their ulp, the second rounding stays under 1 ulp.
  3. **Algorithms:** table-driven argument reduction to a small interval, then a Taylor
     series with exact rational coefficients (`1/n!`, `1/(2n+1)`, …). No fitted
     (minimax) polynomials, so every constant can be recomputed and checked from its
     definition.
     - **Tables:** `2^(j/N)`, `log(c_j)`, `sin`/`cos` and `atan` at grid points.
     - **Trig reduction:** large arguments use Payne–Hanek reduction against a table of
       the bits of 2/π, long enough for the largest `long double` exponent, in 64-bit
       integer arithmetic. No `__int128`, as in D-015.
  4. The x87 control word must select 64-bit precision with round-to-nearest. This is
     Linux's initial state for a process. A test checks it.
  5. **Originality:** the algorithms are implemented from their published descriptions
     (Knuth TAOCP vol. 2 §4.2.2; Dekker 1971; Payne & Hanek 1983) and from C17 Annex F,
     not ported from any libm.
- **Test oracle:** `tests/sloplibc/gen/gen-math-transcendental.py`, a build-time Python
  tool using only the standard library's `decimal` (about 600 bits of precision, with
  π computed to the needed length).
  - **Per case:** the generator stores the two representable neighbours of the exact
    value in each type; for exact cases both are the same value.
  - **Cross-check:** it compares its results with the host glibc libm (through
    `ctypes`) and stops on a disagreement over 1 ulp, so a bug in the oracle is caught
    by a second, independent implementation.
  - **The generator is kept in the repository**, unlike the D-015/D-016 table
    generators. This oracle is our own arbitrary-precision code, so it must be
    reviewable and re-runnable. The data is still committed, and `make check` does not
    run Python against libm.
- **Outcome (2026-12-03):** all functions in scope are implemented and pass 16,962
  generated cases in all three types, on the host, under UBSan (both allocators) and in
  QEMU. Each function group was also checked by mutation: deliberately broken builds
  (too few series terms, missing table low parts, a narrow 2/pi window, wrong
  quadrant or parity, unscaled squares, a cancelling formula) must fail the table.
  - **Bugs found by the cases and fixed before commit:** `log` of the top binade
    (`ld_pow2(-16383)` out of range), `atan(LDBL_MAX)` (Veltkamp split overflow),
    `hypot(-0, 0)` (an abs helper that kept -0), and an argument-evaluation-order bug.
  - **Oracle bugs found by the glibc cross-check or exactness asserts:** decimal
    conversions rounding to the default 28-digit context (`scaleb`, unary minus), a
    float-seeded integer root, a non-representable "double" argument, loose error
    bounds near 1. A representability guard on every case input now stops the generator
    on the last kind.
  - **Limits:** a within-1-ulp table cannot see internal errors below about half an ulp
    (the pairs' low parts of some constants are not needed for faithful results). Speed
    was not a goal: 0.6-1.4 µs per call (STATUS.md).

## D-019 — slopinit architecture and Stage 3 scope

- **Date:** 2026-12-03 · **Status:** accepted (owner); readiness, `enable --now` and
  on-disk journal are superseded by D-045 (Stage 6 #7/#8). Socket activation, targets
  and cgroups remain deferred.
- **Problem:** Stage 2 is complete (#8, transcendental maths, D-018); Stage 3 starts
  now. Slopinit must be light and fast like runit but offer convenient
  service management and a journal like systemd, without systemd's monolithic scope or
  compatibility with any existing init system.
- **Choices:**
  - **Ordering:** Stage 3 starts after Stage 2 #8 completed.
  - **PID 1 does only PID-1 work and supervision:** mounts, console, environment, orphan
    reaping, `SIGCHLD`/`SIGTERM`/`SIGINT` through `signalfd` plus `poll` (no async signal
    handlers), service supervision, the control socket, bounded log forwarding and
    shutdown. It does not store the journal, manage devices, cgroups, D-Bus, targets,
    socket activation or networking.
  - **Separate tools:** `slopctl` is the control client. `sloplogd` is a separate journal
    daemon started and supervised as an ordinary service; `sloplog` queries it. If
    `sloplogd` is absent or dies, PID 1 keeps console logging and a bounded buffer, and
    never blocks.
  - **Units:** one `key = value` file per service. Definitions live in
    `/etc/slop/services/available/<name>.conf`; an enabled service has a symlink in
    `/etc/slop/services/enabled/<name>.conf` pointing at `../available/<name>.conf`.
    `slopctl enable/disable` creates or removes that symlink through PID 1, which validates
    the target. The format follows the SSI configuration convention.
  - **First-version scope:** `simple` and `oneshot` service types, `restart =
    no|on-failure|always` (`oneshot` accepts only `no`), `restart_delay`,
    `stop_timeout`, `start_timeout` (oneshot default 30 s, 0 disables), `after` and
    `requires`.
    `slopctl` offers `list`, `status`, `start`, `stop`, `restart`, `enable`, `disable`,
    `poweroff` and `reboot`. Readiness notification (`READY=1`) and `enable --now` are
    now Stage 6 #8 (D-045); socket activation and targets remain deferred.
  - **Journal:** a bounded in-memory ring (512 records, about 2 MiB) with service, stream, pid and
    timestamp. `sloplog` supports service filtering, the last N records and follow mode.
    On-disk persistence arrives with the Stage 6 root image and journal (D-045, D-046);
    the old "Stage 9" is today's Stage 10 after D-032. The wire protocol is
    line-oriented headers plus a raw payload; no binary structures are exposed to other
    components.
  - **Security:** control and journal sockets live under `/run/slop/`, mode 0600, owned
    by root. Services run as root until Stage 6 introduces users. No listener on the
    network.
- **Why:** supervision belongs in PID 1 because it already owns child reaping and
  shutdown; putting it in a second manager would add IPC and a failure mode without
  reducing PID 1's responsibilities. Moving the journal out keeps PID 1 small and makes
  the log store restartable and independently testable. Plain text units and protocols
  are easy to audit and fit the project's SSI conventions. `signalfd` avoids hand-written
  signal-return assembly and the usual handler races.
- **Consequences:** there is no systemd compatibility, no cgroups, no per-service
  supervisor processes and no persistent journal yet. A crashing `sloplogd` loses the
  current ring; only the bounded in-PID-1 buffer can be replayed after it returns.
  A service tree is stopped through its process group (`SIGTERM`, then `SIGKILL` after
  `stop_timeout`), not a cgroup.

## D-020 — Original newc writer replaces GNU cpio for initramfs images

- **Date:** 2026-12-03 · **Status:** accepted.
- **Problem:** Stage 3 needs an initramfs with directories, regular files, symlinks and a
  real `/dev/console` device node. Creating a device node on the build host needs root;
  GNU cpio cannot archive one that does not exist on disk. The Stage 1 review already
  required `/dev/console` in the initramfs (D-011).
- **Options:** keep GNU cpio and create device nodes on disk with root; generate a
  temporary archive with cpio and inject a device header; write an original newc writer.
- **Choice:** `scripts/mkcpio.py`, a build-time Python writer for the newc format. It
  walks the staging tree in bytewise sorted order, assigns inode numbers in that order,
  writes uid/gid 0 and mtimes from `SOURCE_DATE_EPOCH` (default 0), stores symlinks as
  links, and accepts `--device PATH:MODE:MAJOR:MINOR` for device nodes that never exist
  on the host. `--list` and `--extract` are used by the tests and skip device creation.
  `scripts/make-initramfs.sh` (single-binary test images) and
  `scripts/make-slopinit-initramfs.sh` (Stage 3 image) both use it.
- **Why:** the writer is small, reproducible, needs no privileges and supports exactly the
  newc features the kernel's initramfs reader accepts. It also removes the dependency on
  GNU cpio's archive quirks from the image path. `cpio` is still used by
  `scripts/tests/analyze-test.sh` to copy the tree into a scratch directory, so it stays a
  build-time dependency.
- **Evidence:** `scripts/tests/mkcpio-test.py` covers entries, modes, uid/gid, mtimes,
  symlink targets, virtual device nodes, extraction, bad/duplicate/unsafe device paths,
  truncated and bad-magic archives, determinism and reproducibility.
  `scripts/tests/slopinit-initramfs-test.py` checks the real Stage 3 archive (including
  `/dev/console` 5:1) and `scripts/tests/repro-test.sh` compares all eight archives.
- **Consequences:** `mkcpio.py` is now part of the build and must be changed with the newc
  format tests. Compression and ownership policy beyond uid/gid 0 remain deferred.

## D-021 — slopbox is a multi-call binary with a narrow first command set

- **Date:** 2026-12-03 · **Status:** accepted (owner started Stage 4 while Stage 3
  follow-ups remain open).
- **Problem:** Stage 4 needs the utility set from docs/VISION.md, but one binary per
  command would duplicate argument parsing, error formatting and dispatch, and the
  project has no shell yet.
- **Choice:** one `slopbox` binary. `slopbox CMD ARGS...` dispatches; a symlink named
  `CMD` pointing at `slopbox` invokes the same command. Each command is a separate
  source file returning an SSI exit code; shared helpers live in `slopbox/common.c`.
  The first increment implemented:
  - filesystem: `ls mkdir rmdir rm cp mv ln readlink stat touch chmod chown`
  - text: `echo cat head tail wc printf`
  - system information: `uname env date id whoami`
  Stage 4 #5 added the remaining VISION commands (`find grep sort ps kill df mount
  umount dmesg`) with the narrower semantics recorded in D-022. `cp` copies regular
  files only; `rm -r` implements recursion; `chown` accepts numeric IDs; `id`/`whoami`
  do not read a user database until Stage 6.
- **Why:** a multi-call binary keeps the image small, gives every command identical
  diagnostics and exit-code handling, and is what Slopsh invokes. The
  command split lets each command be tested and reviewed independently.
- **Consequences:** symlinks are part of the image contract and must be reproducible;
  dispatch by `argv[0]` has no PATH search. Unsupported options fail with status 2
  rather than being silently ignored. Numeric `chown` and `id` are deliberately
  narrower than POSIX until users exist.

## D-022 — Stage 4 #5 commands use narrow, documented subsets

- **Date:** 2026-12-03 · **Status:** accepted. Owner asked for the remaining Stage 4
  commands; the subsets below avoid a regex engine, a passwd database and a mount table
  parser that the project does not have yet.
- **Choice:**
  - `find` supports paths, `-name` (with `*` and `?` only), `-type f|d|l` and `-print`;
    it uses `lstat()` and never follows symlinks.
  - `grep` matches fixed strings only, with `-c -i -l -n -q -v` (ASCII case folding).
    A pattern containing the BRE metacharacters `^ $ . * [ \` is rejected with a
    diagnostic unless `-F` is given, so a regex-looking pattern cannot silently search
    for its literal text; `-E` is rejected. It returns 0 on a match, 1 on no match and
    2 on usage or I/O errors.
  - `sort` is stable, compares bytes by default, and supports `-n` (decimal numeric
    prefix, no exponent), `-r` and `-u`.
  - `ps` reads `/proc/PID/stat` and prints `PID PPID STAT COMMAND` using the kernel
    `comm`; `-e`, `-A` and `-a` are accepted as "all processes".
  - `kill` accepts numeric signals 0–64 and the usual uppercase names, including a
    `SIG` prefix; it does not accept negative process-group ids yet.
  - `df` uses `statfs(2)` for each path, reports 1K blocks (or `-h`), and uses the path
    as the filesystem name.
  - `mount` supports `-r`, `-w`, `-t`, `-o` and the common `ms_*` flags, including
    both the negative and positive forms (`noexec`/`exec`, `nosuid`/`suid`,
    `nodev`/`dev`, `sync`/`async`, `noatime`/`atime`, `nodiratime`/`diratime`) and
    `relatime`/`strictatime`; unrecognised `-o` tokens are passed as filesystem data.
    `umount` supports `-f` and `-l`. Neither reads `/etc/fstab` or lists mounts.
  - `dmesg` uses `klogctl()` (`syslog(2)`), strips the leading `<N>` priority marker
    from each line and supports `-c` to clear the ring after reading.
- **sloplibc additions:** `statfs`, `fstatfs`, `klogctl` and the `sys/statfs.h` /
  `sys/klog.h` headers, with the x86_64 layouts checked by static assertions.
- **Why:** these are the smallest useful implementations for the booted system and
  Slopsh's first scripts; the omitted features need components that arrive later
  (a regex engine, users, fstab/disk management).
- **Evidence:** `make check` (191 `slopbox-test` checks plus the guard unit test,
  `libc-test` host and UBSan runs), `make analyze` (86 sources) and the QEMU
  `run-test-slopinit` suite, which mounts and unmounts tmpfs and exercises every new
  command.
- **Consequences:** `grep` is not POSIX BRE/ERE; `sort -n` does not parse exponents;
  `ps` shows only the short command name; `kill` cannot signal a process group by a
  negative id; `df` does not resolve mount sources; `mount`/`umount` are privileged
  commands with host tests limited to usage errors.

## D-023 — Slopsh Phase 1 uses freestanding C and the Unix process interface

- **Date:** 2026-12-03 · **Status:** implemented; merged to `main` in PR #19 (2026-12-03).
- **Problem:** Ship the first shell without adding a runtime dependency or
  locking later extensions into a second parser.
- **Options:** `no_std` Rust offers stronger memory ownership for spans and
  structured values, but here it needs a Rust target, panic and allocation
  strategy, libc FFI or a second syscall layer, and ELF audit integration.
  Freestanding C17 already uses Slopinux's startup, allocator, path and process
  APIs with static linkage, strict compiler diagnostics and no new build tools.
  Both options could use the same Linux terminal and process interfaces.
- **Choice:** C17 for the bounded Phase 1 shell. Parse each input line into a
  simple command-list AST before evaluation. Keep word validation and expansion
  on one quote scanner, and pass argv directly to a separate process layer.
  Isolate terminal detection from language evaluation. Use ordinary argv,
  environment, streams and statuses for Slopbox interoperability.
- **Why:** Reuse the audited native toolchain and keep startup and process
  integration small. The syntax and execution layers can evolve independently
  as the language gains compound statements and structured values.
- **Consequences:** C requires explicit bounds and error checks. Phase 1 caps
  source lines, word count and expanded arguments; tests cover limits,
  representative scripts, malformed input, a PTY and real Slopbox dispatch in a
  booted image. `# slopsh-version: 1` is an optional language marker, matched
  case-insensitively with optional blanks and colon to avoid running a versioned
  script under unintended semantics. Invalid `exit` operands stop a non-interactive
  script and leave an interactive session running. Structured
  pipeline conversion and any Slopbox JSON schema are later phase work.

## D-024 — Text pipelines start concurrently with ordered redirections

- **Date:** 2026-12-03 · **Status:** implemented; merged to `main` in PR #20 (2026-12-03).
- **Problem:** Text pipelines need to stream without deadlock, preserve Unix
  descriptor ordering, and clean up even if a pipe or fork fails during setup.
- **Choice:** Keep a rolling pair of `O_CLOEXEC` data pipes and launch all
  stages before waiting. A private start pipe holds each child until setup
  succeeds. The parent releases one byte per stage atomically, or closes the
  pipe on failure so children exit without running a partial pipeline. No
  process-wide cleanup signals are needed. The last stage's status is reported.
- **Descriptors:** Connect the pipe first, then apply redirections in parse
  order. Isolate pipeline builtins in child processes. For a stand-alone
  builtin, save each changed descriptor and its close-on-exec flag and restore
  them after use. Shell syntax exposes descriptors 0–9; the script source and
  backups use private descriptors above that range via `F_DUPFD_CLOEXEC`.
  Output redirections create files with mode `0666` filtered through `umask`,
  matching conventional shells.
- **Errors:** Failure setting up a special builtin's redirections (`exit`,
  `export`, `unset`, `:`) stops a non-interactive shell with status 1. An
  interactive shell reports it and continues. Descriptor restoration exits only
  if a standard descriptor or its original flags cannot be restored; diagnostics
  use the saved stderr when available. Backup-close errors and nonstandard
  descriptor restoration errors are reported as status 1 without forcing exit.
- **Consequences:** Parent pipe descriptor use is bounded, independent of
  stage count. Setup needs two extra descriptors for the start pipe.
  A setup failure produces status 1; redirection failure during a running
  pipeline affects that stage. Process groups, terminal handoff and `pipefail`
  are out of scope for this increment.

## D-025 — `console = interactive` units and the `make run-slopsh` image

- **Date:** 2026-12-03 · **Status:** implemented.
- **Problem:** The owner asked for `make run-slopsh`: boot Slopinux into an
  interactive Slopsh. slopinit gave every service `/dev/null` as stdin and journal
  pipes as stdout/stderr, so no service could talk to a person on the console.
- **Options:** (a) Slopsh as `/init`: no mounts, no reaping, and exiting the shell
  panics the kernel. (b) A getty/login program: Stage 6 work, not needed to get a
  prompt. (c) A slopinit unit setting that hands a service the console.
- **Choice:** (c). `console` accepts `interactive` besides `yes`/`no`, for `simple`
  units only (boot waits for a oneshot, so an interactive oneshot would hold PID 1).
  The child, already a new session leader, opens the tty behind the console
  (`/sys/class/tty/console/active`, falling back to `/dev/console`) without
  `O_NOCTTY` and uses it for fds 0–2; Linux never makes `/dev/console` itself a
  controlling terminal. PID 1 keeps opening the console with `O_NOCTTY`, so
  terminal signals reach only the service's session. Output is not journaled.
  `config/slop/services-shell` enables `logger` and a `shell` unit
  (`/bin/slopsh`, `restart = always`, `restart_delay = 1`); `make run-slopsh` boots
  it interactively, and `run-test-slopsh` drives the same image through the serial
  console from `scripts/tests/slopsh-console-test.py`.
- **Consequences:** Ctrl-C at the prompt ends the shell along with the foreground
  command (Phase 1 Slopsh has no signal handling, see SLOPSH.md); slopinit starts a
  fresh shell after one second, so the session recovers. `exit` and Ctrl-D also
  give a fresh prompt; `slopctl poweroff` (or QEMU's Ctrl-A X) ends the VM. The
  shell runs as root, like every unit (per-service users are later work).
  *Update 2026-12-04 (D-030):* Slopsh now has job control, so Ctrl-C ends only the
  foreground command and the shell keeps running; the `shell` unit sets
  `stop_timeout = 1` because an interactive shell ignores SIGTERM.

## D-026 — Stage 5 covers Slopsh Phases 1, 2 and 5; Phases 3, 4 and 6 move to Stage 10

- **Date:** 2026-12-03 · **Status:** accepted by the owner.
- **Problem:** The ROADMAP rule requires measurable acceptance criteria before a stage can
  be called complete, and Stage 5 had none. Its six Slopsh phases span a full Unix shell,
  a typed scripting language, structured pipelines and Slopbox structured output; holding
  Stages 6–9 until all six are done delays login, packages and networking for features
  none of them needs.
- **Options:** (a) all six phases close Stage 5; (b) Phases 1–2 only; (c) Phases 1, 2
  and 5: a complete Unix shell with interactive editing.
- **Choice:** (c), chosen by the owner. Phases 3, 4 and 6 form Stage 10, keeping their
  phase numbers; its criteria are written before it starts. The owner also decided that
  `make run` boots to a Slopsh prompt at the end of Stage 5 (VISION.md success criterion
  1), and that correctness is measured against SLOPSH.md plus a tested list of POSIX
  shell behaviours with documented deviations, not full POSIX conformance.
- **Consequences:** The Stage 5 criteria and work items are in ROADMAP.md. A system
  built through Stage 9 has a Unix-style shell with no typed values or `|>`; `slopbox
  ps --json` and the other structured-output work wait for Stage 10 unless the owner
  moves it forward.

## D-027 — Slopsh command substitution, globbing and multiline input

- **Date:** 2026-12-03 · **Status:** implemented (Stage 5 #4).
- **Problem:** Phase 2 needs `$(...)`, pathname expansion, `&&`/`||` and commands
  spanning lines, without giving up Slopsh's rule that expanded text is never
  re-parsed or split (D-023), and with bounded memory.
- **Choices:**
  - **Input:** read physical lines until the parser stops reporting an
    *incomplete* error (open quote, trailing `\`, `|`, `&&`, `||`, open `$(`),
    then parse and run the whole command. Per-line 16 KiB and per-command 64 KiB
    limits; the AST limits stay as in Phase 1. A syntax error discards the whole
    command. Errors point at the opening quote or `$(` when the input ends.
  - **`$(...)`:** the body is validated by parsing it as a nested list (no
    parenthesis counting), at most 16 levels deep; each validation borrows a
    heap AST. At expansion time the body runs in a fork with stdout on a pipe,
    and the parent reads the output into the command's argument space. Trailing
    newlines are removed. Output with a NUL byte or over the argument space fails
    the command (status 1). Rejecting NUL is chosen over silently dropping it.
    The output is never split or globbed. An empty substitution is still one
    (empty) argument, consistent with "one lexical word, one argument". Backquotes
    are rejected: their escaping rules are error-prone and `$(...)` covers them.
    `$((` is rejected until arithmetic is designed.
  - **Globbing:** only the unquoted `*`, `?`, `[` written in the script are
    pattern characters; expansion results and quoted text are escaped in a
    parallel pattern buffer. This keeps the no-re-parsing rule while giving the
    usual `*.c` behaviour. A pattern matching nothing stays literal (POSIX), not
    an error, so POSIX-style scripts keep working. `.` and `..` are never results,
    even for `.*`, so `rm -r .*` cannot reach the parent directory. Matching is
    byte-wise (no locale). Results are sorted by full path in byte order (insertion
    sort; at most 4,096 arguments per command). The directory walk loops over
    literal components and recurses only for wildcard ones, with no per-call
    buffers, so deep patterns do not exhaust the stack. Assignment values and redirection
    operands are not globbed, which POSIX permits and avoids ambiguous redirects.
  - **`&&`/`||`:** a connector on each pipeline in the flat AST; equal precedence,
    left to right.
- **Consequences:** `$(...)` costs a fork per substitution. Scripts relying on
  field splitting of `$(cmd)` (`for f in $(ls)`) must be written differently once
  loops exist; that deviation goes into the POSIX table (Stage 5 #7).

## D-028 — Slopsh compound commands, functions and here-documents

- **Date:** 2026-12-03 · **Status:** implemented (Stage 5 #5).
- **Problem:** Compound commands nest lists inside commands, which the flat
  Phase 1 arrays cannot represent; functions must outlive the input line that
  defined them; here-document bodies come after the command that uses them.
- **Choices:**
  - **Syntax tree in an arena, owned by a reference-counted source.** Each
    complete command is copied into a `sh_source` and parsed into that source's
    arena. Nodes point into the text, as before. Defining a function takes a
    reference to its source, and each running call takes another, so a body
    stays valid if the function is redefined (even by itself) while it runs. No
    function body is copied or re-parsed. Options rejected: copying the
    definition's text and re-parsing it (breaks bodies whose here-document lines
    follow the closing brace, and parses twice); deep-copying the tree.
  - **Grammar:** reserved words are recognised only unquoted, as whole words, in
    command position; every list stops at `)`, `;;`, NUL or a closing reserved
    word, and the caller checks that it is the one expected. Missing closing
    words at the end of input are *incomplete*, so the multiline reader of D-027
    keeps reading. Limits: 100 nested compound commands in the text, 256
    pipeline stages, 256 nested function calls.
  - **Stack budget (corrected after the PR #25 review).** The first version
    claimed these limits fit a 1 MiB stack; they did not: recursion through
    nested bodies multiplies them (97 nested loops × recursion crashed an 8 MiB
    stack). Now one run-time budget, 1,000 levels, counts compound commands and
    function calls being executed together. Large scratch arrays (parser word and
    redirection lists, `for`/`case` words, the variable-name buffer of `$NAME`,
    pipeline stage arrays) were moved to the heap or out of the recursive path,
    leaving about 400 bytes per level, so the budget uses under half of a 1 MiB
    stack. Reaching a depth limit prints an error and abandons the whole
    top-level command (status 1), including enclosing loops, which would
    otherwise keep running; the next top-level command runs normally. Tests
    recurse through 97 nested loops and ifs under a 1 MiB stack.
  - **Here-documents:** a `<<` operand queues the redirection; the next newline
    token reads the bodies in order. Bodies with an unquoted delimiter are
    validated when read (backquotes, unterminated `$(`), expanded each time the
    redirection is applied, and written to an anonymous `memfd_create` file
    before being placed on the descriptor. A pipe would need a writer process
    (and reaping it) for bodies larger than the pipe buffer; a temporary file
    needs a writable directory. `memfd_create` needs Linux 3.17 with
    `CONFIG_MEMFD_CREATE`, which a project-built kernel must keep (D-010).
    A here-document started inside `$(...)` must have its body inside it too;
    POSIX lets the body follow the enclosing command, but Slopsh rejects that
    form (a syntax error) instead of handing the pending body to the outer
    parser. It goes into the POSIX deviation table (Stage 5 #7).
  - **Functions and builtins:** lookup order special builtins (`:`, `break`,
    `continue`, `exit`, `export`, `return`, `unset`), functions, regular
    builtins (`cd`, `local`), `PATH` (POSIX 2.9.1). Special builtins cannot be
    redefined. `local` is dynamic scoping with saved and restored value and
    export state per call frame. `break`/`continue`/`return` set flags on the
    shell state that every list checks; function calls, subshells and pipeline
    stages start with no enclosing loop.
  - **`cd` is physical:** `PWD` is `getcwd()` after `chdir`; there is no logical
    `-L` mode and no `CDPATH`. This avoids tracking `..` through symbolic links;
    it is listed for the POSIX deviation table (Stage 5 #7).
  - **`case` patterns follow D-027:** expansion results in a pattern are literal,
    unlike POSIX; also for the deviation table.
- **Consequences:** Expanded words for `for` and function arguments are copied
  out of the shared argument buffer before the body runs. GCC `-fanalyzer`
  cannot follow a `local` save record into the caller's frame list; `save_variable`
  carries a local `-Wanalyzer-malloc-leak` exemption (STATUS.md). Slopbox has no
  `true`, `false` or `test`, so conditions use other commands until those exist
  (resolved by D-029: Slopsh builtins).

## D-029 — `true`, `false` and `test`/`[` are Slopsh builtins first

- **Date:** 2026-12-04 · **Status:** decided by the owner (with the second developer);
  implemented (Stage 5 #12).
- **Problem:** Shell conditions (`if`, `while`, `&&`) need `true`, `false` and
  `test`/`[`. Neither Slopsh nor Slopbox provides them (D-028 consequences).
- **Options:** Slopbox commands only; Slopsh builtins only; both.
- **Choice:** Slopsh provides them as regular builtins now. They may also be added to
  Slopbox later if something outside the shell needs them as programs (for example a
  unit's `exec` line or a program calling `execve`). The idea of having the same
  command both in the shell and in the multi-call binary follows the owner's
  reference to BusyBox's design; no code is taken from BusyBox (AGENTS.md §3).
- **Why:** Conditions are evaluated constantly in scripts, so a builtin avoids a
  fork and exec for each one, and Slopsh scripts keep working when Slopbox is
  absent. Nothing outside the shell needs them yet.
- **Consequences:** `test`/`[` follows the POSIX `test` utility specification
  (XCU, argument-count rules); the supported operators and any deviations go into
  SLOPSH.md and the POSIX table of Stage 5 #7. Deviations so far: more than four
  arguments (`-a`, `-o`, nested parentheses; obsolescent in POSIX) is a usage error;
  a regular builtin is used without first searching `PATH`; and `-r`/`-w`/`-x` check
  the real user and group IDs with `access(2)` (added to sloplibc for this), where
  POSIX asks for the effective IDs. The results differ only in a set-ID program, and
  Slopinux has none yet; `faccessat2(AT_EACCESS)` would switch to the effective IDs.
  Integers with leading or trailing blanks are a usage error (POSIX does not require
  accepting them, though many shells do). If a Slopbox version is added later,
  both implementations must give the same results, checked by shared test cases.

## D-030 — Slopsh signals, traps and job control without signal handlers

- **Date:** 2026-12-04 · **Status:** implemented (Stage 5 #6).
- **Problem:** `trap`, Ctrl-C at the prompt and job control (`&`, `jobs`, `fg`,
  `bg`, Ctrl-Z) need the shell to react to signals, and sloplibc deliberately has no
  asynchronous signal handlers (D-019: components block signals and read them from a
  `signalfd`). Job control also needs terminal process groups and terminal modes,
  which sloplibc did not have.
- **Choices:**
  - **No handlers: a signalfd read at safe points.** Slopsh blocks every signal it
    handles and reads them from a `signalfd` after each pipeline, while waiting at the
    prompt (`poll` on stdin and the descriptor) and inside `wait`. This is exactly when
    POSIX says traps run: a signal that arrives while a foreground command runs is
    acted on after it completes, and `wait` returns 128 + the signal, after which the
    trap runs. Rejected: handlers that set a flag (need a `sigaction` with a restorer
    trampoline and `EINTR` handling at every blocking call; against D-019).
    Blocked: SIGCHLD whenever the descriptor exists (so `wait` cannot miss an exit:
    it creates the descriptor before its first check); each trapped signal; in an
    interactive shell also SIGINT, SIGQUIT, SIGTERM, SIGTSTP, SIGTTIN and SIGTTOU,
    which it ignores unless trapped (POSIX), SIGINT cancelling the input or the
    running command. A script creates the descriptor only when `trap` or `wait`
    needs it, so a script without them costs no extra descriptor or system call.
  - **Children.** `sh_fork` blocks all signals around `fork`; the child drops the trap
    actions (ignored signals stay ignored), restores the signal mask Slopsh started
    with, and only then can receive anything. So a background job of a script
    already ignores SIGINT/SIGQUIT (POSIX: asynchronous lists without job control)
    before any signal reaches it, and stdin is `/dev/null` before its redirections.
    `execve` always gets the startup mask. A subshell or background list runs an
    EXIT trap it set itself.
  - **SIGCHLD keeps its default disposition** (corrected after the PR #28 review).
    With `SIG_IGN` the kernel reaps children itself and `waitpid` fails, so the shell
    could report no status and `wait` hung. `trap '' CHLD` is only recorded, and a
    SIGCHLD ignored when Slopsh starts is reset to the default (unlike the POSIX rule
    for other signals ignored on entry; for the deviation table). SIGCHLD that arrives
    while the CHLD action runs is discarded: the action's own commands would
    otherwise queue it again forever. Each child of the shell outside the action
    still runs the action once (an external `printf` in a script is such a child).
    Since the action's foreground commands are reaped before it returns, the shell
    checks its job table before and after the action: if a background job ended or
    stopped meanwhile, the action runs once more instead of losing that SIGCHLD.
  - **`trap '' SIG` uses `SIG_IGN`**, so started commands inherit it, as POSIX
    requires. This needs a real disposition change, so sloplibc gained `sigaction`,
    **limited to `SIG_DFL` and `SIG_IGN`**: a function handler or `sa_flags` is
    refused with `EINVAL`, keeping D-019's rule while still letting programs ignore
    or restore signals. Signals ignored when a non-interactive shell starts cannot
    be trapped or reset (POSIX; silently left alone).
  - **Job control** is on when the shell is interactive and its process group owns
    the terminal (otherwise it says "no job control" and runs without it). The shell
    keeps a duplicate of the terminal above fd 9, leads its own process group, and
    gives each job (a pipeline's stages share one group) its own group; the parent
    and child both call `setpgid` and, for a foreground job, `tcsetpgrp` (the child
    has SIGTTOU blocked at that point). The foreground job is waited for with
    `waitpid(-pgid, WUNTRACED)`; when it stops, the shell takes the terminal back,
    saves the job's terminal modes and restores its own (`tcgetattr`/`tcsetattr`,
    added to sloplibc with `tcgetpgrp`/`tcsetpgrp`/`getpgrp`); `fg` reapplies the
    job's modes. A foreground job killed by SIGINT abandons the rest of the
    top-level command, as Ctrl-C in the shell itself does.
  - **Jobs** are tracked per process (running, stopped, done), and Slopsh only ever
    waits for pids it started, never `waitpid(-1)`, so it cannot reap a pipeline
    stage or command substitution that another part of the shell waits for.
    `LIST &` runs the and-or list in a forked shell (a lone simple command is
    executed by that child directly, so `$!` is the command); the job table is
    bounded to 1,024 entries by forgetting the oldest finished jobs. The job's
    record is allocated before the fork, so when 1,024 jobs are unfinished (or memory
    runs out) `&` fails with status 1 and starts nothing, rather than leaving a
    process the shell could never wait for (PR #28 review). Command
    substitutions are not jobs and stay in the shell's process group.
  - **Formats** follow POSIX `jobs`: `[N] C STATE COMMAND` with `+`/`-`/space for
    the current/previous job and states `Running`, `Stopped (SIGTSTP)` (the stopping
    signal), `Done`, `Done(N)` and `Terminated (SIGNAME)`; `&` in an interactive
    shell prints `[N] PID`; finished jobs are reported before the next prompt.
- **Consequences / deviations** (for the POSIX table, Stage 5 #7): no `kill`
  builtin, so `kill %1` is not available (Slopbox `kill` takes pids; `kill -- -PGID`
  is not supported either); `jobs` in a subshell or pipeline lists nothing (the
  table is not inherited); `trap -p` and trap listing inside `$(...)` are not
  supported; no SIGHUP is sent to jobs when the shell exits (the kernel sends
  SIGHUP and SIGCONT to stopped jobs whose group becomes orphaned); `wait` does
  not return for a stopped job. Typing Ctrl-C in the moment between starting a
  command and handing it the terminal reaches the shell instead (it then abandons
  the rest of the line once the command ends); every shell has this window. An
  interactive shell ignores SIGTERM, so the `shell` unit sets `stop_timeout = 1`
  (D-025 update).

## D-031 — `"$@"` and `$*` without field splitting

- **Date:** 2026-12-04 · **Status:** implemented (Stage 5 #7).
- **Problem:** `"$@"` (pass every positional parameter on as its own argument) is
  the usual way to write wrappers, and it was a syntax error. Slopsh has no field
  splitting (D-027), where POSIX defines `$@` and `$*` partly through it.
- **Options:** list it as a deviation (leaves the most common wrapper idiom
  unusable); add field splitting (reverses D-027); expand `$@` into separate fields
  directly, without splitting anything else (chosen).
- **Choice:**
  - Where arguments are produced (simple commands, `for` words), `$@` ends the
    current field after each parameter; text before and after joins the first and
    last fields. Unquoted `$*` behaves the same, since without splitting the only
    difference POSIX makes is the split. `"$*"` is one field joined with spaces
    (Slopsh has no `IFS`).
  - A word made only of `$@` (quoted or not) gives no field when there are no
    parameters; any other part, including `''` or `""`, keeps one field. An empty
    parameter is an empty field, unquoted too, since Slopsh never deletes empty
    fields (D-027); POSIX deletes it from unquoted `$@`.
  - Where a single string is needed (assignments, redirection targets, `case`
    words, here-documents) both join with spaces.
  - A word that `$@` turns into several fields is not globbed: the fields are
    data (D-027), and globbing each piece would let the pattern characters
    written next to `$@` apply to only some of them.
- **Consequences:** the expansion keeps one contiguous buffer with `'\0'` field
  boundaries, so no extra allocation. The POSIX table in SLOPSH.md lists the
  remaining deviations with their reasons (acceptance criterion 4).

## D-032 — Missing POSIX features join Stage 5; a stabilisation stage before packaging

- **Date:** 2026-12-04 · **Status:** decided by the owner.
- **Problem:** The POSIX table of Stage 5 #7 showed that Slopsh lacks features
  ordinary scripts use (prefix assignments, `set`, `shift`, `eval`, `exec`, `.`,
  `readonly`, `${...}` operators, `$((...))`, tilde expansion, `read`), outside the
  Stage 5 criteria agreed on 2026-12-03. Bugs and known issues also accumulate in
  STATUS.md with no stage that is responsible for them.
- **Choice (owner):**
  - Stage 5 gains work item **#13** for these features, done next, and acceptance
    criterion 10 in ROADMAP.md, so Stage 5 is not complete without them.
  - A new **Stage 7 — Stabilisation** is dedicated to fixing bugs and known issues,
    between System management and packaging. Its proposed criteria are in
    ROADMAP.md and are confirmed with the owner before the stage starts.
  - The later stages move up by one: sloppkg and slopcrypto 7 → 8, Networking
    8 → 9, Complete distribution 9 → 10, Structured Slopsh 10 → 11. Earlier
    DECISIONS.md entries keep the numbers they were written with (D-026 says
    Stage 10 for Structured Slopsh, now Stage 11); current docs use the new ones.
- **Consequences:** the first PR of #13 needs a plan for splitting the features
  into reviewable pieces. A bug that blocks the work at hand is still fixed in that
  work; Stage 7 is for the rest.

## D-033 — Stage 5 #13 is delivered in six PRs; `set` supports every POSIX option

- **Date:** 2026-12-04 · **Status:** decided by the owner.
- **Problem:** D-032 asked for an agreed split of work item #13 before it starts, and
  the scope of `set` (criterion 10 needs only `set --`) was open.
- **Options for `set`:** only `--` and listing; `--`, listing and `-e -u -x -f`; every
  POSIX option.
- **Choice (owner):** every POSIX `set` option (`-a -b -C -e -f -h -m -n -u -v -x` and
  their `-o` names, `+` forms, `set -o`/`set +o` listing, and `$-`). The work is
  split into PRs, each with docs, success and error-path tests and a STATUS update,
  in this order:
  1. prefix assignments (`x=1 cmd`), `readonly`, `exec`, `command` — first, because
     `readonly` changes every path that sets a variable;
  2. `set --` and variable listing, `shift`, `eval`, `.`, `times` (with a sloplibc
     `times` wrapper);
  3. the `set` options and `$-`;
  4. `${...}` operators and tilde expansion;
  5. arithmetic `$((...))`;
  6. `read`, `umask`, `getopts`, the QEMU self-test script of criterion 10, and the
     final move of every #13 row from the deviation list into the POSIX table.
- **Consequences:** until PR 3 lands, `set` with an option is a usage error (status 2),
  documented as unfinished in SLOPSH.md and STATUS.md. Technical choices inside each
  PR (such as how `read` splits fields without `IFS`, D-027) get their own entries.

## D-034 — Prefix assignments, `readonly`, `exec` and `command` in Slopsh

- **Date:** 2026-12-04 · **Status:** accepted (agent; Stage 5 #13, PR 1 of D-033).
- **Problem:** XCU 2.9.1 leaves open whether prefix assignments to a function
  persist or are exported, and how they combine with `local`; `readonly` needs a
  place in a variable model that keeps shell variables in a list and exported
  ones only in `environ`; `exec` and `command` change descriptors and the lookup
  order that the evaluator owns.
- **Choices:**
  - *Prefix assignments* are expanded after the redirections (XCU order). For a
    program they are set in the forked child just before `execve`, so the shell
    never changes; for a function or regular builtin they are saved in a frame
    like `local`'s, set exported, and restored afterwards (as bash does); for a
    special builtin they stay in the shell. Reusing the `local` save/restore code
    keeps one mechanism for every temporary variable.
  - *`readonly`* is a separate list of names, so a name can be readonly while
    unset. `sh_setvar`/`sh_unsetvar` refuse readonly names; only restoring a saved
    frame bypasses the check and drops the mark (the readonly variable was the
    temporary one). Prefix assignments are checked by their literal names before
    anything runs, so a readonly error never starts a program or forks.
  - *Assigning a readonly variable* ends a non-interactive shell (XCU 2.8.1); other
    builtin failures on readonly names keep the existing Phase 1 deviation (status
    1 or 2, script continues). Ending the script protects whatever relied on the
    value; a builtin's failure is visible in `$?`.
  - *`exec` with a command* runs through the same temporary path as a regular
    builtin: redirections saved and assignments framed. On success the backups
    (close-on-exec) vanish with the shell; on failure an interactive shell gets its
    descriptors, variables and signal mask back. `exec` without a command applies
    redirections without saving them.
  - *`command`* is resolved in the evaluator, not as a builtin body, because it
    re-enters the lookup (skipping functions, demoting special builtins) and must
    still honour prefix assignments and redirections. `-v`/`-V` share a
    `sh_find_program` that mirrors the `execve` search without executing.
- **Consequences:** `export NAME` of an unset readonly name is an error (no
  exported-but-unset variables). The `set` options of D-033 PR 3 will add `-a`
  (allexport) on top of `sh_setvar`.

## D-035 — `set` operands, `shift`, `eval`, `.` and `times` in Slopsh

- **Date:** 2026-12-04 · **Status:** accepted (agent; Stage 5 #13, PR 2 of D-033).
- **Problem:** `set --` needs storage for positional parameters that outlives the
  argument buffer; `.` must read a file command by command like a script while a
  command is running; XCU leaves some error handling to the shell.
- **Choices:**
  - *Positional parameters set by `set`* are one allocation (pointers and text)
    owned by `positional_block`. A function call saves the caller's block and frees
    its own on return, so `set` inside a function never leaks or changes the
    caller's parameters. `shift` only moves the pointer.
  - *`.` reuses the script reader* (moved from `main.c` to `input.c`): the static
    line and command buffers are safe to share, because each complete command is
    copied into its own source before it runs. Only the top-level reader prompts or
    handles Ctrl-C. Nesting is limited to 64 files (each holds a descriptor) and by
    the existing 1,000-level execution depth.
  - *A syntax error in `eval` or a `.` file* ends a non-interactive shell with
    status 2, as at top level and as XCU 2.8.1 requires; an interactive shell
    reports it and returns 2. Lookup and usage errors (`.` file not found, `shift`
    past the end) keep the Phase 1 deviation: status 1 or 2 and the script goes on.
  - *`.` searches `PATH` only* for a name without `/` (no fallback to the current
    directory, as XCU specifies), for a readable regular file, and takes exactly one
    operand: `. FILE ARG...` is not POSIX and is a usage error. `return` ends the
    file, also from inside a function's caller chain only at the file's own level.
  - *`times`* uses sloplibc's new `times()` and prints POSIX's `%dm%fs` format with
    integer arithmetic: Linux x86_64 counts 100 ticks a second (`USER_HZ`, a fixed
    kernel ABI), so the six decimals are exact.
  - *`set` options* are a usage error naming the option until D-033 PR 3.
- **Consequences:** `set` lists variables sorted by byte value (C locale) and
  leaves out inherited names that are not valid shell names, so the listing can
  always be read back.

## D-036 — Slopsh shell options (`set -e`, `-u`, `-x`, … and `-o` names)

- **Date:** 2026-12-04 · **Status:** accepted (agent; Stage 5 #13, PR 3 of D-033).
- **Problem:** the owner asked for every POSIX `set` option (D-033). Several touch
  the whole shell (`-e`, `-u`, `-x`), some depend on features Slopsh does not have
  yet (`vi` needs the line editor of Stage 5 #8, `nolog` needs history, `-h` a
  command-location memory), and the XCU rules for `-e` are subtle.
- **Choices:**
  - *Storage:* one process-wide bit set (`sh_options`); forks copy it, which is the
    subshell inheritance XCU requires. Job control keeps its own state and mirrors
    `monitor` into the set.
  - *`-e`:* checked once per pipeline, where it ran. A counter marks where -e is
    ignored (conditions of `if`/`while`/`until`, `!` pipelines, and-or members
    before the last) and is inherited by everything run there, function bodies
    included. A compound command other than a subshell never triggers on its own
    status, because the commands inside it were already checked; a function call
    is a simple command and does.
  - *`-u`:* an unset variable, positional parameter or `$!` is an expansion error
    that ends a non-interactive shell (XCU 2.8.1). Words that Slopsh expands in a
    program's own process (its redirections, here-documents and prefix
    assignments) fail only that command; moving those expansions into the shell
    would change the D-034 order for a rare case. With `-e` the failure still ends
    the script.
  - *`-x`:* the trace is written when the prefix assignments are expanded, the one
    point every simple command passes after expansion; words are quoted with the
    `set` listing's rules. `PS4` is used without expansion: parameter expansion of
    arbitrary text is not available outside a word.
  - *`-C`:* `>` creates new files with `O_EXCL` and accepts an existing file only
    if it is not regular (`/dev/null`); `>|` was added to override it.
  - *`-b`:* a job's end is reported while the shell waits at the prompt (on
    SIGCHLD), then the prompt is shown again; while a command runs, reports wait
    for the next prompt as before.
  - *`ignoreeof`:* ten consecutive end-of-files still leave, so a terminal that has
    gone away cannot make the shell spin.
  - *Deferred or without effect:* `set -o vi` is refused until Stage 5 #8 (turning
    it off is accepted); `nolog` and `-h` are accepted and have no effect, because
    there is no history and no remembered command locations; PATH is searched on
    every call.
  - *Invocation:* `slopsh` takes the same letters and `-o` names before `-c` or the
    script, so `#!/bin/slopsh -e` works; `-i` and `-s` are not supported.
- **Consequences:** `pipefail` (POSIX.1-2024) is included. Each deferred piece is
  listed in SLOPSH.md's deviations.

## D-037 — `${...}` parameter operators and tilde expansion in Slopsh

- **Date:** 2026-12-04 · **Status:** accepted (agent; Stage 5 #13, PR 4 of D-033).
- **Problem:** XCU 2.6.2 operators and 2.6.1 tilde expansion must fit Slopsh's
  existing rules: no field splitting and expansion results that are never
  patterns (D-027), bytes as characters (D-014), and one scanner that both
  validates and expands a word.
- **Choices:**
  - *One scanner:* the word walker gained modes: a brace word ends at an unquoted
    `}` and may hold blanks and newlines; inside double quotes (or a
    here-document) the word of `-`, `=`, `?` and `+` is quoted too and `'` is an
    ordinary character, while a `%`/`#` pattern keeps its own quoting, as XCU
    specifies. Only the word that is needed is expanded. The operator code lives
    in `param.c`, tilde expansion in `tilde.c`, sharing a private header.
  - *Patterns:* `%`, `%%`, `#`, `##` use the glob matcher on bytes. As everywhere
    in Slopsh, pattern characters act only where written in the script: `${f#$p}`
    takes `$p` literally (POSIX would treat its `*` as a pattern). The search is
    quadratic in the value's length in the worst case; values are bounded by the
    131,072-byte argument space.
  - *Errors:* `${x?msg}` and `${1=x}` (only variables can be assigned) are
    expansion errors that end a non-interactive shell; assigning a readonly
    variable through `${x=...}` is reported as such. `set -u` does not apply to
    `-`, `=`, `?`, `+` and does to `#`, `%` and `${#x}`. `${#@}` and `${#*}` give
    `$#`.
  - *Tilde expansion* happens at the start of a word, of a brace word, and in real
    assignments (prefix and assignment-only, not `export NAME=~`) after `=` and
    each unquoted `:`. `~` is `HOME`; `~NAME` is read from `/etc/passwd` (at most
    1 MiB, no NSS, as Slopinux has no other account database yet). An unset HOME
    or unknown user leaves the word as written; a quoted `~` or prefix is never
    expanded. The result is literal.
  - Inside double quotes, `"${x:-~/a}"` is not tilde-expanded (the word is
    quoted), as in dash.

## D-038 — Arithmetic expansion `$((...))` in Slopsh

- **Date:** 2026-12-04 · **Status:** accepted (agent; Stage 5 #13, PR 5 of D-033).
- **Problem:** XCU 2.6.4 leaves the integer width, overflow, `++`/`--` and the
  `$((` versus `$( (` ambiguity to the shell, and C's own rules make overflow and
  some shifts undefined behaviour, which Slopsh must never execute.
- **Choices:**
  - *Signed 64-bit (`long`)*, the C type XCU names. Constants are decimal, octal
    (leading `0`) and hexadecimal (`0x`); a constant that does not fit is an error.
  - *Errors instead of wrapping:* overflow of `+ - * / << unary-`, division or
    remainder by zero and shift counts outside 0..63 are expansion errors (a
    script ends with status 1; an interactive command fails). Silent wrap-around
    hides bugs, and C leaves it undefined. `LONG_MIN % -1` is defined as 0; `>>`
    keeps the sign. The checks use the compiler's overflow built-ins, which need
    no runtime library (the ELF audit passes).
  - *Operators:* everything XCU lists, by C precedence, with `&&`, `||` and `?:`
    short-circuiting (the branch not taken is parsed but neither evaluated nor
    allowed to fail). `++`, `--` (optional in XCU) and the comma operator are
    errors, so `x--1` cannot mean two different things.
  - *Variables* named without `$` must hold an integer constant with an optional
    sign and blanks around it; unset or empty is 0, or an error under `set -u`.
    Assignments go through `sh_setvar` (readonly, `set -a`).
  - *Expansion first:* the text up to the matching `))` (parentheses counted) is
    expanded as in double quotes, then evaluated. `$((` always starts arithmetic;
    a command substitution that starts with a subshell needs a space: `$( (cmd) )`.
  - Nesting is limited to 200 levels of parentheses and operators, so a hostile
    expression cannot exhaust the stack.

## D-039 — `read`, `umask` and `getopts` in Slopsh; Stage 5 #13 closes

- **Date:** 2026-12-04 · **Status:** accepted (agent; Stage 5 #13, PR 6 of D-033;
  the `read` splitting rule was approved by the owner on 2026-12-04).
- **Problem:** these utilities change the shell itself, so they must be builtins.
  `read` normally splits with `IFS`, which Slopsh does not have (D-027).
- **Choices:**
  - *`read [-r] [-d DELIM] NAME...`* splits at unprotected spaces, tabs and
    newlines; each NAME but the last gets one field and the last gets the rest of
    the line without trailing blanks (owner's choice). It reads one byte at a time
    so a later command still sees the rest of its input, accepts lines up to 1 MiB,
    drops NUL bytes, and in an interactive shell waits like the prompt, so Ctrl-C
    cancels it (status 130). Status 1 at end of file, 2 on an error. `-d` is from
    POSIX.1-2024; `-p` and the other bash options are not provided.
  - *`umask [-S] [MASK]`* accepts octal masks up to 0777 and chmod-style symbolic
    modes applied to the complement of the mask (`u=rwx,g=rx,o=`, `g+w`, `o=u`;
    `s` and `t` have no mask bits); `-S` prints the symbolic form.
  - *`getopts`* keeps its position inside grouped options (`-abc`) in shell
    state tied to the OPTIND value it last set; setting OPTIND (to 1 or any other
    value) starts over at that word. The shell sets `OPTIND=1` at start-up (XCU), so
    `set` lists it.
  - *Criterion 10:* `tests/slopsh/posix.sl` is installed as `/bin/slopsh-posix` in
    the slopinit images; slopinit's self-test runs it through its `#!/bin/slopsh -eu`
    line and compares one output line that covers `set --`, `shift`, `eval`, a
    prefix assignment, `${x:-default}`, `$((...))` and the other #13 features. The
    host suite runs the same script and expects the same line.
- **Consequences:** every feature of Stage 5 #13 is implemented. What XCU lists and
  Slopsh still lacks (backquotes, `<>`, descriptors above 9, `alias`, `kill`,
  `type`, `pwd`, `echo` as builtins, `PPID`, `LINENO`, `IFS`, `PS1`, `PS2`, `ENV`,
  `-i`, `-s`) stays outside #13; the owner can add any of it later.

## D-040 — Slopsh prompt editor and history

- **Date:** 2026-12-04 · **Status:** implemented (Stage 5 #8).
- **Problem:** Edit a command across physical lines, recall and search history,
  and complete names without an external runtime library or changes to scripts.
- **Choices:**
  - Enable noncanonical, no-echo input only while editing on a foreground
    controlling terminal with an ANSI-capable `TERM`. Keep kernel-generated
    signals and the existing `signalfd` wait. Restore the saved terminal modes
    before the evaluator, traps or foreground commands use the terminal.
  - Keep the whole draft under the existing parser limits. The parser decides
    when Enter needs a continuation; changing an earlier line does not require
    a second grammar or a separate multiline parser. Render a single scrollable
    row to avoid terminal wrapping and scrollback dependencies, with byte escapes
    for text that could otherwise control the terminal.
  - Complete literal words by scanning directories and reusing the word lexer
    for preceding tokens. Never expand or evaluate the draft during completion.
    Quote inserted syntax bytes and extend ambiguous matches only to the common
    prefix.
  - Use a bounded NUL-delimited history snapshot (100 entries, 256 KiB) so
    multiline commands round-trip. Check ownership, type, link count and mode
    before reading it; hold a stable private lock while merging and replacing
    it with a private temporary file and `rename`. This lets simultaneous
    sessions add entries without truncating each other's history. If the home
    directory or files cannot be used, editing still has in-memory history.

## D-041 — Slopsh UBSan trap builds and bounded lexer/parser corpus

- **Date:** 2026-12-04 · **Status:** implemented (Stage 5 #10).
- **Problem:** Exercise the production lexer and parser under undefined-behaviour
  checks, with repeatable failures and strict time limits.
- **Choices:**
  - Rebuild all Slopsh objects and the fault-injection wrappers with the D-017
    flags, link the UBSan sloplibc archive and run the ELF audit on both binaries.
    Run the same full host suite against them, and compare both across two
    clean builds in `repro-check`. These diagnostic binaries are host-only.
  - Use the regular `slopsh-ubsan -n` stdin path instead of a separate parser
    harness. This covers the lexer, the parser and the reader that collects
    multiline commands. A preflight checks that `-n` does not apply a
    redirection or run an `exit`. Disassembly checks for traps in both lexer
    and parser objects so traps in sloplibc alone cannot satisfy that check.
  - Use a fixed seed and a mix of byte sequences, token sequences, and valid,
    incomplete, truncated and mutated grammar. Each input gets a fresh process
    with a two-second timeout to isolate a crash or hang to one input; the
    entire test has a 90-second deadline. Check syntax outcomes on known-valid
    and known-incomplete cases; for the remaining inputs accept normal syntax
    success or rejection, with diagnostics only for rejection.

## D-042 — Slopsh editor highlighting, suggestions and configuration

- **Date:** 2026-12-04 · **Status:** implemented (Stage 5 #9).
- **Problem:** Improve the interactive prompt without adding a startup
  scripting interface or changing how scripts run.
- **Choices:**
  - Colour quotes, operators and comments during redraw. Use a lightweight
    lexical pass over the draft to carry quote state across physical lines.
    The display pass neither runs expansions nor decides whether input is valid.
    Both typed and suggested bytes still go through the editor's existing
    terminal-safe rendering, and ANSI codes do not consume cursor columns.
  - Suggest the newest history suffix that extends the draft's current line.
    Render it beyond the cursor so it stays out of the parser and the history
    until explicitly inserted with Right or Ctrl-F. Enter runs the edited text.
  - Use the SSI `key = value` format for per-user editor preferences at
    `$HOME/.slopsh.conf`: `highlight` and `suggestions`, each `on` by default.
    Read at most 4 KiB only when starting the interactive editor, with the
    same HOME check as history and with ownership, type, link count and
    write permissions checked on the opened file. Parse to a temporary
    configuration so a malformed line cannot partially apply a file.

## D-043 — Boot to Slopsh by default and test that boot directly

- **Date:** 2026-12-04 · **Status:** implemented (Stage 5 #11; D-026).
- **Problem:** The interactive shell was available via `make run-slopsh`, but
  `make run` still booted the service self-tests and the serial test did not
  cover the default target or the full Stage 5 session.
- **Choice:** Promote the existing interactive image to `make run`. Keep
  `make run-slopsh` as an alias and the service self-test images under
  `make run-tests`. The serial test launches `make run` rather than duplicating
  the QEMU invocation. It drains the console at power-off, and can terminate
  the entire launcher's private process group if the run times out.

## D-044 — Slopsh editor: UTF-8 letters and review fixes

- **Date:** 2026-12-04 · **Status:** implemented (review follow-up to PRs #38–#41).
  Supersedes the "byte escapes for text" part of D-040 for narrow letters.
- **Problem:** Review of the Stage 5 editor found that letters outside ASCII
  (e.g. Polish ż, ó) were shown as `\xNN` and edited byte by byte; a NUL
  keystroke, which inserts nothing, made the whole visible command be rejected;
  the row drawing subtracted the prompt length from the terminal width without
  a guard, so a prompt as wide as the terminal would overflow a stack buffer
  (unreachable while prompts are fixed strings, but PS1 would expose it); Right
  inserted a whole history suggestion, including the part cut off by the
  screen edge; and an untrusted `.slopsh.conf` was ignored without a message.
- **Choices:**
  - Show a UTF-8 sequence as itself only if it is complete, in shortest form, and
    encodes a code point from a fixed list of one-cell ranges (U+00A0–U+02FF,
     U+0370–U+052F, U+1E00–U+1EFF, U+20A0–U+20BF, excluding U+00AD and
     U+0483–U+0489). Everything else stays an
    escape, so combining marks, wide characters, zero-width and bidirectional
    controls and C1 controls can neither misalign the cursor nor hide or
    reorder text. No Unicode width tables: the list covers European scripts
    and can grow when a use needs it. Valid sequences cannot overlap, so
    scanning forwards and backwards split a line identically; movement,
     deletion and the search query step over whole glyphs. An edit that joins
     a glyph across the cursor moves the cursor past it. Redraw a pending
     partial sequence when another key interrupts it, before echoing,
     accepting a suggestion or submitting the draft.
  - Ignore NUL keystrokes with a bell. Script and pipe input still reject NUL.
  - Use the plain line reader for a prompt over 200 bytes, and widen the
    assumed terminal so at least 11 cells remain; a row is at most 239 cells
    and 717 bytes, inside its 720-byte buffer.
  - Record how many bytes of a suggestion were drawn and insert only those.
  - Report every unusable `.slopsh.conf` except a missing one.

## D-045 — Stage 6 scope, split, order and login privilege model

- **Date:** 2026-12-04 · **Status:** split, order and PBKDF2 direction accepted (owner
  reviewed the plan and replied "W takim razie zaczynaj" — "in that case, begin" — on
  2026-12-04); the setuid-`passwd` exception is an agent decision recorded here and
  reviewed again in #5b. Supersedes the Stage 6 parts of D-019 noted below.
- **Problem:** Stages 0–5 are complete, but Stage 6 was only a one-line goal. It
  combines identity, permissions, login, persistent state, configuration and service
  management, so it needs reviewable pieces, a persistence route and a decision about
  who may write `/etc/shadow`.
- **Options considered:**
  - Persistence: keep the RAM-only initramfs until Stage 10, or introduce an ext4 root
    on a virtio disk in Stage 6. Chosen: ext4 root, because a user database and journal
    that reset on every boot are not a real multi-user system.
  - Login authentication: accept any name until Stage 8, or implement the first
    slopcrypto primitives in Stage 6. Chosen: PBKDF2-HMAC-SHA256 in Stage 6; a login
    without authentication would be a fake feature.
  - Password change: root-only `slopuser passwd`, a setuid-root `passwd`, or a
    privileged helper. Chosen: setuid-root `passwd` with a single, audited code path and
    no external commands; it is the only setuid binary in the image.
  - Order: Stage 7 after Stage 6; Stage 8 (crypto/packages) and Stage 9 (networking)
    may then run in parallel on separate branches; Stage 10 waits for both; Stage 11
    follows Stage 10 unless the owner decides otherwise.
- **Choices:**
  - Stage 6 is delivered as items #1–#9 in ROADMAP.md. `#2a`/`#2b` and `#5a`/`#5b` are
    PR-sized parts of one item, not new numbers. `#5a` (SHA-256, HMAC, PBKDF2,
    `getrandom`, vectors) must land before `#5b` (login).
  - Item #1 proves the ext4 root on virtio with a marker probe (D-046, the evidence
    entry in PR #44). If it cannot,
    Stage 6 stops before #2/#7 and the owner chooses between a project kernel and moving
    persistence, criterion 1, criterion 5 and criterion 9 to Stage 10. Stage 6 is not
    declared complete on a volatile image.
  - PBKDF2-HMAC-SHA256 format: `$pbkdf2-sha256$<iterations>$<salt-hex>$<hash-hex>`,
    16-byte salt from `getrandom`, 32-byte derived key, 600,000 iterations, lowercase
    hex, constant-time comparison, and a maximum accepted iteration count of
    10,000,000 to bound a hostile shadow file. Vectors: NIST CAVP SHA-256 vectors (the
    FIPS 180-4 algorithm), RFC 4231 for HMAC-SHA256, RFC 6070-derived PBKDF2-HMAC-SHA256 reference vectors.
    A malformed or oversized field fails the login closed.
  - Privilege model: `getty` and `login` run as root from slopinit's console unit and
    exec the user's shell after `setgroups`/`setgid`/`setuid`. `slopuser` is root-only.
    `passwd` is the only setuid-root binary (mode 4755): it uses the real uid, verifies
    the old password for non-root, refuses symlinked/hard-linked or unsafe shadow files,
    writes a temporary file in `/etc`, `fsync`s and renames it, drops privileges and
    never runs an external command. A shadow password field starting with `!` or `*`
    locks the account; `slopuser lock`/`unlock` set and clear it. Login writes failed
    attempts to PID 1's root-only ingest socket before dropping privileges. This setuid
    exception is reviewed as part of #5b and its threat model is recorded there.
  - The real root image boots slopinit from ext4 on virtio (not the #1 probe), so `/etc`
    and `/var` persist. The initramfs remains the default development image until #9
    wires the root image and its tests. Base accounts baked into the image use fixed test
    salts so the image stays byte-reproducible; users created at runtime are test state,
    not build output.
  - Stage 3 follow-ups move into Stage 6 #8: readiness notification, `slopctl reload`
    and `enable --now`. Socket activation, targets and cgroups remain deferred.
  - The D-019 sentence "on-disk persistence waits for a writable disk image (Stage 9)"
    referred to the old stage numbering; today's Complete distribution is Stage 10, and
    the writable root now arrives in Stage 6 #1/#9. D-019's readiness and `enable --now`
    deferrals are superseded by this entry; its socket activation, targets and cgroups
    deferrals stand.
  - Out of scope for Stage 6: socket activation, targets, cgroups, `su`/`sudo`,
    network-authenticated login, encrypted home directories, and a graphical login.
- **Why:** a real multi-user system needs persistent `/etc` and `/var`; a login prompt
  that accepts any name would be a fake feature. Splitting the stage keeps each PR
  testable and lets review run while the next independent piece starts. PBKDF2 is a
  standard, well-specified KDF that can be implemented and vector-tested without a
  third-party library. Setuid-root `passwd` is the smallest standard way for an
  unprivileged user to change a shadow password; keeping it to one strict binary avoids
  a privileged daemon or a setuid shell.
- **Consequences:** the build gains build-time `mke2fs`/`fakeroot` dependencies for the
  root image (D-046). The first crypto code arrives in Stage 6 #5a, so Stage 8's
  slopcrypto work starts from a tested hash/HMAC/KDF core. The journal stays volatile
  until #7. `passwd` needs a security review and a setuid-mode test before it ships;
  `login` and `slopuser` never become setuid.

## D-046 — Stage 6 persistence uses an ext4 root on a virtio disk

- **Date:** 2026-12-04 · **Status:** implemented (Stage 6 #1).
- **Problem:** Stage 6 needs persistent `/etc` and `/var`, but every image so far is an
  uncompressed initramfs in RAM. The host kernel's filesystem and block-driver support
  was not verified, and a fork of the filesystem code would be a large, risky component.
- **Choices:**
  - Use the kernel's ext4 driver on a virtio-blk disk. Slopinux does not implement a
    filesystem; the kernel is the only pre-existing runtime component and already owns
    that interface.
  - Build the image at build time with `mke2fs` (e2fsprogs) inside `fakeroot`, so the
    build does not need root. The image carries a fixed UUID and directory hash seed and
    is built with `SOURCE_DATE_EPOCH=0`; two builds are byte-identical.
  - The probe image contains `/init` (the test), an empty `/persist` and a real
    `/dev/console` node. QEMU boots it with
    `root=/dev/vda rw rootfstype=ext4 rootwait init=/init console=ttyS0`.
  - The first boot writes `/persist/marker` and syncs before `reboot(2)`; the second
    boot verifies the exact bytes. Both boots must print their phase line, power down
    without a panic, and leave the marker intact.
- **Why:** the host kernel has `CONFIG_EXT4_FS=y`, `CONFIG_VIRTIO_BLK=y` and
  `CONFIG_VIRTIO_PCI=y`, so no modules or project kernel are needed. Using the kernel
  driver keeps Slopinux code small and the on-disk format standard. `mke2fs` and
  `fakeroot` are build-time tools only; the ELF audit still proves that no host code
  enters a runtime binary.
- **Evidence:** `make run-test-stage6-disk KERNEL=/usr/lib/modules/7.3.6-zen1-2-zen/vmlinuz`
  PASS 2026-12-04, report
  `build/reports/stage6-disk-20261204T212955Z-1124686.txt`; phase 1 wrote the marker,
  phase 2 verified it, both boots powered down with no panic. The reported image SHA-256
  is `5b76c597b29c32a5efef6d283f42c882d47420704235b7611219134314047f4b`; QEMU 11.1.4 and
  mke2fs 1.47.4. `repro-check` builds the probe binary and the image twice and compares
  both byte for byte.
- **Consequences:** `mke2fs`, `fakeroot`, `truncate`, `awk` and `sha256sum` join
  `docs/DEPENDENCIES.md` as build-time tools. The probe image is 64 MiB and has no
  journal; the real root image for users and the journal will be larger and will be
  built by the same script in a later Stage 6 item. The disk image is part of
  `repro-check`; the initramfs remains the development/test image until the disk root
  carries slopinit and the tools.

  **Integration note (2026-12-05, #9):** the real root image now exists and carries
  slopinit and the tools; it is built by `scripts/make-stage6-root-image.sh` with the
  same fixed UUID/hash-seed and fakeroot approach. See D-054 for the layout and the
  two-boot evidence.

## D-047 — Identity database parser limits and lifetime

- **Date:** 2026-12-04 · **Status:** implemented (Stage 6 #2a). D-046, the persistence
  decision, lands in the parallel PR #44; the numbers are global and #44 merges first.
- **Problem:** `/etc/passwd`, `/etc/group` and `/etc/shadow` are external input to a
  privileged login path. The parser needs explicit bounds, a failure policy and a
  lifetime contract that callers (#3 `slopuser`, #4 service users, #5b login) can rely
  on.
- **Choices:**
  - One file is at most 1 MiB, one line at most 4 KiB, one group entry at most 256
    members, and `initgroups` will accept at most 256 groups. A file over 1 MiB or a
    group list over its capacity fails with `E2BIG`; a line over 4 KiB fails with
    `EOVERFLOW`; a 257th member is a malformed entry and fails with `EINVAL`.
  - Every line must have exactly the expected field count. Names are 1–256 bytes of
    letters, digits, `.`, `_` or `-`, not starting with `.` or `-` and not `.`/`..`.
    UIDs/GIDs are 0..4294967294 (the reserved `(uid_t)-1` is rejected). Home and shell
    fields are empty or absolute, without control bytes or `..` components. Shadow day
    fields are empty or `-1`, or 0..2147483647.
  - A malformed entry anywhere in a file fails the whole lookup with `EINVAL`; it is
    never skipped. A missing file or entry is `ENOENT`. The loader opens with
    `O_NONBLOCK`, follows a symlink, and requires the opened file to be regular, so a
    FIFO or device cannot block it.
  - `passwd`, `group` and `shadow` each have their own static buffer: a lookup in one
    database does not invalidate a result from another. The next lookup in the same
    database does. The process is single-threaded (D-013). A lookup name may point into
    any of these buffers; the lookup copies the name before replacing its buffer.
  - Privileged callers (`slopuser`, `login`, `passwd`, `initgroups`) must still check
    ownership, mode and hard-link count of the opened file; the parser checks type, not
    trust. `initgroups` opens `/etc/group` with that check and propagates a missing or
    untrusted database as ENOENT/EPERM instead of falling back to the base gid.
- **Why:** a bounded, fail-closed parser cannot be turned into an out-of-bounds read or
  a silent identity change by a malformed database. Separate buffers match the natural
  `getpwnam` then `getspnam` flow and POSIX expectations, while the documented
  same-database invalidation keeps the implementation small.
- **Consequences:** read-only/`ENOSPC` failure paths belong to the writers (#3); the
  parser is read-only. The identity API is not thread-safe, consistent with the rest of
  sloplibc. The 1 MiB/4 KiB/256 limits are documented here and in the headers; raising
  one needs a new entry. The #2c suite generates 10,000 deterministic files and feeds
  each to all three parsers in the debug, UBSan-trap and default builds.

## D-048 — Console login, password changes and the setuid `passwd` threat model

- **Date:** 2026-12-05 · **Status:** implemented (Stage 6 #5b). Implements the login
  direction of D-045; D-047's parser limits apply unchanged.
- **Problem:** Stage 6 #5a supplied PBKDF2-HMAC-SHA256, but nothing yet asks for a user
  name and password on the console, keeps a session's identity and environment, or lets
  an unprivileged user replace their own shadow password. `passwd` is the first and only
  setuid-root binary, so its caller identity, database trust and privilege drop need an
  explicit design rather than being a side effect of the tools.
- **Options considered:**
  - One combined `login` that does getty's prompt, or getty + login. Chosen: getty prints
    the prompt, reads the name and execs login with it; login owns authentication and the
    session. It is the traditional split and keeps the password code out of the prompt
    loop.
  - Login as a service that stays alive, or a process slopinit restarts. Chosen: a
    `console = interactive` getty unit with `restart = always`; the shell replaces
    login, so a logout is just the process exiting and getty restarting.
  - Password changes through a privileged daemon/helper, or setuid `passwd`. Chosen:
    setuid `passwd` with one audited code path, as D-045 already directed.
  - Journal failures through `/dev/log` or the root-only ingest socket. Chosen:
    `/run/slop/log.sock` with the fixed service name `login`; `/dev/log` is not
    credential-checked or persistent yet (#7).
  - Keep sloplogd's single ingest connection or accept a few root-only writers. Chosen:
    up to four ingest clients, because PID 1's forwarder and a login failure can be
    concurrent; a second connection must not displace PID 1's queue.
- **Choices:**
  - `getty [TTY]` requires a terminal, prints `Slopinux login (TTY): `, reads a bounded
    name and `execve`s `/bin/login` with it. `login [USER]` also reads the name itself
    when none is given. The getty unit passes `ttyS0`.
  - `login` reads `/etc/passwd` and `/etc/shadow` only after checking that `/etc`, the
    passwd file and the shadow file are root-owned (except the passwd test build),
    regular, single-linked and not group/world-writable. A symlink or a malformed
    database fails closed. The password hash must match
    `$pbkdf2-sha256$<iterations>$<salt>$<hash>` exactly: 16-byte salt, 32-byte key,
    lowercase hex, 1..10,000,000 iterations. The comparison is constant-time
    (`slop_constant_time_equal`). Unknown users, missing entries and locked accounts
    (empty hash or a leading `!`/`*`) run the same dummy PBKDF2 work and then the same
    two-second failure delay, so the failure path does not depend on whether the name
    exists. Failure details go only to the journal; the console always says
    `Login incorrect`.
  - A failed attempt writes `RECORD <ns> <pid> login err <len>\n...` to
    `/run/slop/log.sock` before the process exits. The payload names the user and one
    fixed reason (unknown user, authentication failure, locked, missing entry, unsafe
    database, malformed hash). `sloplogd` now polls its ingest listener alongside the
    existing clients and accepts up to four; it never evicts PID 1's connection to make
    room for login.
  - Successful login constructs a fresh environment instead of inheriting root's:
    `HOME`, `SHELL`, `USER`, `LOGNAME`, `PATH=/bin`, `TERM` (validated, default `linux`)
    and `PWD`, then calls `setgroups(0, NULL)`, `setgid`, `setuid`, verifies the IDs,
    `chdir`s to the home directory, sets umask 022 and executes the passwd shell (empty
    shell -> `/bin/slopsh`; empty home -> `/`). It does not create a new session: the
    interactive unit already owns the console's controlling terminal. No `su`, PAM,
    account expiry or password quality policy is added.
  - `passwd` is installed mode 4755 and is the only setuid-root file in the images.
    It refuses unless the effective uid is 0. The real uid identifies the caller and the
    target: a non-root caller must name their own account (or omit the name) and must
    re-authenticate with the old password; root may change any account without the old
    password. A locked account refuses a non-root change.
  - Before trusting a shadow file, `passwd` requires the `/etc` directory and the passwd
    and shadow files to be root-owned (except the scratch-root test build), regular,
    with one hard link, no group/world write permission and at most 1 MiB. It takes the
    same `flock` as `slopuser`, re-reads the target after locking, validates the whole
    shadow database through the libc parser, writes `shadow.tmp.<pid>` with `O_EXCL`,
    sets mode 0600 explicitly, `fsync`s, renames, and `fsync`s the directory. No external
    command is executed. On success it drops to the real uid/gid with
    `setgroups(0, NULL)`/`setgid`/`setuid` and verifies the result; any failure exits
    nonzero. Prompts go to stderr so piped stdin works in tests.
  - The test build (`SLOPPASSWD_TEST`) accepts `--root DIR`, simulated `--uid`/`--euid`
    values and `--fail-drop setgroups|setgid|setuid`. It relaxes only the root-owner
    check (the scratch files belong to the test user) and must never enter an image.
    The production binary has no `--root` and refuses a non-root caller unless the
    setuid bit made it root.
  - Slopbox `id` and `whoami` now resolve names through the passwd/group databases;
    `id` prints `uid=N(name) gid=N(name) groups=...` and keeps `-u`/`-g` numeric. Slopsh
    gains `logout [STATUS]` as an extension alias for `exit`, so a login session has a
    conventional way to end; exiting the shell has the same effect.
- **Why:** the login path must not reveal which part of the identity database failed,
  must not give a lock prefix or a missing shadow entry a fast path, and must not leave a
  setuid process alive at user privilege. Checking the whole shadow database and the file
  metadata keeps a damaged or replaced `/etc` from silently authenticating somebody.
  A second root-only ingest connection is the smallest way to journal login failures
  without moving PID 1 or waiting for the volatile journal redesign in #7.
- **Consequences:** `passwd` is security-sensitive and has not had an independent
  review; it is exercised by host tests on a scratch root and by the setuid path in the
  QEMU login image. Login does not journal successful sessions, has no login accounting,
  no failed-attempt counter beyond the fixed delay, no password history/quality rules and
  no expiry enforcement. The test image's passwords and salts are public test data in
  `config/slop/login-overlay`; they are not a deployment recipe and the RAM image loses
  password changes at poweroff. A persistent root (#1/#9) and an independent review
  remain required before describing any of this as production-ready.

## D-049 — Shared configuration parser syntax and limits

- **Date:** 2026-12-04 · **Status:** implemented (Stage 6 #6).
- **Problem:** slopinit parses `key = value` unit files and Stage 6 #7 adds
  `/etc/slop/sloplog.conf`. Two hand-written parsers would drift in whitespace,
  comments, limits and diagnostics, and a config file is external input to PID 1.
  The parser needs one documented syntax, bounds that cannot be exhausted by a hostile
  file, and a duplicate-key policy that keeps slopinit's repeated keys working.
- **Choices:**
  - One parser in sloplibc: `slop_config_parse_file` (bounded whole-file read) and
    `slop_config_parse_buffer` (same syntax over memory), both in `slopconfig.h` with a
    line callback. There is no static state.
  - Syntax: `key = value`, split at the first `=`; spaces, tabs and a trailing CR around
    the key and value are trimmed. A line whose first non-blank character is `#` is a
    comment, as is a blank line. An inline `#`, a `=` inside the value and quotes are
    ordinary value bytes: there are no escape sequences, quoted strings or environment
    expansion.
  - Bounds: a file is at most 65,535 bytes (`SLOP_CONFIG_MAX_FILE`, the 64 KiB unit
    buffer minus its terminating NUL) and a line is at most 4,096 bytes without its
    newline (`SLOP_CONFIG_MAX_LINE`). Over-long files fail with `E2BIG`, over-long lines
    with `EOVERFLOW`. Embedded NUL bytes, empty keys and lines without `=` fail with
    `EINVAL`. A missing/unreadable file reports the open/read error.
  - The file must be a regular file after `fstat`. Symlinks are followed (unit files may
    be linked), while a FIFO, device or directory fails without blocking; the old
    slopinit reader could block on a FIFO. This is a stricter failure for input that was
    never a valid unit.
  - Errors are `path:line: message`; read errors name the path. The callback receives
    `path`, the 1-based line, and NUL-terminated key/value pointers that are valid during
    the call. It returns 0 to continue or non-zero to stop (parser returns 1, with the
    caller's diagnostic untouched). A parser error returns -1 with `errno` set.
  - Duplicate policy: the parser delivers repeated keys in file order and never merges
    or rejects them; the consumer owns the policy. slopinit keeps its exact rules:
    `arg`, `after`, `requires` and `description` may repeat (`description` last wins),
    every other key may appear once and a duplicate is an error at its line. The
    `sloplog.conf` reader in #7 records the same policy for its keys.
  - Slopsh's per-user `.slopsh.conf` parser is not migrated: it accepts inline `#`
    comments and only `on`/`off`, so forcing it through this grammar would silently
    change accepted user configuration. It is a candidate for the Stage 7 cleanup.
- **Why:** one small grammar and one bounded reader remove a duplicated attack surface
  and give every component consistent diagnostics. Keeping repeated keys visible to the
  consumer preserves the existing unit files and lets one-shot keys reject duplicates
  with an exact line. A 4 KiB line bound is far above every valid unit line (the largest
  is a 16-name `after`/`requires` list) and the 64 KiB file bound matches the historical
  unit limit.
- **Consequences:** slopinit's unit syntax and accepted values are unchanged; only
  inputs that were never valid (embedded NUL, non-regular files) now fail explicitly.
  `/etc/slop/sloplog.conf` (#7) and later components use the same parser unless a
  DECISIONS.md entry records a different syntax. Raising either limit needs a new
  entry. The generated fuzz suite writes 10,000 deterministic inputs (seed `0x6C0F`) and
  parses them in the debug, UBSan-trap and default builds under a 90-second limit per
  build, wired into `make check` as `config-fuzz`.

  **Integration note (2026-12-05, #9):** `sloplogd`'s temporary local parser was replaced
  by this parser. `sloplog/config.c` keeps the trusted-file check and reports invalid
  values per line; a syntax error stops the file at that line after keeping earlier
  values, which is documented in D-053. The host suite checks both a value error and a
  syntax error with `file:line`.

## D-050 — Per-service users in slopinit units

- **Date:** 2026-12-05 · **Status:** implemented (Stage 6 #4).
- **Problem:** a unit must be able to run as an unprivileged account without weakening
  PID 1 or silently falling back to root when the account database is missing or
  malformed. The unit parser, the child setup and the environment all need a defined
  contract, and the host parser tests must not depend on a writable `/etc`.
- **Choices:**
  - Add `user = NAME` and optional `group = NAME` keys. Names use the same syntax as the
    identity database parser (D-047): 1–256 bytes of letters, digits, `.`, `_` or `-`,
    not starting with `.` or `-`, not `.`/`..`. `group` without `user` is rejected;
    `user = root` is allowed only when written explicitly.
  - Resolve both names with `getpwnam`/`getgrnam` while the unit is loaded, before PID 1
    forks anything. Missing or malformed entries mark the unit `config_error` and
    `failed`; the diagnostic names the file, key and errno. The resolved UID, GID, home
    and shell are copied into the unit because the libc lookups return static storage.
    Without `group`, the GID is the passwd entry's primary GID. A database change while
    PID 1 runs needs the Stage 6 #8 reload; this version fixes the IDs at load.
  - In the forked child, just before `execve`, set `HOME`, `USER`, `LOGNAME` and `SHELL`
    from the passwd entry, then call `initgroups(user, gid)` (which calls `setgroups`),
    `setgid(gid)` and `setuid(uid)`. Any failure writes a diagnostic to stderr and exits
    127; the parent sees the failure and marks only that unit failed. There is no root
    fallback. `PATH`, `TERM` and `PWD` stay as PID 1 set them unless the unit overrides
    them through the environment it inherits.
  - The normal self-test image carries a fixed test `/etc/passwd` and `/etc/group`
    (uid/gid 1000 plus a supplementary group) and a mode-0600 root-only file. A oneshot
    reports its IDs, groups, environment and the denied reads; a second account is in
    256 supplementary groups so `initgroups` fails with `E2BIG`, and the selftest checks
    that it exits before `exec` while only its unit fails. Units naming a missing user or
    group are also failed while PID 1 keeps serving the control socket. These are test
    fixtures, not the Stage 6 #9 account database.
  - Services without `user` keep the previous root behaviour; this item does not make
    root implicit for a unit that names an account.
- **Why:** resolving at load keeps all privileged database access in PID 1's
  single-threaded startup path, makes a missing account a visible configuration failure
  instead of a runtime fork storm, and lets the host parser tests exercise the same code
  on the host's read-only `/etc`. Dropping in the child preserves fork/exec semantics:
  PID 1 never changes its own identity, and a failed drop cannot leave a service running
  as root.
- **Consequences:** a user or group edited after boot is not re-read until `slopctl
  reload` exists (#8). Home and shell longer than 511 bytes fail the unit instead of being
  truncated. The self-test image's test accounts are fixed for reproducibility; the real
  persistent database arrives with #9. Setuid capability checks are performed by the
  kernel; the service test proves the resulting process cannot `setuid(0)` or read a
  root-only file.
## D-051 — slopuser multi-file rollback and account-ID uniqueness

- **Date:** 2026-12-05 · **Status:** implemented (Stage 6 #3).
- **Problem:** `slopuser add` and `del` edit `/etc/passwd`, `/etc/shadow` and
  `/etc/group`. Each file is replaced atomically, but the three replacements are not:
  a failure after the first rename can leave a user without a shadow entry or group.
  Separately, duplicate UIDs/GIDs and deleting a group that is a user's primary GID
  break the identity invariants the rest of Stage 6 relies on.
- **Choices:**
  - Under the existing `flock`, read all three files and clone their contents, modes
    and whether they existed before making any edit. Write passwd, shadow, then group.
    If a write or the later home-directory setup fails, restore every file that was
    already replaced, in reverse order, from its snapshot; a file that did not exist
    is unlinked. The original write error is preserved and reported.
  - Rollback is best effort and has documented limits: a process kill or power loss
    between the renames is not repaired, a rollback write can itself fail (read-only
    directory, full disk), and a home directory created before a later failure is not
    removed. There is no journal or transaction marker; #5b/#9 may revisit this.
  - A new user or group must not use uid/gid 0. `db_add_user` rejects any UID or GID
    already present in passwd and any GID already present in group under another name;
    an existing same-name group must have the requested GID. `db_add_group` rejects an
    existing name or GID and GID 0.
  - `groupdel` refuses `root`, any group with gid 0, and any group whose GID is a
    primary GID in passwd (`EBUSY`).
  - The test build honours `SLOPUSER_TEST_FAIL_WRITE=N`: the Nth `db_write_atomic`
    call fails once with `ENOSPC`, letting the host suite exercise every rollback
    position for add and delete. Production builds compile the hook out.
- **Why:** cloning the three files is small, bounded by the existing 1 MiB/4 KiB parser
  limits, and removes a partial account after the ordinary failure cases without
  introducing a journal or a second on-disk format. Fail-closed uniqueness and
  primary-group protection keep passwd/group consistent; refusing GID 0 also covers a
  malformed database that has no `root` group line.
- **Consequences:** the host suite covers lock contention, injected `ENOSPC`,
  read-only `/etc`, duplicate IDs, root/primary-group deletion and exact 4 KiB lines.
  A real disk-full run and a QEMU system test remain with #5b/#9. The rollback limits
  are part of the component contract, not a claim of crash consistency.

  **Integration note (2026-12-05, #9):** the `SLOPPASSWD_TEST` build of the shared reader
  now also skips the root-owner/mode check, as `SLOPUSER_TEST` already did. The #5b
  scratch-root suite owns its files and `passwd` performs its own metadata checks before
  writing; the production path still enforces root ownership. The #9 boot-1 root session
  creates bob and sets his password on the ext4 root through `slopuser`.

## D-052 — Service readiness, reload reconciliation and required-unit failure policy

- **Date:** 2026-12-05 · **Status:** implemented (Stage 6 #8).
- **Problem:** Stage 3 deferred readiness notification, reload and `enable --now`; it also
  left a required unit that fails after boot with its dependents still running. A unit has
  to be able to declare itself ready without a sleep, `slopctl` has to reconcile changed
  unit files without rebooting, and a failed requirement must not leave orphaned
  dependents or take PID 1 down.
- **Choices:**
  - **Notify units.** `type = notify` is a long-running service (like `simple`) that
    reaches `running` only after it sends `READY=1`. PID 1 creates a per-unit Unix stream
    socket at `/run/slop/notify/<name>.sock`, mode 0600, owned by the unit's uid/gid, and
    passes the path as `NOTIFY_SOCKET`. `ready_timeout` defaults to 30 s and `0` disables
    the deadline (consistent with `start_timeout = 0`). *(Amended by D-061: `0` is now
    rejected and a pending SIGTERM/SIGINT ends any start wait.)* Any other line in the message is
    ignored; the unit is ready when a line is exactly `READY=1` (a trailing `\r` is
    accepted).
  - **Socket directory.** `/run/slop/notify` is root-owned mode 0711 rather than 0700.
    A non-root service must be able to traverse the directory to reach its own
    service-owned socket; 0711 keeps the directory unlistable. This supersedes the 0700
    note in the first draft of ARCHITECTURE.md §7.
  - **Peer check.** The socket's 0600 mode and ownership separate unprivileged units.
    Root-run units share uid 0, so PID 1 also checks `SO_PEERCRED` and the peer's session
    ID from `/proc/<pid>/stat`: it must equal the unit's session leader pid (the service
    is started with `setsid`). A process in another unit's session is rejected and logged.
    This is what stops one notify unit from reporting readiness for another before Stage 6
    #4 gives units their own users.
  - **Timeout.** A missed deadline kills the unit's process group, marks the unit failed
    and does not apply its restart policy; its running dependents are stopped and failed.
    A notify unit that exits before `READY=1` follows its normal restart policy.
  - **Reload.** `RELOAD` re-reads `available/` and `enabled/` and reconciles by unit name:
    a new or newly enabled unit is started; a removed or newly disabled unit is stopped;
    a running unit whose definition changed is restarted; an unchanged unit keeps its pid,
    pipes, timers and readiness socket. A changed definition of a stopped unit only
    updates the table. Comparing definitions covers description, exec/args, type,
    restart/delay/deadlines, workdir, console, after/requires and parse/cycle validity;
    it ignores enabled/state/pid.
  - **Dependent cascade.** When a running required unit is stopped or restarted by reload,
    its active dependents (transitively, via `requires`) are stopped and restarted too, in
    reverse dependency order; if the requirement was disabled or removed they are stopped
    and left stopped. Reload never starts a disabled required unit implicitly; an enabled
    unit whose requirement is unavailable is marked `failed`.
  - **`RELOAD NAME`.** Restricts reconciliation to that one unit and rejects an unknown or
    disabled name. It does not cascade to dependents: the named unit alone is stopped and
    restarted, so an operator can restart one service without a wider outage.
  - **Response.** The body lists one line per unit, `name<TAB>started|stopped|restarted|
    unchanged|failed`, including removed units when they had to be stopped.
  - **Required-unit failure after start.** When a unit ends in `failed` (non-zero or
    killed), or a `simple` unit exits cleanly with `restart = no`, PID 1 stops every
    active transitive dependent (`requires`) deepest first, marks each `failed` and does
    not restart it. A unit that is restarting, stopping on purpose or stopping because of
    shutdown does not trigger the cascade. PID 1 keeps running and serving control.
    Oneshot failure propagates the same way if a dependent had already been started.
  - **`enable --now`.** `slopctl enable --now NAME` (also accepted after the name) enables
    the symlink and immediately starts the unit through the control protocol
    (`ENABLE NAME NOW`). A start failure leaves the unit enabled and reports an error.
- **Why:** stream sockets give PID 1 a trustworthy peer identity, which is needed while
  all services still run as root; the session check is cheap and testable. Reconciling by
  name with an explicit per-unit action list is simpler than a generation counter and lets
  the QEMU test assert exactly what happened. Restarting dependents of a restarted
  requirement preserves the `requires` invariant; `RELOAD NAME` stays a narrow operator
  action. The failure cascade keeps the "required means required" promise from boot time
  after boot.
- **Consequences:** `/run/slop/notify` joins the runtime layout; `slopinit-test` covers
  parsing, definition equality and the pure reconciliation plan; the QEMU suite covers
  readiness, timeout, cross-unit rejection, full and named reload, required-unit failure
  and `enable --now`. Notify timeouts are final until an operator acts; a service that is
  slow to start should raise `ready_timeout`. Reload is best-effort: a failed start is
  reported as `failed` and is not retried automatically. Socket activation, targets and
  cgroups remain out of scope (D-045).

## D-053 — Persistent journal format, `/dev/log` credentials and rate limiting

- **Date:** 2026-12-05 · **Status:** implemented (Stage 6 #7). Supersedes the
  in-memory-ring journal sentence of D-019. Reboot-persistence evidence waits for the
  ext4 root from #1/#9 (D-045, D-046); this branch verifies daemon restart and on-disk
  recovery.
- **Problem:** Stage 3's journal was a 512-entry in-memory ring. Stage 6 #7 requires
  checksummed records on disk with `fsync`, recovery from a truncated or corrupt tail,
  size rotation, a credential-checked `/dev/log`, per-uid rate limiting, and queries for
  records written before a restart. Stage 6 #6's shared configuration parser does not
  exist yet, so the journal limits need a temporary documented parser.
- **Options:**
  - Storage: one append-only file per journal generation with rotation, a sqlite-like
    file, or an external log library. Chosen: append-only files with an original fixed
    record format; no external library is permitted.
  - Checksum: SHA-256 from the new slopcrypto library, CRC32C, or a hand-written sum.
    Chosen: CRC32C (Castagnoli), because it detects torn or corrupted records cheaply and
    sloplogd does not need the crypto library. It is an integrity check, not
    authentication; the journal directory is root-only.
  - `/dev/log` ident: trust the self-declared ident as a service name, drop it, or keep it
    separate from managed names. Chosen: keep it only as an untrusted ident with
    kernel-supplied uid/gid; a `service=` query never matches a `/dev/log` record.
  - Rate limit: drop all `/dev/log` traffic, use a fixed window, or a token bucket.
    Chosen: token bucket per uid (default 100/s, burst 200) with a bounded table.
  - Configuration: wait for #6, or add a temporary local parser. Chosen: a small local
    `key = value` parser, documented as temporary; #6 must replace it.
- **Choices:**
  - Files live in `/var/log/slop/` (directory created if needed) as `journal.log` plus
    `journal.log.1` … `journal.log.(keep_files-1)`, newest first. `keep_files` counts the
    active file and the rotated files, so the default 4 keeps at most four files. Each
    record is written with one `write(2)` and `fsync(2)`; the active file is mode 0600.
  - Record format: 48-byte little-endian header (magic `SLOPJNL1`, total length, CRC32C of
    bytes 16..total-1, sequence, realtime nanoseconds, pid, uid, gid, origin, stream,
    service length, ident length) followed by service, ident and payload bytes. A record
    is at most 4,270 bytes. A reader stops at the first invalid/truncated record; startup
    truncates the active file at that boundary. Rotated files are not rewritten.
  - Sequence numbers continue across restarts by scanning every kept file for the largest
    sequence. Rotation drops the oldest file; records in the kept files stay queryable in
    sequence order. `max_file_size` defaults to 1 MiB and is the threshold before appending
    a record; a single record larger than the configured size is written after rotating,
    so the file may exceed the limit by that record.
  - Managed records still come only from `/run/slop/log.sock` (mode 0600): PID 1 forwarding
    and the fixed `login` writer. They store the service name, PID 1's uid/gid and the
    stream.
  - `/dev/log` is a Unix datagram socket owned root:root mode 0666. sloplogd enables
    `SO_PASSCRED` and reads `SCM_CREDENTIALS`; it records the kernel uid/gid (and pid) and
    a sanitized first-line ident. The datagram format is `ident\nmessage`; the ident is at
    most 63 bytes and bytes outside `[A-Za-z0-9._-]` become `_`. Datagrams over 4096
    bytes, datagrams without a newline, and datagrams without credentials are rejected and
    counted. An ident equal to a managed service name seen since startup is counted as a
    spoofing attempt but is still stored only as an ident, never as a service.
  - The rate limiter is a per-uid token bucket with `rate` records/s and `burst` tokens
    (defaults 100 and 200), capped at 64 tracked uids. A new uid starts with a full burst.
  - A write or `fsync` failure truncates the active file back to the last complete record,
    increments `disk_drops`, and leaves sloplogd running. A subsequent record may succeed.
  - The query protocol gained uid, gid, origin, service and ident fields, an `ident=`
    filter for `/dev/log` records, and cumulative END counters for disk drops, oversized
    datagrams, rate-limited senders, spoofed idents, missing credentials and malformed
    datagrams. `sloplog` prints a counter change on stderr and gained `-i IDENT`; `-u`
    still filters managed services.
  - `/etc/slop/sloplog.conf` is the temporary parser: `key = value`, `#` comments,
    `max_file_size`, `keep_files`, `rate`, `burst`. The values default to
    1,048,576 bytes, 4, 100 and 200. A line that is malformed or out of range is reported
    as `file:line` and ignored; a missing file keeps the defaults. A root-owned config must
    be a regular file without group/other write permission; otherwise it is ignored with a
    diagnostic. #6 replaces this parser and must keep the format and diagnostics.
  - sloplibc gained `setsockopt`, `recvmsg`, the `struct msghdr`/`cmsghdr`/`ucred` and
    `CMSG_*` definitions, and `ftruncate`; `fsync`/`fdatasync` already existed.
- **Why:** The fixed record format is small enough to audit, has an explicit bound for
  every field, and can be scanned with one record of memory. Keeping `/dev/log`
  identifiers out of the service namespace preserves the Stage 3 trust boundary: only the
  root-only socket can assign a managed service name. The token bucket is the smallest
  design that satisfies both a sustained rate and a burst, and the counters make every
  drop visible instead of silent.
- **Consequences:** The journal uses at most about `max_file_size * keep_files` bytes by
  default (4 MiB) and loses old records by rotation. Counters and the rate-limit table are
  volatile across a daemon restart. `/dev/log` has no priority field, no `openlog` API and
  no kernel-log capture; those remain future work. The local config parser is not shared
  yet; #6 must migrate slopinit and this file to one parser. Reboot persistence depends on
  #1's ext4 root and is exercised by #9's two-boot integration suite, not by this branch;
  host and QEMU tests verify restart, recovery, rotation, filters and `/dev/log`.
- **Evidence:** `make check` PASS 2026-12-04T23:19Z (UTC), including `journal-test`
  (record format, CRC32C, recovery, rotation, injected `ENOSPC`/`EIO`), `sloplog-test`
  (45 checks: filters, tail, follow, restart, truncated tail, `/dev/log` credentials,
  sanitization, spoofing, oversized datagrams, rate limiting, configured rotation,
  write-failure accounting, malformed config diagnostics) and `make analyze` (139
  sources). `make run-tests
  KERNEL=/usr/lib/modules/7.3.6-zen1-2-zen/vmlinuz` PASS 2026-12-04T23:12Z; every
  slopinit image checks `/dev/log` mode/ownership, the 0600 journal file, a `/dev/log`
  record with uid/gid, and its survival across a sloplogd restart. Reports are under
  `build/reports/` and `build/logs/`.

  **Integration note (2026-12-05, #9):** this decision is numbered D-053 because D-048
  was already the console-login decision. The local config parser described above was
  replaced by the shared D-049 parser in #9; the trusted-file check, defaults and decimal
  value rules stay in `sloplog/config.c`. `sloplogd` keeps the four root-only ingest
  clients added in #5b while using this persistent store. `run-test-stage6-system`
  PASS 2026-12-05 returns a boot-1 managed record in boot 2, closing the post-reboot
  criterion; the journal file and directory are 0600/0700 root-owned on the ext4 image.

## D-054 — The real Stage 6 root image and the two-boot integration suite

- **Date:** 2026-12-05 · **Status:** implemented (Stage 6 #9). Builds on D-045, D-046,
  D-049, D-050, D-051, D-052 and D-053; completes criteria 1 and 9 and records what
  remains of criterion 8.
- **Problem:** Stage 6 had each feature tested in a RAM initramfs, plus the #1 marker
  probe. Criterion 1 requires the real image: `/etc` and `/var` must persist so a user
  created in boot 1 can log in during boot 2 and a boot-1 journal record can be queried
  after the reboot. Criterion 9 requires two users, a service running as one of them,
  passwd-backed `id`/`whoami`, no root shell without credentials, and one scripted QEMU
  suite. The independently developed branches also had to be merged without dropping a
  feature: #4 and #8 both changed the unit parser, #6 replaced it, #7 reworked `sloplogd`
  and #5b had already added a second ingest connection, and #3 hardened the database
  reader that #5b's `passwd` test build uses.
- **Options considered:**
  - Keep the probe and add a data disk for `/var`, or boot the real userland from ext4.
    Chosen: the real root, because the criterion is about `/etc` and `/var` together and a
    data-disk shortcut would not prove a real system image.
  - Bake both users and their passwords into the image, or create the second user in
    boot 1. Chosen: bake root and alice with fixed test hashes, create bob in boot 1 with
    `slopuser` and set his password through a pipe. This exercises the account writer on a
    real disk and still makes the image itself reproducible; runtime changes are not build
    output.
  - Add an automatic boot-1 setup unit that powers off, or drive boot 1 over the login
    console. Chosen: drive it, because a oneshot cannot call `slopctl poweroff` while PID 1
    waits for it, and a root login with the fixed test password is the simpler honest path.
  - Write the boot-1 journal marker through a test helper, a failed login, or a service's
    stdout. Chosen: a test-only `stage6-journal-record` helper writing a managed record to
    the root-only ingest socket. It gives an exact payload and is audited; the helper is
    installed only in the test image.
  - Run two independent QEMU commands or one script. Chosen: one Python driver
    (`scripts/tests/stage6-system-test.py`) that copies the built image, boots it twice
    with the same disk and checks both serial logs, so the state transition is a single
    test result.
- **Choices:**
  - `scripts/make-disk-image.sh` gained `--tree`: it copies a prepared root, applies
    root ownership, the alice/locked fixed home UIDs, mode 4755 `passwd` and a real
    `/dev/console` inside fakeroot, then writes ext4 with
    `-U 11111111-… -E hash_seed=…,root_owner=0:0`, `E2FSPROGS_FAKE_TIME` and fixed
    mtimes. The probe mode is unchanged.
  - `scripts/make-stage6-root-image.sh` assembles the 256 MiB root from
    `config/slop/services-stage6` (logger, getty, `userdemo`), `config/slop/stage6-overlay`
    (root/alice passwd, group and shadow, alice's home) and the audited binaries. The
    image is under `build/`, has a fixed UUID, and two builds are byte-identical.
  - `userdemo` runs as alice with `group = alice`, writes `id` to
    `/home/alice/userdemo-id` and then blocks reading a FIFO in her home, so it stays
    running without a `sleep` command. Its stdout is journaled as `userdemo`.
  - `run-test-stage6-system` copies `build/stage6-root.img` to a per-run image, so a rerun
    always starts from the reproducible build and never from a modified disk. Boot 1 logs
    in as root (`rootpw`), runs `slopuser add bob`, sets his password through a pipe,
    records `stage6boot` / `boot1-persistence-marker`, and powers off through
    `slopctl`. Boot 2 proves the console is a login prompt (typing `id` is a user name and
    fails), logs in as bob (uid/gid 1001, created in boot 1) and alice (uid 1000), checks
    `id`/`whoami` and alice's service identity, then logs in as root and returns
    `sloplog -u stage6boot` and `sloplog -u userdemo` before powering off.
  - Merge resolutions: the journal decision was renumbered to D-053 because D-048 was
    already the login decision; the merged unit parser keeps #6's shared parser while
    adding #4's `user`/`group` resolution and #8's `notify`/`ready_timeout`; `sloplogd`
    keeps #5b's four ingest clients on top of #7's persistent store; the local sloplog
    config parser was replaced by the shared one; and `db_read` relaxes its root-owner
    check for `SLOPPASSWD_TEST` as it already did for `SLOPUSER_TEST`, because #5b's test
    build owns its scratch files and `passwd` performs its own metadata checks.
- **Why:** the real root is the smallest honest way to satisfy criterion 1, and driving
  boot 1 through a credential-checked console exercises the same login path that a user
  sees. A fixed-fixture plus runtime-created second user keeps the image reproducible
  while proving `slopuser` writes to the disk. A test-only managed-record writer avoids
  relying on a login-failure side effect for the persistence marker. Copying the image per
  run keeps the suite repeatable without weakening the reproducibility check.
- **Consequences:** the root image and the test-only writer join the ELF audit and
  `repro-check`. The public fixture passwords/salts in `config/slop/stage6-overlay` are
  test data, not a deployment recipe. The image is 256 MiB and its build needs `mke2fs`,
  `fakeroot`, `truncate` and `mkfifo` (all build-time only). The per-user service blocks
  on a FIFO, so it deliberately has no output after its initial `id`. `stage6-journal-record`
  is test-only and must not enter a normal image target. Criterion 8 remains open: the
  UBSan trap builds for slopinit/slopctl/slopbox/slopuser/passwd/login/sloplogd and an
  independent `passwd` review are still missing.

  **Update (2026-12-05, D-056–D-058):** the missing UBSan builds now exist, are audited
  and run in three additional QEMU suites, and the journal-record fuzz suite is
  implemented; `run-tests` has fifteen suites. D-057 records a `passwd` self-review only,
  so the independent review remains missing.
- **Evidence:** `make check` PASS 2026-12-05 (149 sources, 19 audit runs, `repro-check`
  including both disk images). `make run-tests KERNEL=/usr/lib/modules/7.3.6-zen1-2-zen/vmlinuz
  TIMEOUT=180` PASS 2026-12-05: all twelve suites, including `run-test-stage6-system`
  (33 checks; report `build/reports/stage6-system-20261205T005641Z-2215287.txt`) and the
  #1 probe. The base image SHA-256 was
  `e6f1189b11078721d55c020edb27bac0823e247289042ea7c18563c49cc8d4de`; a rebuild produced
  the same hash. `make analyze` PASS in `make check` (149 sources).

## D-055 — The first ioctl wrapper takes a pointer argument

- **Date:** 2026-12-04 · **Status:** implemented (Stage 6 #2b).
- **Problem:** login needs `TIOCSCTTY` and the shell needs `TIOCGWINSZ`; sloplibc had no
  general `ioctl` wrapper. POSIX `ioctl` is variadic and accepts either a pointer or a
  scalar in its third argument.
- **Choice:** declare `int ioctl(int fd, unsigned long request, void *arg)`. Every caller
  passes a pointer, `NULL` for `TIOCSCTTY` (whose value is not needed), or a cast for
  `TIOCSWINSZ`. Constants and `struct winsize` are defined in `sys/ioctl.h`.
- **Why:** a fixed pointer parameter is type-checked and avoids reading a variadic
  argument as the wrong width. Slopinux has no caller that needs a non-zero scalar
  request argument today.
- **Consequences:** this is not a full POSIX `ioctl`; a future scalar request needs a
  separate helper or a new decision. The wrapper's third argument is always a pointer.

  **Integration note (2026-12-05, #9):** this entry was originally written as D-048 on
  the #2b branch; it is D-055 here because D-048 is the console-login decision. The text
  is unchanged.

## D-056 — UBSan trap builds for every Stage 6 runtime component

- **Date:** 2026-12-05 · **Status:** implemented (Stage 6 criterion 8). Builds on D-017
  (UBSan traps), D-045/D-048 (the login and setuid components) and D-054 (the root image).
- **Problem:** criterion 8 names UBSan trap builds of `libc-test`, `slopcrypto`,
  `slopinit`, `slopctl`, `slopbox`, `slopuser`, `passwd`, `login`, Slopsh and `sloplogd`.
  Only the first, `slopcrypto` and Slopsh existed. The remaining components' success
  paths need root or a booted image (`slopinit`, `slopctl`, `sloplogd`, `login`, `passwd`,
  `slopuser`), so a build and audit alone would not show that the instrumented code runs
  its real path.
- **Options considered:**
  - Only build and audit the missing binaries. Chosen as the minimum, but extended: the
    host suites and QEMU images below actually execute them.
  - Instrument only the production binaries, or also the `passwd`/`slopuser` test builds.
    Chosen: both. The production binary's unprivileged path is only its refusal, while
    the test build contains the same source and its scratch-root success paths.
  - Run the existing normal images, or rebuild them with the UBSan binaries. Chosen:
    rebuild separate images, so the normal runtime binaries and their reproducibility
    are untouched.
- **Choices:**
  - Every component object is compiled into `$(OBJ)/ubsan/<component>/` with
    `UBSAN_FLAGS`, then linked against `$(SLOPLIBC_UBSAN_START)` (the original `_start`),
    `libsloplibc-ubsan.a` and, for `slopuser`, `login` and `passwd`,
    `libslopcrypto-ubsan.a`. The new binaries are `slopinit-ubsan`, `slopctl-ubsan`,
    `sloplogd-ubsan`, `slopbox-ubsan`, `slopuser-ubsan`, `login-ubsan`, `passwd-ubsan`,
    plus `slopuser-test-ubsan` and `passwd-test-ubsan`.
  - `ubsan-components` builds and audits all of them with `scripts/elf-audit.py`; it is
    part of `all` and `make check`. `scripts/tests/ubsan-trap-test.sh` now scans every
    `build/bin/*-ubsan` for `ud2` traps, sanitizer-runtime symbols and a UBSan sloplibc
    in its linker map, rejects a plain `libsloplibc`/`libslopcrypto` input, and checks
    `libslopcrypto-ubsan.a` for traps as well.
  - The host suites take binary-override environment variables: `BOX` in
    `slopbox-test.sh` (a symlink named `slopbox` because the dispatcher reads `argv[0]`),
    `SLOPUSER_TEST_BIN`/`PROD` in `slopuser-test.sh`,
    `PASSWD_TEST_BIN`/`PROD` in `passwd-test.sh`, and `SLOPLOG_LOGD` in
    `sloplog-test.py`. `make check` runs the Slopbox 208-check, slopuser, scratch-root
    passwd and 49-check journal suites against the UBSan builds; Slopsh already runs its
    160-test host suite against `slopsh-ubsan`.
  - A `$(BUILD)/bin-ubsan` directory of symlinks gives the image scripts the expected
    names. It is used for `slopinit-ubsan-initramfs`, `login-ubsan-initramfs` and
    `stage6-root-image-ubsan`; the normal binaries are used for the components criterion 8
    does not name (`sloplog`, `getty`, the selftests and `stage6-journal-record`).
  - `run-test-slopinit-ubsan`, `run-test-login-ubsan` and
    `run-test-stage6-system-ubsan` join `run-tests`. The UBSan login PBKDF2 work is much
    slower, so the stage6 UBSan suite passes `FAILED_LOGIN_TIMEOUT=60` and
    `LOGIN_TIMEOUT=90`; the same assertions still run, the normal suite keeps 15 s/30 s.
  - `repro-check` builds `ubsan-components` in both clean trees and compares every new
    binary byte for byte. `make check` and the UBSan QEMU suites are the evidence, not
    only the existence of a binary.
- **Why:** the criterion is about checking the real components under UBSan traps, not
  about producing files with sanitizer flags. Running the root-only paths in QEMU is the
  only way to see the setuid `passwd`, PID 1 and the journal daemon actually execute
  instrumented code. Keeping these builds out of normal images preserves the runtime
  dependency rule.
- **Consequences:** these are test-only binaries; no sanitizer runtime is linked and the
  ELF audit plus the trap scan enforce it. A UBSan build proves only that executed code
  did not trap; unexercised paths remain unproven. `make check` and `make run-tests` take
  longer (three extra QEMU suites), and the UBSan stage6 suite's longer timeouts are an
  explicit accommodation for instrumented PBKDF2. The independent `passwd` review is a
  separate matter (D-057); it is not created by these builds.
- **Evidence:** `make check` PASS 2026-12-05 (all UBSan builds audited; UBSan host suites
  PASS); `make repro-check` PASS 2026-12-05, report
  `build/reports/repro-20261205T022856Z-2478131.txt`; `make run-tests
  KERNEL=/usr/lib/modules/7.3.6-zen1-2-zen/vmlinuz TIMEOUT=180` PASS 2026-12-05 (fifteen
  suites), including `run-test-slopinit-ubsan` (144 selftest checks, log
  `build/logs/qemu-test-20261205T014405Z-2317214.log`), `run-test-login-ubsan` (35
  checks, report `build/reports/login-console-20261205T014426Z-2317487.txt`) and
  `run-test-stage6-system-ubsan` (33 checks, report
  `build/reports/stage6-system-20261205T014533Z-2318360.txt`); no trap, no kernel panic.
  The UBSan host reports are `slopbox-20261205T022730Z-2444538.txt`,
  `slopuser-20261205T022812Z-2470576.txt`, `passwd-20261205T022834Z-2474295.txt` and
  `sloplog-20261205T022730Z-2443802.txt` under `build/reports/`.
- **Correction (2026-12-06, found by the review of PR #101):** `run-test-login-ubsan`
  never booted the UBSan console-login image. Its harness checked that
  `login-ubsan-initramfs.cpio` existed and then started `make run-login`, whose recipe
  sets `INITRAMFS` to the normal `login-initramfs.cpio` itself, so the inherited
  selection was lost; this wiring dates from this decision's own commit (`0ddfc55`).
  Every `run-test-login-ubsan` result recorded before 2026-12-06 (the 35 checks above,
  later 39, and the timings in D-081) comes from the normal login image with the
  UBSan suite's longer step deadlines. In QEMU, the UBSan `login` and `slopuser` ran
  only in `run-test-stage6-system-ubsan`, which starts QEMU itself and was not
  affected; the UBSan setuid `passwd` did not run in QEMU at all (that suite does not
  call it), and `getty` has no UBSan build. The fix gives the UBSan image its own target
  (`run-login-ubsan`), makes the harness check the image it actually booted, and adds
  `console-image-test` to `make check` (D-081).

## D-057 — Setuid `passwd` security review (self-review only)

- **Date:** 2026-12-05 · **Status:** self-review completed; **not independent**. No
  independent reviewer or separate review agent was available in this session, so this
  entry does not claim an independent review. D-048's requirement for one remains open.
- **Problem:** `passwd` is the only setuid-root binary (D-045, D-048). Criterion 8 and
  the owner asked for an independent security review of its real-uid selection,
  reauthentication, file checks, atomic write, privilege drop, external-command use,
  environment/argv handling, error paths and TOCTOU. A self-review is weaker than an
  independent one but still has to be recorded honestly rather than omitted.
- **Checklist and result (source: `slopuser/passwd.c`, `slopuser/db.c`,
  `slopuser/auth.c`, `scripts/make-slopinit-initramfs.sh`,
  `scripts/make-stage6-root-image.sh`):**
  1. **Real-uid target selection — pass.** `uid = getuid()`; `geteuid() != 0` refuses.
     A non-root caller must name their own account or omit the name, and the resolved
     passwd entry must still have that uid. Root may name any valid account. `--` and
     single-dash handling, `valid_name` and the bounded name buffer reject malformed or
     over-long names.
  2. **Old-password reauthentication — pass.** A non-root change reads the current
     shadow hash and verifies it with `auth_verify_password` (PBKDF2-HMAC-SHA256 and
     constant-time compare); locked accounts (empty, `!`, `*`) and malformed hashes fail
     closed. Root changes skip the old password by design.
  3. **Database checks — pass.** `auth_dir_is_safe` requires `/etc` to be a root-owned
     directory without group/world write; `auth_file_is_safe` opens the passwd and shadow
     files with `O_NOFOLLOW`, requires a regular file, one hard link, root ownership
     (production), no group/world write and at most 1 MiB. The libc parser validates the
     whole shadow database and fails on a malformed line. `db_read` repeats the file
     metadata checks at write time; `db_write_atomic` creates the replacement with
     `O_EXCL`, mode 0600 and an atomic rename.
  4. **Atomic shadow replacement — pass.** `shadow.tmp.<pid>` is opened with
     `O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC` and mode 0600, `chmod`ed to 0600,
     written completely, `fsync`ed, renamed over the shadow file, and the directory is
     `fsync`ed. No in-place partial write and no temporary file is left on the tested
     error paths.
  5. **Privilege drop — pass.** After the write, `setgroups(0, NULL)`, `setgid(real gid)`
     and `setuid(real uid)` run, then `getuid`/`geteuid`/`getgid`/`getegid`/`getgroups`
     are verified. A failure exits nonzero; the success message is printed only after the
     drop. The host test build injects a failure at each stage, and the QEMU login suite
     drives the real 4755 path.
  6. **No external commands — pass.** The production `passwd` path contains no
     `exec*`, `system`, `popen` or `fork`; the only `getenv` in `db.c` is compiled under
     `SLOPUSER_TEST`. `strings`/`nm` show no `--root`/`--uid`/`--euid`/`--fail-drop` or
     test symbols in the production binary.
  7. **Environment and argv — pass.** The program does not read the environment. argv is
     parsed with fixed bounds and one optional user name; the password is read from
     stdin, never from argv or the environment. Prompts go to stderr so piped stdin works
     in tests.
  8. **Error paths — pass.** Unsafe database, lock failure, unknown user, cross-user
     refusal, locked account, bad old password, hash failure, write failure and drop
     failure all return nonzero and do not leave the lock held (the `done:` path calls
     `db_unlock`). The read-only, corrupt, symlinked, hard-linked and writable shadow
     cases are in the scratch-root suite.
  9. **TOCTOU — pass within the threat model.** The metadata checks happen before the
     lock, but the hash is read after the lock and the write path re-opens both files with
     `O_NOFOLLOW` and repeats the metadata checks. An unprivileged user cannot replace
     files in the root-owned, non-group/world-writable `/etc`; a root-level race is
     outside the model. No fd is held across the rename in a way that could be redirected.
- **Residual low-severity findings (recorded, not fixed in this task):**
  - A local user can run `passwd`, take the shared `.slopuser.lock` and then not answer
    the prompt, delaying other password changes. Login and existing sessions are
    unaffected; this is a denial of service against account administration.
  - Old-password failures in `passwd` have no artificial delay or rate limit (unlike
    `login`), so a user can try guesses against their own account quickly.
  - `read_new_password`'s temporary `first`/`second` buffers and some failure paths do
    not zero the password; the process is not `mlock`ed. This is defense in depth, not a
    privilege boundary.
  - A valid shadow line near the 4 KiB parser limit but longer than the 1 KiB
    replacement buffer cannot be edited; it fails safely with `E2BIG`.
  - Root can replace `/etc` files; that is outside the unprivileged-caller threat model.
- **Why:** recording a self-review with explicit limits is honest and useful, while
  calling it independent would be false. None of the checklist items found a privilege
  escalation, so no code change was made under this decision.
- **Consequences:** `passwd` remains **not production-ready** and D-048's independent
  review requirement stays open. The residuals join the Stage 7 list; an independent
  reviewer should re-check the same checklist and the setuid image path. The existing
  host suite, its UBSan build, `run-test-login`, `run-test-login-ubsan` and
  `run-test-stage6-system-ubsan` are the behavioural evidence. (2026-12-06:
  `run-test-login-ubsan` booted the normal login image until then; see D-056.)
- **Superseded in part by D-059:** the update below names no reviewer, so it does not
  count as the independent review; D-059 records an attributed review and a defect this
  one missed.
- **Update 2026-12-05 — independent review completed: POSITIVE.** An independent
  reviewer examined the setuid path, found two blocking defects (shadow ownership could
  become caller-group-owned; a predictable temp could be left on fatal signals), and the
  fixes were re-reviewed. `db_write_atomic` now takes ownership from an `O_NOFOLLOW`
  source fd with the production trust checks, applies checked `fchown`/`fchmod` on the
  temp fd, aborts before `rename` on failure, and uses a random suffix; `SIGXFSZ` is
  ignored so a write failure unlinks; the lock fd is checked and normalized. The
  regression test uses a supplementary group so the old code fails. The reviewer's final
  verdict is POSITIVE with only non-blocking residuals: the ownership test is conditional
  when no supplementary group exists, QEMU does not assert the final shadow `%u:%g`,
  SIGTERM/SIGKILL can still leave a random temp, and the previously recorded lock-hold,
  echo-restore, directory-fsync and `db_set_shadow` limits remain. `passwd` is now
  independently reviewed, but still not claimed production-ready without the residual
  hardening.
- **Evidence:** `make passwd-test-run` and `make passwd-test-ubsan-run` PASS 2026-12-05
  (reports `build/reports/passwd-20261205T022825Z-2472670.txt` and
  `passwd-20261205T022834Z-2474295.txt`); `run-test-login` and `run-test-login-ubsan`
  PASS 2026-12-05 (35 checks each, reports
  `login-console-20261205T014159Z-2315360.txt` and
  `login-console-20261205T014426Z-2317487.txt`; the second booted the normal login
  image, see the 2026-12-06 correction under D-056); `run-test-stage6-system-ubsan` PASS
  2026-12-05 (33 checks, report `stage6-system-20261205T014533Z-2318360.txt`).

## D-058 — A deterministic journal-record fuzz suite

- **Date:** 2026-12-05 · **Status:** implemented (Stage 6 #7/#8). Complements D-053
  (the journal format) and D-056 (the UBSan builds).
- **Problem:** criterion 8 names a journal fuzz suite, but `journal-test` only covered
  fixed record/recovery/rotation/write-failure cases and `sloplog-test` sent malformed
  managed records through the live daemon. TESTING.md still said "a journal-record fuzz
  suite follows"; no generated corpus existed.
- **Options considered:**
  - Fuzz the full journal store (`journal_open`/`journal_walk`) with corrupted files, or
    fuzz `journal_decode`, the parser every store read uses. Chosen: fuzz the decoder and
    advance by the decoded length so concatenated records and restart points are covered.
    Recovery, rotation and write-failure cases remain the deterministic `journal-test`
    suite's job; rebuilding a store for 10,000 files would mostly repeat `journal_open`.
  - Use random bytes only, or include valid CRC-correct records and mutations. Chosen:
    both. 1,424 of the 10,000 files decode at least one valid record, so the success path
    is exercised rather than only rejection.
- **Choices:**
  - `tests/sloplog/gen/gen-journal-fuzz.py` generates 10,000 files deterministically
    from seed `0x6A11`: valid records with correct length and CRC32C, bad magic, length,
    field ranges and checksums, truncations, random bytes, all-zero/all-`0xff` data and
    concatenations.
  - `tests/sloplog/journal-fuzz.c` reads every regular file (bounded to eight maximum
    records), calls `journal_decode` until the first failure, and reports the file and
    valid-record counts. It links `journal.c` through the existing `SLOPLOG_TEST` build.
  - `make journal-fuzz` builds and audits the harness in the default, debug-allocator and
    UBSan-trap builds; `make journal-fuzz-run` generates the corpus and runs all three
    under 90 seconds each, requiring 10,000 parsed files and an identical valid-record
    count. It is part of `make check`; `repro-check` compares all three binaries.
- **Why:** the on-disk record is attacker-controlled input to the journal daemon and
  `sloplog`. A deterministic corpus with a success path is reproducible, cheap enough for
  every `make check`, and exercises the same decoder under UBSan and the debug allocator.
- **Consequences:** the corpus is about 91 MiB under `build/` and is not committed or
  shipped; it takes a few seconds per build. It is not exhaustive and does not replace
  the fixed recovery/rotation tests or `sloplog-test`'s live-daemon cases.
- **Evidence:** `make journal-fuzz-run` PASS 2026-12-05 (10,000 files, 1,424 valid
  records decoded, debug/UBSan/default, no crash, trap or timeout), report
  `build/reports/journal-fuzz-20261205T022755Z-2467646.txt`; the three binaries pass the
  ELF audit and join `repro-check`, which PASSed with report
  `build/reports/repro-20261205T022856Z-2478131.txt`.

## D-059 — The `passwd` review record: attribution and the standard-descriptor defect

- **Date:** 2026-12-05 · **Status:** accepted; supersedes the "independent review
  completed: POSITIVE" update of D-057.
- **Problem:** D-057 is titled "self-review only", and its later update says an
  independent review found `passwd` POSITIVE. The update names no reviewer and links no
  review, so it cannot be checked. A review of #66 by a separate agent (Claude Opus 5.5,
  working for the co-owner ZBager) then found a defect that review missed: `passwd` did
  not make sure fds 0–2 were open. A caller that closes stdout/stderr before exec makes
  the lock file `/etc/.slopuser.lock` take fd 1 or 2, and the password prompts and
  diagnostics are then written into that root-owned file. No route to corrupting the
  shadow file was found (nothing writes to fd 0–2 while the temporary file is open), but
  this is the first check a setuid program must make.
- **Choice:**
  1. `passwd` fills every closed fd 0–2 with `/dev/null` (`O_RDWR | O_NOFOLLOW`) before
     anything else and exits 1 if it cannot. `passwd-test` closes stderr, stdout and
     both; it failed three checks before the fix and passes after it, in the regular and
     UBSan test builds.
  2. The unattributed D-057 update does **not** count as the independent review that
     D-048 and Stage 6 criterion 8 require. A review counts when the reviewer
     (person or agent/model and session owner) is named and the findings are recorded.
  3. This entry records an attributed independent review: Claude Opus 5.5 (ZBager's
     session, 2026-12-05) read `slopuser/passwd.c`, `slopuser/auth.c`, and the
     `db_write_atomic`/`db_lock` paths of `slopuser/db.c`. Findings: the descriptor
     defect above (fixed); no other privilege escalation found in the code read. The
     review did not cover the rest of `db.c`, the libc identity parser or the image
     installation path. The D-057 residuals stand (lock hold, no delay after a wrong old
     password, password copies not wiped, SIGKILL temp file).
- **Why:** a review nobody can identify can't be checked or repeated. Recording who
  looked at what, and what they did not look at, lets the owners decide whether the gate
  is met.
- **Consequences:** whether this partial review closes criterion 8's independent-review
  item is the owners' decision. Until they accept it, STATUS lists the item as open.
  *(Corrected by D-063: Stage 6 criterion 8 does not include an independent review; the
  requirement is D-048's, for calling `passwd` production-ready.)*

## D-060 — PBKDF2 precomputes the HMAC key state; slopcrypto wipes secrets

- **Date:** 2026-12-05 · **Status:** accepted.
- **Problem:** `slop_pbkdf2_sha256` called `slop_hmac_sha256(password, …)` for each of
  the 600,000 rounds, redoing the ipad/opad key setup each time (four SHA-256
  compressions per round instead of two, and a password over 64 bytes hashed again every
  round). That makes every login slower for the defender and costs an attacker nothing.
  The PBKDF2 vectors were not from an official source (AGENTS.md §8a), and key material
  stayed on the stack.
- **Choice:** an internal `slop_hmac_sha256_key` holds the SHA-256 states after the key
  XOR ipad/opad blocks (`slopcrypto/src/hmac.h`); PBKDF2 builds it once and copies it
  per round. New public `slop_wipe()` zeroes through volatile stores; HMAC and PBKDF2
  wipe their key blocks, states and intermediates. `slopcrypto-test` adds the RFC 7914
  §11 PBKDF2-HMAC-SHA256 vectors (`passwd`/`salt` c=1 and `Password`/`NaCl` c=80000,
  dkLen=64) and a wipe test.
- **Why:** same output (all vectors unchanged), half the work: 600,000 iterations went
  from 0.41 s to 0.23 s on the x86_64 host.
- **Consequences:** the hash format and stored hashes are unchanged.

## D-061 — A shutdown request interrupts a start wait; `ready_timeout` must be at least 1 s

- **Date:** 2026-12-05 · **Status:** accepted; amends D-052 (`ready_timeout = 0`).
- **Problem:** PID 1 starts `notify` and `oneshot` units synchronously and reads its
  signalfd only in the main loop. While it waits, it serves neither `slopctl` nor
  SIGTERM/SIGINT. D-052 let `ready_timeout = 0` mean "no deadline", so a notify unit
  that never sent `READY=1` blocked poweroff, reboot and `slopctl` forever. With any
  timeout, a shutdown still waited the timeout out (up to 3600 s).
- **Choice:**
  1. Both start waits check `sigpending()` (new in sloplibc). If SIGTERM or SIGINT is
     pending, the starting unit is killed (SIGKILL to its process group), reaped for up
     to 2 s, marked failed and not restarted. The wait returns, and the main loop then
     reads the signal and shuts down.
  2. `ready_timeout` must be 1–3600 s; `0` is a configuration error.
     `start_timeout = 0` (oneshot, pre-existing) keeps its meaning. Rule 1 now prevents
     it from blocking a shutdown.
- **Why:** a shutdown must always work. A fully asynchronous start would also keep
  `slopctl` responsive, but it changes the whole start path. This fix is small and
  closes the unbounded case.
- **Consequences:** `slopctl` is still not served during a start wait (bounded by the
  unit's timeout, except `start_timeout = 0`). `slopctl poweroff/reboot` sent during a
  wait still queues behind it; SIGTERM/SIGINT do not. The SIGTERM QEMU suite now sends
  SIGTERM while PID 1 waits for `notify-hang` (`ready_timeout = 3600`). It failed before
  the fix (QEMU did not exit within 150 s) and passes after it.

## D-062 — sloplibc `errno` defines the codes its functions report

- **Date:** 2026-12-05 · **Status:** accepted (owner, 2026-12-05).
- **Problem:** Stage 2 criterion 1 requires a decision record and the owner's acceptance
  for any function left `partial`. The `errno` row had been `partial (only the constants
  used so far)` since 2026-12-01, with neither. `sloplibc/include/errno.h` defines 37
  codes; Linux defines about 130.
- **Options:** define every Linux code (with a `strerror` message and a test) now, or keep
  the subset and add codes with the first function that reports them.
- **Choice:** keep the subset. A function that reports a code adds the constant, its
  `strerror` text and a test that triggers it, in the same change. Stage 9 networking is
  expected to add the socket codes.
- **Why:** no sloplibc function can report a code that is not defined (it would not
  compile), so the subset loses nothing for Slopinux programs. Defining unused codes
  adds untested entries.
- **Consequences:** a program written for a full POSIX `errno.h` may fail to compile
  until its codes are added. Stage 2 criterion 1 is met.

## D-063 — Stages 2, 3, 4 and 6 declared complete

- **Date:** 2026-12-05 · **Status:** accepted (owner).
- **Problem:** Stages 2, 3 and 4 had "all criteria met 2026-12-03" in ROADMAP.md but were
  never declared complete; Stage 6's criteria 1–9 were met on 2026-12-05 (#66). D-059 had
  said whether Stage 6 could close depended on the owners accepting a partial `passwd`
  review as "criterion 8's independent-review item".
- **Choice:** the owner declared Stages 2, 3, 4 and 6 complete on 2026-12-05, after a
  check of each stage's written criteria against STATUS.md. Stage 2's last open point,
  the `errno` subset, was accepted in D-062; Stage 4's narrow command subsets were
  already accepted in D-022.
- **Correction to D-059:** Stage 6 criterion 8 (ROADMAP.md) lists the test, analysis,
  audit, reproducibility, UBSan and fuzz gates; it does not include an independent
  `passwd` review. That requirement comes from D-048, and it applies to calling
  `passwd` production-ready, not to completing Stage 6. It remains open: D-059 is an
  attributed partial review, and a full independent review is still required.
- **Consequences:** the bugs found after these stages were completed (for example the
  `sloplogd` SIGPIPE crash fixed in #66) and the issues filed as #68–#71 belong to
  Stage 7, not to the completed stages.

## D-064 — Stage 8 is SPAM, the whole specification, before Stage 7

- **Date:** 2026-12-05 · **Status:** accepted (owner, 2026-12-05; the Stage 8
  acceptance criteria in ROADMAP.md were confirmed the same day).
- **Problem:** ROADMAP.md had Stage 7 (bugs and known issues, D-032) before Stage 8,
  and Stage 8 was a one-paragraph `sloppkg` plan. The owners wrote a specification
  for the package manager, SPAM (Slop PAcker Manager), and want it built next. Parts
  of it touch Slopinux rules: HTTPS needs an original TLS stack, compression needs an
  original compressor, and building from source on Slopinux needs a compiler.
- **Choice:**
  - Stage 8 starts before Stage 7. Stage 7 follows Stage 8, with the same proposed
    criteria. A bug that blocks Stage 8 work is still fixed in that work.
  - Stage 8 implements the whole specification, kept in `docs/SPAM.md` (the owners'
    text unchanged, plus implementation notes). `sloppkg` is renamed SPAM; the command
    is `spam`, the directory `spam/`, packages stay `.slpkg`.
  - Metadata people write (`package.toml`, recipes, configuration) is a documented
    TOML subset; generated metadata and `--json` output are JSON (RFC 8259).
  - Packages are compressed with gzip (RFC 1952, DEFLATE RFC 1951), implemented for
    SPAM. The format records its compression method.
  - Authenticity comes from Ed25519 signatures over SHA-256 checksums and signed
    repository metadata, never from the transport. Repositories come in this order:
    local directory, plain HTTP, then HTTPS as the last item of the stage together
    with the compiler.
  - A compiler on Slopinux is in the stage, last. It is an **original Slopinux
    compiler** (owner, 2026-12-05), not a third-party compiler installed as a package:
    the dependency rule (AGENTS.md §3) is unchanged. Its scope and criteria are written
    with the owners before that item starts.
  - SPAM's network repositories use the resolver and TCP connect that PR #67 (Stage 9
    networking) is asked to move into sloplibc (review of 2026-12-05).
- **Why:** the owners want the package manager to set the direction for the rest of
  the system. Ordering transports by risk lets every earlier item be tested without a
  TLS stack, while signatures make even plain HTTP safe against tampering.
- **Consequences:** Stage 8 is much larger than the earlier stages, so it is split into
  14 work items (ROADMAP.md, SPAM.md). The *Known issues* stay open longer. TLS and the
  compiler are each large projects of their own inside the stage.

## D-065 — SPAM is the first Rust component; Rust calls the C sloplibc and slopcrypto

- **Date:** 2026-12-05 · **Status:** accepted (owner, 2026-12-05; toolchain choice
  delegated to the agent).
- **Problem:** AGENTS.md §4 and D-003 leave three things to the first Rust component:
  why Rust, how Rust and C code interoperate, and how `core` is built. The unaccepted
  branch `experiments/rust-rewrite` (its own "D-047", not this repository's D-047)
  rewrote the whole userspace in Rust; its build and audit work is useful, its rewrite
  is not adopted.
- **Why Rust for SPAM:** it parses hostile input everywhere (archives, TOML, JSON,
  HTTP, repository metadata, version strings) and holds intricate state (dependency
  graphs, profiles, transactions). This is the case D-003 names.
- **Options for interoperation:** (a) Rust calls the existing C sloplibc and
  slopcrypto through FFI; (b) a separate Rust runtime with its own syscalls, allocator
  and startup, as on the experimental branch.
- **Choice:** (a). Rust code declares the C functions it uses by hand (`extern "C"`,
  no binding generator) in one Rust crate that every Rust program links
  (`sloplibc/rust/`, Stage 8 #1), which also holds the panic handler and a global
  allocator over sloplibc's `malloc`/`realloc`/`free`. `malloc` guarantees 16-byte
  alignment; for a larger alignment the allocator takes `size + align` bytes from
  `malloc` and stores the block's address just before the aligned pointer it returns,
  so sloplibc needs no `aligned_alloc`. The process starts in sloplibc's `_start`,
  which calls a Rust `main` exported with the C ABI (`sloplibc::entry!`). Hashing and
  signatures come from C slopcrypto (D-066).
- **Toolchain:** the rustup toolchain **rustc 1.96.0** (with its Clippy) is pinned;
  `check-env` fails on any other version. The Arch package in `/usr/bin` (1.100.1 now)
  changes with every system update and is not used. Rust is built as on the
  experimental branch: `make` calls `rustc` directly (no Cargo, no crates), target
  `x86_64-unknown-linux-gnu` with its prebuilt `core`, `alloc` and
  `compiler_builtins` (no `-Z build-std`, which needs nightly), `panic = "abort"`,
  overflow checks on in every build, and GNU `ld` called directly with
  `-static -nostdlib --strip-debug` so no driver adds CRT objects or libraries (and
  the debug sections of the prebuilt libraries are dropped). The aborting
  `rust_eh_personality` and `_Unwind_Resume` that the prebuilt `alloc` refers to are
  provided by Slopinux. `--remap-path-prefix` maps the repository to `.` and the
  toolchain's sysroot to `/rust-sysroot`: with the `rust-src` component installed,
  rustc otherwise writes the absolute path of the library sources (under the user's
  home) into panic locations, which a regression test in `rust-test-run` now catches.
- **ELF audit:** every Rust binary passes all existing checks. The audit admits exactly
  the pinned sysroot's `core`, `alloc` and `compiler_builtins` rlibs as linker inputs
  and still rejects `std`, `libc`, CRT objects and libgcc. A new check requires every
  definition of `memcpy`, `memmove`, `memset`, `memcmp`, `bcmp` and `strlen` to come
  from an input under `build/`, so `compiler_builtins` cannot supply them silently.
  Admitting these rlibs is the consequence D-003 foresaw, not an allowlisted finding.
- **Why:** one syscall layer, one allocator, one startup and one crypto library to
  test and maintain; the experimental branch shows how large a second runtime gets.
- **Consequences:** Rust code sees C's conventions at the boundary (`-1` and `errno`
  for the POSIX-style functions, negative errno for the Slopinux ones) and wraps them
  in `Result`. `unsafe` stays in the FFI crate and at raw memory, each block with a
  `SAFETY` comment, enforced by Clippy's `undocumented_unsafe_blocks`. Clippy joins
  `make analyze`; Rust binaries join `repro-check`. A panic prints one line,
  `sloplibc: panic at FILE:LINE:COL: MESSAGE`, and aborts (SIGABRT).
  The Rust overflow checks replace a UBSan trap build for Rust code.

## D-066 — SHA-512 and Ed25519 go into C slopcrypto

- **Date:** 2026-12-05 · **Status:** accepted (owner, 2026-12-05).
- **Problem:** SPAM needs Ed25519 signatures (RFC 8032), which need SHA-512. slopcrypto
  is C and already has SHA-256, HMAC, PBKDF2 and `getrandom`, used by `login` and
  `passwd`. D-003 suggests Rust for crypto.
- **Options:** add them to C slopcrypto; write them in Rust inside SPAM or a Rust
  crypto crate.
- **Choice:** C slopcrypto, with the same gates as its existing code: official test
  vectors (FIPS 180-4 for SHA-512, RFC 8032 §7.1 for Ed25519, including rejection of
  non-canonical encodings and small-order points), the UBSan trap build, `make analyze`
  and constant-time handling of secret data in signing.
- **Why:** one crypto library for every component, C or Rust, with one test suite;
  SPAM calls it through FFI (D-065).
- **Implementation (Stage 8 #2, 2026-12-05):** `sha512.c`, `fe25519.c` (five 51-bit
  limbs, products in `unsigned __int128`, which GCC compiles to `mul` with no helper),
  `ge25519.c` (RFC 8032 §5.1.4 extended-coordinate formulas, §5.1.2/§5.1.3 encoding
  and decoding), `sc25519.c` (bit-serial reduction mod L with masked subtraction) and
  `ed25519.c`. Constants are computed, not typed: the SHA-512 round constants and
  initial values from the prime roots with exact integers, L's bytes from its decimal
  value, and `d`, `2d`, `sqrt(-1)` and the base point B as 51-bit limbs with exact
  integers (B's x checked against the decimal value in RFC 8032 §5.1). They are
  `const` data; `slopcrypto-test` recomputes each from its definition and decodes B's
  encoding (review of #76: the first version computed them at run time into a lazy
  cache and fell back to the identity if B failed to decode).
  - API: `slop_ed25519_public_key(seed, pk)`, `slop_ed25519_sign(seed, msg, len, sig)`
    and `slop_ed25519_verify(pk, msg, len, sig)` returning 1 or 0. Signing derives the
    public key itself instead of taking it from the caller, because signing with a
    mismatched public key reveals the private key.
  - Verification is cofactorless ([S]B = R + [k]A, compared as encodings) and strict:
    S must be below L (RFC 8032), and the public key and R must be canonical, on the
    curve and not of small order. Without the small-order check a signature with
    R = B and S = 1 verifies for every message under the identity key; the test
    suite has that forgery as a case. A key of mixed order (small-order component
    plus a prime-order one) is not rejected: key generation never produces one, and
    signing under such a key still needs the discrete logarithm of its prime-order
    part, so accepting it gives nobody more than the key's owner already has.
  - Secret data (the clamped scalar, the nonce, intermediate points) never decides a
    branch or a memory index: the scalar multiplication always doubles and adds and
    keeps the sum through a mask, and the reduction mod L always subtracts and keeps
    the result through a mask. This is by construction; timing has not been measured.
    `slopcrypto-test.sh` checks the compiled code: the field select has no
    conditional branch and the scalar multiplication exactly one (its loop), so a
    compiler turning the mask back into a branch fails the test. What counts as secret
    is listed in `ed25519-internal.h`; secrets and the intermediate points of a scalar
    multiplication are wiped with `slop_wipe` after use.
  - Review of #76 also made `sc25519_reduce` abort on an input over 68 bytes (it used
    to reduce a prefix silently) and made signing safe when the signature buffer
    overlaps the message (it is built locally and copied out at the end); both have
    regression tests that failed before the change.
  - Vectors: the RFC 8032 §7.1 set is extracted from the RFC text by a script, and 64
    more keys and signatures come from OpenSSL (through Python `cryptography`), an
    independent implementation; both generated headers are committed and `make check`
    needs neither tool.
- **Consequences:** like the rest of slopcrypto, it has had no independent review and
  is never described as secure or production-ready (AGENTS.md §8a).

## D-067 — SPAM's formats, version order and constraints; `bcmp` in sloplibc

- **Date:** 2026-12-05 · **Status:** accepted (agent, within D-064; open to the owners'
  review in the Stage 8 #3 PR).
- **Problem:** D-064 chose a TOML subset and JSON and the specification asks for
  SemVer comparison "when packages follow SemVer", but neither says which subset,
  how non-SemVer versions order, or what `xyz@1.2` and dependency constraints mean.
  Separately, the first Rust code that compares slices failed to link: rustc emits
  calls to `bcmp`, which sloplibc did not have.
- **Choices** (full rules in SPAM.md, "Formats and versions"):
  - TOML subset: strings, 64-bit integers, booleans, arrays, inline tables, tables,
    arrays of tables, dotted keys. Floats, dates and times, multi-line strings and
    non-decimal integers are rejected as unsupported: nothing SPAM reads needs them,
    and an error is better than a guess. Every redefinition is an error.
  - JSON: RFC 8259 with duplicate keys rejected (two readers could otherwise see
    different values), numbers kept as text (sizes are 64-bit integers; no rounding
    through floating point), and sorted keys on output so the same metadata always
    gives the same bytes to sign.
  - Versions: SemVer 2.0.0 precedence for SemVer versions; the Debian/RPM convention
    for the rest (letters after a number sort later, `~` starts a pre-release), with
    both kinds placed in one element order so the order stays total and transitive
    across them. The first draft let letters sort before the end of a version, which
    put `9.6p1` before `9.6` and was inconsistent with SemVer's pre-release rule; the
    unit and fuzz tests now check sequences of both kinds.
  - Constraints: a bare version is a prefix (`1.2` = the 1.2 series, what the
    specification's `xyz@1.2` needs); `=` is exact; `>`, `>=`, `<`, `<=`; `^` and `~`
    for SemVer as in common package managers. Pre-releases match only constraints that
    name a pre-release of the same MAJOR.MINOR.PATCH.
  - Limits on hostile input: JSON depth 64, TOML depth and key parts 32, versions and
    constraints 128 characters, 16 comparators.
  - `bcmp` is added to C sloplibc (`string.c`) with a libc-test case. It is a compiler
    helper like `memcpy`: the audit's check 7 already requires it to come from
    `build/`, and `compiler_builtins` must not supply it.
- **Review of #77 (2026-12-05):** three version bugs fixed, each with regression
  cases that the old code failed (checked with a probe against the old library):
  pre-releases were excluded from constraints only in SemVer form, so `*` and
  `>=1.0` matched `2.0~rc1` (now any `~` version is a pre-release); malformed SemVer
  such as `1.0.0-rc_1` fell back to a generic version that sorts after `1.0.0` (now
  an error, `BadSemver`); `=1.2` matched no SemVer version (now a short SemVer bound
  is filled with zeros for `=`, so `=1.2` is `=1.2.0`; an error was considered but
  would make exact pins of generic versions such as `=9.6` impossible, and series
  semantics would duplicate the prefix form). Also: JSON numbers are a validated
  type, so the writer cannot emit invalid JSON; JSON error columns count characters
  like TOML's; signatures cover written bytes only; `bcmp` relies on `-fno-builtin`.
- **Consequences:** a recipe that needs a float or a date cannot be written in
  `package.toml` until the subset grows (a new decision). `^` and `~` match only
  SemVer versions (three-part), as bound and as candidate.


## D-068 — Stage 9 (networking) starts before Stages 6–8; its scope includes DHCP

- **Date:** 2026-12-04 · **Status:** decided by the owner.
- **Note on numbering:** the Stage 9 records were first written as D-050–D-055 on
  their branch. They are D-068–D-073 because `main` had reached D-067 (Stage 8) when
  the branch was last merged with it; D-074 records the PR #67 review.
- **Problem:** the owner asked for Stage 9 while Stages 6 (system management), 7
  (stabilisation) and 8 (packages and crypto) are unfinished, and the stage had no
  acceptance criteria.
- **Choice (owner):**
  - Stage 9 starts now. It needs nothing from Stages 6–8: slopnet runs as root, as
    every service does today, and goes into the initramfs directly.
  - The criteria in ROADMAP.md Stage 9 are accepted, with a DHCPv4 client added
    (work item #8, criterion 7). IPv6 addresses and routes are configured
    statically; there is no DHCPv6 or router-advertisement handling of our own.
  - This session's machine is an arm64 Mac; the owner chose to build and test in an
    emulated x86_64 Arch Linux container on it (D-070 records how tests run there).
- **Consequences:** Stage 6 work that touches the same files (slopinit units,
  initramfs scripts) merges with Stage 9's; whoever merges second resolves it.

## D-069 — Stage 9 parsers are written in C

- **Date:** 2026-12-04 · **Status:** decided by the owner.
- **Problem:** D-003 names networking as a place where Rust may fit better. slopnet
  parses three kinds of untrusted input: netlink replies (from the kernel), DNS
  replies and DHCP messages (from the network).
- **Options:** C with generated-input tests and UBSan trap builds, as for the shell
  parser and TZif files; Rust for the DNS and DHCP parsers, which would be the first
  Rust component on `main` and need Rust/C linking, a pinned toolchain and audit work.
- **Choice (owner):** C. Each parser reads through one bounds-checked cursor type
  that refuses to read past its end, has a generated-input test in `make check`
  run on a UBSan trap build, and hand-made malformed cases.
- **Why:** the parsers are small; the existing test discipline covers this class of
  code; a first Rust component is a larger decision than this stage needs.

## D-070 — Building and testing Stage 9 on an arm64 Mac

- **Date:** 2026-12-05 · **Status:** in use for Stage 9 (owner chose Docker, D-068).
- **Problem:** the build host of DEPENDENCIES.md is x86_64 Arch Linux; this machine
  is an arm64 Mac. In an x86_64 container emulated by Docker Desktop (Rosetta), GCC
  and QEMU work, but Slopinux's static test binaries die with SIGTRAP (exit 133)
  before `main`, so the host suites cannot run there.
- **Choice:** reuse the `slopinux-dev` image and test VM made for the Rust experiment
  (D-047 on the `rust-rewrite` branch, `scripts/dev-container/`): compile and run the
  build-side checks in the container; run the host suites in a QEMU guest booted from
  the image (a real x86_64 Linux kernel, TCG, unprivileged user, `lo` up as on a
  normal host); run `make run-tests` in the container (TCG). The scripts stay on that
  branch; this session ran local copies adapted to `main`'s targets.
- **Known limits:** `slopsh-fuzz` has a fixed 90-second budget and runs out of time in
  the emulated guest after about 10,800 of its 12,288 inputs (no crash, trap or
  per-input timeout); everything else passes there. A result from this setup names
  it, so it is not mistaken for a native run.
- **Follow-up:** porting `scripts/dev-container/` to `main` (with targets that match
  `main`'s Makefile) would make this setup reproducible for every agent.

## D-071 — Network card drivers in test images come from the kernel's own modules

- **Date:** 2026-12-05 · **Status:** in use for the Stage 9 QEMU network test.
- **Problem:** the Stage 9 QEMU suite needs a network card. The Arch kernel used for
  `make run-tests` builds `virtio` and `virtio_pci` in, but `virtio_net` (with
  `failover` and `net_failover`) and `e1000` are loadable modules. A Slopinux image
  had no way to load a module.
- **Options:** require a kernel with the drivers built in (a custom kernel build, a
  large download and new build dependency); use QEMU's e1000 (still a module here);
  load the matching modules from the kernel package at boot.
- **Choice:** load modules. sloplibc wraps `finit_module(2)`; `slopbox insmod FILE
  [PARAM...]` loads one file. At build time `scripts/kernel-module.py` reads the
  release from KERNEL's boot header, takes `virtio_net` and its dependencies from that
  release's `modules.dep` under `/usr/lib/modules`, decompresses them (zstd needs
  Python 3.14's `compression.zstd`; xz and gzip use the standard library) and checks
  that each is an x86_64 ELF relocatable file. The image's `modules` oneshot loads
  them in `load-order`, before the `network` unit.
- **Why:** kernel modules are part of the Linux kernel, the one pre-existing component
  a Slopinux image may contain (AGENTS.md §3); they are copied, not built or changed.
  The modules must match the booting kernel exactly, which a lookup by its release
  guarantees; the kernel itself refuses a mismatched one.
- **Consequences:** the network image is not reproducible across kernels, only for one
  kernel. `make check` does not build it (it needs the kernel's module tree);
  `make run-tests` does. No module autoloading (no udev, no `modprobe`): an image
  lists the modules it needs.

## D-072 — slopnet configuration: one file per interface under /etc/slop/slopnet

- **Date:** 2026-12-05 · **Status:** implemented (Stage 9 #6). Changes the file
  named in ROADMAP.md Stage 9 item 6 and criterion 6.
- **Problem:** the roadmap named one file, `/etc/slopnet.conf`. The SSI conventions
  (ARCHITECTURE.md §6) put configuration under `/etc/slop/<component>/` in
  `key = value` lines. One flat file would also need sections to hold several
  interfaces, and `key = value` has no sections.
- **Choice:** one file per interface, `/etc/slop/slopnet/IFACE.conf`, with the keys
  `method`, `address`, `gateway` and `nameserver` (format in SLOPNET.md). The file
  name gives the interface. `slopnet up` reads and checks every file before it
  changes anything. Run as root, it refuses files not owned by root or writable by
  others. Since D-074 the files are parsed by the shared configuration parser
  (`slopconfig.h`, D-049) with its syntax and limits; slopnet keeps its own keys,
  the ownership check and the refusal of symlinks. `slopnet dhcp` without an argument takes the one interface whose file
  says `method = dhcp`.
- **Also:** `slopbox sleep SECONDS` (whole seconds) was added. The DHCP QEMU test
  waits for the lease with it, because Slopsh has no sleep builtin.

## D-073 — DHCP client and resolver design

- **Date:** 2026-12-05 · **Status:** implemented (Stage 9 #4 and #8).
- **Problem:** make a DHCPv4 client and a DNS resolver whose logic can be tested
  without a network, with the fewest moving parts.
- **Choices:**
  - The DHCP state machine (`slopnet/dhcp.c`) is pure. It gets the time in
    milliseconds and each received datagram. It returns what to send, apply or
    remove. The host test drives it with a simulated clock and server through
    every state change: backoff, offer selection, NAK, renewal, rebinding and
    expiry. `dhcp_io.c` alone touches sockets and netlink.
  - Messages go over an ordinary UDP socket on port 68, bound to the interface with
    `SO_BINDTODEVICE` and allowed to broadcast. Before an address exists, the kernel
    sends from 0.0.0.0. The client sets the broadcast flag, so the server's reply
    reaches the socket without a packet socket. A packet socket would mean building
    IP and UDP headers by hand. The cost: a server that ignores the broadcast flag
    is not supported.
  - Retransmission follows RFC 2131 §4.1 (4 s doubling to 64 s) without the
    optional random jitter. There is no ARP probe and no DECLINE. INIT-REBOOT is
    not used, so a restart begins with DISCOVER. These are listed as limits in
    SLOPNET.md.
  - The resolver (in sloplibc since D-074) reads `/etc/hosts` first; any match there
    means DNS is not asked.
    Each UDP query uses its own connected socket and a random ID from `getrandom`,
    and the reply must repeat the question. The kernel then drops datagrams from
    other sources, and a spoofed reply must also guess the ID and port. UDP replies
    are at most 512 bytes (no EDNS); a truncated reply is repeated over TCP.
- **Why:** pure state machines and parsers are what the fuzz and unit tests can
  reach (D-069). What is left out is not needed on QEMU's network or a simple
  home network; it is listed so that it is not mistaken for support.

## D-074 — The resolver and TCP connect become a sloplibc API for SPAM

- **Date:** 2026-12-05 · **Status:** implemented (review of PR #67, for Stage 8).
- **Problem:** Stage 8 is SPAM (D-064), the first component besides slopnet that uses
  the network, and its first Rust component calls the C sloplibc through FFI (D-065).
  The resolver lived inside `slopnet` (`resolv.c`, `dns.c`, `cursor.c`), used static
  buffers, and only `slopnet` could call it. `spam install` runs as an ordinary user.
  The review also found two `getrandom` wrappers (sloplibc and slopcrypto) and
  slopnet's own `key = value` parser next to the shared one (D-049).
- **Choices:**
  - `sloplibc/include/slopresolv.h` declares `slop_resolve`, `slop_resolve_text`,
    `slop_resolv_conf_read`, `slop_tcp_connect` and `slop_tcp_connect_addrs`
    (SLOPNET.md lists them). The functions are re-entrant: no static or global
    state, every buffer comes from the caller (a 64 KiB `struct
    slop_resolve_buffer` holds the largest TCP reply), nothing is allocated. A
    `timeout_ms` argument bounds a whole lookup. The status tells found, no such
    name, no data, server failure (an error reply or a malformed one), no reply, no
    nameservers, bad name and local error (with an errno) apart, each with a fixed
    text. `slopnet lookup`, `ping`, `connect` and `check` call these functions;
    there is one resolver.
  - `slop_tcp_connect` resolves both families and tries each address in the
    resolver's order (hosts-file order, or IPv4 before IPv6 from DNS). Each attempt
    gets an equal share of the time that is left, so a silent first address cannot
    use the whole limit. It returns a plain blocking, close-on-exec socket, or a
    negative errno, so that a later TLS layer can wrap it; TLS is not part of this.
  - The DNS parser (`sloplibc/src/dns.c`, internal header) and the bounds-checked
    cursor move into sloplibc; the cursor becomes public (`slopcursor.h`,
    `slop_cur_*`) because slopnet's netlink and DHCP parsers still use it. The DNS
    hand-made cases and fuzzing move from `slopnet-parser-test` to `resolv-test`
    (`make resolv-unit`, `resolv-fuzz`); the scripted DNS server and its cases move to
    `tests/sloplibc/` (`make resolv-host-test`), which also tests the time limit, file
    refusals and TCP connect. All run in `make check`.
  - **Safe for an ordinary user.** The hosts file and resolv.conf are read only if
    they are regular files of at most 64 KiB, owned by root or the effective user,
    and not writable by group or others; otherwise the lookup ends with a local
    error (EINVAL, EFBIG, EACCES). (The owner rule now applies only to files the
    caller names; superseded for `/etc/hosts` and `/etc/resolv.conf` by D-084.) Opening uses `O_NONBLOCK`, so a FIFO cannot hang
    the caller. No environment variable (`RES_OPTIONS`, `HOSTALIASES`, ...) is read.
    The QEMU suites run lookups and TCP connections as root and again as the Stage 6
    test account `sloptest` (a `usercheck` unit with `user = sloptest`), and check
    that the account cannot change addresses.
  - **One `getrandom`.** sloplibc's `getrandom` (sys/random.h) is the only syscall
    wrapper. slopcrypto's `slop_getrandom` keeps its contract (fill the whole buffer,
    0 or -1) as a loop over it; libc-test tests the wrapper, slopcrypto-test the loop.
  - `slopnet up` parses its files with `slop_config_parse_buffer` after reading them
    with its own ownership and symlink checks (D-072).
  - `EFBIG` joins sloplibc's errno list (D-062) for the over-large file.
- **Why:** one resolver with one set of tests; an interface a Rust caller can use
  through FFI without global state; the checks that matter once the caller is not
  root.
- **Consequences:** the resolver keeps its limits (D-073): no search domains, cache,
  EDNS or DNSSEC. A hosts file over 64 KiB is refused rather than read in part.
  Addresses from DNS stay IPv4-first; an RFC 6724 ordering is not implemented.

## D-075 — A user-database lookup that finds nothing leaves errno alone (POSIX)

- **Date:** 2026-12-05 · **Status:** implemented (#63). Replaces D-047's sentence "A missing file or entry is `ENOENT`". The rest of D-047 stands.
- **Problem:** `getpwnam`, `getpwuid`, `getgrnam`, `getgrgid` and `getspnam` (and the `slop_*_file` variants) returned NULL with `errno = ENOENT` when the database was read correctly but had no such entry. POSIX says such a lookup returns NULL and leaves `errno` unchanged. The portable `errno = 0; p = getpwnam(x); if (!p && errno == 0)` therefore reported every unknown user as an error, and a missing file looked the same as a missing entry.
- **Options considered:** keep `ENOENT` and document the deviation, or follow POSIX. Following POSIX was chosen when the open issues were assigned (the issue left both open).
- **Choices:**
  - Not found returns NULL with `errno` exactly as the caller left it: the lookups save it on entry and restore it.
  - Real failures keep setting `errno`: `ENOENT` for a missing file, `EINVAL` for a malformed entry or an invalid lookup name, `EPERM` for a file the privileged-reader check refuses, `E2BIG`, `EOVERFLOW`, `EISDIR`, `ENOMEM`, and the `open`/`read`/`close` errors.
  - `getgrouplist`-style helpers and `initgroups` are unchanged: a user in no group is not an error, and a missing `/etc/group` is `ENOENT`.
  - Every caller in the tree was audited. Callers that tell the cases apart now set `errno = 0` first:
    - slopinit's `user`/`group` resolution: "user 'x' does not exist" versus "user 'x' cannot be resolved: REASON".
    - `login`: journal reason "unknown user"/"missing shadow entry" versus "identity database error: FILE: REASON". The console message, the dummy PBKDF2 work and the 2 s delay are identical.
    - `passwd`: "the user x does not exist", "the account for uid N does not exist", or "cannot look up ...: REASON".
  - Slopbox `id`/`whoami` never used `errno`; they print the number when no name is found and are unchanged. `slopuser` does not use the lookups.
- **Why:** portable code and the POSIX contract work unchanged, and a missing database file (`ENOENT`) can no longer be mistaken for a missing account.
- **Evidence:**
  - 2026-12-05, on the PR #90 branch (emulated setup of D-070): the libc suite checks `errno == 0` and an unchanged preset `EBADF` after a not-found lookup in all five functions, `ENOENT` for missing passwd, group and shadow files, and the 1 MiB file without entries; the unfixed library failed these 10 checks in every variant. `slopinit-test` (2 new checks) and `passwd-test` (2 new checks) failed before the caller changes and passed after them.
  - 2026-12-06, on the branch split out of PR #90 after its review (same emulated setup, test VM): `libc-test` in the default and UBSan builds PASS in all four runs each (the debug-allocator builds exceeded the script's 60 s per-run limit under emulation, exit 124); `slopinit-test` (137 checks) and `passwd-test` in the regular and UBSan builds PASS. On x86_64, CI run 47646766846 for PR #103 (2026-12-06, head `5eeda85`): `make check` PASS, including `libc-test` in all four builds (the debug-allocator builds too), `slopinit-test` and `passwd-test` in both builds.
- **Consequences:** a caller that wants to tell the cases apart must clear `errno` first; `pwd.h`, `grp.h` and `shadow.h` say so. No code in the tree relies on `ENOENT` meaning "no such user" any more.

## D-076 — Trusted reads of passwd, group and shadow for privileged processes

- **Date:** 2026-12-05 (first delivered on PR #90; re-delivered on its own pull request after that PR's review, 2026-12-06) · **Status:** implemented (#61). Amends D-047's bullet "Privileged callers ... must still check ownership, mode and hard-link count of the opened file; the parser checks type, not trust". The library now does that check itself for every privileged reader, on the descriptor it reads. D-048's path checks in `login` and `passwd` stay as an extra layer.
- **Problem:** since #48, `initgroups()` read `/etc/group` in trusted mode, but `getpwnam`, `getpwuid` and `getspnam` did not. Yet `login`, `passwd` and slopinit's per-service users base privilege decisions on `/etc/passwd` and `/etc/shadow`. Callers could not check the opened file (the descriptor is internal). The path checks in `login` and `passwd` were a check-then-open race, and slopinit did no check at all.
- **Options considered:**
  - `_trusted`/checked variants of every lookup: every privileged call site must remember them, and library code calling `getpwnam` bypasses them.
  - A process-wide switch set at start: forgetting it silently reads untrusted files.
  - Trusted mode keyed to the effective uid, plus the switch for test builds. Chosen.
- **Choices:**
  - A process whose effective uid is 0 always reads passwd, group and shadow in trusted mode. So does any process that called `slop_userdb_require_trusted(owner)` (`<slopuserdb.h>`). `initgroups` is always trusted, as before.
  - The check is on the opened descriptor (`fstat` after `open(O_NONBLOCK)`). The file must be a regular file owned by the trusted owner (root), not writable by group or others, with exactly one hard link.
  - For `/etc/shadow` the library also refuses any group or other permission bit (0600 or stricter). A group- or world-readable shadow has already leaked its hashes, and refusing it makes the mistake loud. Every Slopinux image installs shadow 0600 and the writers always write 0600 (confirmed below).
  - A refused file fails with `EPERM` and a reason (e.g. "/etc/shadow: untrusted file: more than one hard link", D-077), never as "not found".
  - Deliberately not checked, as for the group file since #48: the containing directory and symlinks in the path. A symlink is followed and its target is checked. `login` and `passwd` still refuse a symlinked file and an unsafe `/etc` with their own path checks (D-048). `login` now runs those checks after the lookups, so the journal names the library's specific reason.
  - `slop_userdb_require_trusted(owner)` lets the unprivileged test builds exercise the check on scratch files they own: `passwd-test` and `slopuser-test` pass their own uid. The production `passwd`, `slopuser`, `login` and slopinit pass 0.
  - With effective uid 0 the call refuses any other owner (`EPERM`) and root stays the owner, so a relaxed check can never apply in a privileged process, whatever binary it is. Trusted mode cannot be turned off.
  - Trusted callers (effective uid 0): slopinit's unit resolution and `initgroups`, `login`, setuid `passwd`, `slopuser` (including `check`), any root shell command.
  - Unchecked callers (unprivileged, informational): Slopbox `id`/`whoami` run by a user, and the host unit tests that do not opt in.
- **Why:** keying the check to the effective uid makes the safe path the default for every privileged program, including future ones and library code, with nothing to forget. The switch only exists so unprivileged test builds can run the same code.
- **No image ships an accessible shadow file (asked for in the PR #90 review, 2026-12-06).** Refusing a group- or world-accessible `/etc/shadow` locks every login, so every shadow file the project produces was traced:
  - Sources: only `config/slop/login-overlay/etc/shadow` and `config/slop/stage6-overlay/etc/shadow` exist (git stores them 0644, so every builder sets the mode itself). `tests/slopinit/` supplies passwd and group, no shadow; the slopnet guest overlays have no `/etc/shadow`.
  - `scripts/make-slopinit-initramfs.sh` (the login image and its UBSan build, the only initramfs with an overlay that has a shadow file) copies overlay files as 0644 and then sets `/etc/shadow` to 0600; `scripts/mkcpio.py` stores `st_mode & 07777` and uid/gid 0 for every entry. `scripts/make-initramfs.sh` (slophello, libc-test, rust-test, spam-unit) packs one binary and no `/etc`.
  - `scripts/make-stage6-root-image.sh` sets 0600; `scripts/make-disk-image.sh --tree` sets 0600 again and chowns the whole tree to 0:0 inside fakeroot before `mke2fs -d`. This covers `build/stage6-root.img`, its UBSan build and the copies that `run-test-stage6-crash` and `run-test-userdb-recovery` boot. The probe image of `run-test-stage6-disk` has no `/etc`. Agent C saw mode 0600 in the built root image with `debugfs stat` on 2026-12-06.
  - Writers: `slopuser` and `passwd` write shadow only through `slopuser/db.c`, always with mode 0600: `stage_file()` creates the temporary file with `O_CREAT|O_EXCL` under `umask(0)` and mode 0600, then `fchown`s it to the old file's owner and `fchmod`s it to 0600 before any data is written, and renames it over the old file. A new file gets the effective uid (root in the installed tools).
  - Going forward: `make-disk-image.sh` now reads `/etc/shadow` back from every tree-mode image with `debugfs` and fails the build (removing the image) unless it is a regular file owned 0:0 with no group or other bit. Shown failing on 2026-12-06 in the dev container of D-070: a copy of the script without its `chmod 0600` built images with shadow 0640, 0604 and 0660, and each was refused (0600 and 0400 passed). Every console suite also covers it at run time, because each root login is a trusted read of the shadow file: an image with an accessible shadow could not pass any of them. `run-test-login` and `run-test-stage6-system` additionally assert root:root, 0600 and one link after `passwd` (D-083).
- **Evidence:**
  - 2026-12-05, on PR #90's branch (arm64 Mac, x86_64 container, host suites in the TCG test VM of D-070), in QEMU as root (`run-test-libc`): root-owned scratch files are checked. A group- or world-writable, hard-linked or uid-1000-owned passwd, a world-writable group, and a group- or world-readable shadow are refused with `EPERM` and the expected reason. A 0400 shadow is accepted. Root cannot relax the owner. The unfixed library failed 12 of these checks.
  - Same day and setup, on the host: a child process that opts in checks the same rules with its own uid.
  - The real ext4 root (`run-test-userdb-recovery`, boot 1; PR #90's branch 2026-12-05 and this branch 2026-12-06, TCG in the dev container): `login` refuses root and a `slopctl reload` of the `user = alice` unit fails, each with the reason in the journal or on the console, for a group-writable, hard-linked and non-root-owned `/etc/passwd` and a group-readable and hard-linked `/etc/shadow`. `slopuser check` reports each. The unit's console diagnostic failed before this change.
- **Consequences:**
  - An administrator who runs `chmod 644 /etc/shadow` locks every login until it is fixed (through `slop.rescue`, D-077).
  - A root process cannot read a database it knows to be unsafe; `slopuser check` reports why.
  - The directory and symlink limits above remain.

## D-077 — The account database writer validates; FILE:LINE diagnostics; the `slop.rescue` boot

- **Date:** 2026-12-05 (first delivered on PR #90; re-delivered on its own pull request after that PR's review, 2026-12-06, with the rescue clean-up below) · **Status:** implemented (#62). Keeps D-047's rule that a malformed entry fails the whole file and adds what makes it survivable: writer validation, a location for the damage, and a recovery path. Amends D-051: the directory `fsync` result is now checked.
- **Problem:** one malformed line in `/etc/passwd` (a crash mid-edit, a typo) stops every login, root's included, and fails every per-service user unit. The supported writers did not validate what they published; only line length and NUL bytes were checked. Nobody could see where the damage was, and there was no way in without `login`.
- **Choices:**
  - **Writer:**
    - `slopuser` and `passwd` (through `slopuser/db.c`) validate the complete new passwd, group or shadow file with `slop_userdb_validate()`, which runs the lookups' own line splitter and parsers.
    - `add` and `del` check all three new files before anything is staged.
    - A file any reader would reject is refused with `EINVAL` and "refusing to write an invalid database: FILE:LINE: REASON", and nothing is written.
    - The write itself: temporary file in the same directory with `O_EXCL`, full write, `fsync`, `rename`, `fsync` of the directory. A failed directory `fsync` is an error; when the rename had already happened, the message says the file was replaced but may not survive a crash. Multi-file changes use D-083's staged commit; the validation before publishing applies to it too.
  - **Diagnostics:**
    - The lookups stay silent. After a failed lookup, validation or check, `slop_userdb_error()` returns "FILE:LINE: REASON" for a malformed line (1-based; this includes an over-long line or a NUL byte). It returns "FILE: REASON" for a file that cannot be used: missing, not regular, untrusted, or over 1 MiB. A successful or not-found lookup clears it.
    - `slopuser check` (new) reads the three files exactly as the lookups do, trust check included. It prints one line per problem (every malformed line, not only the first) and exits 1 if there is any. It writes nothing and takes only a shared lock (D-083).
    - slopinit's unit resolution names the line ("user 'alice' cannot be resolved: /etc/passwd:3: expected 7 colon-separated fields"). `slopctl reload` now also logs its configuration errors.
    - `login` writes the diagnostic to the journal only; `passwd` prints it.
  - **Recovery:**
    - The whole word `slop.rescue` on the kernel command line, read from `/proc/cmdline`, makes PID 1 start `/bin/slopsh` as root on the console's real tty (a new session, with the tty as controlling terminal).
    - This happens after `/dev`, `/proc`, `/sys`, `/run` and `/tmp` are mounted and before any unit or account file is read. No password, no network, no extra daemon.
    - PID 1 reaps every child while it waits.
    - **When the shell exits, PID 1 stops everything it left running** (added after the PR #90 review, which found that a job started in the background from the rescue shell kept running as root into the normal boot, outside any unit and with nothing to stop it): if PID 1 still has children, it sends SIGTERM and then SIGCONT to every process (`kill(-1, ...)` from PID 1 reaches all processes except PID 1; kernel threads ignore it; SIGCONT lets a stopped process act on the SIGTERM), reaps for at most 3 s, then sends SIGKILL and reaps for at most 5 s more, and logs what it did ("rescue: N leftover process(es) ended", or that some did not exit after SIGKILL, for instance one blocked in the kernel). At that point no unit has started, so every process but PID 1 came from the rescue shell; and every such process is a child of PID 1 (orphans are reparented to it), so "no children left" (`ECHILD`) means none is left. The wait is bounded at 8 s; a process that survives SIGKILL is reported and the boot continues, because it cannot be ended from userspace anyway.
    - Then the normal boot continues: units load from the repaired files and the login prompt appears.
    - A `kill -TERM 1` or `kill -INT 1` from the shell powers off or reboots instead, without starting a unit.
    - The procedure is in ARCHITECTURE.md §9.
  - **Security trade-off:**
    - The option needs no credentials, so anyone who can change the kernel command line gets a root shell. That is no new privilege: the same person can already boot `init=/bin/slopsh` (a root shell without `/proc`, `/dev` or a clean way back) or any other init.
    - Kernel command-line and console access are physical or boot-loader access, which the security model leaves out of scope. Protecting them (boot-loader password, locked console) is the administrator's job, and becomes Slopinux's when a boot loader is chosen.
    - Remote and unprivileged local users cannot set the option.
    - What the rescue shell changed on disk stays (that is its purpose); only its processes are ended.
- **Why:**
  - Validation at the only writer keeps Slopinux's own tools from creating the lockout.
  - The location turns "everything fails with EINVAL" into a one-line fix.
  - The rescue boot is the smallest way in that needs nothing from the damaged files, and it keeps D-047's fail-closed reader rule. Ending its processes before the boot continues keeps "no root process runs outside a unit or a login session" true after a rescue.
- **Evidence:**
  - 2026-12-05, on PR #90's branch (arm64 Mac, x86_64 container, host suites in the TCG test VM, D-070): the libc suite checks the recorded FILE:LINE for passwd, group and shadow damage, missing files and invalid names, the validator's per-line reports and that validation leaves earlier lookup results intact. `slopuser-test` covers `check` output and status, and shows that `add` on a damaged passwd and `passwd` on a damaged shadow are refused with the line named, all three files byte-identical; the unfixed tools failed 14 of these checks.
  - Same day and setup, QEMU TCG (`run-test-userdb-recovery`, five boots on a copy of the real ext4 root, 80 checks then): a truncated `/etc/passwd` line is reported by `slopuser check` and refused by `slopuser add`. At the next boot slopinit names it on the console and root's login fails with only "Login incorrect". A `slop.rescue` boot gives a root shell without login. The file is repaired with `grep -v`, `chmod` and `mv`, `slopuser check` passes, and `exit` continues to the login prompt. Root logs in and the journal holds login's FILE:LINE record. The next normal boot logs in root and alice. `kill -TERM 1` in a rescue shell powers off without starting units. Without the slopinit part the same suite failed 18 of 72 checks.
  - 2026-12-06, this branch, `make run-test-userdb-recovery KERNEL=/boot/vmlinuz-linux-zen TIMEOUT=300` in the dev container (QEMU 11.1.4 TCG, no KVM): PASS, 86 checks, 117 s with make; boots 43.6, 18.7, 19.3, 21.9 and 9.1 s; PBKDF2 steps 2.4 s (successful login), 2.4 s (refusal at the getty prompt, timed to `Login incorrect`, before login's 2 s delay) and 4.3-4.5 s (refusals from the shell, timed to login's exit, after the delay), all from the suite's `qemu-timing:` lines. In boot 3 the rescue shell started `/bin/slopbox sleep 1001 &` and, after `trap '' TERM HUP`, `/bin/slopbox sleep 1003 &`; both were running before `exit`; slopinit logged "stopping the processes the rescue shell left running", "processes still running 3000 ms after SIGTERM; sending SIGKILL" and "2 leftover process(es) ended", and neither `/proc/PID` existed after root logged in. The same suite with the slopinit fix reverted failed exactly the three slopinit log checks (3 of 86); in that run the two job checks passed vacuously, because the image links no `sleep` applet and the jobs never started, which is why the test now starts them through `/bin/slopbox` and requires them to be running before `exit`.
  - Deadlines (D-081): 210 s per boot, 25 s for a successful and 30 s for a refused login step, by the rule over both hosts' TCG times: the Mac's above (slowest boot 46.3 s, refused login 6.6 s) and the first x86_64 TCG run (manual run 47654474178 on the fork, head `b9dc8db`, 2026-12-06: PASS, 86 checks, boots 43.74/15.02/15.51/16.11/4.86 s, successful login 2.80 s, refusals 2.80-5.01 s). The slowest boot is still the Mac's, so 210 s; the refusal 6.6 s gives 30 s; the successful-login step stays at the 25 s shared by every normal-image PBKDF2 step. The suite boots the normal Stage 6 root image, no UBSan binaries. Under KVM in CI (first run of this PR) its boots took 24.1, 8.6, 9.3, 5.1 and 1.0 s; KVM times do not set deadlines.
  - Not tested: a process that survives SIGKILL (the 5 s bound and the log line are covered by reading the code only).
- **Consequences:**
  - `slopuser` cannot repair a file it would refuse to write. Repair is by hand from the rescue shell, or with `slopuser del` for an entry whose name field is intact (the result is validated).
  - `slopuser check` does not look for cross-file problems: duplicate names or ids, or a shadow entry without a passwd entry.
  - Leaving the rescue shell takes up to 8 s longer when it left processes behind; a long-running job cannot be carried from the rescue shell into the normal boot (start it as a unit instead).

## D-078 — `/dev/log` rate-limit table: reclaim refilled slots, then evict the least recently used uid

- **Date:** 2026-12-05 · **Status:** implemented (#69). Supersedes the sentence "capped at 64 tracked uids" in D-053.
- **Problem:** `sloplogd` kept one token bucket per uid in a 64-slot table and never freed a slot. Once 64 distinct uids had used `/dev/log` since startup, every datagram from every new uid was dropped and counted only as rate-limited. With per-service users and login users this is reachable on a long-running system, and nothing reports it. While rewriting the limiter, a second defect turned up: the refill reset the bucket clock on every datagram and discarded the partial token. A sender arriving more often than once per token interval (10 ms at the default 100/s) therefore earned no tokens after its burst.
- **Options:**
  - A larger table: only moves the limit.
  - Keep refusing new uids: silences legitimate users for good.
  - Reclaim only refilled slots: still refuses when 64 uids are active.
  - A shared overflow bucket for uids without a slot: refuses a uid because of other uids' traffic.
  - A growing or hashed table: needs an allocator and unbounded memory for no gain.
  - Reclaim refilled slots, else evict the least recently used uid.
- **Choice:** the last option. A uid without a slot takes, in order:
  1. a free slot;
  2. else the least recently used slot whose bucket has refilled to `burst`;
  3. else the least recently used slot.
  - "Recently used" is a per-table 64-bit tick taken by every datagram, allowed or refused, so the choice is deterministic.
  - A new or returning uid starts with a full burst.
  - The refill now credits only the time that whole tokens cost and carries the remainder over.
  - The limiter lives in `sloplog/ratelimit.{c,h}` with an explicit clock.
- **Why:** reclaiming a refilled bucket loses no state, because the uid would have a full burst anyway. Eviction only loses the state of the uid that has been quiet longest. An evicted uid can be evicted again only after 64 other uids have sent since its last datagram, so it gets at most one fresh burst per eviction cycle. A uid that keeps sending, even while refused, is never the victim.
- **Trade-off:** a party cycling more than 64 uids gets round the per-uid limit. The uid is the kernel's `SCM_CREDENTIALS` value, so an unprivileged sender cannot claim another uid. The bypass needs root, `CAP_SETUID`, or control of more than 64 accounts. Root can already write without limit to the root-only ingest socket. Disk use stays bounded by rotation (`max_file_size` × `keep_files`).
- **Evidence:**
  - 2026-12-05, on the PR #90 branch (emulated setup of D-070): `ratelimit-test` against the old code accepted 64 of 200 distinct uids, 6 checks failed. After the fix it passed in the regular and UBSan builds, including a noisy uid that stays limited while 200 newcomers churn the table, reclaim before eviction, and one burst per eviction. The steady-sender case accepted 200 instead of 1,200 before the refill fix, and 1,200 after. A one-off root run in the test VM (not a committed test) sent 100 forged uids to `sloplogd` and `sloplogd-ubsan`: all 100 stored, and a noisy uid kept to its burst of 3 of 20.
  - 2026-12-06, on the split branch: `sloplog-test` and `sloplog-test-ubsan` 56 checks each PASS in the test VM, each running its build of `ratelimit-test`.
- **Consequences:**
  - New test binaries `ratelimit-test` and `ratelimit-test-ubsan` are built by `all`, audited, compared by `repro-check`, and never installed in an image. `sloplog-test` and `sloplog-test-ubsan` run them.
  - There is no committed end-to-end test with more than 64 real uids, because forging credentials needs root.
  - The rate table is still volatile across a daemon restart.
  - #58 (SIGPIPE from a query client that hangs up) was already fixed by `d16d573`; its regression test now covers both a client that closes mid-answer (the daemon's write fails with `ECONNRESET`, no signal) and one that closes before reading (`EPIPE` and SIGPIPE). Only the second can catch a SIGPIPE regression: with `SIG_IGN` reverted it failed with exit status -13 (PR #90 branch, 2026-12-05). The host suite now polls for journal records instead of sleeping a fixed time.

## D-079 — Required-unit depth limit and shared request writes in slopctl/sloplog

- **Date:** 2026-12-05, amended 2026-12-06 after the PR #90 review · **Status:** implemented (#59, #60).
- **Problem:**
  - #59: the depth guard in `start_requirements()` was never counted, so a `requires` loop not marked by cycle detection would recurse until PID 1's stack overflowed. Today no such loop reaches this code: `service_order()` runs at boot and after every reload and marks every unit in a cycle, or depending on one, and `supervise_start_unit()` refuses those. The guard is the second line of defence if that ever changes.
  - #60: slopctl and sloplog sent requests with a single `write()` and reported a stale `errno` on a short write.
- **Options considered:**
  - For #59: thread a depth through a static helper with a limit, or detect loops with a visited set.
  - For #60: write a local loop in each client, add a new shared helper, or reuse the existing `slop_write_all` in `slopinit/util.c`.
  - For testing #59 without forking: a test-only `#ifdef`, or an injected start function.
- **Choices:**
  - `start_unit_depth()` passes `depth + 1`. The limit is `depth >= SLOP_MAX_SERVICES`: a chain of distinct units ends at depth 63, so reaching 64 is a loop. Every unit on the chain is marked FAILED, the root logs one line ("required units nest deeper than 64, a requires loop; not started") and the start returns -1.
  - Each unit this path marks FAILED also stops its active dependents and marks them failed (`supervise_fail_dependents`), as every other failure does. The first version left them out, because the cascade itself stopped at its own depth guard inside a loop; the PR #90 review asked whether dependents were left behind, and they were (see Evidence). The cascade now marks each unit it enters and enters it at most once, so it crosses a `requires` loop and finishes; its recursion is at most the table size deep, and its depth guard and the "dependent failure cascade too deep" log line are gone. On a loop-free table it stops the same units in the same deepest-first order as before.
  - Reuse `slop_write_all`. slopctl and sloplog link `slopinit/util.o`. `slop_write_all` now sets `errno = EIO` when `write()` returns 0, so callers can always print `errno`. slopctl's stdout output is also written fully, and a failure there exits 1.
  - `supervise_start_unit_with(table, index, with_requires, start)`. `supervise_start_unit` is that function with `supervise_start`. The host test passes a fake that marks the unit running.
- **Why:** these are the smallest changes. They need no new data structure beyond a 64-byte per-cascade mark array, no second full-write loop and no test-only build flavour of `supervise.c`. The control path (`control.c`) is unchanged.
- **Evidence:**
  - 2026-12-05, on the PR #90 branch (emulated setup of D-070): before the fix, `slopinit-test` with a requires loop died with SIGSEGV (status 139); after it the suite passed, including a self-requiring unit and a legitimate 64-unit chain that pins the limit. The `slop_write_all` test forces real short writes (a reader that stops and continues the writer across a 1 MiB pipe stream) and an `EPIPE` after a partial write; both passed in the VM. It proves the loop both clients call; it does not drive the two client binaries into a short write, and the `write()`-returns-0 path is covered by inspection only.
  - 2026-12-06, the review finding, in the test VM: a loop below a restarting unit whose running dependent (and that dependent's own dependent) sits after the loop in the table, and a cascade started below a loop. Before the change `slopinit-test` failed 2 of 137 checks: the dependents of a unit failed by the depth limit stayed running, and the cascade stopped at its depth guard ("dependent failure cascade too deep") before it reached the dependent. After it: PASS, 137 checks, with a diamond of dependents still failed by one cascade.
- **Consequences:**
  - sloplog's link line depends on `slopinit/util.o` (a cross-component object).
  - A misconfigured loop now fails cleanly instead of crashing PID 1, and its units' dependents fail with it. `service_order()` cycle marking is still the first line of defence.
  - #68 (same change set, no decision needed): the regular and UBSan variants of the slopuser, passwd, Slopbox and sloplog suites, and `analyze`/`analyze-test`, no longer share scratch paths, and `passwd-test-run` has its prerequisites. The racing pairs failed 11 of 12 `make -j2` runs before and passed 12 of 12 after (PR #90 branch, 2026-12-05).

## D-080 — The real root image has the ext4 journal; an unclean power-off is tested

- **Date:** 2026-12-05 · **Status:** implemented (#64). Amends D-046 and D-054.
- **Problem:** `scripts/make-disk-image.sh` built every image with `mke2fs -O ^has_journal`. That suited the Stage 6 #1 probe, which writes one marker, syncs and powers off cleanly. But the real root (`build/stage6-root.img`, D-054) went through the same command, although it holds `/etc/passwd`, `/etc/shadow` and the persistent system journal, and Slopinux has no `fsck`. An unclean end (QEMU killed, a hang ending in a timeout, a host crash) could leave the filesystem inconsistent with nothing to repair it, and nothing tested that case.
- **Options considered:**
  - Keep the root unjournaled and record a recovery path. Rejected: without a journal the only repair is `fsck`, and the kill test showed real damage.
  - Write a Slopinux `fsck`. Rejected for now: it is a large component, and the kernel's journal replay covers an interrupted power-off without new code.
  - Journal every image or only the root. Chosen: only the root image. The #1 probe keeps `^has_journal` as a minimal, clean-power-off regression of the virtio/ext4 path.
  - Keep mke2fs's default error behaviour `continue`, or record `remount-ro`. Chosen: `remount-ro` (`mke2fs -e remount-ro`), the usual choice for a root filesystem. Once the kernel finds an inconsistency it stops writing instead of building on it, and without `fsck` nothing would repair the added damage later. Setting it in the superblock leaves the kernel command lines unchanged.
- **Choices:**
  - `make-disk-image.sh --tree` runs `mke2fs -O has_journal -e remount-ro`: a 16 MiB internal journal in inode 8. Probe mode keeps `-O ^has_journal`. The fixed UUID and hash seed, `root_owner=0:0`, `E2FSPROGS_FAKE_TIME`, `SOURCE_DATE_EPOCH=0`, the fixed mtimes and fakeroot are unchanged. The journal superblock takes the filesystem UUID and the fake time, so nothing new needs pinning; two builds are byte-identical (`cmp`, `repro-check`).
  - Mounting is unchanged: `root=/dev/vda rw rootfstype=ext4 rootwait`, no `rootflags`. `/` is mounted read-write directly with `data=ordered` and the superblock's `errors=remount-ro`.
  - After an unclean end, the needs-recovery flag is still set. At mount, the kernel (jbd2) replays every committed transaction, drops the uncommitted one, processes the orphan list and logs `EXT4-fs (vda): recovery complete` before the mount completes. No userspace step is involved.
  - If the replay or the mount fails, there is no fallback: root cannot be mounted, the kernel panics, and with `panic=1` and `-no-reboot` the VM ends.
  - The suite `run-test-stage6-crash` (`scripts/tests/stage6-crash-test.py`, in `run-tests`) uses the test-only writer `stage6-crash-writer` (`tests/stage6/crash-writer.c`; audited, in the normal and UBSan root images, in `repro-check`).
    - **Writer:** appends 64-byte records that depend only on tag and index. Every 16 records it fsyncs the log, replaces a state file (temporary file, fsync, rename, directory fsync), and only then prints `durable N`.
    - **Image check:** the suite checks the superblock (journal present, `remount-ro`) and boots a scratch copy four times.
    - **Every boot** must reach the login prompt. As root, `dmesg` must show `/dev/vda` mounted read-write and, after a kill, `recovery complete`. It must show no ext4 error, "mounting unchecked fs", "fs with errors", read-only remount or root-mount failure. `/` must be writable. The verifier must accept every earlier cycle with at least as many valid records, and a state count at least as large, as the last `durable` line the host saw before the kill. `sloplogd` must accept a record that `sloplog` returns.
    - **Boots 1-3** then start the writer and SIGKILL QEMU after 1, 4 and 12 `durable` lines plus 0, 0.5 and 1.5 s, while it is still writing; the suite checks that the writer had not finished or failed.
    - **Boot 4** also logs in as alice and must power off cleanly.
    - The actions are fixed; the exact cut point varies with timing.
- **Why:** the journal turns an interrupted write into a replay the kernel already performs, which is the only recovery available without `fsck`. The kill test shows that it works, and its negative run shows that the risk was real.
- **Evidence (2026-12-05, measured on PR #90's branch, which first carried this change; TCG under Rosetta on an arm64 Mac; kernel 7.3.6-zen1-2-zen; QEMU 11.1.4; mke2fs 1.47.4):**
  - `make run-test-stage6-crash` PASS, 93 checks, four times in the change's own runs: three with `TIMEOUT=300`, one with the default deadline.
  - Boots 2-4 always logged `recovery complete` and kept every acknowledged record, with no bytes after the last valid one (for example, acknowledged/found/state 224/240/224, 1104/1120/1104, 2240/2256/2240). There was no ext4 error line, and both users logged in.
  - **Negative:** the same suite against the same tree imaged by the previous script (no journal, `errors=continue`) failed 22/90, 19/89 and 21/88 checks:
    - every later boot logged "mounting unchecked fs, running e2fsck is recommended";
    - "failed to insert inode 89: doubly allocated?", "iget: checksum invalid" and "extent tree corrupted" appeared;
    - reading the writer's logs failed with EIO or EUCLEAN;
    - fsynced data was lost: cycle 1 had 256 records verified intact after the first kill and 0 valid records after the second; later state files were missing.
    - The unjournaled system still booted and accepted logins, so the journal-replay, error-line and data checks, not "boots and logs in", are what separate the two cases.
  - `repro-check` PASS with the journaled image and `stage6-crash-writer`.
  - In the re-delivery: `make run-test-stage6-crash TIMEOUT=300` PASS (93 checks) on 2026-12-06 in the dev container (TCG; records acknowledged/found 96/96, 1792/1808, 5680/5680). On x86_64 with KVM, CI runs 47644461746 and 47646208347 (2026-12-06) passed it with the default deadline, together with `repro-check` in `make check`: the writer got further before each kill (acknowledged 352 and 432, 2192 and 2640, 7792 and 7888 records in cycles 1-3), every later boot replayed the journal and kept every acknowledged record.
- **Consequences:**
  - The root image carries a 16 MiB journal out of 256 MiB, and the recorded root-image hash changes (STATUS.md has the current one).
  - **Still not covered:**
    - damage the journal cannot repair stays, because there is no `fsck`;
    - a corrupted or unreadable journal makes the root unmountable (kernel panic at boot);
    - media errors are untested; with `errors=remount-ro`, `/` would turn read-only and the system would run without persistence until the next boot;
    - data written but not fsynced may be lost, because `data=ordered` journals only metadata. The suite reports trailing bytes, which were 0 in every journaled run.
    - three cut points per run, not every possible one;
    - QEMU runs with `cache=writethrough`, so a real disk's write cache is not modelled.

## D-081 — QEMU uses KVM when usable; suite deadlines come from measurements

- **Date:** 2026-12-05 · **Status:** implemented (#65). Builds on D-010, D-045 and D-056.
- **Problem:** no QEMU invocation asked for KVM, so every suite ran under TCG, and each login, failed login or `passwd` costs a 600,000-iteration PBKDF2-HMAC-SHA256. Deadlines were not derived from anything: one `TIMEOUT ?= 60` for every suite (the console suites needed `TIMEOUT=180` by hand), hard-coded 20/30 s waits in the login suite, and unmeasured 60/90 s for the UBSan two-boot suite. Nothing checked that the shipped iteration count stays 600,000.
- **Options considered:**
  - `-machine accel=kvm:tcg`, or several `-accel` options, so QEMU falls back itself. Rejected: QEMU then prints KVM warnings into the captured serial log on every host without KVM, and the report could not say what actually ran.
  - Probe `/dev/kvm` in every script. Rejected: several copies to keep in step.
  - One helper used everywhere. Chosen.
  - Pin `-cpu` (for example `host` under KVM). Rejected: QEMU's default x86_64 model is the same under both accelerators, and the images target the x86-64 baseline, so leaving `-cpu` out keeps the guest CPU identical; no test depends on a CPU feature.
  - Lower the PBKDF2 iteration count in test images. Rejected: the measurements show every suite finishes in minutes with 600,000, so no image uses a lower count.
- **Choices:**
  - `scripts/qemu-accel.sh` prints `kvm (...)` when `/dev/kvm` (or `QEMU_KVM_DEVICE`) is a character device the user can read and write **and** a probe QEMU starts KVM with it (`qemu-system-x86_64 -machine none -accel kvm -nodefaults -display none -monitor stdio`, fed `quit`: it opens the device and creates a VM without running anything; libvirt probes QEMU the same way). Otherwise it prints `tcg (...)` with the reason, for a failed probe QEMU's last error line. `QEMU_ACCEL=tcg` forces TCG and runs no probe. `QEMU_ACCEL=kvm` forces KVM and is refused (exit 2, QEMU's message quoted) when the device is not usable or the probe fails. Any other value is refused.
  - Why the probe (added after the PR #90 review, which asked for the KVM branch to be read with care before its first real run): with systemd, `/dev/kvm` is a static device node of mode 0666 whenever the `kvm` module exists, even where KVM cannot run (VT-x/AMD-V off, a VM without nested virtualization). The device test alone chose `kvm` there, and every boot then failed with QEMU exit status 1. Checked in the dev container (no KVM): with `QEMU_KVM_DEVICE=/dev/null` the real QEMU 11.1.4 probe fails with "failed to initialize kvm: No such file or directory" and the choice is `tcg (...)`; forced `kvm` is refused; the same probe command with `-accel tcg` exits 0, so the command line and the `quit` path work. The successful KVM probe first ran in CI on 2026-12-06 (see the evidence below).
  - Every QEMU start (`run-qemu.sh` in both modes, which also covers the slopnet suites, `disk-persistence-test.sh`, and the Python suites that start QEMU themselves) passes `-accel <choice>`.
  - Every report has an `accelerator:` line. Run mode prints `run: accelerator: ...`, which the console suites copy into their reports. `make check-env` prints the choice for information only.
  - Every suite also prints, and writes into its report, one line per measured interval: `qemu-timing: accel=<kvm|tcg> duration=<seconds>s deadline=<seconds>s <what>`. The intervals are each QEMU boot (`run-qemu.sh` test mode, so also the slopnet suites; each boot of `run-test-stage6-disk`, `run-test-stage6-system` and its UBSan build, and `run-test-stage6-crash`), the whole run of the two console suites (from starting `make run`/`run-login` until QEMU has ended), and each PBKDF2 step of the login, two-boot and crash suites, each with the deadline that bounded it. `grep qemu-timing:` over a CI log or the uploaded `build/reports/` gives the accelerator and every margin, so the rule below can be reapplied from any run without reading serial logs (added after the PR #90 review).
  - `run-qemu-test` uses a fake QEMU that records its arguments, with `QEMU_KVM_DEVICE` stand-ins: `/dev/null` as usable; a missing path, a regular file and, where present, a character device without access as unusable. The fake also answers the probe, succeeding or failing on request. It checks `-accel kvm|tcg`, forcing, the refusals (QEMU not started), the report and run-mode lines, no `-cpu`, identical arguments apart from the accelerator, exactly one probe when KVM is a candidate and none otherwise, and a usable device whose probe fails: TCG with QEMU's message in the report and run-mode line, and a refused `QEMU_ACCEL=kvm`. The test unsets `QEMU_ACCEL` and `QEMU_KVM_DEVICE` first, so the caller's environment cannot change it.
  - **Rule:** a deadline is 4x the slowest measured TCG time of what it bounds, rounded up: to 30 s with a 60 s minimum for a whole run or boot, and to 5 s for one PBKDF2 step. The slowest supported host governs: every host with TCG measurements counts (the emulated Mac of D-070, the slowest, and GitHub's x86_64 runners so far), and a deadline must hold on all of them. Where a host has only a total over several boots, a boot is taken as that total times the largest share that boot has in any per-boot TCG measurement (wording made explicit on 2026-12-06, after the first per-boot TCG run showed that the even split used until then underestimated the later boots). The factor leaves room for a busy shared host while a hang is still reported within minutes. Re-deriving a value needs only the `qemu-timing:` lines of a TCG run (`QEMU_ACCEL=tcg` on a KVM host): the largest `duration=` of that kind, times 4, rounded up. KVM timings show CI's margin but do not set deadlines, because a deadline must also hold on a host without KVM.
  - `TIMEOUT=N` (command line or environment) overrides every suite. Otherwise each Makefile rule passes its own value through `qemu_timeout`, and `TIMEOUT ?= 60` stays for the short suites and for rules that pass `$(TIMEOUT)`. `LOGIN_TIMEOUT` and `FAILED_LOGIN_TIMEOUT` override the step deadlines, now also in the UBSan rules. Empty values mean the default.
  - **Values** (docs/TESTING.md has the table and the measurements): 60 s for the short single-boot suites and the #1 disk probe per boot; 120 s for the slopinit suites, slopinit-UBSan and slopsh; 360 s for `run-test-login`; 660 s for `run-test-login-ubsan` (540 s until 2026-12-06); 180 s per boot for the two-boot suite and 270 s per boot for its UBSan build; 480 s per boot for `run-test-stage6-crash` (150, 210 and 360 s until 2026-12-06, from even splits of whole-suite totals); PBKDF2 steps 25 s for normal images and 70 s for UBSan images (40 s until 2026-12-06).
  - **CI (D-085):** the `run-tests` job sets `QEMU_ACCEL=kvm`, so every boot fails instead of falling back to TCG when KVM does not start, and a passing run shows that KVM was used; the job no longer passes `TIMEOUT=120`, so each suite runs with its own deadline. Neither `make check` job, as `slop` or as root (D-087), sets it: they boot nothing real. A manual run (`workflow_dispatch`) has the input `qemu_accel`, `kvm` (default) or `tcg`: with `tcg` the `run-tests` job runs every suite under TCG on an x86_64 runner, with the deadlines as committed, and its `qemu-timing:` lines are the x86_64 TCG measurements the rule needs. Pushes and pull requests always use `kvm`. The value reaches the shell only through an environment variable and is checked against `kvm|tcg` before use.
  - **Iteration count:** checked from outside `slopuser/auth.c`. `run-test-login` reads `/etc/shadow` as root after alice's `passwd` change and requires `$pbkdf2-sha256$600000$` on root, alice and locked, plus a non-fixture salt for alice. `run-test-stage6-system` does the same for root, alice and bob after `slopuser passwd bob`, in the normal and UBSan images.
- **Why:** one decision point makes every suite fast where KVM exists and identical where it does not, and reporting the choice keeps results comparable. Deadlines are failure detectors; they should follow measurements, with a rule a later agent can reapply.
- **Evidence (2026-12-05, measured on PR #90's branch, which first carried this change):**
  - Measured on an arm64 Mac with QEMU 11.1.4 TCG in an x86_64 container under Rosetta, while other VMs ran. This is an upper bound for the slow path, not the x86_64 build host's numbers (D-060 measured 0.23 s natively for 600,000 iterations).
  - PBKDF2 steps, seconds from sending the password to the result (normal / UBSan): successful login 4.2-5.2 / 4.2-6.6; failed login (to the `Login incorrect` line, printed before the fixed 2 s delay, which is therefore not included) 4.4-6.1 / 4.4-9.6; `passwd` wrong old password 2.4-3.0 / 2.4-3.6; old-password check 2.4-2.8 / 2.4-3.4; new hash and write 3.2 / 3.0-4.0; `slopuser passwd` 2.6-3.0 / 5.2-5.8.
  - Whole runs: `run-test` 11 s, libc 12, libc-UBSan 14, slopinit 28, reboot 29, SIGTERM 27, SIGINT 25, nolog 13, slopinit-UBSan 27, slopsh 25, disk probe 20 (two boots), rust 9, spam-unit 10, login 84, login-UBSan 128, two-boot 66, UBSan two-boot 73, crash suite 351 (four boots, busy machine) and 70-77 (idle).
  - The UBSan PBKDF2 steps here are 1.0-1.6x the normal ones, not the large factor D-056 assumed.
  - `run-qemu-test` failed 20 checks against the previous runner. It now passes 25 cases in the container and 27 in the test VM.
  - At that time the KVM branch had not run for real: no host used for the change had `/dev/kvm`. It first ran in CI on 2026-12-06, below.
- **Evidence added in the re-delivery (2026-12-06, after the PR #90 review):**
  - x86_64 TCG whole-suite times from the six CI `make run-tests` jobs that ran before this change (no `-accel`, so TCG; `TIMEOUT=120`): runs 47584222800 and 47584160699 on `main`, 47581240349, 47593420448, 47590064953 and 47613751542 on pull requests. Each time is the job log's timestamp of the suite's PASS line minus the second-resolution start stamp in its report or log name. Every suite is within its deadline by at least the factor 4 except the UBSan two-boot suite: 40-102 s for two boots, so up to about 51 s a boot by the half-total convention used for the Mac numbers, which gives 4 x 51 = 204, rounded up to 210 s per boot (the Mac alone gave 150 s); superseded on 2026-12-06 by the measured per-boot split, below. The full table is in TESTING.md.
  - Those jobs' reports had no step timings, so no x86_64 TCG PBKDF2 step time exists yet. In the same jobs the whole login suites took 40-61 s against the Mac's 84 and 128 s, which suggests the x86_64 TCG steps are faster than the Mac's, not slower; the 25 s and 40 s step deadlines stand on the Mac numbers until a TCG run on x86_64 records `qemu-timing:` step lines.
  - `run-qemu-test` with the probe and timing-line cases: 28 cases PASS in the dev container on 2026-12-06 (one SKIP: no character device without access there); against the previous `qemu-accel.sh` the new probe cases fail (14 failure lines).
- **CI evidence (2026-12-06, x86_64 with KVM on GitHub's runners):** runs 47644461746 (head `6391f76`, tested as the merge `f50dc6f` into `main` `e8c8dc4`) and 47646208347 (head `e7b6584`, the same tree with signed-off commits, tested as the merge `00ee8db`).
  - Both jobs passed in both runs with the deadlines exactly as committed and no `TIMEOUT` override: `make check` printed `check: PASS` (8 min 27 s and 8 min 18 s), `make run-tests` passed all twenty suites (4 min 30 s and 4 min 23 s).
  - The KVM path ran for real: `check-env` in the `check` job printed `QEMU accelerator       kvm (/dev/kvm is usable and QEMU starts KVM)`, the first successful probe, and all 51 `qemu-timing:` lines of each `run-tests` job say `accel=kvm` (a plain `grep qemu-timing:` finds 53 because the job log also echoes the workflow's own comment twice) (that job forces `QEMU_ACCEL=kvm`, so a TCG fallback would have failed it).
  - Margins: no boot or console run used more than 11 % of its deadline (`run-test-slopsh`, 13.4 of 120 s); the UBSan two-boot boots took at most 11.0 of 210 s. The ten UBSan PBKDF2 steps took 0.4-1.2 s against 40 s, the fifteen normal ones 0.4-0.6 s against 25 s. TESTING.md has the per-suite table ("measurements C").
  - These are KVM times; they do not set deadlines. The x86_64 TCG times follow.
- **x86_64 TCG evidence (2026-12-06):** manual CI run 47648592442 on the fork `diffiii/slopinux` (`qemu_accel=tcg`, head `8360c0e`, GitHub's `ubuntu-24.04` runner in the CI container). Both jobs passed with the deadlines as committed and no `TIMEOUT` override (`make check` 10 min 58 s, `make run-tests` 7 min 14 s, all twenty suites); all 51 `qemu-timing:` lines say `accel=tcg`.
  - No boot or run used more than 15 % of its deadline (two-boot boot 2: 22.2 of 150 s; UBSan two-boot boot 2: 29.8 of 210 s; slopinit UBSan 17 of 120 s). The fifteen normal PBKDF2 steps took 1.6-3.2 s against 25 s, the ten UBSan steps 1.6-5.2 s against 40 s. TESTING.md has the table ("measurements D").
  - The PR #90 review asked for the UBSan step deadlines (60/90 s lowered to 40 s) to be checked against CI timings: on x86_64 they take 1.6-5.2 s under TCG and 0.4-1.2 s under KVM. By the rule x86_64 TCG alone would give 25 s; the Mac's 9.6 s gives 40 s and governs, so 40 s stays. Likewise 25 s for the normal steps (x86_64 alone: 15 s), and every whole-run deadline (each is set by the Mac's numbers, which are slower than x86_64's).
  - Per-boot times show the two boots of the two-boot suites are not equal: boot 2 takes 67 % of the total (65 % in the UBSan build) under TCG, and about the same share under KVM; the crash suite's boot 4 takes 33 % of four. The 150 s, 210 s and 360 s per-boot deadlines had been derived from even splits of whole-suite totals (A: 66 s, B: 102 s, A: 351 s). With the measured shares the rule gives 180 s for `run-test-stage6-system`, 270 s for its UBSan build and 480 s for `run-test-stage6-crash`, so those three were too short and were raised to these values. x86_64 TCG alone would give 90, 120 and 60 s.
  - Still not measured: per-boot times on the Mac (the multi-boot suites have only totals there, so the share estimate stands in for them), and `run-test-spam-unit` with the Stage 8 PRs (71-73 s under CI's TCG in set B).
- **Rule wording (2026-12-06):** every recorded TCG run counts, on every host, not only the latest. GitHub's shared runners varied from run to run: two TCG runs of the same binaries (TESTING.md sets D and F) differed by 1.1-1.75x for normal code and up to 2.7x for UBSan code, and in the slower one UBSan code ran 2.5-3x slower than on the Mac, so "the Mac is the slowest host" holds for most suites but not all. The factor 4 is kept; a slower run recorded later can raise a deadline again.
- **Correction (2026-12-06, found by the review of PR #101):** `run-test-login-ubsan` had always booted the normal login image (its harness started `make run-login`, whose recipe sets `INITRAMFS` itself; see the D-056 correction). Every "UBSan console login" number above and in TESTING.md sets A-D is therefore the normal image: the Mac's 128 s whole run, the console-login part of set A's UBSan step ranges, set B's 42-61 s, set C's 19.2 s and 0.4-0.6 s steps and set D's 44.4 s and 1.6-3.2 s steps. The real UBSan steps in those sets are only the two-boot suite's (C 0.8-1.2 s, D 5.2 s).
  - Fix: the UBSan image has its own target, `make run-login-ubsan`; `run-test-login-ubsan` passes `RUN_TARGET=run-login-ubsan` to the harness, which starts that target. Both console harnesses read the image QEMU was given from run-qemu.sh's `run: booting` line, record it as `initramfs booted:` and check it is the requested file. `make console-image-test` (in `make check`) runs the three console suites through their real targets with a fake QEMU and checks each `-initrd`; against the previous wiring it fails (the UBSan suite's `-initrd` was the normal image).
  - Audit of the same kind of fault: only the two console suites start QEMU through a nested make. `run-test-slopsh` starts `make run`, which boots the same image the harness requests (no variant; now checked too). Every other QEMU suite passes its image to `run-qemu.sh` or starts QEMU itself with it: the slopinit, libc, slophello, rust, spam-unit and slopnet suites (`INITRAMFS` set by the suite's own recipe), and the disk, two-boot (and its UBSan build) and crash suites (`IMAGE`). The environment the harness passes on does reach the nested make's `run-qemu.sh`: `QEMU_ACCEL`, `KERNEL` and `BUILD` are inherited (the x86_64 TCG run's console suites report `accel=tcg` although auto mode would have chosen KVM there); `TIMEOUT`, `LOGIN_TIMEOUT` and `FAILED_LOGIN_TIMEOUT` are read by the harness itself.
  - First real run (set E in TESTING.md): `make run-test-login-ubsan TIMEOUT=300` on the Mac (TCG), PASS with 40 checks, no trap; whole run 75.8 s, PBKDF2 steps 5.25-5.68 s. By itself that gives 330 s and 25 s.
  - x86_64 runs of the real image (head `4e8e9e2`, 2026-12-06), both jobs green with the deadlines as committed then: KVM, CI run 47652671170: steps 0.8-1.0 s, whole run 23.2 s; TCG, manual run 47652664524 on the fork: steps 13.8-17.2 s, whole run 160.6 s, and the two-boot UBSan steps 13.8-14.0 s (5.2 s in the earlier TCG run 47648592442; that job was 1.58x faster overall). By the rule the TCG run gives 70 s per UBSan PBKDF2 step (4 x 17.2) and 660 s for the UBSan console-login run (4 x 160.6), so the 40 s and 540 s deadlines were too short and were raised to 70 s and 660 s. CI run 47656035045 (2026-12-06, head `7c4cbfe`, tested as the merge `699af73` into `main` `04db648`) ran them: all three jobs PASS, the UBSan steps 0.8-1.0 s against `deadline=70s`, the UBSan console-login run 23.2 s against `deadline=660s`, all 51 `qemu-timing:` lines `accel=kvm`. Every other deadline still follows from the rule with the slower run included (TESTING.md has the per-deadline list); the UBSan two-boot suite's 270 s per boot holds narrowly (4 x 66.3 = 265).
- **Consequences:** on a KVM host every suite gets faster without a change. A host where `/dev/kvm` is accessible but KVM cannot start runs under TCG and says why in every report; `QEMU_ACCEL=kvm` turns that into a failure where KVM is required (CI). The UBSan PBKDF2 step limits went down from 60/90 s to 40 s on the Mac's numbers; the first x86_64 TCG run of the real UBSan console-login image showed that was too low by the rule (17.2 s, needing 70 s), which is the PR #90 review's concern. The iteration count in shipped and test images stays 600,000, and both console suites fail if any stored hash does not carry it.

## D-082 — Wiping passwords and derived keys in login, passwd and slopuser

- **Date:** 2026-12-05 (first delivered on PR #90; re-delivered unchanged on its own pull request after that PR's review, 2026-12-06) · **Status:** implemented (#70). Resolves the "password copies not wiped" residual of D-057 and D-059; uses `slop_wipe` from D-060.
- **Problem:** plaintext passwords and PBKDF2 outputs stayed in memory after use: `login`'s password buffer (also across the two-second failure delay), `passwd`'s old/new password buffers, `slopuser passwd`'s two buffers, and in `auth.c` the derived and expected keys of `auth_verify_password`, `auth_waste_time` and `auth_hash_password` plus the hex encoding of the new key. `passwd` cleared one copy with `memset`, which the optimiser may drop as a dead store. A failed `auth_read_line` (over-long line) and a failed `auth_hash_password` (output too small) left a truncated password or hash in the caller's buffer.
- **Options considered:** wipe with `memset` (removable by dead-store elimination); sprinkle `slop_wipe` before every `return` (easy to miss one); give every secret a small scope or one exit that wipes it (chosen); additionally `mlock` the buffers.
- **Choice:**
  - Every function that holds a secret has one exit or one small scope that calls `slop_wipe` on it: `auth_verify_password` (salt bytes, expected key, derived key), `auth_waste_time` (derived key), `auth_hash_password` (salt, derived key, both hex encodings, and the whole output buffer on failure), `auth_read_line` (the one-byte read buffer always, the whole output buffer on any failure), and a new `auth_read_new_password` that reads, compares and hashes the new password, wipes both plaintext copies before it returns and the hash buffer on failure. `passwd` and `slopuser passwd` use it, so no tool keeps a new password itself.
  - `login` keeps its password in a block that ends with the wipe, before the journal record, the failure delay and the shell. `passwd`'s old password lives only in `verify_old_password` and is wiped before the result is reported. `passwd` and `slopuser` wipe their encoded hash buffers, and `passwd` its copy of the stored hash, on the way out.
  - Passwords are read with `read(2)` one byte at a time, never through stdio, so there is no stdio buffer to wipe.
  - The buffers are **not** `mlock`ed: Slopinux images have no swap (no swap tool or configuration exists), the secrets live for well under a second outside PBKDF2, `mlock` would need a policy for its failure (RLIMIT_MEMLOCK) in three tools, and the setuid `passwd` is not dumpable. Revisit when swap or hibernation is added.
- **Not covered (recorded, not fixed):** the stored hashes (the 0600 shadow file's contents) stay in sloplibc's lookup cache and in `db.c`'s edit buffers until the process exits. They are what the file holds, not passwords, and wiping the libc cache needs a libc interface. Kernel copies (terminal and pipe buffers) and register or spilled-stack copies inside the PBKDF2 code are out of reach of a userspace wipe.
- **Tests and what they prove:**
  - `slopuser-auth-test` (39 unit checks, 8 of them new) checks that the documented output buffers are zero after a failed `auth_read_line`, a failed `auth_hash_password` and each failing `auth_read_new_password` case (mismatch, empty, missing retype, no input), and that a confirmed new password is hashed.
  - The same suite disassembles `login`, `passwd`, `slopuser` and their UBSan builds with `objdump` and requires a minimum number of `slop_wipe` calls in every function that holds a secret (calls in compiler clones such as `NAME.constprop.0` count for NAME; a static helper the compiler inlined is checked in its caller).
  - Evidence, 2026-12-05 on PR #90's branch (arm64 Mac, x86_64 container, host suites in the TCG test VM of D-070): against the binaries built before the change the `objdump` check reported 38 failures; after it, none. 2026-12-06 on this branch, same setup: `slopuser-auth-test` PASS (39 unit checks, the `objdump` check on all six binaries, and the test-hook check of D-083). The UBSan `login` and `passwd` with these wipes first ran in QEMU on 2026-12-06 (`run-test-login-ubsan`, 46 checks, no UBSan trap; before #101's harness fix that suite booted the normal image).
  - This proves the calls exist in the optimised binaries and that the output buffers are cleared. It does not prove that every path reaches a wipe (that rests on the single-exit structure and review), that no other copy exists (see above), or that the stores reach memory (that is `slop_wipe`'s volatile-store guarantee, tested in `slopcrypto-test`).
- **Consequences:** a new function that handles a password must be added to the wipe list in `scripts/tests/slopuser-auth-test.sh`. Defence in depth only: this is not a privilege boundary, and `passwd` stays not production-ready (D-048, D-059).

## D-083 — Account tool residuals: lock hold, wrong-password delay, stale temporary files, crash-safe multi-file edits, shadow ownership checks

- **Date:** 2026-12-05 (first delivered on PR #90), rewritten 2026-12-06 for the re-delivery on its own pull request after that PR's review · **Status:** implemented (#71).
  - Amends **D-051**: its "best-effort rollback", "no journal or transaction marker" and kill/power-loss limit are replaced by the staged commit below. Its uniqueness and primary-group rules stand, and so does its `SLOPUSER_TEST_FAIL_WRITE` hook, which now counts staged writes, the 4th being the intent record.
  - Amends **D-057**: its residual findings "a local user can hold the lock at the prompt" and "no delay after a wrong old password", and its update's residuals "ownership test conditional", "QEMU does not assert the final shadow owner" and "SIGTERM/SIGKILL can leave a random temp" are resolved as below. The 1 KiB `db_set_shadow` line limit, the root-replaces-`/etc` note and the independent-review requirement of D-048/D-059 stand: `passwd` is still not production-ready.
- **Problem:** the account tools had five recorded robustness and denial-of-service gaps:
  1. `passwd` took `/etc/.slopuser.lock` and then prompted, so a user could hold it forever (leave the prompt open or `SIGSTOP` the process: the real uid may signal a setuid program), and every other `passwd`/`slopuser` waited forever.
  2. A wrong old password in `passwd` failed at once, unlike a failed `login`.
  3. SIGTERM or SIGKILL between writing and renaming left `shadow.tmp.<pid>.<random>` (and the passwd/group equivalents) in `/etc`.
  4. `slopuser add`/`del` replaced passwd, shadow and group one after another with an in-process rollback, so a kill or power loss between the renames left a partial account that nothing detected or repaired.
  5. The ownership regression test was conditional and no QEMU suite checked the shadow file's owner after `passwd`.
- **Choices:**
  1. **Lock.**
     - `passwd` reads the old password, verifies it, reads and hashes the new one, and only then takes the lock. Under the lock it reads the account and the shadow hash again: the account must still be the caller's, and the stored hash must be byte for byte the one the old password was verified against (verification is a function of the password and that string alone, so the earlier check holds for the locked contents). Otherwise it writes nothing ("the password of NAME was changed while passwd was running"). PBKDF2 never runs under the lock. `slopuser passwd` also prompts and hashes before locking.
     - The lock is an exclusive `flock(2)` on `/etc/.slopuser.lock` (root:root 0600). With no prompt and no PBKDF2 under it, a holder only does bounded file I/O. Every waiter (both tools, including `slopuser check`'s shared lock and `slopuser repair`) polls it with `LOCK_NB` and gives up after 10 seconds with "another passwd or slopuser has held the account database lock for 10 seconds; try again later" (`ETIMEDOUT`, exit 1, nothing written).
     - While the lock is held, SIGINT, SIGQUIT, SIGHUP, SIGTERM, SIGTSTP, SIGTTIN and SIGTTOU are blocked and delivered at unlock, so they can neither interrupt an edit nor stop the holder. SIGKILL and SIGSTOP cannot be blocked; see the residual below.
  2. **Delay.** After a wrong old password `passwd` waits a fixed two seconds (`nanosleep`, restarted on EINTR) before it reports the failure, as `login` does after a failed login. It is kept for consistency with `login` and as mild friction for a person typing guesses at the prompt. **It is not a limit on guessing**, for the two reasons the PR #90 review gave: a caller can run many `passwd` processes in parallel, each paying one PBKDF2 and the delay at the same time; and the outcome is visible before the delay ends, because a right guess shows `New password:` as soon as PBKDF2 finishes, so a program that sees no prompt by then knows the guess was wrong and can end the attempt (the caller may signal its own `passwd`) and start the next one. The cost of a guess is the 600,000-iteration PBKDF2 (D-045). Nothing in `passwd` keeps the caller from ending the delay early; a per-account failure counter would need persistent state and its own design.
  3. **Temporary files.**
     - Every locked edit (both tools) removes, after taking the lock, the files in `/etc` whose names are exactly `passwd`, `shadow`, `group` or `.slopuser.intent` followed by `.tmp.<1-10 digits>.<16 lowercase hex digits>`, only if `lstat` shows a regular file (symlinks are never followed, other types and other names are left), then fsyncs `/etc`. Writers create these names only while holding the lock, so under the lock any such file is stale.
     - SIGTERM and SIGINT need no cleanup handler: they are blocked while the lock is held (choice 1), so the edit completes and the signal ends the process after unlock. A SIGTERM there makes `slopuser` exit with status 143 although the change was made; its usage text says so (added after the review). Only SIGKILL (and power loss) can leave a temporary file, and the next edit or the new `slopuser repair` removes it.
     - `slopuser check` reports such files (and non-regular files with such names, to be removed by hand) as problems, under a shared lock so a running edit is never reported.
  4. **Crash-safe multi-file edits.**
     - `slopuser add` and `del` stage all new files (written and fsynced under temporary names) and fsync `/etc`, so the staged names are durable before anything refers to them. Then they rename an intent record `/etc/.slopuser.intent` into place (mode 0600, staged and fsynced like the others) that names each staged file and its target in publish order: **that rename is the commit point**. The staged files are then renamed into place in that order and the record is removed.
     - A failure or crash before the commit leaves only temporary files: a failure removes them at once, a crash leaves them for the next locked edit (choice 3). After the commit the staged files are never discarded. The next locked edit — any `slopuser` command that locks, `passwd`, or `slopuser repair` — first publishes whatever the record still names, in order, after checking each staged file like a database file and validating it with the readers' parser, then removes the record. A named file that no longer exists was already published: the staging fsync and the never-discard rule make that inference sound. It reports "completed an interrupted account change (N file(s) published)", or, when every file had already been published and only the record was left, "removed the record of an account change that was already complete".
     - **Review fix (PR #90 review, §4):** on PR #90, `commit_files` published the record with `db_write_atomic`; when the rename succeeded but the directory fsync failed, it reported failure and unlinked the staged files while the record stayed, and the next edit then found every named file missing, removed the record and reported that it had completed an interrupted change although nothing was applied. Now the record's rename is the commit point whatever the fsync returns: if only the fsync fails, the command exits 1 with "the change is committed but /etc/.slopuser.intent could not be flushed to disk (...); `slopuser repair` or the next edit completes it", the staged files stay, and the next locked edit applies the change and says so. The neighbouring failure points of the same function were checked: a failed staging write, the new staging fsync, an over-long record and a failed record rename all leave the record unpublished and remove the staged files; a failed rename of a staged file after the commit leaves it and the record for the next edit, and the message now says whether the file was not replaced or only not flushed; a failed removal of the record (or of its fsync) reports a complete change whose record the next edit removes. A single-file write (`passwd`, `lock`, `groupadd`, ...) whose rename succeeded but whose directory fsync failed now says that the file was replaced but may not survive a crash, instead of a bare error.
     - Roll-forward is deterministic and needs no snapshot; nothing is rolled back, so D-051's in-process rollback is removed. A record that does not parse, or a staged file that is not a regular, valid database file, stops every edit with a message (fail closed).
     - The publish order keeps every intermediate state a consistent database. `add` publishes group, then the locked shadow entry, then the passwd line, so the account exists only once it is complete and locked. `del` publishes passwd first, so the account stops existing at the first rename and only an orphan shadow line or group membership of a non-existent name remains until the change is finished (any later `add` of that name, being a locked edit, finishes it first).
     - The home directory of `add` is created (or an existing one adopted and chowned) before the commit and undone on a failure before it, so nothing after the commit point can fail except a rename or an fsync. `slopuser check` reports a pending record.
  5. **Ownership.** `passwd-test` gives the scratch shadow file a group other than the test user's primary one: a supplementary group, or any other gid when run as root; without either it fails and says why, instead of silently checking nothing.
     - **Requirement on the test user (added 2026-12-06 after this PR's first CI run failed).** CI created its user with `useradd -m -U slop`, so it had only its primary group, and `passwd-test` (and `passwd-test-ubsan`) failed with "the ownership check needs the test user in a supplementary group (id -G: 1000)"; the test VM's user had one, which is why it passed locally. Options weighed: (a) keep the check unconditional and make the environment provide what it needs; (b) prove the owner copy without a second group; (c) skip without one. (b) is not possible without privileges: an unprivileged process can only create files with its own uid and its primary gid (or a supplementary one), so with a single group a writer that copies the old file's owner and one that does not produce identical files, and no observation can tell them apart (a user namespace maps only the caller's own ids without `newgidmap` and a subordinate-gid range, which is host setup again, and a test hook that reports the `fchown` arguments would test the hook, not the file). (c) is exactly the silent no-op #71 reported. So (a): CI creates the test user with a supplementary group (`groupadd slopextra`, `useradd -m -U -G slopextra slop`; since D-087 in the "Prepare the test user" step, for the non-root jobs only: the root `make check` job needs no group, because root may give the scratch file any gid); `make check-env`, the first step of `make check`, fails at once for a non-root user without a supplementary group and says how to add one (`usermod -aG GROUP USER`, then log in again); `passwd-test`'s own message points to it. A developer's host needs nothing beyond that one group, which most desktop accounts already have (`wheel`, `users`, `sudo`, ...); running the suite as root also works (it then uses another gid). `slopuser-test` and the other host suites do not depend on the caller's groups. Shown 2026-12-06 in the test VM of D-070: a user created like CI's old one (`useradd -m -U`, `id -G` one group) gets the CI failure in `passwd-test` and `passwd-test-ubsan` (2 problems each) and `check-env`'s "test user groups MISSING: ... passwd-test needs one more"; a user created like CI's new one (`useradd -m -U -G slopextra`) passes both suites and `check-env` reports its supplementary group.
     - `run-test-login` (after alice's `passwd`) and `run-test-stage6-system` (after bob's `passwd` on the persistent root, a new step) assert as root that `/etc/shadow` is `Uid: 0 Gid: 0`, mode 0600, one link, and that no temporary file or intent record is left in `/etc`. A setuid `passwd` that forgot the `fchown` would leave the file owned by the caller's group and fail this check.
  6. **Test-only hooks.** The test builds alone (`-DSLOPUSER_TEST`, `-DSLOPPASSWD_TEST`) read `SLOPUSER_TEST_KILL_AT`, `_TERM_AT` and `_STOP_AT` (`staged:FILE` or `renamed:FILE`: SIGKILL, SIGTERM or SIGSTOP at that step), `_LOCK_WAIT=SECONDS`, `_FAIL_WRITE=N` and `_FAIL_SYNC=FILE|staged` (the directory fsync after that rename, or after staging, fails with EIO), and `passwd-test` accepts `--euid` and `--fail-drop`. Since the review this is checked, not assumed: the audit step of `slopuser`, `passwd`, `login` and their UBSan builds also runs `scripts/check-no-test-hooks.sh`, which fails the build if any of those names is in the binary, and `slopuser-auth-test` requires the same check to fail on `slopuser-test`, `passwd-test` and their UBSan builds.
- **The shield (on PR #90, removed after its review).** PR #90's `passwd` raised a "shield" before taking the lock and around the old-password check: `setresuid(0, 0, 0)` so the real uid became 0 and the caller could no longer signal the process (kill(2) needs the sender's real or effective uid to match the target's real or saved uid), the terminal signals blocked, and the real uid lowered again before the new-password prompts. It argued that the caller must not stop `passwd` while it holds the lock, and must not skip the wrong-password delay. The review rejected both: the first is already handled by reading every password before the lock, a lock section of bounded I/O and the 10 s waiter limit; the second gains nothing, because the delay does not slow a guesser (parallel runs; the result is visible when PBKDF2 ends). In return the shield added uid switching back and forth in the only setuid binary, signal-mask juggling, and moved the process's per-user accounting (RLIMIT_NPROC) to root. It is gone completely (code, the QEMU "unstoppable delay"/`kill -STOP` check and the host SIGHUP check); this branch never contained it. `passwd`'s real uid stays the caller's for its whole life, and its header now says which exit paths drop privileges: only the success path drops them, after the write; every failure path exits at once with the ids exec gave it, which gains nothing for anyone because nothing runs after exit.
- **Residual: a caller can stop its own `passwd` while it holds the lock.** Without the shield the invoking user may send any signal to `passwd`, including SIGSTOP and SIGKILL, also during the short locked write. What then happens, exactly:
  - The lock is an advisory `flock` on the open lock file; it belongs to the stopped process's open file description, so it stays held for as long as the process is stopped, however long that is.
  - Every other account edit (`passwd` of any user, `slopuser add/del/passwd/lock/unlock/groupadd/groupdel/repair`, `slopuser check`) waits 10 s and then fails with the message of choice 1, writing nothing. Logins, `id`/`whoami`, slopinit's unit users and every other reader take no lock and are unaffected. The stopped process holds at most one staged `shadow.tmp.*` file; `/etc/shadow` itself is either the old file or the new one, never partial.
  - The caller can continue it (`kill -CONT`: the change completes and the lock is released) or kill it. Root can do the same; the holder's pid is in `/proc/locks` (readable by everyone) or visible as a stopped `passwd` in `ps`.
  - A killed holder (SIGKILL, at any point): the kernel releases the `flock` when the process ends. If it died before the rename, `/etc/shadow` is unchanged (the old password still works) and the staged file is removed by the next locked edit; if after, the new hash is in place. `passwd` writes one file and no intent record, so there is never a partial change of its own to finish; if it was killed while finishing another tool's interrupted change on taking the lock, that change stays pending for the next edit, as after any kill (choice 4).
  - So a local user who knows their own password can block account edits for everyone (not logins) until they or root end the stopped process, and can repeat that. It grants no privilege and corrupts nothing. This is accepted rather than closed with privilege changes; a way to close it without them (for example a lock owned by a short-lived helper that holds no caller-signalable state) would need its own design.
  - Tested (`passwd-test`, host): a `passwd` stopped by `SLOPUSER_TEST_STOP_AT=staged:shadow` while holding the lock makes another change give up after the (test-shortened) lock wait with the message, with nothing written and exactly one staged file; the caller kills it (status 137), the stored hash is unchanged, and the next change succeeds and removes the staged file; a second stopped `passwd` continued with SIGCONT completes its change. Not tested: that a real setuid `passwd` can be stopped by its caller (that is kill(2)'s documented permission rule; the shield's QEMU check showed the reverse on PR #90).
- **Why:** reading everything before locking removes the user-controlled hold at the prompt. The re-check under the lock keeps the old-password guarantee exact without running PBKDF2 under the lock. The waiter timeout covers what cannot be prevented without privilege games (a stopped holder, a hung disk). A redo-style intent over staged files is the smallest mechanism that makes an interrupted change both detectable and finishable without a second on-disk format for snapshots; the publish order makes even the unfinished window safe.
- **Evidence:**
  - 2026-12-05, PR #90's branch (arm64 Mac, x86_64 container, host suites in the TCG test VM of D-070): new host tests failed against the previous builds: `passwd-test` 7, 2 and 6 problems for choices 1-3; `slopuser-test` 3, 16 and 31 problems for choices 1, 3 and 4; with SIGTERM removed from the deferred set, 2 problems. The crash tests kill the writer at every staging and rename step of `add` and `del`. `run-test-login`, `run-test-stage6-system` (and their UBSan builds; the UBSan console-login suite then booted the normal image, see D-081's correction) and `run-test-userdb-recovery` passed there, then with the shield and its checks.
  - 2026-12-06, this branch, same setup, host suites in the test VM: `slopuser-test` and `slopuser-test-ubsan` PASS, `passwd-test` (180 s) and `passwd-test-ubsan` (206 s) PASS, `slopuser-auth-test` PASS. Before the commit-point fix the new `slopuser-test` cases failed with 6 problems, among them "repair reported a completed add that was never applied", which is the review's finding reproduced; after it they pass. The stopped-holder cases pass (they document behaviour; there is no "before"). `run-test-userdb-recovery` PASS (D-077). After merging #101's harness fix (merge `f01c12e`), the first run of the real UBSan console-login image with these tools, `make run-test-login-ubsan TIMEOUT=300` (Mac TCG): PASS, 46 checks, booted `login-ubsan-initramfs.cpio`, no UBSan trap; the instrumented setuid `passwd` read every password before the lock, re-checked under it, kept the 2 s wrong-password delay (step 7.29 s, timed to `authentication failure`, so including it) and left `/etc/shadow` root:root 0600 with one link. Whole run 78.3 s, steps 5.24-7.29 s; by D-081's rule they need 330 s and 30 s, within the 660 s and 70 s that #101 set from its slowest x86_64 TCG run (they were 540 s and 40 s when this run was made). The x86_64 TCG run of this branch (manual run 47654474178, head `b9dc8db`) measured that step at 15.82 s (the plain UBSan steps 13.62-14.02 s) and the whole run at 158.58 s: by the rule 65 s and 660 s, within #101's 70 s and 660 s. The pull-request CI of `b9dc8db` (run 47654188018) passed `make check`, including `passwd-test` with the supplementary group, and `make run-tests`. As root (CI's root `make check` job of D-087), on the tree merged with `main` (test VM, 2026-12-06): `slopuser-test`, `passwd-test` (both builds) and `slopuser-auth-test` PASS; they skip only what root cannot make (a read-only `/etc`, an unreadable shadow file, running the production binaries against the host's `/etc`), and the ownership check runs with another gid. `slopuser`'s intent-record writer is not in that image; its UBSan coverage is `slopuser-test-ubsan` on the host. The PR #90 numbers above were measured on tests that then still included the shield's checks.
  - Not shown failing: the QEMU check "a wrong old password takes at least two seconds" would also pass without the delay under TCG, where PBKDF2 alone takes about 2.4 s; the host test, which measures a wrong password against a right one, is the evidence for the delay. No mutation (`fchown` removed) was run against the QEMU ownership assertions.
- **Consequences / residuals:**
  - The stopped-holder residual above.
  - The delay is per process and not a guessing limit (choice 2).
  - A stopped `slopuser` (root only) or a disk that hangs still delays other edits up to the 10 s limit per attempt.
  - A process killed by SIGKILL after the commit, or a failed fsync after it, leaves the change pending until the next locked edit. Readers see a consistent but unfinished state meanwhile, and `slopuser check` exits 1.
  - The home directory created by an `add` killed before its commit stays (empty, owned by the would-be uid).
  - A changed stored hash makes `passwd` fail instead of re-asking.
  - If root deletes staged files by hand while a record is pending, the next edit takes them for published; `slopuser check` lists a pending record and its files before anyone repairs by hand.

## D-084 — Follow-ups to the PR #67 re-review: resolver file owner, resolv.conf writer, host test guard

- **Date:** 2026-12-05 · **Status:** implemented (issues #84–#88).
- **Note on numbering:** D-075–D-083 are used by the open PR #90 (other issue fixes),
  so this record takes the next free number.
- **Problem:** the re-review of PR #67 left five non-blocking items. (#84) Host test
  cases that expect the kernel to refuse a network or module change were skipped only
  for uid 0, but a non-root user can hold `CAP_NET_ADMIN` or `CAP_SYS_MODULE`, and
  then the cases would change the host (AGENTS.md §7). (#85) The resolver refused a
  `resolv.conf` not owned by root or the caller (D-074), which fails every lookup on
  distributions where `/etc/resolv.conf` is a symlink to a resolver service's file;
  SPAM is meant to run there (SPAM.md §1). (#86) `slopnet` created
  `/etc/resolv.conf.slopnet` with `fopen`, so its mode came from the umask until a
  later `chmod`, and renamed it without `fsync`. (#87, #88) `slopresolv.h` did not say
  that the socket from `slop_tcp_connect` has no I/O time limit, and had an overlong
  comment line.
- **Checked first (#85):** systemd-resolved 262.2, started in a throwaway container
  of the dev image, wrote `/run/systemd/resolve/stub-resolv.conf` and `resolv.conf`
  as `systemd-resolve:systemd-resolve` (uid 973 there), mode 0644. The claim in the
  issue holds.
- **Choices:**
  - **Owner rule (supersedes that part of D-074).** Options: (1) accept any owner
    everywhere, (2) keep the rule and document it, (3) accept any owner only for
    the system's own files. Chosen: (3). `/etc/hosts` and `/etc/resolv.conf`, used
    when the caller gives no path (`NULL`), may have any owner: only root can put a
    file or a symlink there, so root chose the file and its owner. A file the caller
    names (`hosts_path`, `resolv_path`, `slopnet lookup -c/-H`, `check -c`) must
    still be owned by root or the effective user, because there nobody vouches for
    the path; `/tmp/x` could be another user's file. Both kinds are still refused
    when group or others can write them, and keep the type and size checks.
    `slopnet check` without `-c` now passes `NULL` instead of the path's text. (1)
    would have dropped a check that protects root from a planted file; (2) leaves
    SPAM unusable on those distributions.
  - **resolv.conf writer.** `slopnet/resolvfile.c` builds the text in a buffer,
    creates `PATH.slopnet` with `open(O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC |
    O_NOFOLLOW, 0644)`, sets the mode with `fchmod` (so a stricter umask does not
    hide the file from ordinary users), writes, `fsync`s, closes and renames. The
    file is never writable by group or others, not even before the rename. The
    directory is not synced: after a crash the old or the new file is there, both
    whole. The path is a parameter only so that the host suite can run the writer
    on a scratch file; `slopnet` always passes `/etc/resolv.conf`.
  - **Host test guard.** `scripts/tests/hostcaps.py` decides whether a
    "refused without privilege" case may run: not as root, and only if the needed
    capability's bit is clear in both `CapEff` and `CapAmb` of `/proc/self/status`
    (the ambient set is what a non-root child keeps across `exec`, which is how the
    tested binaries start). A missing, repeated or malformed field counts as held,
    and the shell suite treats any failure of the guard as "skip": an unknown state
    never runs a case that could change the host. `slopnet-test` asks for
    `net_admin`, `slopbox-test`'s `insmod` case for `sys_module`; a skipped case
    writes a SKIP line. `make hostcaps-test` tests the guard with made-up status
    texts.
  - **Documentation.** `slopresolv.h` and SLOPNET.md say that `timeout_ms` bounds
    the connect only and how a caller bounds its reads and writes (`poll` plus
    `MSG_DONTWAIT`, or `SO_RCVTIMEO`/`SO_SNDTIMEO`); the overlong line is rewrapped.
- **Why:** the smallest changes that close each item without giving up a check that
  still protects something.
- **Consequences:** a caller that passes the text `/etc/resolv.conf` as a path gets
  the stricter rule; pass `NULL` for the system's file. sloplibc has no `struct
  timeval` yet, so a C caller of `SO_RCVTIMEO` declares the two `long` fields itself.
  The window between creating and renaming the temporary file cannot be observed
  from a QEMU guest script; the host suite covers it by killing the writer at its
  first write (file-size limit 0) and checking the mode of the file it leaves.

## D-085 — Continuous integration on GitHub Actions

- **Date:** 2026-12-05 · **Status:** implemented; passes on `Slopinux/slopinux` and
  on the fork (see Evidence). (D-075 to D-084 are taken by the open PRs #90 and #91.)
  **Update (D-081):** the TCG period below has ended in the change that brought
  `scripts/qemu-accel.sh`: `make run-tests` runs with `QEMU_ACCEL=kvm` and each suite's
  own deadline, without the `TIMEOUT=120` override. The bullets below describe the
  first version.
- **Problem:** a full `make check` and `make run-tests` takes 50 to 75 minutes on the
  arm64 Mac (D-070), where every host suite runs in an emulated test VM, and only an
  agent with the right machine can run them at all. PRs were merged on the evidence of
  whoever ran the tests last, and nothing re-ran them on the merged result.
- **Options considered:**
  - Run on the Ubuntu runner directly (apt packages). Rejected: Ubuntu 24.04 has an
    older GCC (warnings and `-fanalyzer` findings differ under `-Werror`), no
    `linux-zen` kernel or modules, and a kernel image only root can read.
  - An `archlinux:latest` container. Rejected: a rolling distribution makes the
    toolchain change under the tests, so a CI failure could come from Arch, not the
    change.
  - Build and publish our own CI image. Rejected for now: it needs a registry, write
    permissions and a rebuild process, for a saving of about two minutes per run.
  - An Arch Linux container pinned to one Arch Linux Archive snapshot. Chosen.
- **Choices:**
  - `.github/workflows/ci.yml` runs on every pull request, every push to `main` and on
    demand. Two parallel jobs on `ubuntu-24.04` (x86_64): `make check` and `make
    run-tests`, each after `make -j all`. A newer push to the same PR cancels the older
    run.
  - The container is `archlinux:base` with a fixed image tag; pacman's only server is
    the Arch Linux Archive snapshot `ARCH_SNAPSHOT` (2026/12/05), and `pacman -Suu`
    brings every package to that snapshot's version: GCC 16.2.1, binutils 2.47, Python
    3.14.10, QEMU 11.1.4 and `linux-zen` 7.3.6-zen1-2, the versions in DEPENDENCIES.md.
    The downloaded packages are cached per snapshot, so the archive is only used when
    the snapshot changes. Rust is rustup's toolchain at the Makefile's `RUST_VERSION`
    (1.96.0, the version `make check-env` requires) with Clippy (D-065), read from the
    Makefile so the two cannot drift apart, and called through its toolchain
    directory, not the rustup proxy.
  - `/boot/vmlinuz-linux-zen` (D-010's default) is installed by the kernel package's
    mkinitcpio hook, so the commands are the ones in the docs, with no `KERNEL=`.
  - The suites run as an ordinary user (`slop`), as on a developer host, so the
    non-root checks run and root-only checks report SKIP as they do locally. A
    separate job as root is proposed in #93.
  - `make run-tests` gets `TIMEOUT=120` (local default 60 s) while QEMU runs under
    TCG: some leeway for the software emulator without letting a suite get several
    times slower unnoticed. The override is removed once KVM is used.
  - `/dev/kvm` is passed into the container and made usable by that user; QEMU uses it
    once PR #90's `scripts/qemu-accel.sh` (its D-081) is on `main`, and TCG until then.
    The device is required: on a runner without it the container does not start
    (GitHub's standard Linux runners have it).
  - `build/reports/` and `build/logs/` are uploaded as an artifact of every run, kept
    14 days, so a failure can be read without re-running it.
  - The token is read-only and `actions/checkout` keeps no credentials.
- **Why:** native x86_64 runs every host suite directly, with no test VM; GitHub's
  runners cost nothing for a public repository; a pinned snapshot keeps results
  comparable with DEPENDENCIES.md; and every PR gets the same evidence, produced the
  same way, before an owner merges it.
- **Consequences:**
  - A CI pass is evidence for AGENTS.md §5 only for the commit it ran on, and only
    for what it ran: SKIP lines in its reports stay SKIPs.
  - Changing a tool version is a change to `ARCH_SNAPSHOT` (or the Makefile's
    `RUST_VERSION`) plus DEPENDENCIES.md, made in its own PR, so a toolchain change is
    tested by itself.
  - Making the two jobs required checks for merging is a repository setting only the
    owners can change; until they do, CI informs and does not block.
  - The ELF audit, the dependency rule and everything else stay unchanged: CI is a
    build-time tool and nothing from it enters an image.
- **Evidence (2026-12-05):** run https://github.com/diffiii/slopinux/actions/runs/47577471456
  on commit `587c721`, from a draft PR inside the fork, because PR #92 got no run on
  `Slopinux/slopinux`. `make check` took 9 min 39 s and `make run-tests` 6 min 3 s
  (TCG); each job took 11 min 7 s and 7 min 30 s from start to end, and the two run at
  the same time. Uncached provisioning took 45 s plus 6 s for Rust. A PR's caches are
  only visible to that PR, so pushes to `main` seed the shared cache. The second run (commit
  `f69f714`, `TIMEOUT=120`, run 47578626963) restored both caches: provisioning 15 s,
  `make check` 7 min 14 s, `make run-tests` 5 min 28 s, slowest suite about 45 s.
  First run on `Slopinux/slopinux`: the push of the merge commit `b35cab0`, run
  https://github.com/Slopinux/slopinux/actions/runs/47579883604, both jobs PASS (jobs
  8 min 17 s and 9 min 3 s).

## D-086 — The system resolv.conf rule behind a symlink, and the resolv.conf writer's directory sync

- **Date:** 2026-12-06 · **Status:** implemented (issues #95, #96); QEMU and full
  host-suite results come from CI on the pull request (see Evidence).
- **Problem:** the review of PR #91 left two non-blocking items on D-084's code.
  (#95) The system's `/etc/resolv.conf` and `/etc/hosts` may have any owner
  (`LINES_OWNER_SYSTEM`), because only root can put a file or a symlink in `/etc`.
  That covers the entry in `/etc`, not where a symlink there leads: if root points it
  into a directory ordinary users can write, such as `/tmp`, and the target
  disappears (a temp cleaner, a reboot), any user can create a mode 0644 file of their
  own under that name, and the rule accepts it, so that user chooses the nameservers
  of every process, root's included. The QEMU test from #91 put its stub at
  `/tmp/stub-resolv.conf`, the risky layout rather than the real one. (#96)
  `slopnet/resolvfile.c` `fsync`ed the new file and renamed it over the old one but
  did not `fsync` the directory (D-084 said so), so a successful `slopnet up` or
  `slopnet dhcp` could still lose the new file to a power loss right after it
  returned, while the account database writer (`db_write_atomic` in `slopuser/db.c`)
  syncs the directory after its rename.
- **Checked first (#95):** D-084's evidence records the owner and mode of
  systemd-resolved's files but not of their directory. systemd-resolved 262.2 was
  started directly as root (not under systemd as PID 1) in a throwaway container of
  the dev image `slopinux-dev:issues`: `/run/systemd` was `root:root` 0755,
  `/run/systemd/resolve` `systemd-resolve:systemd-resolve` (uid 973) 0755, and
  `stub-resolv.conf` and `resolv.conf` in it `systemd-resolve` 0644. Its unit file
  agrees (`RuntimeDirectory=systemd/resolve`, `User=systemd-resolve`), and its
  tmpfiles entry links `/etc/resolv.conf` to `../run/systemd/resolve/stub-resolv.conf`.
  The real directory therefore belongs to the service account, not to root.
- **Options (#95):** (1) document the limit; (2) for the system's file, accept an
  owner other than root or the caller only when the directory holding the opened file
  is not writable by group or others; (3) move the QEMU stub into a directory that
  ordinary users cannot write, modelling systemd-resolved's layout.
- **Options (#96):** (1) `fsync` the directory after the rename and report a failure
  as a failed write; (2) keep it and document which writers need durability.
- **Choices:**
  - **#95: (1) and (3); (2) is not implemented.** `slopresolv.h` (and the comment at
    `LINES_OWNER_SYSTEM` in `sloplibc/src/lines.h`, SLOPNET.md, ARCHITECTURE.md §9)
    states the limit: the system's file is trusted wherever root's entry in `/etc`
    leads; only the file at the end is checked, not the directories on the way, so
    root must never point `/etc/resolv.conf` or `/etc/hosts`, directly or through a
    chain of symlinks, at a path where any directory can be written by ordinary
    users, such as `/tmp`. ARCHITECTURE.md §9 also stops saying that both files must
    be owned by root or the caller, which D-084 had already changed. The QEMU test's
    stub moves to `/run/stub/resolve/stub-resolv.conf`: `/run/stub` is root's, mode
    0755 (for `/run/systemd`), `/run/stub/resolve` and the file belong to `slopfail`
    (uid 1001, for `systemd-resolve`), modes 0755 and 0644. Every earlier check stays
    (root and `sloptest` resolve through the symlink, both are refused the same file
    named with `-c`, a group-writable file is refused); new checks confirm the two
    directories' owners and modes as root and that `sloptest` cannot create a file in
    the stub's directory.
  - **Why not (2):** it is not sufficient on its own. If root's symlink leads to
    `/tmp/x/resolv.conf` and `/tmp/x` disappears, any user can recreate `/tmp/x` as
    their own mode 0755 directory with their own 0644 file in it: the directory holding
    the file is not writable by group or others, and the rule accepts it. (It does fail
    closed for a file directly in `/tmp`, the issue's example, but not one level
    deeper.) The same holds for a symlink on the way: a user who can recreate it can
    point it at a 0755 directory in their home. Requiring that directory to be owned
    by root would refuse the real layout, whose directory belongs to `systemd-resolve`.
    A sound check has to examine every directory on the resolved path, which means an
    `openat` walk that resolves the symlinks itself (checking a path obtained from the
    opened descriptor afterwards is a race), with a rule for sticky directories and
    for directories owned by the file's owner. That is a much larger piece of
    security-sensitive code in the resolver, for a configuration only root can create.
    It stays the recorded option if a real deployment needs it (e.g. SPAM on a
    distribution that links `/etc/resolv.conf` somewhere unusual).
  - **#96: (1).** After the rename `net_write_resolv_file` opens the directory that
    holds the file (`O_RDONLY | O_DIRECTORY | O_CLOEXEC`), `fsync`s and closes it, and
    returns a negative errno if any of the three fails. The directory is derived from
    the path by `net_resolv_dir` (slopnet.h) before anything changes, so it cannot fail
    after the rename: the part before the last slash, `/` for a file in the root, `.`
    for a name without a slash, `-ENAMETOOLONG` if it does not fit the buffer (never
    cut short). slopnet does not use slopuser's code. If only the directory sync fails,
    the new file is already in place for readers and the temporary name is gone; the
    writer then removes nothing (that name may already belong to another run) and the
    caller reports a failed write, which is true in the sense that the new file might
    not survive a crash. `slopnet up` prints `slopnet: write /etc/resolv.conf: ERROR`
    and exits 1 after its other steps; `slopnet dhcp` prints its error line and keeps
    the lease, as before for any write error.
- **Why:** both items cost little to close. For #95, the case that motivated D-084
  (systemd-resolved) is safe and the unsafe one needs root to create it, so a stated
  limit plus a test that models the real layout is proportionate; a partial directory
  check would look like protection without being one. For #96, one rule for the tree:
  a writer that renames a file into place also makes the rename durable.
- **Consequences:**
  - The two writers still differ in one point: `db_write_atomic` in `slopuser/db.c`
    ignores a failure to open or `fsync` the directory, while slopnet reports it.
    Not changed here.
  - A filesystem whose directories cannot be `fsync`ed would make `slopnet up` and
    `slopnet dhcp` report every `resolv.conf` write as failed. The Slopinux images'
    `/etc` (initramfs, ext4) and the host suite's tmpfs support it.
  - The `fsync` itself still cannot be observed by a test (as D-084 said for the file
    `fsync`); its failure can, and the host suite tests that.
  - The init mounts `/run` as tmpfs without a `mode=` option, so in the test guest it
    is presumably the kernel's tmpfs default, 1777 (sticky, world-writable); not
    checked on a booted guest in this work. The stub's directories are still safe
    there (others cannot write them, and the sticky bit stops other users from
    removing or replacing root's `/run/stub`), but a full-path check under option (2)
    would have to accept sticky directories or refuse this layout.
  - This supersedes D-084's sentence "The directory is not synced".
- **Evidence (2026-12-06):** on the arm64 Mac, in the emulated setup of D-070.
  - Built in the x86_64 dev container: `make -j6 all slopnet-parser-test
    slopnet-initramfs slopnet-dhcp-initramfs` exit 0 with `-Werror`; the ELF audit
    ran as part of it (`slopnet: audited`, `slopnet-parser-test: audited`). Both
    network initramfs archives contain the new guest scripts.
  - One run in the QEMU test guest as the unprivileged user `slop`: `make slopnet-unit`
    → `slopnet-parser-test: PASS (94 checks)` (85 before; the 9 new ones are the
    directory derivation: `/etc/resolv.conf`, `resolv.conf`, `/resolv.conf`,
    `a/b/resolv.conf`, `./resolv.conf`, `/etc//resolv.conf`, a name that just fits,
    one byte too long → `-ENAMETOOLONG`, nothing written then); and `slopnet-test`'s
    writer cases alone (`test_write_resolv`): 16 checks, 0 failures, including the
    two new ones, "a name without a directory is written in the current directory"
    and "a failed directory sync is reported, with the new file in place" (a mode
    0300 directory; it ran, not SKIP). That the second case fails with the old writer
    (which returned 0 after the rename) follows from the code; it was not run.
  - The guest scripts passed a POSIX `sh -n` syntax check on the host; slopsh itself
    did not run them locally.
  - Not run locally, by the owner's instruction to leave expensive checks to CI: the
    full `slopnet-test`, `resolv-host-test`, `make check`, `run-test-slopnet`,
    `run-test-slopnet-dhcp` and `make run-tests`. The pull request's CI run is the
    evidence for those (STATUS.md, Stage 9 checklist).

## D-087 — CI runs `make check` a second time, as root (amends D-085)

- **Date:** 2026-12-06 · **Status:** implemented (issue #93); the root job's first
  result comes from the CI run on its pull request (see Evidence).
- **Problem:** D-085's jobs run every suite as the ordinary user `slop`, so the test
  branches that need root never run in CI: the `geteuid() == 0` branches of
  `tests/sloplibc/libc-test-identity.c` against the host kernel and the host's
  `/etc/group`, the foreign-owner case of `tests/sloplibc/resolv_test.py`, and a
  meaningful owner/group-preservation check in `scripts/tests/passwd-test.sh` (as
  `slop` in CI it has no supplementary group, so the check compares a file with itself).
  Some suites had never run as root on a host at all.
- **Options considered:**
  - Run every job as root. Rejected: the non-root checks (EPERM from the kernel,
    unreadable files, the production `passwd`/`slopuser` refusing a non-root caller)
    would stop running, and they are the ones that model a developer host.
  - Repeat `make run-tests` as root too. Rejected: the QEMU suites already run their
    checks as root inside the guest: the guest kernel starts each suite's `/init` (a
    test binary such as libc-test, rust-test or spam-unit, or `slopinit`) as root, and
    the login suites additionally log in as the ordinary user `alice`. As root on the
    host only the harness (`scripts/run-qemu.sh` and its Python serial readers) would
    change user.
  - A separate workflow or a copied job. Rejected: the step list would exist twice and
    drift.
  - One more entry in the existing job's matrix. Chosen.
- **Choices:**
  - The matrix lists its three jobs with `include:` and a `user` field: `check` and
    `run-tests` as `slop`, and `check` as `root`. The ordinary-user jobs keep their
    names (`make check`, `make run-tests`) and artifact names; the new one is
    `make check (root)` with the artifact `check-root-reports`. Their steps and what
    they test are unchanged.
  - The root job builds and tests as the container's root with Docker's default
    capability set (CHOWN, DAC_OVERRIDE, FSETID, FOWNER, MKNOD, NET_RAW, SETGID,
    SETUID, SETFCAP, SETPCAP, NET_BIND_SERVICE, SYS_CHROOT, KILL, AUDIT_WRITE; not
    SYS_ADMIN, NET_ADMIN, SYS_MODULE, SYS_BOOT, SYSLOG, DAC_READ_SEARCH) and
    Docker's default seccomp profile, which GitHub's container jobs use. Every job
    prints its `Cap*` lines into the log.
  - The root job `chown -R root:root`s the checkout (the slop jobs give it to `slop`),
    so the workspace directory, created by the runner as another uid, does not trip
    git's "dubious ownership" check in `scripts/tests/analyze-test.sh` (`git ls-files`).
    It creates no `slop` account: the root-only branches switch to numeric ids
    (65534, gid 1 or 2), never to a named user.
- **AGENTS.md §7:** the rule forbids running Slopinux system components on a developer
  host. A CI container is created for one job and thrown away, so root there can harm
  nothing that outlives the run; the rule is unchanged for developer hosts, and the
  workflow and TESTING.md say not to run `make check` as root there. The audit below
  was still done first, so that a mistake in a suite cannot reach the runner either.
- **Safety audit of `make check` as uid 0** (every prerequisite of `check` and every
  script and test binary it runs, read on 2026-12-06):
  - No suite boots QEMU (`run-qemu-test` uses a fake `qemu-system-x86_64` and kernel
    files it writes), mounts, loads a module, reboots, sets the time or changes the
    network.
  - Reboot: libc-test, rust-test, slopcrypto-test and spam-unit call `reboot(2)` only
    as PID 1, `stage6-disk-test` refuses to run unless it is PID 1, and no suite runs
    `slopinit`. On the host the tests are never PID 1 (CI's `--init` is).
  - Network: `slopnet-test`'s changing cases (`addr add/del`, `link set`, `route`,
    `up`) run only when `scripts/tests/hostcaps.py` says the process is not root and
    holds neither `CAP_NET_ADMIN` in `CapEff` nor in `CapAmb`; uid 0 is always
    "skip". The cases that run as root name the missing interface `slop-none0` (the
    kernel answers ENODEV before changing anything), `up` only with `-n` (print the
    plan), and `dhcp` only on `slop-none0`, an over-long name or, when
    `/etc/slop/slopnet` does not exist, no interface; all fail at the interface or
    configuration lookup, before any link change or DHCP packet. `ping` sends one
    echo to 192.0.2.1 (TEST-NET-1), as it does for `slop`. `slopnet`'s resolv.conf
    writer is tested on a scratch path.
  - Modules and kernel log: `slopbox insmod`'s refusal case is guarded by the same
    helper (`sys_module`); the cases that run fail on usage, a missing file or an
    over-long parameter before `finit_module`. libc-test calls `finit_module` on the
    host only when not root. `slopbox dmesg`, `mount` and `umount` are tested for usage
    errors only, which are decided before any syscall; libc-test's `klogctl` calls are
    an invalid action and the size query.
  - Host files: the production `passwd` and `slopuser` would edit the host's `/etc`
    as root; both suites run them only when `id -u` is not 0 (now with a SKIP line).
    The test builds (`passwd-test`, `slopuser-test`) are always given `--root` on a
    scratch directory under `build/`; without it they would default to `/etc`, which
    is a risk only if a future test line forgets the option. `sloplogd` unlinks and
    binds its socket paths at start; `sloplog-test` always sets all four
    `SLOPLOG_*` overrides to its scratch directory, so the host's `/dev/log` and
    `/run/slop` are never touched. Every other write is under `build/` or a
    `tempfile` directory; `make-initramfs.sh` and `make-disk-image.sh` refuse a rootfs
    outside `build/`, and `initramfs-test` checks that refusal with paths that do not
    exist.
  - Processes: `kill` is sent only to the suites' own children and shells, `kill -0`
    to `$$`, and `kill -0 2147483647`. As root a stale pid could reach a foreign
    process where an ordinary user would get EPERM; the suites wait for their children
    before signalling them, so this is not expected, but it is one more reason not to
    run `make check` as root on a developer host.
  - Identity: libc-test's root branches change ids only in forked children.
    `fakeroot` (disk images, also in `repro-check`) really chowns files under `build/`
    when the caller is root.
  - With the full capability set (`sudo make check` on a developer host) the same
    guards hold; the extra capabilities (NET_ADMIN, SYS_MODULE, SYS_ADMIN, SYS_BOOT,
    SYSLOG) are not reached by any case that runs as root. The leftovers are a
    root-owned `build/` and the pid point above.
- **Root behaviour audit and fixes:**
  - `scripts/tests/slopuser-test.sh`: "a read-only `/etc` must fail" chmods the
    scratch directory to 0555, which root's CAP_DAC_OVERRIDE ignores, so the add
    succeeded and the suite failed as root. The case now runs only where a probe file
    cannot be created in the 0555 directory, and reports
    `SKIP: read-only database` otherwise. The existing root SKIP for the production
    binary is now printed too, not only logged. Same for `slopuser-test-ubsan-run`.
  - `scripts/tests/passwd-test.sh`: as root the shadow file gets gid 1 (2 if the
    primary group is 1) before the first change, so the owner/group-preservation check
    compares against a group the process does not have, as it does for a user with a
    supplementary group (the same choice as the open PR #90). The two cases that were
    skipped silently as root (production setuid refusal, unreadable shadow file) print
    SKIP lines.
  - `scripts/tests/libc-test.sh`: libc-test leaves out its `finit_module` EPERM case
    as root on the host; its output is compared byte for byte, so the script prints
    the SKIP line.
  - `tests/slopsh/test_slopsh.py`: three checks were left out silently as root (a
    pattern in a mode-0 directory, `[ -r ]`/`[ -w ]` on a mode-0 file, `.` of a mode-0
    file). Each is now a `subTest` that calls `skipTest` as root, and the suite prints
    one `SKIP:` line per skipped check after its result line.
  - Already correct as root, by reading: `elf-audit-test` (unreadable map) and
    `run-qemu-test` (unreadable kernel) probe with `[ -r ]` and SKIP; `slopnet-test`
    and `slopbox-test` SKIP their EPERM cases through `hostcaps.py`;
    `resolv_test.py` runs its foreign-owner case only as root; the identity and
    `access()` checks of libc-test have root branches; slopsh's EACCES cases use files
    with no execute bit, which root cannot execute either.
- **Consequences:**
  - A check skipped in one job may run in the other: `check-reports` and
    `check-root-reports` together are the evidence for both users.
  - One more job of about the length of `make check` runs in parallel with the others.
  - Root-only checks added later (PR #90's D-076 and D-083 cases) run in this job
    once they are on `main`; a failure there is a failing test like any other.
- **Evidence (2026-12-06):** local, on the arm64 Mac: the workflow parses (Ruby's
  YAML loader: three matrix entries, the job and artifact name expressions), every
  `run:` script passes `bash -n`, the changed shell scripts pass `sh -n` and the
  Python file parses. In the test VM (x86_64 Linux under QEMU TCG), as root with the
  bounding set cut to Docker's defaults by `setpriv` (`CapEff: 00000000a80425fb`, uid 0,
  groups 0): the previous `slopuser-test.sh` failed with "add succeeded on a read-only
  database" and "read-only add left a passwd entry"; the new `make slopuser-test-run`
  passed with `SKIP: read-only database` and `SKIP: production non-root check`. As
  `slop` in the same VM, `make slopuser-test-run` passed and ran the read-only case
  (its log shows `slopuser: cannot add charlie: Permission denied`, no SKIP). The VM
  does not apply Docker's seccomp profile.
  The full root `make check`, a full-capability root run, and the other changed suites
  (`passwd-test`, `libc-test`, `slopsh-test`, as root and as `slop`) were not run
  locally (owner decision: CI runs them). The pull request's CI run is the evidence for
  those (STATUS.md, *CI*).
- **Addendum (2026-12-06, when D-081 met this job):** three parts of `make check` from
  D-081 run as root here and were not in the audit above. `check-env` starts a real
  QEMU once to probe KVM (`-machine none -accel kvm`, quit through its monitor: it
  creates a VM with no machine and runs nothing). `console-image-test` runs the console
  suites' make targets with a fake QEMU. `run-qemu-test`'s accelerator case for a
  device the user cannot read and write cannot be built as root and reports SKIP
  ("running as root"), following the convention above. Checked in the dev container as
  root (on a copy of the tree) and as uid 1000: `run-qemu-test` PASS (28 cases) and
  `console-image-test` PASS (4 cases) both ways. In CI run 47656035045 (2026-12-06, head `7c4cbfe`, tested as the merge `699af73` into `main` `04db648`) both
  check jobs printed `console-image-test: PASS (4 cases)`, and the root job printed
  `run-qemu-test: SKIP: accel kvm-no-access: root can read and write every device
  (running as root)` and `check: PASS`.

## D-088 — Run CI from a checkout under the test user's trusted home

- **Date:** 2026-12-06. **Status:** implemented for PR #100; inspect that PR's
  latest checks for CI validation of its current head.
- **Problem:** Stage 8 #5's first host CLI command failed with `unsafe state path
  ancestor`. Diagnostic run [47612710533](https://github.com/Slopinux/slopinux/actions/runs/47612710533)
  printed the actual container layout: `slop` is uid/gid 1000, the checkout was
  chowned to 1000, but `/__w` and `/__w/slopinux` are uid/gid 1001, mode 0755.
  Chowning the checkout leaves foreign-owned state and key ancestors. Production
  SPAM correctly refuses them under D-097.
- **Choice:** copy the checked-out repository, including Git metadata, to
  `/home/slop/slopinux`, chown that copy to `slop`, and run both build and tests
  there. Build output stays inside that repository's ignored `build/`. Upload
  reports/logs from the copied checkout. Retain numeric ancestor diagnostics and
  add a quick real-CLI empty-state probe before the long suites.
- **Why:** the existing trust rules then apply to CI just as on a developer host.
  Do not allowlist UID 1001, exempt CI paths, skip the suite, run tests as root,
  change shared mount ownership, or relax the production filesystem boundary.
  The toolchain, runtime and dependency rules remain unchanged; `cp`/`chown` are
  already build dependencies.
- **Regression:** host cases refuse writable ancestors even above private state
  leaves. QEMU alone creates a uid-1001 0755 directory containing a uid-1000
  private leaf; the real uid-1000 CLI refuses both state and trusted-key paths
  through it without creating state, then installs through safe paths. The old
  CI layout fails the existing empty-state test; the fixed workflow must pass
  that same test and its new early probe.
- **Local evidence:** `make check` PASS (539 core commands and previous suites),
  targeted core QEMU PASS (27 checks), Clippy and ELF audit of the modified
  selftest PASS. Full QEMU/reproducibility evidence is recorded in STATUS.md.
- **Root CI job (2026-12-06):** when `main` was merged into the SPAM stack, its third
  job, `make check` as root (D-087), was given the same treatment: it copies the
  checkout to `/root/slopinux`, owned by root below root-owned `/`, and builds and
  tests there, so SPAM's checks see trusted ancestors for uid 0 as well. The
  ordinary-user jobs still run as `slop` in `/home/slop/slopinux`.

## D-089 — Resolve signed local candidates as one profile transaction

- **Date:** 2026-12-06. **Status:** implemented on `codex/spam-dependencies`;
  validation is recorded in STATUS.md.
- **Problem:** item #6 needs real dependency candidates before repositories (#9),
  a metadata grammar, complete graphs for safe removal, and compatibility with #5.
- **Owner choices:** repeatable `--with FILE.slpkg` candidates, all verified with
  the explicit `--key`, preferring installed packages; dependency strings `name`
  or `name@CONSTRAINT`; `[package] provides = ['capability@VERSION']` and
  `conflicts = ['name@CONSTRAINT']`; optional dependencies enabled with
  `--with-optional`; build dependencies stay separate until the build system.
- **Implementation:** bounded backtracking using the existing Version/VersionReq,
  one active version per name, exact requested archive, all other installed names
  retained. Existing candidates precede supplied versions (descending Version,
  then name/digest). Choose an acyclic provider for every runtime/selected-optional
  edge, detect conflicts in either direction, and reject unsatisfiable graphs.
  Stage every chosen object and publish one complete generation. Preview all
  changes; preserve existing reasons/protection and explicit promotion semantics.
- **Compatibility:** reconstruct edges from signed retained archives under the
  state lock rather than duplicating dependency metadata into the database.
  Version 2 adds only a per-record `with_optional` boolean. Read version 1 as false;
  reads never rewrite it, real mutations publish v2 while keeping old generations.
  Optional selection survives reinstall/replacement; build arrays are validated
  but never treated as runtime dependencies. No runtime or build dependency added.
- **Removal:** validate the remaining complete graph before explicit removal.
  Autoremove retains the transitive closure of all explicit/protected roots in
  this state/profile, then publishes all unreachable dependency removals once.
  Neither operation deletes store data, historical generations or unmanaged files.
- **Bounds:** at most 128 MiB supplied archive bytes per invocation, 512 candidates,
  4,096 combined metadata entries, 256 active packages, and 100,000 search/provider
  attempts shared across the solver's graph checks. A limit is an explicit error,
  never a reason to publish a partial solution. Unsupported named/system profiles
  still fail; multiple versions, repositories and build environments remain later
  work. The resolver is original Rust in the existing no_std runtime (D-065).
- **Regression coverage:** recursive/diamond graphs, a separate exhaustive version
  constraint oracle, missing/transitive/incompatible dependencies, cycles and
  alternate virtual providers, bidirectional conflicts, installed-version preference
  and replacement, optional persistence, explicit promotion, protected reachability,
  independent state, v1/v2 parsing, and generated dependency metadata/argument inputs.
  Expanded CLI interruption tests cover all 24 three-package-install and 9 autoremove
  checkpoints, both error and self-SIGKILL, followed by check and normal retry.
  A new CLI regression first observed `--with` consuming `--json` as its filename;
  option values now refuse a following long option with a usage error.
  Validation: `make check` PASS (2,952 unit checks, nine 12,000-input fuzz
  families, 1,046 CLI/fixture commands, 186 C/12 Rust analysis, ELF audits and
  two-clean-build reproducibility); full `make run-tests` PASS, all 20 suites,
  including 39 core ordinary-user checks and the final UBSan persistent root.
  The isolated version-check mutant failed 19 unit checks; disabling alternate
  provider expansion failed its dedicated regression (one check). No working
  source was changed by the mutation experiments. Logs are listed in STATUS.md.

## D-090 — Several installed versions, automatic aliases, use and pin

- **Date:** 2026-12-06. **Status:** the owner answered the item #7 questions on
  2026-12-06 (owner-approved choices below); implemented for Stage 8 #7 on
  `stage8-7-versions`. Validation is recorded in STATUS.md.
- **Problem:** specification §5 requires several versions of one package side by
  side, automatic aliases, `use`/`current`/`versions`/`pin`/`unpin` and
  `install NAME@SERIES`. Items #5/#6 kept one active version per name: install
  replaced it, the database keyed records by name and the resolver allowed one
  version per name. Item #7 needs an explicit active-version model, an on-disk
  alias view, dependency rules for several versions and a new database schema.
- **Options the owner chose between:** whether an explicit install changes the
  default or only `use` does; aliases as a per-profile symlink directory or a
  restructured `store/NAME/VERSION/`; whether dependencies may use non-default
  versions; what `pin` holds; how a bare `remove NAME` behaves with several
  versions; whether pre-releases enter partial aliases; whether `install xyz@1`
  works before repositories; whether a package may conflict with its own name's
  versions; and whether the development database formats 1/2 stay readable.
- **Owner decisions (approved 2026-12-06):**
  1. A version the user explicitly installs becomes that name's default unless the
     name is pinned. Versions installed only as dependencies never change an
     existing default. The first installed version of a name is its default.
  2. A per-generation `aliases/` directory holds only symlinks to whole version
     roots, e.g. `STATE/current/aliases/xyz@1/bin/prog`. Only the default
     version's files are merged into `tree/`; other versions stay installed
     (records, audited store objects) and are reached through aliases.
  3. The content-addressed `store/<archive SHA-256>/` objects of D-097 stay;
     aliases provide the name/version view (no `store/xyz/1.2.3/` layout).
  4. A requirement is satisfied by any installed matching version, default or
     not. The resolver adds a second version instead of replacing an installed one.
  5. `pin NAME@VERSION` selects that version and holds it: installs do not switch
     the default, `use` to another version is refused, and `remove`/`autoremove`
     of the pinned version are refused/skipped until `unpin`. `pin NAME` pins the
     current default. `unpin NAME` only clears the hold.
  6. `remove xyz` with several versions installed is refused as ambiguous; the
     user writes `xyz@VERSION`. *Recommended default, the owner answered 6.a
     without commenting on it:* when the default version is removed and others
     remain, the newest remaining version (a release preferred over
     pre-releases) becomes the default, and the plan says so.
  7. `xyz@1` / `xyz@1.2` point at a pre-release only when that series has no
     release version.
  8. `spam install xyz@1` / `xyz@1.2` works now over the installed versions plus
     `--with FILE` candidates, picking the newest match. Repository lookup joins
     in #9; nothing else is searched.
  9. A package may declare a conflict with other versions of its own name
     (`conflicts = ['xyz@<2']` in xyz 2.0); such versions are never installed
     together.
  10. Nothing has been released, so database formats 1 and 2 need not stay
      readable. Format 3 is the only one read and written; an old or unknown
      format gives one explicit error, never a silent reinterpretation or an
      automatic rewrite. This **supersedes D-089's "v1 stays readable"**: the old
      read paths are removed and the tests that encoded v1/v2 readability were
      changed deliberately to require the refusal.
- **Assumptions shown to the owner without objection (treated as agreed):**
  reason, protection and `with_optional` are tracked per installed version (per
  record); a bare `NAME` in queries and marks means the default version; `deps`,
  `rdeps` and `graph` always print `name@version` in human and JSON output (a
  format change from #6); `list xyz` shows that name's versions with reason,
  default and pin markers, and `versions xyz` adds the alias table (available
  repository versions join in #9); a different archive with an already installed
  name@version replaces that one record; the 256-package bound counts every
  installed version.
- **Implementation choices (agent, within the decisions above):**
  - Database format 3: records unique and sorted by (name, Version order);
    a `selections` array, sorted by name, holds exactly one
    `{name, default, pinned}` per installed name, and `default` must be an
    installed version. The format number is checked before the object shape.
    `name@version` must fit one 255-byte path component (NAME_MAX); longer
    identities are refused at parse and install time.
  - Alias table (`spam/src/versions.rs`, pure): `name` -> the default's exact
    entry; `name@V` -> `STATE/store/<digest>/root` for every installed V;
    `name@M` and `name@M.m` for SemVer versions -> the exact entry of the newest
    member of that series, a release preferred. Generic (non-SemVer) versions get
    only their exact entry. An installed exact version whose text equals a series
    key (generic `1` beside SemVer `1.2.3`) wins over the series, following §5.1
    "fully qualified versions identify exact versions". Build metadata is not a
    pre-release; equal-precedence versions order by text (D-067).
  - `aliases/` is built, synced and published inside the generation directory
    with the one `current` rename (new checkpoint `aliases-written`); `check`,
    `verify` and every pre-mutation audit compare it exactly (mode 0700, owner,
    no missing/extra entry, exact link text), like `tree/`.
  - The default-version policy is one pure function, `versions::reselect`, used by
    install, remove and autoremove; `use`/`pin`/`unpin` edit the selection and
    validate the new merged tree (file conflicts and the merged link graph) before
    anything is staged. Autoremove roots are explicit, protected and pinned records.
  - Resolver: an identity is name plus exact version text; installed records are
    fixed members of the selection; candidates are added by identity. Graph
    reconstruction chooses, among versions of one name that satisfy a requirement,
    the newest (after real names before virtual providers), independent of the
    default; autoremove therefore removes an older dependency version once a newer
    matching one serves the same requirement.
  - Commands: `install FILE|NAME[@SPEC]` (an argument containing `/` or ending in
    `.slpkg` is an archive; `--key` is required exactly when an archive is
    supplied), `list [NAME]`, `versions NAME`, `current NAME`, `use NAME@SPEC`,
    `pin NAME[@SPEC]`, `unpin NAME`; every NAME argument of the existing commands
    also accepts `NAME@SPEC`. New error codes `ambiguous` and `pinned` (exit 1).
    Plans add `default` (`from`/`to`), `pin` and `unpin` actions and a `default`
    flag on install/replace entries.
- **Why:** these follow the owner's answers. Symlink aliases keep D-097's single
  commit point and audits; a per-name selection table makes the invariants
  (one default per name, default installed) checkable at parse time; isolating the
  policy and alias rules in pure functions lets them be tested exhaustively.
- **Regression coverage:** unit cases for alias tables (specification example,
  pre-releases, build metadata, gaps, single and generic versions, exact-over-series),
  the default policy and pins, format-3 round trips, malformed selections, old
  formats refused with the defined error, multi-version and self-conflict
  resolution. Three new 12,000-input fuzz families: `NAME@SPEC`, alias selection
  against a brute-force oracle with its own order key, and the multi-version
  resolver against a subset-enumeration oracle; the database family now proves no
  format-1/2 input is ever accepted. Real-CLI fixture tests and a fault matrix with
  an error and a self-SIGKILL at all 15 checkpoints of installing a second version
  and all 10 of `use`, `pin` and removing one of two versions; the QEMU selftest
  runs two versions through alias paths as uid/gid 1000.
- **Review fixes (2026-12-06, PR #106 review):**
  - Decision 5 is enforced for the last version of a name too: `reselect` refuses
    any change that drops a pinned selection's version, so `remove xyz` /
    `remove xyz@VERSION` of a pinned only version fail `pinned` with no change
    (before, the name and its pin silently disappeared). `autoremove` cannot reach
    it because pinned records are roots.
  - Mutations of installed records (`remove`, `use`, `pin`, `unpin`, `mark-*`,
    `protect`, `unprotect`, `autoremove`, and `install NAME[@SPEC]` without
    archives) open the state with `store::Access::Write`: a missing or inactive
    state is not created, but an existing one is locked and a stale pending
    pointer is recovered before planning. Only installs of archives create state.
  - Paths shown by `versions`, `current`, `files` and transaction output use the
    normalised state path (`store::normal`), the text the alias links contain;
    `owns` accepts the normalised and the given active-tree prefix.
- **Confirmed by the owner on 2026-12-06** (asked as follow-up questions after the
  implementation; each answer keeps the behaviour as implemented):
  - D. An `install` argument containing `/` or ending in `.slpkg` is an archive,
    anything else a package name; no flag is required for archives.
  - F. Non-SemVer versions (`2024.1`, `9.6p1`) get exact aliases only, no series
    aliases.
  - G. `pin xyz@2` while xyz is pinned to another version is refused until
    `unpin`.
  - H. When several installed versions satisfy one dependency, the edge counts as
    using the newest match, so `autoremove` drops an older version nothing else
    needs.
  - A. A default chosen with `use` keeps its reason: only explicit, protected and
    pinned records are `autoremove` roots, so `autoremove` may remove a default
    that is an unreachable dependency (the newest remaining version then becomes
    the default). Kept as implemented.
  - C. Bare `install NAME` picks the newest installed or `--with` version, marks
    it explicit and makes it the default (unless pinned). Kept as implemented.
  - E. An installed exact version whose text equals a series key (generic `1`
    beside `1.2.3`) wins over the series ("exact beats series"), for aliases and
    for every `NAME@SPEC` argument, `remove` included. Kept as implemented.
- **Decided by the owner on 2026-12-06** (changes the implementation):
  - B. `remove NAME@SERIES` whose series matches more than one installed version is
    refused as ambiguous, like a bare `remove NAME` with several versions: error
    code `ambiguous`, exit 1, the message lists the matching installed versions,
    nothing changes (also under `--dry-run`). A series matching exactly one
    installed version removes it; an exact version removes it (by E, an exact
    match beats the series). Only `remove` changes: `use`, `pin`, `install`,
    queries and marks still resolve a series to its alias target. Before, `remove
    xyz@1` with 1.1.0 and 1.2.3 installed removed 1.2.3. Implemented in
    `versions::find` (`Bare::Unique`); regression cases in `versions-cases.rs` and
    `spam-versions-test.py`.
- **Owner-approved amendment: alias trees (2026-12-06, PR #106 review).**
  - *Before:* decision 2 and the implementation choice above made each exact
    alias `NAME@VERSION` one symlink to its store object's root
    (`STATE/store/<digest>/root`).
  - *Review finding* (changes requested at `4cf2e8e`, `spam/src/aliases.rs:19`):
    an exact alias reached only that package's own files, so a valid relative
    link into a dependency failed. With `engine` providing `lib/engine` and
    `launch` depending on it and providing `bin/launch -> ../lib/engine`,
    `current/tree/bin/launch` ran but `current/aliases/launch/bin/launch` and
    `launch@1.0.0/bin/launch` failed with ENOENT, while `check` reported PASS.
    Reproduced locally on `4cf2e8e` by the new regression test (`FileNotFoundError:
    [Errno 2]` on `current/aliases/launch/bin/launch`).
  - *New rule (the owner's decision, relayed by the project member who forwards
    them):* each alias is its own small tree of links: the version's files plus
    the files of the packages it depends on. No package file is copied; aliases
    contain no package files and only reference immutable versioned
    installations. This replaces the part of decision 2 that made an exact alias a
    single symlink. `NAME`, `NAME@M` and `NAME@M.m` stay symlinks to the exact
    entry chosen by the alias rules.
  - *Implementation (agent, within that rule):*
    - Closure: the version plus every record reached through the dependency
      graph's edges (`resolver::graph`, rebuilt from the signed archives and each
      record's `with_optional`), each edge resolved to the version the graph
      uses (the newest installed match, real names before virtual providers;
      answer H). It is computed, not stored: the database stays format 3.
    - `aliases/NAME@VERSION/` (mode 0700) is built like `tree/` by the same
      function: real directories with their package modes, regular files as
      links to `STATE/store/<digest>/root/PATH`, package symlinks with their
      relative targets.
    - Validation reuses the active tree's code (`database::merge`: conflicts,
      shared directories only with equal modes, no file above another path, safe
      merged link graph); alias trees additionally require every link to resolve
      to an entry of the tree (`package::dangling`, the same resolver). It runs in
      `aliases::layout` at planning time (`install` before staging; `use`, `pin`,
      `remove`, `autoremove` in `Store::validated`) and again in `publish` before
      the generation directory exists. A failing alias tree refuses the operation
      with error code `conflict`, exit 1, a message naming
      `aliases/NAME@VERSION/PATH` and the packages involved, and no change on disk.
    - One commit point: the trees are built and synced inside the new generation
      (new checkpoint `alias-tree-written` once per exact alias, before
      `aliases-written`) before the single `current` rename.
    - `check` and the audit before every mutation first recompute the expected
      layout, so a link that would not resolve in its alias tree fails `check`
      (code `conflict`) even when the files on disk match, then compare every
      alias tree exactly like `tree/` (entries, type, link text, mode, owner,
      nothing extra, at every depth). `verify NAME@SPEC` checks that version's own
      tree completely, its own paths in every other alias tree containing it, and
      the partial aliases naming it.
    - Bounds, checked for all trees before any link validation and before
      staging: 4,096 entries below one exact alias (`an alias tree exceeds 4,096
      entries`; implied by the 4,096 manifest entries) and 65,536 filesystem
      entries in one generation's `aliases/` (`alias trees exceed 65,536 entries
      in one generation`), both error code `invalid`. *Measurement* (2026-12-06,
      this Mac's test VM under TCG with other VMs running, so absolute times are
      far slower than native and only the ratios matter; the same sets with the
      `4cf2e8e` binary as baseline; old generations pruned between steps by the
      measurement script): a realistic set of 8 libraries (30 files) and 32
      applications (20 files, closures of 3-5 packages) ends with 3,756 alias
      entries (baseline 160 symlinks); its 40th install took 64.1 s (baseline
      58.1 s), all 40 installs 1,118 s (893 s), `check` 13.5 s (10.1 s), a
      republish-only `mark-dependency` 49.2 s (40.7 s). A heavy set, one package
      of 1,000 files with 15 dependents, ends with 16,126 alias entries: last
      install 115.8 s (75.7 s), `check` 30.9 s (18.3 s), `mark-dependency` 90.3 s
      (55.4 s). The extra cost grows about linearly, roughly 2.5 ms per alias
      entry per operation under TCG. 65,536 is therefore about 17 times the
      realistic set and 4 times the heavy one, where an install would cost about
      2.5 minutes more under TCG than without alias trees; it still allows, for
      example, a 3,000-file library with 20 dependents. A 3,900-file package with
      15 dependents (about 62,000 entries) was not measurable here: its first
      install alone took 717 s under contention (no baseline run).
    - Link validation borrows paths instead of copying them (`package::View`):
      sloplibc's first-fit `malloc` walks every block, so copying each path of a
      65,536-entry layout made planning and the unit cases quadratic.
  - *Confirmed by the owner on 2026-12-06* (asked after the implementation; each
    answer keeps the behaviour as implemented):
    1. Two members of one version's dependency closure that provide the same path
       (other than a directory with equal modes) refuse the operation, for example
       an application whose two dependencies need different versions of a third
       package with the same file paths. Building that alias tree without the
       conflicting dependency files and reporting it was the alternative. Code:
       `aliases::refused`, called from `aliases::layout`.
    2. A link that does not resolve inside its own alias tree is refused, also
       when it dangles inside its own package or points into a package that is
       not a dependency (the active tree still permits such links). Before, such
       packages installed. This is what makes `check` fail on the finding's
       situation. Refusing only unsafe links (escapes, loops) in alias trees and
       accepting dangling ones was the alternative; `check` could then not detect
       a missing dependency path.
    3. Disk use: every retained generation now holds full alias trees, and old
       generations are kept until cleanup (#12). Each mutation therefore keeps up to
       65,536 alias entries plus the `tree/` entries (inodes) per generation; the
       realistic set above keeps about 4,700 per generation, against about 1,100
       before. A first, deeper-chained 40-package measurement set ran out of the
       test VM's 185,658 tmpfs inodes at its 36th install while every old
       generation was kept (the measurements above prune them). Accepted as it
       is until cleanup arrives with #12; scheduling #12 earlier was the
       alternative.
  - *Kept as before:* `versions NAME` still shows an exact entry as
    `NAME@VERSION -> STATE/store/<digest>/root` (the store object its own files
    link into) and its JSON `path` as `STATE/current/aliases/NAME@VERSION`;
    `files` of a non-default version lists paths under its alias tree.
- Open questions for item #7: none; the owner confirmed the three points of the
  alias tree amendment above on 2026-12-06.

## D-091 — Signed repository metadata: TUF roles, embedded signatures, caller-supplied trust

- **Date:** 2026-12-06. **Status:** owner decisions 1–8 below accepted by the owner
  (2026-12-06, owner-approved); decisions 3, 7 and 8 were revised and decisions 9–14
  added by the owner on 2026-12-06 after an independent security review of PR #109
  (relayed by the project member who forwards the owner's decisions). The concrete
  format and library are the agent's design within them and within D-064 (JSON
  metadata; Ed25519 over SHA-256; local directory first, then HTTP). Part 1 of
  Stage 8 #9 is the library only; the `spam repo …` and `search` integration is a
  later PR.
- **Problem:** repositories need signed metadata with key rotation, expiry and
  rollback protection (specification §11, §12; ROADMAP Stage 8 item 9, criterion 9),
  trust that never comes from the transport, and a format HTTP (#10) can reuse.
- **Owner decisions (2026-12-06):**
  1. Roles carry key lists with M-of-N thresholds, as in The Update Framework (TUF),
     with the roles root, targets, snapshot and timestamp.
  2. A package is trusted only if both hold: its SHA-256 and size are in signed
     targets metadata, AND its own `.slpkg` signature verifies with a publisher key
     that this metadata names.
  3. First trust (revised): a repository is added with its expected name and the
     SHA-256 of one specific root metadata file, both obtained by the user from a
     trusted place (a later `spam repo add NAME URL` passes them); no trust on first
     use. This supersedes the first answer, which named a single root key
     (`--key ROOTKEY`): one key, even one since rotated out, could anchor a new client
     to a forged root with its own key list, so M-of-N thresholds did not protect
     first trust. No root key supplied by the caller is involved any more.
  4. Repositories are configured per scope (an integration concern; the library
     assumes no global location).
  5. Signing keys are plain key files the user chooses (mode 0600), never inside state
     or repository directories. The library never generates, stores or looks for
     private keys; signing takes key material from the caller.
  6. Expired metadata or an obviously wrong clock always fails; no override.
  7. With the same package in several repositories, configuration order decides and
     the first repository that has the name wins entirely (versions never mix).
     Revised: a repository "has the name" only if it lists an entry of that name
     usable on the architecture being installed for (the entry lists that
     architecture or `any`); a repository with the name only for other architectures
     is skipped. Only real package names count, never `provides`.
  8. Repositories can also carry signed build recipes (for `spam install --build
     NAME`, #11). Targets entries therefore have an explicit kind: `package` now;
     `recipe` is reserved for #11. Revised: entries of a kind this version does not
     read (`recipe`, unknown kinds) are skipped and the targets file stays usable; an
     error (`TargetKind`) is raised only when such an entry is what was requested.
     They are covered by the file's signatures and hash like everything else and can
     never shadow or change a `package` entry.
  9. Delegated targets roles: none; one targets role signs everything.
  10. The clock tolerance stays 300 seconds.
  11. An earlier repository that is unavailable (its update failed) or whose metadata
      has expired blocks only the names its last trusted targets metadata listed
      (with the architecture rule of decision 7; that metadata is used only to learn
      the names, never to install from); a requested name it listed makes selection
      fail with an explicit "repository X is unavailable" result, other names fall
      through to later repositories.
  12. Hard-linked files in a local repository directory are accepted (their content
      is untrusted and verified anyway). Symlinks, FIFOs, devices and directories in
      place of files stay refused, and reads stay bounded and no-follow.
  13. No maximum validity period for any role: the publisher decides.
  14. (Recorded with 11.) A repository whose last trusted metadata does not exist at
      all (never successfully updated) is the agent's conservative reading of 11:
      its names are unknown, so it blocks every name. **Confirmed by the owner on
      2026-12-07** (D-114 decision 11, relayed by the project member who forwards
      the owner's decisions); it was an assumption until then.
- **Format (agent design, full reference in SPAM.md "Repository metadata"):**
  `repository.json` is the timestamp role (the only unversioned file, the entry
  point); `metadata/root/N.json`, `metadata/snapshot/N.json` and
  `metadata/targets/N.json` are versioned (TUF consistent snapshots, always on).
  Every file is `{"signatures":[{"key","sig"}],"signed":DOCUMENT}`: the document's
  JSON text is carried as a JSON string and its decoded UTF-8 bytes are exactly what
  is signed, so no canonical-JSON step exists. Ed25519 signs the domain
  `Slopinux repository metadata v1`, NUL, the role name, NUL and SHA-256 of those
  bytes, as the `.slpkg` signature signs a domain and a digest (D-096). Keys are raw
  public keys in lowercase hex and are their own identifiers. Documents carry
  `type`, `spec` 1, the repository name, `version`, `issued` and `expires` (integer
  Unix seconds); snapshot and timestamp references fix version, length and SHA-256;
  targets entries carry kind, name, version, description (added by D-114),
  architectures, location (relative path or HTTP(S) URL), length, SHA-256, publisher
  keys and the dependency, provides and conflicts arrays. Unknown fields are errors.
  `spec` stays 1 after D-114 added the required `description`: no repository in
  this format had been published, so no reader has to tell the two apart; package
  entries of the earlier PR #109 form (without `description`) are now refused as
  `malformed:targets`. Signatures are embedded rather than in
  a `signatures/` directory so a file can never be paired with another version's
  signatures; SPAM.md maps the §11 suggested names onto this layout. A reader counts
  each listed key once however many signatures it carries; only the signing tools
  refuse to add a second signature by the same key.
- **Bootstrap (decision 3):** root files are read from version 1 upward and only
  hashed until one has exactly the given SHA-256; that file must be at its own
  version's path, meet its own threshold, name the expected repository
  (`RepositoryName` otherwise) and not be issued in the future. Why this form and not
  "hash plus version number": the hash fixes the whole file, including its version,
  so the place it is served from cannot change what is accepted; the repository can
  only make bootstrap fail (`Anchor`) by hiding or replacing the file. The user needs
  only one value, and files before the match are never parsed. The anchor may be
  expired; the walk to the newest root follows and only that root must be unexpired.
- **Workflow:** TUF's client workflow implemented from the specification text, not
  from any implementation: root chain walk (each new root meets the old and its own
  threshold and is exactly N+1), timestamp → snapshot → targets with version, length
  and hash binding, rollback refusal for every role, expiry of every role, and a
  threshold that counts distinct listed keys once and ignores unlisted ones. Time is
  a parameter. To make decision 6's "obviously wrong clock" checkable, every document
  has an `issued` time and the client fails when `now + 300 s` is earlier than the
  newest `issued` it trusts or accepts (decision 10).
  - *Fast-forward recovery (TUF 5.3.11):* the trusted timestamp, snapshot and targets
    files and version floors are forgotten only when a key that was trusted for the
    timestamp or snapshot role is no longer trusted for that role, and only after the
    final root of the walk has passed its expiry check (TUF orders 5.3.10 before
    5.3.11). Why: recovery exists for keys REMOVED after a compromise; resetting on a
    mere addition (the first implementation reset on any key-set change) let an
    attacker replay older unexpired metadata after a routine key addition. The
    comparison is between the final root and a reference persisted in the state: the
    timestamp and snapshot key lists of the last root that passed an update's expiry
    check (the anchor at first). That is the root trusted before this update unless
    an earlier update accepted new roots and then failed; storing it means such a
    failure (or an expired final root) cannot make a later update miss a removal.
    A key removed and re-added within one walk is therefore no removal.
  - *Child references (TUF 5.4.3.2, 5.5.5; PR #109 review, 2026-12-07):* a new
    timestamp's snapshot reference and a new snapshot's targets reference must not go
    backward from the reference the trusted parent names, from the stored child or
    from the child's floor; backward is a lower version or the same version naming
    another file (length or SHA-256 differs). The first implementation compared only
    with the downloaded child's version: after an update kept timestamp 2 (naming
    snapshot 2) but snapshot 2 never arrived, a newer timestamp naming snapshot 1
    again was accepted, so an attacker who can interrupt one refresh could move the
    reference back; the same for targets. The trusted parent counts even if expired
    (TUF uses the trusted file for this check whatever its expiry). The references
    live in the stored files, so the state format is unchanged. A stored file
    dropped after a root change takes its reference with it (as TUF, which would no
    longer load that file), while the floors stay; the recovery reset (key removal)
    forgets files and floors alike, as TUF 5.3.11 deletes the trusted timestamp and
    snapshot.
  - *Equal timestamp version (TUF 5.4.3):* a timestamp with the trusted version is no
    change: the new file is discarded and the trusted one is used (its expiry still
    applies, so an expired trusted timestamp cannot be refreshed under the same
    version). The snapshot and targets it binds are then used without being read
    again when the trusted files are exactly the listed ones. With no trusted
    timestamp file (dropped after a root change) an equal version is accepted as new.
  - *Persisting (TUF 5.3.8, 5.4.5, 5.5.7):* `update` returns `Update { state,
    result }` and both types are `#[must_use]`; `state` is always the state to
    persist. Every step TUF persists at once is in it even if a later step fails:
    each accepted root, the recovery reset, the accepted timestamp, the accepted
    snapshot. The state therefore stores the latest accepted file of each role
    separately; a timestamp and snapshot newer than the targets file (a targets
    failure) is a valid state with no usable targets until the next update completes.
    The first implementation kept only root progress, so a failure at targets lost
    the new timestamp and snapshot floors and a replay of the older release was
    accepted (PR #109 review, P1).
  - *Trusted state on load:* treated as untrusted input. Checked: exact format and
    bounds; the stored root file against its OWN key list and threshold only (no
    older root is kept to chain it to); the recovery key lists; each stored
    timestamp, snapshot and targets file against the stored root's thresholds and
    name, at exactly its floor's version and an `issued` time not above the floor.
    Not checked on load: the clock and expiry (`targets` and `update` check them
    against the time they are given).
- **Remaining deviations from TUF:** repository name and `issued` checks are
  additions; first trust is a root-file hash instead of a root file shipped with the
  client; no delegations (decision 9); consistent snapshots are always on and only
  SHA-256 with an exact length is used; version floors survive when a stored file is
  dropped after a root change (TUF would lose the reference with the file);
  fast-forward recovery is triggered by key removal (as above), which is how this
  project reads TUF's "keys have been rotated".
- **Packages and selection:** `check_package` enforces decision 2 and also requires
  the package's signed metadata to repeat the entry's name, version, architectures
  and dependency information, so resolution from metadata cannot differ from what is
  installed. `select` takes every configured repository in order as `Verified`
  targets or `Unavailable` (reason and last trusted targets) plus the architecture,
  and returns `Found`, `Absent`, `Unavailable(position, reason)` (decision 11, in the
  one function `unavailable_blocks`) or `Unsupported(position)` (decision 8).
- **Architecture rule (PR #109 re-review, 2026-12-07):** for one package name and
  version (equal precedence, so build-metadata spellings are one version), the
  architecture sets of all `package` entries are pairwise disjoint, `any`
  overlapping every architecture including another `any`; within one entry no
  architecture appears twice and `any` stands alone. The first implementation
  compared literal (name, version, architecture) strings, so `["any"]` next to
  `["x86_64"]` was accepted and `select` returned both entries for one package
  identity. Reader and writer refuse the same documents (`Malformed(Targets)`).
  Skipped entries take no part: decision 8 says they can never shadow or change a
  package entry, and they cannot, because they are never installable and
  `select` prefers any usable package entry over them. The check sorts one vector of
  (name, version, architecture) and compares neighbours: O(n log n), almost no
  allocation. `select` gets no second check of its own: every `Targets` from
  untrusted bytes passes the reader, and adding a defensive result variant would
  change the API a stacked PR builds on; the fuzz oracle asserts that no selection
  holds two entries of one version.
- **Bounds:** files: root 64 KiB, timestamp/snapshot 16 KiB, targets 8 MiB; 32 keys per
  role, 64 signatures per file, 8 publisher keys and 32 architectures per entry,
  16,384 entries, 4,096 strings per array and 131,072 per targets document, 2,048-byte
  URLs, 1,024 root versions per bootstrap or update, 24 MiB trusted state. Every
  violation is a defined error; nothing panics.
- **Transport:** a `Transport` trait returning bytes or `NotFound`/`TooLarge`/
  `Refused`/`Io`, and `LocalDirectory`, which opens every path component without
  following symlinks, opens the file once non-blocking and reads only a bounded
  regular file through that descriptor (decision 12). Repository files need no
  particular owner. HTTP is #10; an absolute URL location is refused with
  `Location` until then.
- **Open questions awaiting the owner:** none. Decision 14 was an assumption until
  the owner confirmed it on 2026-12-07 (D-114).
- **Testing:** see STATUS.md and TESTING.md; hand-made cases for every role,
  thresholds and each criterion 9 result, generated inputs for every parser, a
  multi-update oracle over generated root chains and releases, a selection oracle,
  and exhaustive single-bit mutation of signed metadata (also with re-signed
  listings, so that only the file's own signatures can refuse it).

## D-092 — SPAM's HTTP/1.1 client: redirects, mirrors and parallel downloads in one process

- **Date:** 2026-12-06. **Status:** implemented as a library (Stage 8 #10 part 1,
  PR #111); no `spam` command uses it yet. Local evidence is in STATUS.md; the
  full-suite evidence comes from CI.
- **Problem:** HTTP repositories (#10) need a download client. D-064/D-074 and
  SPAM.md already fixed: part of SPAM, Rust `no_std` without crates, name lookup and
  TCP through sloplibc, its own read/write time limits, the 64 KiB resolver buffer
  on the heap, plain HTTP before HTTPS (#13). Trust never comes from the transport.
- **Owner decisions (owner-approved, 2026-12-06):**
  1. Redirects are followed, at most **5** per request.
  2. Mirrors are tried **in the configured order** when one fails.
  3. Parallel downloads run **in one process with non-blocking sockets**, like
     pacman: no worker processes or threads. The number of simultaneous downloads
     is a library parameter with a validated bound (1–16); the product default is
     **5** (as in pacman), applied by the integration PR.
- **Owner answers after the first review (owner-approved, 2026-12-06):**
  4. A redirect to `https://` fails **that mirror only** ("HTTPS is not supported
     yet"); the next mirror is tried.
  5. Redirects may go to **any host and port**, including loopback and private
     addresses (trust comes from signatures; SPAM.md states it for the integration).
  6. Name lookup is **synchronous** for now (sloplibc has no asynchronous
     resolver); it pauses the other transfers for at most the time it may use.
  7. After a **cut connection**, the next mirror **continues from the bytes already
     received** (`Range`).
  8. **Wrong content from a mirror:** the library is given the expected size and
     SHA-256 (the caller has them from signed metadata) and verifies the whole file
     before reporting success; a mismatch counts as **that mirror failing**, the
     sink is emptied and **the next mirror starts again from zero**. With 7 this
     means a mixed or wrong file is caught and can never be reported as success,
     and every mirror is tried at most once.
  9. **Time limits stay per attempt**; there is no overall limit per download.
  10. A response with **no stated length** that ends when the server closes is
      accepted; with 8 the digest catches a short file.
- **Design (agent's, inside those decisions; RFC 9110/9112, RFC 3986):**
  - Modules: `url.rs` (strict `http://` URLs, RFC 3986 reference resolution),
    `http_response.rs` (incremental response parser, no I/O), `net.rs` (clock,
    resolver with the heap buffer, non-blocking connect), `http.rs` (request bytes,
    errors, limits, one transfer with redirects and verification), `download.rs`
    (jobs, mirrors, the `poll` scheduler). The C declarations live in
    `sloplibc::net` and `sloplibc::ffi` (streaming SHA-256 of slopcrypto, `fcntl`),
    identical to the headers. sloplibc's C code is unchanged; the non-blocking
    connect is done in Rust over `socket`/`connect`/`getsockopt(SO_ERROR)` with
    `slop_tcp_connect`'s rules: every address in order, each with an equal share of
    the connect time left; a `socket()` failure other than descriptor or memory
    exhaustion (`EMFILE`, `ENFILE`, `ENOBUFS`, `ENOMEM`, which end the job) fails
    only that address, for example `EAFNOSUPPORT` on a kernel without IPv6.
  - Numbers from the network are never used in unchecked arithmetic: lengths,
    chunk sizes and `Content-Range` values are parsed with overflow checks (any
    number of leading zeros, refused above 2^64-1), the range end and length are
    derived with checked operations, writes check `written + n` against the bound,
    and deadlines use saturating additions; a value that cannot be represented ends
    that attempt with a protocol error, never an abort or a wrap.
  - Sinks: a regular file each (pipes, devices and sockets are refused: they cannot
    be truncated, resumed or verified), and no two jobs may write the same file:
    the same descriptor or distinct descriptors with the same device and inode
    (opened twice, a hard link, a `dup`) refuse the whole run before any sink is
    truncated or written (review of PR #111).
  - Jobs: `Content::Known { size, sha256 }` for everything signed metadata
    describes (packages, every file a snapshot lists); the sink must be open
    read-write so the file can be hashed. `Content::Bounded { max_size }` exists
    for a file whose size and digest nobody can know beforehand (TUF-style
    timestamp metadata, which the repository client bounds and verifies itself).
  - Requests: `GET` only, origin-form target, `Host`, a fixed `User-Agent: spam`
    (no user, machine or version data), `Accept-Encoding: identity`, `Range:
    bytes=N-` when resuming, `Connection: close`. One connection per request.
  - Responses are hostile input. Bounds: head 16 KiB, 64 fields, 4 interim 1xx
    responses, chunk line 1 KiB, trailer 4 KiB / 16 fields, URLs 4 KiB. CRLF only;
    a bare CR/LF, obs-fold, whitespace before a colon, `Content-Length` together
    with `Transfer-Encoding`, repeated or list-valued `Content-Length` (even with
    equal values), any transfer coding other than a single `chunked`, `chunked` in
    HTTP/1.0 and 101 each have their own error. Empty list elements, leading zeros
    in lengths and chunk sizes, and an empty port are accepted as RFC 9110/3986
    require. No body for 1xx/204/304. Bytes after a complete message are not read.
    A `Content-Encoding` other than identity is refused.
  - Time limits per attempt from the monotonic clock: connect (lookup plus all
    addresses), idle (no byte sent or received) and total (the attempt with its
    redirects, lookups included: a lookup gets the smaller of the connect and the
    total time left), each 1 ms–24 h; defaults 15 s, 30 s and 1 h. The total limit
    is checked on every readiness event, so a peer that keeps the socket busy
    cannot outlive it. The clock is read again before each transfer is handled.
  - Redirects: 301/302/303/307/308 with exactly one `Location`, resolved against
    the current URL per RFC 3986 §5.2; a URL already visited in the chain is a
    loop; the 6th redirect fails; `Range` is carried to the target.
  - Success: the sink never exceeds the size bound (a stated length above it fails
    before any body byte is written; otherwise the first byte past it fails). A
    `Content-Length` body succeeds only when complete, a chunked body only after its
    last chunk, a 206 only when it reaches its `Content-Range` end; a
    close-delimited body ends when the server closes (answer 10). For
    `Content::Known` every success is then checked against the size and SHA-256
    of the whole sink, including bytes kept from an earlier attempt and the `416`
    and `200`-restart paths; `Content::Bounded` relies on the caller's check.
  - Resume: the sink's present length N is requested with `Range: bytes=N-`. A 206
    must have one `Content-Range: bytes N-L/C` with `L+1 = C` (or `C = *`) and a
    matching `Content-Length`; `L+1` must fit in 64 bits (review of PR #111: `L =
    2^64-1` with `C = *` used to overflow and abort the program). A 200 restarts the file from zero. A 416 with `bytes
    */N` equal to the sink's length completes the download (verified as above);
    any other 416 fetches the whole file once. A sink longer than the bound is
    truncated first. There is no `If-Range`; verification catches mixed content.
  - After a failed attempt the sink holds: nothing after a mismatch; the received
    prefix after a cut (I/O error, idle or total time-out, the server closing
    early, including a close-delimited 206 that stops short); its own previous
    content unchanged after a sink error (it cannot be trusted to truncate); its
    length before the attempt after any other failure (including local ones). The
    observer gets that length as a progress event. If `run` itself fails (`poll`
    or the clock), the sinks of the running transfers keep what they held, never
    above their bound and never reported complete.
  - Mirrors: a job has 1–16 URLs (`Url::child` builds them from base URLs). Every
    failure that belongs to the mirror moves on to the next URL; a local failure
    (sink I/O, socket exhaustion, `poll`, clock, an unusable hosts file or
    resolv.conf, invalid arguments) ends the job at once. A job therefore takes at
    most mirrors × total limit (plus hashing the file), and a run with J jobs and
    concurrency C at most ⌈J/C⌉ times that in the worst case.
  - Scheduler: up to N transfers; one `poll` over all sockets; ready descriptors are
    handled before expired deadlines. Events report attempts, redirects, progress,
    mirror failures and completion; hashing a finished file and a lookup block the
    loop while they run.
- **Not implemented (not asked for by the specification):** HTTPS (#13), proxies,
  cookies, authentication, content codings, keep-alive and connection pooling,
  pipelining, HTTP/2, `If-Range`/conditional requests, retries on the same mirror,
  IDNs, IPv6 zone identifiers, host names with a trailing dot, and bare-LF line
  ends (RFC 9112 allows accepting them; refused as a deliberate limit). URLs with
  user information are refused.
- **Why:** the smallest client that meets the owner's decisions and the
  specification's download features (§11, §14) while treating every byte from the
  network as hostile; the parser has no I/O so it can be tested exhaustively.
- **Consequences:** the integration PR adds repository use (passing size and
  SHA-256 from signed metadata), the cache paths and `.part` file policy, the
  concurrency default of 5, progress rendering, and the QEMU end-to-end test of
  criterion 7. No open owner question remains.

## D-093 — SPAM scopes, named profiles and executable integration

- **Date:** 2026-12-06. **Status:** the owner answered the item #8 questions on
  2026-12-06 (owner-approved choices 1–13 below); implemented for Stage 8 #8 on
  `stage8-8-profiles`. Answers to the open and review questions were relayed later
  that day (see their provenance below) and are implemented with the PR #110
  review fixes. Validation is recorded in STATUS.md.
- **Problem:** specification §4.1, §4.2 and §15 require a user scope that never
  needs root, a system scope for every user, independent profiles with their own
  dependency graphs, reasons and version selections, and executables reachable on
  `PATH`. Items #5–#7 had one private state directory with a single `current`
  pointer at its top, no profiles, no system scope and no `PATH` integration.
- **Options the owner chose between:** one store per scope or per profile; keeping
  or migrating the pre-profile layout; `/var/lib/spam` or `/var/lib/slop/spam` for
  system state; symlinks in `~/.local/bin` versus only printing the profile's bin
  directory; how system executables reach `PATH` (per-file links in `/bin` or
  `/usr/local/bin`, or the profile's bin directory itself); what root without a
  scope flag means; whether scopes see each other's packages; profile commands; how
  `profile remove` of a non-empty profile is confirmed; which sessions get the
  system profile on `PATH`.
- **Owner decisions (approved 2026-12-06):**
  1. One store per scope, shared by that scope's profiles, plus
     `profiles/NAME/{generations,current}` per profile; each profile keeps its own
     database, default versions, pins, reasons and `aliases/`.
  2. No compatibility with the layout of #5–#7 (`STATE/current`,
     `STATE/generations`): nothing was released. It is neither read nor migrated;
     it gives one explicit error.
  3. System state lives in `/var/lib/spam/` (SPAM should also run on other
     distributions), an exception to ARCHITECTURE.md's `/var/lib/slop/<component>/`
     rule, noted there.
  4. User executables: SPAM manages symlinks in `~/.local/bin` and touches only links
     it created. *Recommended default, the owner answered 4.a without commenting on
     it:* if a foreign file or link with the same name already exists there, the
     install is refused.
  5. `login`'s default `PATH` changes so installed programs are found.
  6. System executables: the system `default` profile's `current/tree/bin` is on
     everyone's `PATH`, so it switches atomically with the generation; no per-file
     links in `/bin` or `/usr/local/bin`.
  7. Root running `spam` with no scope flag uses the system scope; an ordinary user
     uses their user scope. `--user`/`--system` select explicitly; `--system` as a
     non-root user is refused with a clear message; `spam` never escalates and is
     never setuid.
  8. Scopes are fully independent for dependencies: a user-scope install never
     counts a system package as satisfying a requirement, and no operation modifies
     another scope or profile to satisfy a dependency.
  9. `spam profile list`, `spam profile create NAME`, `spam profile remove NAME` and
     `--profile NAME` on every command. `default` is always the active profile and
     the only one linked into `~/.local/bin` (user scope) or on `PATH` (system
     scope). There is no "switch active profile" command; `spam env` (#12) will be
     a named profile plus a shell and is not built now.
  10. System-scope packages whose files are not world-readable are refused (the
      counterpart of D-097's owner-readable rule).
  11. `PATH` order: the user's `~/.local/bin`, then the system profile's bin
      directory, then `/bin`.
  12. `spam profile remove NAME` of a profile that still has packages needs `--yes`;
      without it the removal is refused.
  13. Only login sessions get the system profile on `PATH`; services started by
      slopinit keep their `PATH` (`/bin`).
- **Implementation choices (agent, within the decisions above):**
  - Layout: `STATE/.lock`, `STATE/store/<archive SHA-256>/` (shared, unchanged),
    `STATE/profiles/NAME/{current, current.next, generations/g-HEX/}`; the default
    user profile also has `links.json`. Generations, aliases and store links are as
    in D-097/D-090, with store paths still `STATE/store/...`: since the D-090
    amendment each exact alias `aliases/NAME@VERSION/` is a tree of links (the
    version's files plus its dependency closure) inside the profile's generation,
    and its file links point into the scope's shared store with the same
    normalised state path as `tree/`. The exact alias directories get the scope's
    directory mode (0700 user, 0755 system) and owner, and every audit (`check`,
    `verify`, pre-mutation, and an ordinary user's read-only system query, which
    reads them without the lock) compares them against the scope's owner and
    modes; the alias limits (4,096 entries per tree, 65,536 per generation) apply
    per profile generation. `~/.local/bin` links go through `current/tree/bin`
    and never into `aliases/`. `STATE/current`,
    `STATE/current.next` or `STATE/generations` at the top give the error code
    `unsupported-layout` (exit 1) for every command, before anything is created.
  - Scope selection is one pure function (`scope::select`). `--user` and `--system`
    together are a usage error (exit 2); `--system` as non-root is error code
    `permission` (exit 1; before #8 it was a usage error). `--root DIR` keeps
    selecting an independent state directory (same layout) and never links into
    `~/.local/bin`; only the user scope's default profile at its default state
    directory does.
  - Profile names: 1–64 ASCII letters, digits, `.`, `_`, `-`, starting with a letter
    or digit. A named profile must be created first (`not-found` otherwise, nothing
    created); `default` is created on first install. `profile create` stages
    `profiles/.create-HEX/` (with `generations/`) and renames it to `NAME`;
    `profile remove` audits the profile like every mutation, refuses `default`
    (`invalid`), needs `--yes` while packages remain (`confirm`), and renames it to
    `profiles/.removed-NAME-HEX/`. Each rename is the single commit point; nothing
    is deleted recursively (cleanup is #12). Entries starting with `.` are never
    profiles. New error codes: `exists`, `permission`, `confirm`,
    `unsupported-layout`, `links-incomplete`.
  - Locking: one nonblocking scope-wide lock (`STATE/.lock`) for every profile and
    the shared store, so two profiles of one scope are never changed concurrently
    (the second gets `busy`). Store objects stay immutable once published and are
    reused by digest after an audit, so one profile's operation never modifies an
    object another profile uses; the pre-mutation audit, `verify` and `check` keep
    their per-profile meaning.
  - Executable links: `~/.local/bin/NAME -> STATE/profiles/default/current/tree/bin/NAME`
    for every NAME whose lookup `tree/bin/NAME` ends at a regular file (revised by
    the PR #110 re-review fix below). Because the
    text goes through `current`, only added and removed names are relinked. The
    pure planner `links::decide` classifies each entry as missing, SPAM's (a symlink
    of the caller with exactly that text) or other; the rule it applies and the
    record format were revised by the PR #110 review fixes (below). The plan is
    computed before staging, so a refusal changes nothing. The record is written
    ahead (checkpoint `links-intent`); after the rename SPAM removes and adds
    links (`links-removed`, `links-added`) and then records exactly the linked
    names (`links-recorded`). A failure after the commit is `links-incomplete`
    (exit 1). `check` (which opens the state for writing for the owner of the
    scope) and the next mutation repair the links from the record; `check`
    reports what it repaired (`repaired`). `~/.local/bin` is created 0700 when
    missing. Plans show `link`/`unlink`/`adopt`/`release` actions.
  - System scope (`Policy::Shared`): state root, profiles, generations, trees,
    aliases and store objects are owned by root with mode exactly 0755, files 0644,
    the lock 0600 (root only, so no user can hold it). Missing ancestors are
    created 0755, and every component of `/var/lib/spam` itself must be
    searchable by everyone (its programs are on every `PATH`); an explicit
    `--root` under the system scope is not on anyone's `PATH` and is exempt, so
    test states under a private build directory (CI's root job builds in
    `/root/slopinux`) work. An extracted
    store root is set to 0755. Decision 10 is enforced at install time, before
    staging: files must be readable by all (0444), directories readable and
    searchable by all (0555), and nothing may be group- or other-writable (system
    files are on every user's `PATH`). The user-scope rules of D-097/D-088 are
    unchanged.
  - `login` builds `PATH` with `auth_login_path` (slopuser/auth.c):
    `HOME/.local/bin:/var/lib/spam/profiles/default/current/tree/bin:/bin`; the user
    entry is left out for a home that is not absolute or contains `:` or a control
    character, and (answer d) for a home of `/` or one that is not a directory
    owned by the account. slopinit's service `PATH` is unchanged.
- **Why:** these follow the owner's answers. The scope lock is the simplest correct
  choice with a shared store and future cleanup; the write-ahead record is what
  lets SPAM tell its own links from foreign ones after any crash without a second
  commit point.
- **Regression coverage:** unit cases for scope selection, profile names, paths,
  link planning, the link record and the old layout; three new 12,000-input fuzz
  families (profile names and HOME paths, link planning against a set-based oracle
  with an applied-state check, link records) and new argument invariants;
  real-CLI fixture tests and fault matrices (install into a named profile,
  install adding a link, remove deleting a link, profile create, profile remove,
  each with an error and a self-SIGKILL at every checkpoint); the QEMU selftest
  runs the system scope as root and uses it as uid/gid 1000 through `login`'s
  `PATH`. Host suites must never touch `/var/lib/spam`, also as uid 0 (CI's
  `make check (root)` job): as root every host invocation must pass its own
  `--root` or `--user` (root's own user scope under the test `HOME`, answer J;
  the runner raises otherwise), and `/var/lib/spam` is compared by lstat metadata
  before and after `spam-core` (so a non-root run beside a real, root-owned
  `/var/lib/spam` works). The PR #110 review fixes added: a deterministic
  remove/install interleaving held at a checkpoint (`SPAM_TEST_HOLD` in the fault
  CLI), a matrix where the user creates a file with the pending name or an
  unrelated name after an error or SIGKILL at every link checkpoint, released,
  adopted and damaged-record cases, unusable `~/.local/bin` cases, the first
  install refusal, record-limit unit cases and an encode/parse property in the
  record fuzz family; in QEMU: read-only system queries as uid 1000, root's
  `--user`, setuid and setgid copies, a `~/.local/bin` owned by another user, a
  `HOME` in another user's home and a group-writable system directory.
- **Answers to the open questions I–N and the review questions (a)–(h), dated
  2026-12-06.** Provenance: these answers reached the implementing agent from the
  managing agent, which attributed them to the owner through the project member
  who forwards the owner's decisions (the same route as decisions 1–13). The
  implementing agent did not see the owner's own message; the owner should
  confirm this list when reviewing PR #110. Recorded as relayed:
  - I. Ordinary users may run read-only queries against the system scope (`list`,
    `info`, `files`, `owns`, `versions`, `current`, `deps`, `rdeps`, `graph`,
    `verify`, `check`, `profile list`); every change stays refused (`permission`).
    Implemented: `scope::select` allows `--system` for an ordinary user only for
    commands that change nothing. Such a reader opens the state without the
    root-only lock, never recovers or writes, and reads the `current` pointer
    once, working from that generation's immutable files, so it sees root's state
    before or after a commit and is never `busy`; state ownership is checked
    against root (`Policy::owner`). `check` as such a reader audits and reports
    `read_only` and `pending_pointer` without repairing. QEMU proves it as uid 1000
    while root holds the lock with a pending pointer and after root installs.
  - J. `--user` for root means root's own user scope under root's `HOME`, with
    every user-scope rule. Implemented; the host suites as root now run the HOME
    cases through `--user` instead of skipping them.
  - K. The `default` profile can never be removed (as implemented).
  - L. System state is root-owned with directories 0755 and files 0644 (as
    implemented).
  - M. A state chosen with `--root DIR` never creates links in `~/.local/bin` (as
    implemented).
  - N. System-scope packages with files or directories writable by group or
    others are refused (as implemented; a QEMU case for a directory was added).
  - Named profiles in the system scope are fine (they follow from decision 9).
  - (a) When a user replaces or changes a link SPAM created, SPAM forgets that
    name, leaves the user's entry alone and continues; plans and `check` say which
    names were released and why; the name is linked again only once it is free and
    an operation wants it (an occupied name refuses only an operation that newly
    wants it, decision 4). Implemented with review item 2 as the one rule below.
  - (b) SPAM's exact link (owned by the caller, a symlink whose text is byte for
    byte SPAM's, for a name the current generation provides) missing from the
    record is adopted by `check`; a mutation that wants that name may adopt it on
    the same condition. Implementation choice within this answer: "wants" is read
    as "the generation the mutation makes current provides the name", so an
    install also adopts such a link for a name it adds (before, a `conflict`); a
    link with any other owner or text stays foreign.
  - (c) An unsafe (group/other-writable, wrong owner) or symlinked `~/.local/bin`
    refuses only operations that would add or remove a link there; others and
    `check` proceed, `check` reporting the condition. Implemented: an operation
    "would add or remove a link" when it changes the set of names the default
    profile provides in `bin/`; while the directory is unusable nothing in it is
    observed, created, removed or recorded.
  - (d) `login` does not put `<home>/.local/bin` on `PATH` when the home is `/` or
    is not owned by the account (no-follow stat of the home itself at login).
    A home that does not exist or cannot be examined counts as not owned, and so
    does a home that is a symbolic link or not a directory (first implemented as
    the conservative reading of the answer; confirmed by the owner on 2026-12-07,
    relayed by the project member who forwards the owner's decisions).
    Implemented in `auth_login_path`.
  - (e) Profile names stay case-sensitive (as implemented).
  - (f) `--root DIR` stays a state selector that never touches `~/.local/bin`,
    also when DIR is the default user state (as implemented; documented in
    SPAM.md as a testing option).
  - (h) `spam check` may keep repairing the leftovers of an interrupted operation
    for the owner of a scope (as implemented), consistent with the read-only
    `check` of answer I.
  - No open questions remain for item #8.
- **PR #110 re-review fix (2026-12-07, implementation; the owner's rules are
  unchanged):** the names "directly in the merged tree's `bin/`" were taken from
  literal manifest paths starting with `bin/`, so a merged tree whose `bin` is a
  symlink (`toolpayload` provides `sbin/mytool`, `tool-layout` provides
  `bin -> sbin`) ran `tree/bin/mytool` but got no `~/.local/bin/mytool`, and
  `check` saw nothing wrong. Now `links::desired`, the one definition used by the
  link plan, the unusable-directory rule (answer c), `check`'s repair and adoption
  and the foreign-entry refusal, takes NAME when a lookup of `tree/bin/NAME`,
  resolved through the merged tree's links by the pure `database::resolve`
  (manifests only, the bounds of the link check every merged tree already passes:
  40 links, 8,192 components, no escape above the tree root), ends at a regular
  file. Consequences for literal entries, chosen for consistency with that lookup:
  a `bin/` link to a directory or a dangling `bin/` link is no longer a name (a
  link in `~/.local/bin` to it would not run anything); a `bin/` link to a file
  elsewhere still is. The owner confirmed this change for literal entries on
  2026-12-07 (relayed the same way). Alias trees derive no `bin/` names. A `bin` provided
  differently by two packages (a directory and a link, or two links) was and is a
  path conflict refused by the merge. No checkpoint count changed.
- **PR #110 second re-review fix (2026-12-07, P3, implementation; the owner's
  rules are unchanged):** the lookup above resolved `bin` and then the expanded
  prefix plus NAME, each with a fresh budget of 40 links, so a chain within the
  limit in each segment but over it end to end was linked and the link then
  failed with ELOOP. Starting a program as `~/.local/bin/NAME` is one kernel
  lookup with one budget of 40 links (Linux `MAXSYMLINKS`), and it follows
  exactly: (1) the generated link `~/.local/bin/NAME`; (2) the profile's
  `current -> generations/g-HEX`; (3) every link of the merged tree from
  `tree/bin` to the file (`bin` and any chain it starts, NAME and any chain it
  starts); (4) the tree's entry for a regular file, a link into
  `STATE/store/DIGEST/root/PATH`. No other link is on the path: SPAM refuses
  symbolic links in every component of `~/.local/bin` and of the state path, and
  generations, `tree/`, its directories and store objects are real directories
  with regular files. So `links::desired` now checks each name with one lookup of
  `bin/NAME` from the tree root (`database::resolve_within`) allowing at most
  40 − 3 = 37 links in the tree; a longer lookup is not a name, like any lookup
  that does not end at a regular file. Verified in the test VM: 37 links in the
  tree (40 in all) are linked and execute; 38 (41 in all, 20 + 18 per segment)
  are not linked, and a link with SPAM's text to them fails with ELOOP. The
  bound applies to `~/.local/bin` names only; programs run through
  `current/tree/bin` or alias trees are not linked by SPAM. No checkpoint count
  changed.
- **PR #110 review fixes (implementation, within the decisions above):**
  - One rule for `~/.local/bin` (review items 2, 3, 5; answers a–c). `links.json`
    (format 1, never released before) holds `directory`, sorted `links` (names
    SPAM linked or adopted) and `pending` (names it is about to link), at most
    4,096 names together and 1 MiB. `links::decide` sees the record, the names the
    active generation provides (C) and those the resulting generation provides
    (D): another entry at a name in D \ C refuses the operation as `conflict`; a
    recorded or pending name occupied by another entry is released (`replaced` or
    `occupied`) and the operation continues; SPAM's exact unrecorded link for a
    name in D is adopted (recorded as linked before the commit only when C
    provides it, otherwise as pending); a pending name counts as SPAM's only when
    C provides it and the entry is SPAM's link, so an interrupted operation never
    makes a name SPAM did not create look like its changed link. Before the
    pointer rename the record holds SPAM's kept and to-be-removed links in `links`
    and the names to create in `pending` (`links-intent`); afterwards exactly the
    linked names. The intent and final records are encoded at planning time, so a
    record SPAM could not read back is refused before staging. A damaged record
    refuses mutations (pointing at `check`) and `check` rebuilds it. An unusable
    `~/.local/bin` (a symlink or non-directory in its path, another owner,
    group/other writable, not examinable) refuses only operations with D ≠ C, with
    a message naming the directory and the reason; other operations proceed
    (`links-skipped`) and `check` warns. A state path with a symbolic link
    component is refused with a clear message instead of a raw errno.
  - A first install plans everything, including the link plan, before any state
    exists (review item 4): planning opens a missing profile without creating it;
    `commit` creates it and fails `busy` if another process installed in between.
  - `profile remove` takes the scope lock before it looks at the profile and
    decides existence, database, audit, package count and `--yes` under it
    (review item 1; maintainer review on PR #110). `profile create` and every
    other mutation already re-read their state under the lock.
  - `spam` refuses to run, before looking at any argument or environment
    variable, when the real and effective uid or gid differ (review item 6).

## D-094 — HTTPS: TLS 1.3 scope, and its primitives in C slopcrypto

- **Date:** 2026-12-06 · **Status:** decisions 1–6 accepted (owner, 2026-12-06); the
  implementation choices of part 1 below are the agent's, inside those decisions.
  Revised the same day after the review of pull request #107 (argument checks, the
  X25519 errno, aliasing rules, the branch check, the HKDF cross-checks, open
  questions).
- **Problem:** Stage 8 #13 needs an original TLS 1.3 client with certificate
  validation (ROADMAP.md criterion 11). Which cipher suites, key exchanges and
  certificate signatures it supports, where trust comes from, and where the code lives
  are the owners' decisions.
- **Owner decisions (2026-12-06):**
  1. Cipher suites TLS_AES_128_GCM_SHA256 and TLS_CHACHA20_POLY1305_SHA256.
  2. Key exchange X25519 and P-256 (secp256r1).
  3. Certificate signatures RSA and ECDSA P-256/P-384, in addition to Ed25519.
  4. No certificate authorities are shipped: an administrator or user adds CA files,
     plus a per-repository `--ca FILE`.
  5. No revocation checking.
  6. The primitives live in C slopcrypto; the TLS protocol and X.509 parsing are a
     separate Rust library `sloptls/`, used by `spam`.
  Agreed assumptions: TLS 1.3 only; no session resumption, 0-RTT or client
  certificates.
- **Parts:** (1, this entry's implementation) SHA-384, HKDF-SHA256, ChaCha20-Poly1305,
  AES-128-GCM and X25519 in slopcrypto; (2) P-256 ECDH, ECDSA P-256/P-384 and RSA
  verification; (3) `sloptls/`: X.509, the handshake (RFC 8448 traces) and records.
- **Implementation of part 1 (agent's choices):**
  - Public interface, all in `slopcrypto.h`: `slop_sha384`;
    `slop_hkdf_sha256_extract`/`_expand`; `slop_chacha20_poly1305_seal`/`_open`;
    `slop_aes128_gcm_seal`/`_open`; `slop_x25519` and `slop_x25519_public_key`. Every
    one but `slop_sha384` returns `int` and checks its arguments.
    ChaCha20, Poly1305, the AES block function and GHASH stay internal (their
    headers in `slopcrypto/src/`, used white-box by the tests): the TLS library needs
    only the AEADs, and a smaller surface leaves less to misuse. The AEAD calls take the
    raw key and do the key setup per call (one TLS record), so callers hold no expanded
    key state to wipe. HKDF-Expand-Label is TLS framing and goes to `sloptls/`.
  - Conventions as in the rest of slopcrypto: `int` functions return 0 or -1 with
    errno. EINVAL is a caller's error: a NULL pointer (with a length, where a length
    goes with it), an out-of-range length or counter overflow; nothing is written
    then. EBADMSG is bad data from the peer: an AEAD tag that does not match (the
    output buffer is then zeroed), and an all-zero X25519 shared secret (a peer value of
    small order, which RFC 8446 section 7.4.2 requires the handshake to refuse with an
    alert; `out` is then all zero). Using EBADMSG for both keeps the existing meaning
    "the peer's data is invalid" and lets the TLS layer tell the alert case from a
    programming error.
  - Aliasing, stated per function in `slopcrypto.h`: AEAD text output may be exactly
    the text input (in place) and must not overlap it otherwise, nor `key`, `nonce`,
    `aad` or `tag`; seal's `tag` must not overlap any other argument (seal writes the
    ciphertext before it reads `aad`, so AAD inside the output would be authenticated
    after being overwritten). HKDF-Extract output may overlap the salt and the IKM;
    HKDF-Expand output may overlap the PRK but not `info`; X25519 output and SHA-384
    output may overlap their inputs. Each permitted overlap is tested.
  - Limits, each refused before any memory is touched: ChaCha20-Poly1305 texts of
    at most (2^32 − 1) × 64 bytes (RFC 8439: the 32-bit block counter starts at 1 and
    never wraps); AES-128-GCM texts of at most 2^36 − 32 bytes and AAD of at most
    2^61 − 1 bytes (SP 800-38D section 5.2.1.1); HKDF output 1 to 255 × 32 bytes and a
    PRK of at least 32 bytes (RFC 5869). Only 96-bit nonces and 128-bit tags.
  - SHA-384 shares the SHA-512 core (`sha512.c`): its own initial value, computed
    from the definition with exact integer square roots, and output truncated to six
    words. HMAC-SHA-384/HKDF-SHA-384 are not added: the existing HMAC is SHA-256-only,
    and neither chosen suite needs them; SHA-384 is for certificate signatures.
  - X25519 reuses the Ed25519 field arithmetic `fe25519.c` (the field is the same,
    RFC 7748 section 4.1) and adds the RFC's Montgomery ladder with a masked swap.
    Non-canonical u values and bit 255 are handled as RFC 7748 requires (reduced,
    ignored).
  - **Secret-independent timing, by construction, not measured.** No branch or
    memory index depends on keys, plaintext-derived secrets or shared secrets:
    - AES: no lookup tables. SubBytes is computed from its definition (inverse in
      GF(2^8) as x^254 by an addition chain of eleven multiplications, then the affine
      map) on all eight byte lanes of a 64-bit word at once with shifts, ANDs, XORs and
      multiplications by constants; MixColumns uses a masked xtime. This is our own
      arithmetic construction from FIPS 197 section 5.1.1, not a published bitsliced
      circuit. The cost: about 6 MB/s for AES-128-GCM against about 409 MB/s for
      ChaCha20-Poly1305 — but those two figures were measured natively on the arm64
      development host with clang -O2, not on the x86_64 GCC build Slopinux ships.
      `slopcrypto-test` therefore prints one informational line per AEAD (seal of
      1 MiB on the monotonic clock, never a pass/fail condition), so the CI log on
      real x86_64 hardware gives the shipped figure. A number from an emulator (QEMU
      TCG, Rosetta) says nothing about real hardware and is not recorded.
    - GHASH: the bit-serial multiplication of SP 800-38D section 6.3 (Algorithm 1)
      with the conditional XOR and reduction done through masks; no tables of
      multiples of H.
    - ChaCha20 and Poly1305 are add/rotate/XOR and 26-bit-limb arithmetic; the
      Poly1305 final reduction computes h − p and selects with a mask, written out
      without loops.
    - X25519: 255 ladder steps, masked swaps.
    - AEAD decryption computes the tag first, compares it with
      `slop_constant_time_equal`, and decrypts only when it matches.
    - Secrets (key schedules, keystream blocks, one-time keys, H, the GHASH and
      Poly1305 state, ladder values) are wiped with `slop_wipe` after use.
  - **What the disassembly check proves** (`scripts/tests/slopcrypto-test.sh`, run by
    `make slopcrypto-test-run`, on the objects GCC built for this host): for a table
    of 25 functions — the ones whose branch-freedom this entry and D-066 claim, plus
    their out-of-line helpers (`fe25519_cmov`, `_from_int`, `_add`, `_sub`, `_mul`,
    `_square` and `carry`; `ge25519_scalarmult`, `_add`, `_double`; `x25519_ladder`
    and `cswap`; `slop_aes_sub_bytes64`, `gf256_mul64`, `xtime64`, `rotl8x8`,
    `slop_aes128_encrypt`, `sub_bytes`, `shift_rows`, `xtime`; `slop_gf128_mul`;
    `slop_poly1305_final`, `block`, `carry_all`, `store_le32`) — each has exactly the
    expected number of conditional branches, and every call or jump that leaves it
    goes to another function of the table (checked the same way) or to `slop_wipe` or
    `memset`, named per function. An indirect call, an unlisted callee (including a
    compiler clone such as `gf256_mul64.part.0`) or a missing function fails, so a
    helper the compiler keeps out of line is always inspected. The expected numbers
    are: zero for the field functions, `cswap`, the S-box and its helpers; one for the
    ladder (its loop over 255 bits), the scalar multiplication (256 bits), GHASH
    (128 bits) and `slop_poly1305_final` (the public test for a partial last block);
    two for `slop_aes128_encrypt` (the round loop and MixColumns' column loop, with
    `mix_columns` and `xtime` inlined); four for `sub_bytes` (the byte loops loading
    and storing its two words). Mutants outside the repository (not committed): a
    branch in a helper forced out of line (`xtime64`), a branch in the Poly1305 select
    and a branch in `cswap` each pass the earlier check (which counted branches only
    inside five named functions) and fail this one; an early return in `gf256_mul64`
    fails both.
  - **Not guaranteed:**
    - Which branch is which: a loop branch replaced by a secret-dependent one keeps
      the count and passes. The non-zero counts were attributed by reading the
      disassembly when the table was written.
    - Memory indexing is not checked at all; the absence of secret-indexed loads
      rests on the source (no tables) only.
    - Functions outside the table are not checked: among them the AES key schedule
      (`slop_aes128_init`), ChaCha20 (`slop_chacha20_block`, `_xor`), the Poly1305
      block loop (`slop_poly1305_update`), the GCM and AEAD glue (`ctr`,
      `ghash_absorb`, `compute_tag`), the field inversion (`power`) and encoding
      (`fe25519_to_bytes`). Their branches are, by the source, on public lengths and
      loop counters. `slop_wipe` and `memset` loop over public lengths.
    - The expected counts hold for the GCC of the build host (D-009, DEPENDENCIES.md);
      another compiler or version may change them and makes the check fail until a
      person re-reads the disassembly.
    - That multiplications by constants and the 64×64 multiply take data-independent
      time on every x86_64 CPU (true of the implementations known to us, not
      measured); timing has not been measured at all.
    - Register and stack spills are not wiped. In particular `gf256_mul64`'s array
      `a_x[8]`, which holds S-box intermediates of the key and the state, is not
      wiped: in the current build it lives only in registers (no stack slot), and
      wiping it with `slop_wipe` would force it into memory and add a call to the
      branch-checked S-box. The callee-saved registers it pushes hold its callers'
      values.
    - No hardware AES instructions are used.
  - Vectors are typed in from the documents, the source named beside each: FIPS 180-4
    examples (SHA-384), RFC 5869 A.1–A.3, RFC 8439 2.1.1–2.8.2 and A.1–A.5, FIPS 197
    appendices A.1 (key expansion words), B and C.1, the GCM specification's test cases
    1–4 with their intermediate H, X and GHASH values, RFC 7748 sections 5.2 (1 and
    1,000 iterations) and 6.1. RFC 8439's hex dumps were converted to C strings
    mechanically (`tests/slopcrypto/gen/extract-rfc8439.py` lists them from the RFC
    text); everything else was typed. The 1,000,000-iteration X25519 value takes about
    36 s natively, so it was checked once on the host (matching) and is not in the
    suite. More cases from independent implementations are generated by
    `tests/slopcrypto/gen/gen-tls-cases.py` into the committed `tls-cases.h`: both
    AEADs over every combination of 12 text and 6 AAD lengths (AAD only, empty, and
    non-block lengths) and 16 X25519 key pairs from OpenSSL's libcrypto through Python
    ctypes; 8 HKDF cases (PRK and output) and 6 HKDF-Expand cases with PRKs of 33 to
    200 bytes from OpenSSL's own HKDF (the `openssl kdf` command), each also
    recomputed in the generator from RFC 5869 with Python's `hmac`, which must agree;
    and 11 SHA-384 lengths from Python `hashlib`. The tests are split by primitive
    into `tests/slopcrypto/slopcrypto-test-tls*.c`.
- **Answered by the owner on 2026-12-06** (asked as follow-up questions after the
  review of PR #107; each answer keeps the behaviour as implemented, and no open
  question remains for part 1):
  1. **AES-128-GCM speed: accepted.** The table-free software AES above stays (about
     6 MB/s on the arm64 host; the x86_64 figure comes from the CI log), and the TLS
     client is to prefer ChaCha20-Poly1305. The CPU's AES instructions and a faster
     table-free software AES were the alternatives.
  2. **Reachability of the raw internals: left as it is.** `slop_chacha20_*`,
     `slop_poly1305_*`, `slop_aes*`, `slop_gf128_mul` and `x25519_ladder` keep external
     linkage (the white-box tests call them) and stay out of the public header, like
     the existing `fe25519_*`/`ge25519_*`. No visibility rule or link-time check.
  3. **HKDF-Expand with an output length of 0 stays refused** with EINVAL.
- **Consequences:** like the rest of slopcrypto this code has had no independent
  review and is never described as secure or production-ready (AGENTS.md §8a).
  AES-128-GCM is slow (accepted by the owner, answer 1). Validation of part 1 is recorded in
  STATUS.md.

## D-096 — SPAM's native indexed `.slpkg` v1 container and bounded gzip

- Renumbered from D-086 on 2026-12-06: `main` had taken that number for a different decision.
- **Date:** 2026-12-06. **Status:** container architecture accepted by the owner in
  this session; encoding details chosen by the agent within Stage 8 #4 (D-064).
- **Problem:** packages need compression, random access, signatures over everything
  extracted, and a hostile-input parser that cannot write before verification.
- **Options:** gzip-compressed tar, or a native index with separate gzip streams.
  The owner chose the native indexed container after being shown both options.
- **Choice:** a fixed 32-byte little-endian header, bounded JSON index (including
  original TOML metadata and file checksums), contiguous per-file gzip streams, and
  a final Ed25519 signature. The exact v1 layout is in SPAM.md. The signature covers
  a domain separator and SHA-256 of every preceding byte, including the header,
  index and compressed payload. Trust comes from an externally supplied public key;
  packages cannot grant trust to themselves. Unknown versions/flags, unknown index
  fields, unused payload bytes and trailing data are errors.
- **Compression:** original Rust implementations of [RFC 1951](https://www.rfc-editor.org/rfc/rfc1951)
  and [RFC 1952](https://www.rfc-editor.org/rfc/rfc1952), no
  dependencies. The decoder handles stored/fixed/dynamic DEFLATE, optional gzip
  fields (including FHCRC), and concatenated members. It bounds total output before
  appending/copying; ISIZE never authorises allocation. The deterministic writer
  uses fixed Huffman coding with a single previous candidate per three-byte hash
  (32 KiB window, 258-byte maximum match), or stored blocks if smaller. Dynamic
  Huffman *encoding* is unnecessary for compatibility; it is supported in decoding.
- **Extraction:** `verify` has no filesystem effects and returns an immutable
  `VerifiedPackage` only after all decompression and file checksums succeed. This
  initial implementation holds the package and verified file bytes in memory,
  bounded by 128 MiB compressed, 256 MiB unpacked, 1 MiB index and 4,096 entries.
  Extraction creates a new private root below a caller-controlled parent fd. All
  path components are opened with `O_DIRECTORY|O_NOFOLLOW`; regular files use
  `O_CREAT|O_EXCL|O_NOFOLLOW`. Explicit directory parents are required. Symlinks are
  created after regular files, and their graph is resolved (before handling `..`)
  to reject escapes and cycles. Directory modes are applied children-first at the
  end. Hard links, device nodes, FIFOs, sockets, set-ID/sticky bits, ownership and
  xattrs are not restored. Regular files, directories and safe relative symlinks
  are the complete v1 entry types.
- **Boundary:** an invalid/tampered archive cannot create even its destination root.
  A filesystem error during extraction can leave a private, unpublished staging
  directory. This is not a transaction or an install command. Stage 8 #5 must add
  atomic database/profile publication and recovery; #12 adds history/rollback.
  Parent directory selection and protection from hostile same-uid concurrent
  mutation are the caller's responsibility. Restrictive umasks may prevent opening
  a newly created directory; extraction reports that error rather than widening
  the process umask. File and final directory modes are explicitly set with fchmod.
- **Shared APIs:** C sloplibc adds openat/mkdirat/fstatat/unlinkat/renameat/symlinkat/
  readlinkat from the Linux ABI/man-pages, with no reuse of closed PR #78's code.
  SHA-256's existing streaming context/init/update/final become public without an
  ABI or algorithm change. Rust declares the C crypto APIs and filesystem calls it
  actually uses. The Rust-program Makefile macro accepts additional C archives;
  the ELF audit is unchanged. Crypto remains C (D-066).
- **Testing:** hand-made malformed gzip and signed archive cases, independent
  Python zlib/gzip/hashlib/JSON cross-checks, every-byte tampering through the full
  extraction path, generated signed/unsigned archive and gzip inputs, and the
  existing `spam-unit` QEMU image. Test probes are not the `spam` CLI and their
  fixed signing seed is test data only.

  The complete `spam-unit` boot took about 82 s under TCG (2,848 checks), so it has
  a dedicated `SPAM_UNIT_TIMEOUT` budget of 180 s; other suites retain `TIMEOUT`.
  This retains the exhaustive tampering tests in QEMU as well as on the host.

## D-097 — SPAM core uses a store and one atomic generation pointer

- Renumbered from D-087 on 2026-12-06: `main` had taken that number for a different decision.
- **Date:** 2026-12-06. **Status:** the owner accepted store-plus-generations and
  initially rejecting unreadable entries; remaining details are agent choices
  within Stage 8 #5 (D-064).
- **Problem:** local install/remove must publish a consistent file tree and package
  database from the first CLI milestone. A later rollback feature cannot repair an
  unsafe in-place database or a profile that changes before its transaction commits.
- **Options:** an in-place installation with an undo/recovery journal, or separate
  store objects and prepared generations switched by a single pointer rename.
  The owner chose the latter.
- **Layout:** the default user state is `$HOME/.local/share/spam`, or an explicit
  absolute `--root DIR`. `store/SHA256/` contains the exact signed `package.slpkg`
  and its extracted `root/`. `generations/g-HEX/` contains `database.json` and a
  complete `tree/`; `HEX` is 16 random bytes rendered as 32 lowercase hex digits.
  `current -> generations/g-HEX` is the only activation pointer. Regular active
  files are symlinks to the package's store root; package symlinks retain their
  relative targets; directories are merged only with identical permissions.
  SPAM never changes a published store object's contents. The owner can still
  modify them; audits detect this rather than describing the filesystem as immutable.
- **Atomicity:** under a nonblocking exclusive flock on a checked `.lock` file,
  validate the old state and plan the change. New package objects first occupy
  random `stage-HEX` directories, and are renamed to their content hash only after
  extraction and archive writing are complete and synced. Build and validate the
  complete new database/tree, sync files and directories, create `current.next`,
  sync its parent, then rename it over `current` and sync the parent again.
  The pointer rename is the commit point. A failure after it returns a distinct
  `commit-uncertain` error, never a claim that nothing changed. Both old and new
  generations are complete. Retry reads the actual pointer; a stale checked
  `current.next` is removed under the lock. Abandoned prepared directories and old
  generations/objects remain inactive and are retained, not recursively deleted.
  History, rollback UI and garbage collection are still #12.
- **Database:** version 1 JSON records the generation ID and sorted, unique package
  names, versions, archive SHA-256, accepted public key, base reason (explicit or
  dependency), a separate protected flag, and complete file/type/mode/size/hash/link
  manifests. Protection survives reason changes and replacement. Bounds: 8 MiB
  database, 256 active packages, 4,096 manifest entries across them, plus D-096's
  per-package bounds. Parsing validates schema, topology and the combined symlink
  graph; merging separately valid packages must not create an escape or cycle.
  Publication validates the serialised database and re-audits referenced store
  objects before creating its generation.
- **Trust and paths:** local install requires an explicit `--key FILE`, raw 32-byte
  Ed25519 public key or 64 lowercase hex characters with optional LF. No package
  grants trust to itself. Persist the accepted public key with its archive record
  so later checks verify the original signature. Keyrings, revocation and repository
  trust metadata remain #9. Key files must be bounded, single-link regular files,
  owned by root or the caller and not group/world writable. Their ancestors are
  opened one component at a time with no-follow directory descriptors and must
  belong to root or the caller without group/other write permission, except
  root-owned sticky ancestors such as /tmp. State roots and managed directories
  must be private and owned by the caller. Archives are opened nonblocking with
  no-follow and checked as bounded regular files before reading; FIFOs cannot hang.
  Arguments/state paths must be UTF-8. State paths reject dot components; trusted
  key paths allow `.` but reject `..`. Same-uid hostile concurrent mutation is
  outside the private-state boundary; foreign users and package bytes are not.
- **Preservation:** mutations audit stored bytes, modes, links and both trees first.
  Modified, missing or unmanaged active/store paths cause a refusal, with no
  replacement of the active generation. This initially refuses rather than
  merging user changes. Remove deactivates owned files; old data/generations remain
  on disk. A package cannot overwrite another package's file, and unknown user
  files are never deleted or silently hidden by a new generation.
- **Permission policy:** the owner accepted initially refusing regular files lacking
  owner-read and directories lacking owner-read/search. An ordinary user cannot
  checksum those after reopening without changing their permissions or gaining
  privilege. Refusal preserves package modes and meaningful verification; design
  support for those modes separately before widening this initial installation
  subset. The archive format itself is unchanged.
- **Milestone boundary:** one active version per name and one default user profile.
  Reinstalling an explicitly requested package promotes its base reason to explicit;
  installing a newer local archive replaces its active version atomically and
  preserves protection. `mark-dependency` records manual changes, but packages with
  runtime dependencies are refused until #6 implements resolution. Build/optional
  dependency metadata is preserved in the archive. Version aliases/multiple active
  versions are #7, named/system scopes and ~/.local/bin integration are #8. The
  core exposes executables through `STATE/current/tree/bin/` and prints that root.
  Root does not silently select system scope. There are no installation scripts.
- **Shared/build changes:** original C fdopendir adopts a readable directory fd on
  success and leaves it with the caller on error. Rust declares the exact C stat,
  dirent, directory, process and identity APIs it uses; ABI sizes/offsets are checked
  at compile time. Directory records are read within their variable d_reclen,
  never as a speculative 256-byte array beyond the kernel's returned record.
  The `spam` binary and library have separate dep-info/log/Clippy paths and explicit
  build-directory dependency lookup, avoiding target-name collisions and missing
  transitive rlibs; the ELF audit remains unchanged.
- **Testing:** the separately audited test-only CLI injects errors or self-SIGKILL
  at every checkpoint (14 install, 9 remove, 9 reason changes); production `spam`
  does not read those test environment variables. A successful retry must recover
  each cut while `check` accepts only a complete old or new generation. Test an
  actual EFBIG write failure too. The QEMU PID 1 integration drops children to
  uid/gid 1000, uses the real CLI and executes an installed original Slopinux ELF.
  Every new external parser (database and arguments) gets at least 12,000 generated
  inputs. Regression tests first detected malformed random IDs (an inferred i32
  array at a void-pointer FFI), then passed after using explicit u8 bytes; a
  writable-key-directory test first observed acceptance, then requires refusal.

  Validation 2026-12-06: full `make check` PASS (2,875 unit checks; 12,000 inputs
  each for eight parsers; 535 core fixture/CLI commands; 186 C sources and 12 Rust
  crates analysed), two clean builds byte-identical, and all 20 QEMU suites PASS
  including 24 real-CLI checks as uid/gid 1000. An isolated mutant that switched
  current immediately after generation mkdir was caught by the fault matrix when
  `check` found the incomplete generation; the working implementation was unchanged.
  The directory-fd and durability choices follow [fdopendir(3)](https://man7.org/linux/man-pages/man3/fdopendir.3.html),
  [rename(2)](https://man7.org/linux/man-pages/man2/rename.2.html) and
  [fsync(2)](https://man7.org/linux/man-pages/man2/fsync.2.html); no implementation
  source from another userspace was copied.

## D-098 — Internet access in the default development boot

- **Date:** 2026-12-06
- **Problem:** the owner wants `make run` to have internet access and ping
  `www.kernel.org`; only the Stage 9 test images configured a network card.
- **Choice:** build a separate `run-initramfs.cpio` with the existing Slopinux
  slopnet, kernel-matched virtio modules and a small development overlay. Load the
  driver and apply a static IPv4 configuration before starting the shell; QEMU
  user networking provides NAT, gateway and DNS. No DHCP daemon is necessary for
  QEMU's fixed development subnet. Keep the kernel-independent shell archive for
  host archive checks and reproducibility. The network units report failure while
  leaving the shell available to diagnose it.
- **Alternatives:** attaching a card alone leaves the driver and configuration
  missing; TAP/bridging requires host configuration and privileges; reusing the
  network test image runs test services and shuts the VM down.
- **Boundary:** no third-party userspace is added to the guest, no ports are
  forwarded, and the runner does not change host configuration. Internet echo
  depends on host ping socket permissions and remote ICMP policy. Ping takes a
  hostname; TCP port 443 reachability does not imply HTTPS/TLS support.
- **Validation:** fake-QEMU regression for both aliases; boot configuration and
  gateway echo in the standard console suite; opt-in live kernel.org DNS, echo and
  TCP test. Session results and environment limitations are in STATUS.md.


## D-099 — Rust 1.96.0 is a minimum, with matching Clippy (amends D-065)

- **Date:** 2026-12-06
- **Problem:** the exact Rust 1.96.0 requirement rejects newer stable compilers,
  including the owner's installed 1.99.1 despite its passing build and runtime tests.
- **Owner decision:** accept Rust 1.96.0 or above.
- **Choice:** `RUST_VERSION` is the minimum stable release. Compare major, minor
  and patch numerically; reject older, malformed and prerelease version strings.
  Check Clippy against the selected compiler's release series rather than the
  minimum. Keep the target rlib checks and the complete ELF audit unchanged.
- **CI:** continue installing 1.96.0 to exercise the minimum supported compiler;
  builds on newer compilers must pass the same checks. Reproducibility means two
  builds with the same toolchain, not identical output across compiler versions.
- **Validation:** `rust-version-test` exercises the minimum, newer patch/minor and
  three-digit minor versions, old/malformed/prerelease strings and mismatched
  Clippy. See STATUS.md for this session's full host check result.

- **Integration with current main:** Clippy 1.99 rejected constant
  `chunks_exact(2)` calls in SPAM's hex decoder and gzip fixture decoder. Use
  `as_chunks::<2>().0.iter()` in both, preserving the existing validation and
  decoding behavior rather than suppressing the warnings. The ordinary Clippy
  targets failed before these edits and pass after them (12 crates).


## D-100 — Bind network images to the selected kernel and support built-in drivers

- **Date:** 2026-12-06. **Trigger:** PR #113's requested review changes.
- **Problem:** a kernel selected through `KERNEL` could be older than the staged
  module list and so reuse a previous kernel's drivers. The packager also treated
  built-in drivers as missing and omitted a modular virtio PCI transport.
- **Choice:** before checking the module-list target, run a content-based selection
  check. A host-only `kmods-net/selected-kernel` stamp records the resolved kernel
  path, embedded release, selected module directory and requested drivers. Write
  it only when these change. The stamp invalidates the load order and all network
  archives on selection changes, including older-dated kernels and changed symlink
  targets; unchanged selections keep archive mtimes unchanged. The kernel image
  also remains a prerequisite for ordinary rebuilds at the same path/release.
- **Drivers:** request both `virtio_pci` and `virtio_net`, with dependencies before
  each driver. Skip built-ins identified by `modules.builtin`, including built-in
  dependencies; a fully built-in setup may have no `modules.dep` and an empty load
  order. Missing drivers still fail the build, and cycles remain errors. Remove
  obsolete staged .ko files when switching to built-ins. Built-in semantics follow
  the [kernel Kbuild documentation](https://www.kernel.org/doc/html/latest/kbuild/kbuild.html#modules-builtin).
- **Boundary:** the stamp contains host paths but is not copied into an image.
  Only the selected Linux kernel's modules enter the guest; no host module loader,
  host configuration change or additional runtime dependency is introduced.
- **Validation:** `kernel-module-test` drives the real run-image recipe with
  synthetic bzImages and module metadata, extracts the archive and compares its
  payloads. Fixtures are never loaded or booted. Session evidence is in STATUS.md.

- **Re-review follow-up (2026-12-06):** the reviewer approved the three fixes but
  reproduced stale archives after replacing a module within the same release.
  The host selection stamp now also records SHA-256 fingerprints of every selected
  module source (the compressed source when applicable), `modules.dep` and
  `modules.builtin`. The graph is resolved before fingerprinting so transitive
  dependencies are included. Content changes refresh staging and all dependent
  images even when input timestamps are preserved; unchanged content leaves the
  stamp and archives untouched. Python's existing build-only hashlib does the
  fingerprinting; no hashing library or cache data enters the guest. Tests replace
  direct/transitive modules and both metadata files at their old timestamps.

## D-101 — Slopsh prompt configuration: data, not a startup script

- Renumbered from D-086 on 2026-12-07 because `main` allocated it to the resolver.
- **Date:** 2026-12-06 · **Status:** implemented (owner request; Slopsh improvement).
- **Problem:** the interactive prompt was the fixed `slopsh$ `. A command's status and
  running time could only be found by typing `echo $?` or `times`, and the owner asked
  for a configurable left/right prompt with optional colours, without turning Slopsh
  into a heavy `oh-my-zsh`-style startup framework.
- **Options considered:**
  - `PS1`/`PS2` expansion and an executable `~/.slopshrc`. Rejected: Slopsh has no
    `PS1`, and sourcing an arbitrary script at startup is exactly the slow/plugin path
    D-042 avoided; it would also need command substitution in the prompt.
  - A new executable configuration language. Rejected: more parser surface, slower and
    harder to audit than the existing trusted `key = value` file.
  - Extend the existing `$HOME/.slopsh.conf` with declarative prompt settings. Chosen.
- **Choices:**
  - `~/.slopsh.conf` gains `prompt` and `prompt_right` templates, `prompt_status`
    (`nonzero`, `always`, `never`), `prompt_duration` (`on`/`off`),
    `prompt_duration_min_ms` (0 to 86,400,000, default 1000) and `prompt_colors`
    (`auto`, `on`, `off`). Unquoted values keep the old `#` comment rule; a quoted
    `"..."` value keeps spaces and `#` and accepts only `\\` and `\"` escapes.
  - Tokens are `{user}`, `{cwd}`, `{mark}`, `{status}`, `{duration}` and the style
    tokens `{bold}`, `{dim}`, `{red}`, `{green}`, `{yellow}`, `{blue}`, `{magenta}`,
    `{cyan}`, `{reset}`. `{{` and `}}` are literal braces. Unknown tokens and control
    bytes make the whole file invalid, as any other bad setting does; defaults return.
  - The built-in default stays `slopsh$ ` and the right prompt is empty, so scripts,
    `TERM=dumb` and existing users see no change. Prompt settings are read only when
    the editor starts, with the existing trusted-file checks.
  - `{cwd}` shortens `$HOME` to `~` and keeps the tail of a long path (up to 120
    cells) with a leading `...`. Dynamic values are copied cell by cell: a control
    byte or a non-narrow UTF-8 sequence becomes `?`, so a hostile directory name
    cannot move the cursor or change colours.
  - The right prompt is drawn at the right edge only when it fits; the editable row
    shrinks by its width plus one gap. It disappears when the terminal is narrow, when
    it has no visible semantic token, and on the `> ` continuation line. It never
    shows on `TERM=dumb`, scripts or pipes.
  - `{status}` is red when non-zero and green at zero; `{duration}` is yellow; `{user}`
    is bold, `{cwd}` blue and `{mark}` red for root and green otherwise. `auto` obeys
    `NO_COLOR` (any value, including empty) and `TERM=dumb`; `on` forces colours and
    `off` removes every prompt SGR sequence.
  - Duration is measured with `CLOCK_MONOTONIC` around `sh_execute`; it covers
    builtins, pipelines, foreground waits and command substitution, but not prompt
    drawing. It formats as `123ms`, `1.2s` or `1m02s`. Status and duration describe the
    last command that ran; a blank line does not replace them.
  - The prompt is rebuilt once per command, not per keystroke, into fixed buffers; it
    allocates nothing and starts no process. The user name is resolved once when the
    editor starts, the directory once per prompt, and `clock_gettime` is called twice
    per executed command. The editor recomputes no prompt during typing apart from the
    existing row redraw.
  - `slopsh/display.c` now owns the narrow-UTF-8 cell rules shared by the editor and
    the prompt, so ANSI SGR sequences consume zero cursor columns and a UTF-8 prompt
    keeps the cursor aligned. A prompt wider than 200 cells is cut off. The PR #99 review fix also bounds
    it by the real terminal width (capped at 240), minus 11 editing cells and
    one unused final column. The directory keeps its tail inside that budget,
    and UTF-8/SGR sequences remain whole. The editor never increases the
    reported width to fit a prompt; a too-small terminal or a shrink between
    prompt building and editor entry uses the plain reader.
  - `config/slop/slopsh-root.conf` is a documented example for `/root/.slopsh.conf`;
    it is not installed automatically by any image.
- **Why:** this gives the requested `user@directory`, status and duration display with
  one small parser extension and one fixed-buffer renderer. It keeps startup fast,
  makes the prompt data rather than code, and leaves the existing default, scripts and
  dumb terminals untouched.
- **Consequences:** `PS1`/`PS2` and executable startup files remain unsupported; the
  prompt configuration is not a shell script. The right prompt reserves space, so a
  very wide left prompt can hide it. A command killed between `sh_execute` and its
  clock read loses its duration for that prompt. The editor still reads the file once
  at startup, so a change needs a new shell.
- **Evidence (2026-12-06):** `make slopsh-test` PASS 169 tests and
  `make slopsh-test-ubsan` PASS 169 tests (report names in STATUS.md). The new cases
  cover the shipped root example, left/right rendering, `nonzero`/`always`/`never`,
  the one-second duration threshold, colours and `NO_COLOR`, invalid templates,
  a narrow terminal, a long UTF-8 directory, a quoted `#` and the reproducibility of
  `build/bin/slopsh`. `make analyze` PASS (187 C sources), `run-test-slopsh` PASS 49
  checks, `run-test-login` PASS 35 checks and `run-test-slopinit` PASS. The full
  `make check` could not run locally because the host has rustc 1.100.1 and the project
  pins 1.96.0 (D-065); CI run 47592728603 (2026-12-06) PASS both jobs: `make check`
  in 7 min 42 s and `make run-tests` in 6 min 26 s.

- **PR #99 review follow-up (2026-12-07):** merge `main` without rewriting shared
  history and keep the resolver's D-086 under its existing identifier. Prompt
  expectations derive the mark from the effective UID for ordinary-user/root CI.
  The geometry regression failed four cases before the width fix; it now verifies
  initial cell budgets, in-range cursor addresses, insertion, horizontal scrolling
  and the executed value on 20/80/240-column PTYs with narrow UTF-8 and colours.
  Tiny 1/11/12-column terminals are tested too. `make -j4 check` PASS, including
  171 tests in each shell build, analysis, audits, fuzzing and reproducibility.
  Final QEMU and CI evidence is recorded in STATUS.md.

## D-114 — SPAM repository commands and install by name from signed local repositories

- **Date:** 2026-12-07. **Status:** the owner answered the questions of Stage 8 #9
  part 2 on 2026-12-07 (decisions 1–11 below, relayed by the project member who
  forwards the owner's decisions); implemented on `stage8-9b-repo-commands`, stacked
  on PR #110 (scopes and profiles) and PR #109 (repository metadata, D-091). The
  owners answered the open questions 1–9 and A–D on 2026-12-07 (relayed by the
  project member who forwards the owners' decisions); three answers changed the
  behaviour (7, B, D: "Round 2" below). The questions at the very end are new and
  await the owners. Validation is recorded in STATUS.md.
- **Problem:** D-091 built the repository metadata library (TUF roles, trust state,
  selection, local transport) with no command using it. Specification §11 and §15
  require `spam repo add|list|remove|update`, `spam update`, `spam search`, `spam
  info` and `spam install NAME` from repositories; ROADMAP Stage 8 criterion 7 needs
  an ordinary user to install from a signed local repository, and criterion 9 the
  repository security cases through the commands.
- **Owner decisions (2026-12-07):**
  1. The trusted root fingerprint is a required flag: `spam repo add NAME URL
     --root-sha256 HEX` (D-091 decision 3: first trust is the expected repository
     name plus the SHA-256 of one specific root metadata file; no trust on first
     use, no root key from the caller).
  2. Repository order is the order in which they were added; the first repository
     that has a name wins entirely (D-091 decisions 7 and 11 define "has the name",
     unavailable and expired repositories). To reorder, remove and add again. No
     priority option.
  3. A scope's repository list and its trusted metadata live inside that scope's
     state directory and are changed only through `spam repo` commands (no
     hand-edited configuration file).
  4. Each scope has only its own repositories: the user scope does not use the
     system scope's repositories, and the reverse.
  5. Repository metadata is refreshed only by `spam repo update` / `spam update`.
     `install` uses the last trusted metadata and fails if it has expired (D-091
     decision 6: expired metadata or an obviously wrong clock always fails, no
     override).
  6. In `spam install ARG`, an argument that contains `/` or ends in `.slpkg` is a
     file (today's local install, still requiring `--key FILE`); anything else is a
     package name looked up in repositories.
  7. Packages fetched from a repository are kept in a cache in the state directory
     until `spam cache clean` (Stage 8 #12).
  8. `spam search TEXT`: case-insensitive match in package names and descriptions,
     across all repositories of the scope.
  9. `spam info NAME` for a package that is not installed shows the repository's
     information.
  10. Assumptions the owner accepted with the list: in this step a repository URL is
      a local directory (`http://` arrives with the HTTP wiring, `https://` with TLS:
      both are refused now with a message saying so, not silently treated as paths);
      install by name picks the newest version that satisfies the request and takes
      dependencies from repositories; removing a repository leaves its installed
      packages in place; the database records which repository a package came from.
  11. Confirmed: an earlier repository that was never successfully updated blocks
      every package name from later repositories, because its names are unknown
      (D-091 decision 14, now confirmed there).
- **Implementation choices (agent, within the decisions above and D-089/D-090/D-091/
  D-093; each with its reason):**
  - *Layout.* `STATE/repositories/list.json` (the ordered list),
    `STATE/repositories/s-<32 hex>.json` (one trusted metadata state, exactly
    `TrustedState::to_bytes`), `STATE/cache/<archive SHA-256>.slpkg`. Directories
    and files take the scope's modes (user 0700/0600, system root 0755/0644). Why:
    the per-scope state directory already has the owner, mode and lock discipline
    (decisions 3 and 4); one file per role of data keeps each format small.
  - *One commit point.* `list.json` is the only file ever replaced (written as a
    `.tmp-` file, synced, renamed, directory synced); a trusted state is written
    once under a new random name before the list that names it. `repo add`,
    `repo remove` and `repo update` therefore each have one commit point, like a
    generation switch (D-097). Why: a kill at any step leaves the old list and the
    states it names or the new ones; no recovery logic is needed. An update that
    changes nothing writes no new state. (Round 2: after a commit that ends a
    successful update, states no list names are deleted; `repo remove` keeps the
    removed repository's state in the list as retained.)
  - *List format 1:* `{"format":1,"repositories":[{"name","url","root_sha256",
    "state","state_sha256","checked","result"}]}` (`state_sha256` since review round
    1), exact fields, at most 16 repositories and 64 KiB (format 2, round 2, adds
    `retained`);
    `result` is `ok` or a stable code of the error that ended the last update
    (`expired:timestamp`, `transport:root:not-found`, …), which reads back to the
    same error. Why: the code lets selection report the real reason and keeps the
    file free of free text.
  - *Persisting updates.* `repo update` persists every repository's resulting
    `Update::state` and result in one list commit, also when an update failed
    (D-091 "Persisting"); it prints the report and then exits 1 with code
    `repository` when any update failed. All states are loaded before anything is
    written: a damaged state ends the command with no change.
  - *`repo add` verifies first.* It bootstraps from the root file with the given
    SHA-256, runs a complete first update and only then creates the state directory,
    takes the lock and commits; a refused `repo add` creates nothing. Why: open
    question 1 (conservative), and nothing is left behind by a mistyped hash.
  - *Locking.* Changes take the scope lock (D-093). `install NAME` consults the
    repositories and keeps the scope lock from planning until its commit, so a
    concurrent `repo update`/`repo remove`/second install gets `busy`. `repo list`
    and `search` never take the lock: they read the list once and the immutable
    states it names, so they see the list before or after a change; `info` first
    reads the installed packages, which takes the lock as every installed query by
    the scope's owner does. An ordinary user's read-only queries of the system
    scope (`repo list`, `search`, `info`) follow D-093 answer I.
  - *Selection and resolution.* A repository is unavailable when its last update
    failed (open question 2), or its trusted metadata is incomplete, expired or from
    the future (`TrustedState::targets`); `repository::select` applies D-091
    decisions 7, 11 and 14. Discovery looks up the requested name and, recursively,
    every runtime (and with `--with-optional` optional) requirement name that no
    installed package satisfies; a stop at an unavailable or recipe-only repository
    ends the install (round 2: it starts from the chosen version and follows only
    admitted versions). The resolver (D-089/D-090) chooses among installed packages
    and the discovered entries from their signed metadata alone
    (`Package::from_lists`, the arrays the package must repeat), so only the chosen
    archives are fetched. Each is accepted only by `repository::check_package`
    (signed length and SHA-256 AND a publisher signature the entry names, and the
    package's own metadata repeating the entry), then the existing permission and
    transaction checks apply. Bounds: 512 candidates (the resolver's), 128 MiB of
    archives per install. The installed architecture is x86_64 (the `install` rule).
  - *Cache.* Content-addressed by the signed SHA-256; only verified archives are
    written, at commit time before staging (checkpoint `cache-written` per archive),
    and a cached file is verified again before every use. A dry run reads archives
    into memory and writes nothing. A cached file that fails was refused and left
    in place (open question 7); round 2: deleted and fetched again.
  - *Database format 4.* Each record has `repository` (the repository name, or
    `null` for a local archive); format 3 databases are still read (their records
    have no repository) and are written back as format 4. `info` shows it.
  - *Targets entries carry `description`.* Decision 8 needs descriptions in signed
    metadata, so `search` works without fetching archives: package entries of D-091's
    targets format gain the required field `description` (the `.slpkg` rule,
    1–4,096 bytes, no control characters), which `describe` copies and
    `check_package` compares like the other repeated fields. This amends PR #109's
    format before any repository was published.
  - *CLI.* `repo add NAME DIRECTORY --root-sha256 HEX` (64 lowercase hex digits);
    `http://` and `https://` are usage errors (exit 2) whose message says the
    transport is not available yet; relative paths, other schemes and `.`/`..`
    components are usage errors; the directory is stored normalised. `--profile` and
    `--dry-run` are refused for repository commands (repositories belong to the
    scope). New error codes: `repository` (metadata verification failed),
    `unavailable` (D-091 decision 11), `untrusted` (an archive or cached archive
    failed its check), `fetch` (reading an archive failed), `unsupported` (a
    recipe-only name, or an archive at an HTTP URL); `exists` and `not-found` are
    reused. Exit statuses stay 0/1/2.
  - *`spam check`.* For the scope's owner it also checks the list, every state it
    names, every state file's and cached file's owner, mode and type, and every
    cached archive against the SHA-256 in its name; it removes `.tmp-` files of
    interrupted writes (reported in `repaired`). Damaged entries fail it; nothing
    else is repaired.
- **Questions answered by the owners on 2026-12-07** (asked as open questions,
  each implemented with the first, most conservative option; the answer, relayed by
  the project member who forwards the owners' decisions, follows each):
  1. `repo add` when the first update fails: (a) nothing is added and nothing is
     created (implemented); (b) add it anyway and record the failed update (it is
     then unavailable and, by decision 11, blocks every name of later
     repositories); (c) register only, without contacting the repository, and let
     the first `repo update` bootstrap it. **Answer: (a), current**; pinned by
     `criterion9` (expired metadata at add: nothing created).
  2. A repository whose last update failed while its previous metadata is still
     complete and unexpired: (a) unavailable until an update succeeds, blocking the
     names its last metadata listed (implemented); (b) keep using the previous
     metadata until it expires, reporting the failed update. **Answer: (a),
     current**; pinned by `criterion9` (unknown key) and `selection`.
  3. `install NAME` when the version it would choose is already installed: (a) no
     change and exit 0, except that an explicit install makes that version the
     default and promotes a dependency to explicit, as for local archives (D-090;
     implemented); (b) an error "already installed". **Answer: (a), current**;
     pinned by `basics` (`install hello@2` twice; the default move).
  4. Repositories together with local archives: (a) `install FILE` and `install NAME
     --with FILE` never consult repositories, exactly as before (implemented);
     (b) take missing dependencies of local archives from repositories; (c) refuse
     `--with` while repositories are configured. **Answer: (a), current**;
     pinned by `owner_answers` (a local archive installs while every repository
     name is blocked).
  5. Pre-release versions in "newest": (a) the existing rule for installed
     versions: a bare NAME takes the newest release, a pre-release only when the
     repository has no release of the name; a series takes the newest member, a
     release preferred; dependency constraints follow `VersionReq` (implemented);
     (b) the newest including pre-releases; (c) pre-releases only when named
     exactly. **Answer: (a), current**; pinned by `owner_answers`.
  6. Which repository `info` shows when several have the name: (a) only the first
     repository that has it, the one install would use, with the entry install
     would choose and the list of its versions (implemented); (b) every
     repository's entries in order, marking the one install would use. **Answer:
     (a), current**; pinned by `selection`.
  7. A cached archive that fails its check: (a) refuse the install, leave the file in
     place, `spam check` reports it; it is fetched again once removed (implemented);
     (b) move it aside and fetch the archive again automatically; (c) delete it and
     fetch it again. **Answer: changed to (c)** ("deleted and fetched again; the
     fetched copy is verified anyway"); implemented in round 2.
  8. `search` and unavailable repositories (failed last update, expired or
     incomplete): (a) skip them and report each as skipped with its reason
     (implemented); (b) also show their last trusted entries, marked stale.
     **Answer: (a), current**; pinned by `criterion9` and `selection`.
  9. A dependency naming a capability (`provides`) that no package of that name
     offers: (a) repositories are searched by package name only (D-091 decision 7:
     `provides` never counts), so the capability must come from an installed package
     or from a package already among the install's candidates, otherwise the
     install fails `dependency` (implemented); (b) also look providers up in the
     repositories (a rule for which repository wins would be needed). **Answer:
     (a), current**; pinned by `provides_rule` (route 6) and the unit discovery
     cases.
- **Review round 1 (PR #124, 2026-12-07; independent review relayed by the managing
  agent; implementation choices, the owner's decisions unchanged):**
  1. *First repository wins against `provides`.* Discovery assigned each name to its
     first repository, but the resolver could then satisfy a requirement with a
     capability (`provides`) of a package from a later repository (reproduced:
     A lists `libgreet 1.0.0` and `hello` requiring `libgreet;libfoo`, B lists
     `libfoo 9.0.0` providing `libgreet@9.0.0`; `install hello` installed no
     `libgreet`). Now discovery returns the names a repository lists as packages
     (`claimed`), and `resolver::solve_claimed` satisfies a requirement on a claimed
     name, made by a package that is not a retained installed record, only with a
     package of that very name (the winning repository's, or an installed one);
     a capability of another package never stands in for it. Discovery skips a
     lookup only when an installed package *of that name* satisfies the
     requirement, so an installed provider no longer hides the name: the winning
     repository's package is installed beside it, and an unavailable winner fails
     the install (open question A, implemented as (a)). Requested names were
     already exact; capabilities no repository lists as a package keep open
     question 9's rule; local installs (`--with`, archives) keep the plain rule.
  2. *`repo remove` then `repo add` forgets rollback protection.* The new
     repository starts from the root file the hash names, with no version floors,
     so whoever controls the repository directory can then serve any older release
     whose metadata has not expired (expiry still bounds it). This is today's
     behaviour, pinned by a test as open question B; `repo remove` and the
     damaged-state message now say so, and "remove and add again" is documented
     with that cost.
  3. *A missing, foreign or replaced state file.* It is now a damaged repository:
     `repo list` shows it (`status: damaged`, reason `state`, the message naming the
     file and what re-adding costs); like a never-updated repository it blocks every
     name after it (`unavailable`, D-091 decision 14); `search` skips it; `repo
     update` updates the others and reports it (exit 1); `repo remove` works; `check`
     fails `invalid` naming it. A state file must be a single-link regular file of
     the scope's owner and file mode, read without following symbolic links. A
     symbolic link or a socket in the cache is refused as `untrusted` and left in
     place, like a tampered cached file. A `.tmp-` entry that is not a plain file of
     the scope's owner is reported (`modified`) and never removed. No Rust debug text
     of an internal error reaches the user any more: system errors are described
     (`fs::errno_text`), archive errors too (`package::Error::text`).
  4. *One candidate bound.* Installed versions and repository entries together are
     at most 512 for one install (the resolver's bound), with one message; before,
     installed versions were not counted and the resolver's terse message appeared.
  5. *Binding of the list to its states (suspicion a).* Each list entry records
     `state_sha256`, the SHA-256 of its state file, checked on every load, so another
     or an older state put under the name is refused as damaged. The list's
     `root_sha256` cannot be checked after `repo add`: it names the first trusted
     root, which later rotations legitimately replace. Neither binding protects
     against someone who can write the state directory (the scope's own user, or
     root): they can rewrite the list too; it protects against mix-ups and stale
     copies.
  6. *Terminal-safe output.* Repository and package text may contain format
     characters (bidirectional overrides, zero-width characters, the byte-order
     mark) and line or paragraph separators that the metadata rules accept. The
     signed format is unchanged; every human-readable line SPAM prints now writes
     each control character (Cc), format character (Cf) and line or paragraph
     separator (Zl, Zp) as `\u{X}`, and `--json` output writes them as JSON `\uXXXX`
     escapes (`display.rs`, `json::to_string_terminal`). Backslashes are not escaped.
  7. *Lockless readers and retired states (suspicion d).* `repo list`, `search` and
     `info` read the list again (up to three times) when a state it names is missing,
     so a later cleanup (#12) that deletes states no list names, under the lock and
     after its list commit, never shows them a damaged repository.
  8. *Measured (suspicions b, c):* loading trusted metadata is quadratic in the number
     of targets entries because sloplibc's first-fit allocator walks every block,
     allocated or free, on each `malloc` and each `free` (`sloplibc/src/stdlib.c`);
     under Rosetta in the dev container a query took 1.3 s with 500 entries, 5 s with
     1,000 and 19 s with 2,000, so the format's bound of 16,384 entries would take
     about 20 minutes. Not changed here (the allocator is another component; SPAM
     cannot avoid one allocation per entry field); recorded as a known issue and a
     task. `spam check` hashes every cached archive: 20.5 MB in 0.1 s, linear.
  9. *Smaller fixes:* `check` reports removed interrupted writes in its own JSON
     field `removed` and human line; comments cite the right open questions; the
     test fixture lost a needless borrow inside `format!`.
- **Further questions of review round 1, answered by the owners on 2026-12-07:**
  - A. (For confirmation; implemented as (a), which decision 7 requires.) May a
    capability (`provides`) from one repository satisfy a requirement on a name an
    earlier repository lists as a package? (a) No: only that repository's package of
    that name; (b) yes. Sub-case: an already *installed* package that provides the
    name: (a) does not satisfy a requirement on a name a repository lists as a
    package (implemented: the repository's package is installed beside it, and an
    unavailable winning repository fails the install); (b) satisfies it, as
    installed packages satisfy requirements elsewhere. Reproduction in
    `scripts/tests/spam-repo-rules-test.py` (`provides_rule`). **Answer: (a)**
    ("only the first repository's package of that name"), pinned by `provides_rule`
    (seven routes) and its mutants.
  - B. `repo add` of a previously removed name: (a) starts fresh, rollback floors
    reset, documented (implemented); (b) reuses the retained floors when the name and
    root hash match; (c) refused unless an explicit flag says to forget the old
    state. Reproduction: `readd` in the same file. **Answer: changed to (b)**
    ("the earlier state is reused when name and root fingerprint match");
    implemented in round 2.
  - C. Recovering from a damaged state file: (a) remove and add again (implemented;
    resets rollback protection); (b) `spam check` falls back to the newest retained
    state of that repository. **Answer: (a), current**; pinned by
    `damaged_states` and `owner_answers`.
  - D. Superseded trusted-state files (each up to 24 MiB, one per changing update):
    (a) kept until the cleanup command of a later item (implemented); (b) deleted
    after each commit; (c) the last N kept. **Answer: changed** ("deleted after
    each successful update"); implemented in round 2.
- **Round 2 (PR #124, 2026-12-07): the maintainer's finding P2 and the owners'
  three changed answers:**
  1. *Discovery follows only versions that can be chosen (finding P2).* Discovery
     received only the requested name and followed the dependencies of every
     version, so an unavailable repository holding a dependency of another version
     (or of a dependency version no requirement admits) blocked a valid install.
     Now `install` selects the requested name's entries (`repo_install::requested`),
     chooses the version first (the existing rule with the installed ones:
     exact, series or newest, a release preferred), and discovery starts from that
     version's requirements; an entry of a required name is followed (becomes a
     candidate and has its own requirements looked up) only when its version
     satisfies a requirement on that name made by the chosen version or by an entry
     already followed. Every required name is still looked up, so an unavailable
     repository that may list it still stops the install (decision 11); a
     dependency of a version that can be chosen still blocks. The bound counts the
     installed versions, all entries of the requested name and the followed
     entries (512, unchanged for the cases `limits` pins). The same path serves
     `--dry-run`; `info` does no dependency discovery; there is no upgrade command
     yet (#12). One consequence: an entry no requirement admits by version is no
     longer a candidate, so it cannot supply a capability (`provides`) either
     (question E below).
  2. *A cached archive that fails its check is deleted and fetched again.* A
     plain single-link regular file of the scope's owner and file mode whose
     length, SHA-256, signature or metadata fails is deleted (one `unlink`, then a
     directory sync) by an install that will commit, under the scope lock, before
     the archive is fetched from the repository and verified as always; a second
     failure is the ordinary refusal (`untrusted`), with no retry. A dry run does
     not delete it and reads the repository's copy. Anything else under the name
     (a symbolic link, a hard link, a device, a socket, another owner or mode) is
     still refused and left in place: it is not spam's file. A concurrent process
     only ever uses a cached file after verifying what it opened. `spam check`
     still reports a bad cached file and does not delete it (question F).
  3. *`repo remove` keeps the state; `repo add` resumes from it.* The list format
     becomes 2: `{"format":2,"repositories":[…],"retained":[{"name","root_sha256",
     "state","state_sha256"}]}` (format 1 is still read, as having none retained;
     at most 16 retained; a retained (name, root) never equals a configured one and
     no state file is named twice). `repo remove` moves the entry's state into
     `retained` in the same list commit when the state loads (owner, mode, SHA-256,
     format, repository name); a damaged state is not kept, since it protects
     nothing and would leave `check` failing after the documented recovery (answer
     C). `repo add NAME URL --root-sha256 HEX` with a retained state of that name
     and root fingerprint loads it (validated like any state) and runs the first
     update from it instead of the root file, so a replayed older release is
     refused (`rollback`); another root fingerprint starts fresh and leaves the
     retained state alone; a retained state that cannot be used never blocks the
     add: the add starts fresh, says why (`warning`, a `note:` line) and drops the
     retained entry. The output says what is kept (`retained`, `resumed`). When a
     17th state would be retained, the oldest is dropped and the output says so
     (question G). `spam check` validates retained states like configured ones
     (question H).
  4. *Superseded states are deleted after each successful update.* After the list
     commit (and its directory sync) of a `repo update`/`update` in which at least
     one repository updated successfully, and of every `repo add`, every
     `s-<32 hex>.json` that the committed list (configured and retained) does not
     name and that is a single-link regular file of the scope's owner and mode is
     deleted (checkpoint `repo-state-removed` per file); anything else is left for
     `check` to report. A kill or error before or during the deletion leaves
     unnamed files, which the next successful update deletes; an error there ends
     the command with code `cleanup` ("the change is committed"). A failed update
     deletes nothing, so a state it persisted and the one before both stay until
     an update succeeds. Lockless readers (`repo list`, `search`, `info`) read the
     list again when a named state is gone (review round 1 point 7).
- **New open questions (round 2), each implemented with the most conservative
  reading:**
  - E. A capability from a dependency version no requirement admits: (a) such an
    entry is not a candidate (implemented: discovery follows only admitted
    versions); (b) every entry of a looked-up name stays a candidate for
    capabilities, which brings back finding P2's blocking for its dependencies.
  - F. `spam check` and a bad cached archive: (a) reports it, deletes nothing; the
    next install deletes and fetches it again (implemented); (b) `check` deletes it
    too.
  - G. Retained states of removed repositories: (a) at most 16, the oldest dropped
    with a message (implemented); (b) no bound beyond the list's 64 KiB; (c) refuse
    `repo remove` when full.
  - H. A retained state that cannot be used: (a) `spam check` fails naming it, and
    `repo add` of that name and root starts fresh and drops it (implemented);
    (b) `check` only reports it as a warning.
  - I. A way to really forget a removed repository (its retained state): (a) none
    (implemented); (b) a flag or command for it, e.g. `repo remove --forget`.
- **Testing:** unit cases for the list format (valid, malformed, boundaries), the
  result codes (every error reads back), URLs, discovery over several repositories
  and the list, state and cache files; three fuzz families (lists, result codes,
  repository command lines); the host suite `spam-repo-test.py` (inside
  `spam-core`) through the real CLI: every command's success, usage and failure
  cases, every criterion 9 case with nothing changed when it must fail, selection
  across repositories, user and named-profile scopes, error and self-SIGKILL
  matrices of `repo add` (6 checkpoints), `repo remove` (5), `repo update` (6) and
  install from a repository (24), and the scope lock held at a checkpoint in both
  orders; the QEMU suite `run-test-spam-repo` (criterion 7, signed local repository
  half, as uid 1000 and in the system scope). Review round 1 adds
  `scripts/tests/spam-repo-rules-test.py` (inside the same suite): every route of the
  `provides` rule, dependency-level selection, the manifest comparison for each
  field, the cache re-check, damaged, foreign and replaced state files, the
  candidate bound on both sides with and without installed versions, terminal-safe
  output, re-adding a removed repository, and a database written by the previous
  release (format 3, `tests/spam/data/`), with mutants for each new rule.

## D-116 — Repository publishing: `spam repo create|publish|sign|rotate-key` and `spam key generate`

- **Date:** 2026-12-07. **Status:** the owner answered the three questions of Stage 8
  #9 part 3 on 2026-12-07 (decisions 1–3 below, relayed by the project member who
  forwards the owner's decisions); implemented on `stage8-9c-repo-publish`, stacked on
  `stage8-9b-repo-commands` (PR #124, D-114), which contains PR #110 and PR #109
  (D-091). The owners answered the thirteen open questions on 2026-12-07 (below:
  eleven kept as built, two changed); review round 2 added three questions. Validation
  is recorded in STATUS.md.
- **Problem:** D-091 built signed repository metadata and D-114 the consumer commands,
  but a repository could only be written by a test fixture. Specification §11 ("users
  must be able to create and host their own repositories") and §12 (key management,
  key rotation, metadata expiration) and ROADMAP Stage 8 criteria 7 and 9 need
  publisher commands and key generation, with key files that follow D-091 decision 5.
- **Owner decisions (2026-12-07):**
  1. The commands for people who publish a repository live under `spam repo`:
     `create`, `publish`, `sign`, `rotate-key` (create it, add a package, re-sign its
     metadata, rotate keys).
  2. `spam key generate FILE` writes a private key (mode 0600) and `FILE.pub`.
  3. Expiry dates are given explicitly by the publisher whenever metadata is signed;
     there are no defaults.
  Binding from D-091: TUF roles and M-of-N thresholds; keys are plain files the user
  chooses, mode 0600, never inside state or repository directories, and SPAM never
  stores or looks for private keys by itself; a package is trusted only if its hash
  and size are in signed targets metadata AND its own signature verifies with a
  publisher key named there; targets entries have an explicit kind; no delegations;
  no maximum validity period; local directories in this step. From D-114: targets
  entries carry a required `description`.
- **Commands (agent design within the decisions; full reference in SPAM.md
  "Publishing a repository"):**
  - `spam key generate FILE`; `spam repo create DIR --name NAME --role-key ROLE=FILE.pub
    … [--threshold ROLE=M …] --expires ROLE=DATE … --signing-key FILE …`;
    `spam repo publish DIR FILE.slpkg … --root-sha256 HEX --publisher-key FILE.pub …
    --expires targets=DATE [--expires snapshot=DATE --expires timestamp=DATE]
    --signing-key FILE …`; `spam repo sign DIR --root-sha256 HEX [--expires ROLE=DATE
    …] [--signing-key FILE …]`; `spam repo rotate-key DIR --root-sha256 HEX --role ROLE
    --old OLD.pub --new NEW.pub --expires root=DATE [--expires ROLE=DATE …]
    --signing-key FILE …`. Why `ROLE=VALUE` options: one form for four roles instead of
    sixteen option names. `--json`/`--verbose` as everywhere; `--user`, `--system`,
    `--root`, `--profile`, `--dry-run` are usage errors: the commands act on the
    directory and the key files named, never on SPAM's state, take no scope lock and
    behave the same for every user (running them as root means nothing special: files
    are then root's, with the same modes). `spam` still refuses to run when real and
    effective ids differ.
  - Dates are `YYYY-MM-DDTHH:MM:SSZ` only (UTC, `Z` required, seconds, years
    1970–9999). Why: one unambiguous format; no time zones or relative dates to
    misread. A role with several keys needs `--threshold ROLE=M`; one key means 1.
  - Exit statuses 0/1/2 as before; new error codes `incomplete` (a release was kept
    pending; the report on stdout says what is missing), `pending` (another command
    refused because a release is pending), `busy` (the repository lock), `clock`
    (this computer's clock is more than 300 s behind the newest metadata), `expired`
    (review round 2: clients would refuse the result because a role has expired), and the
    existing `usage`, `invalid`, `exists`, `untrusted`, `repository`, `io`.
  - Output: what each role of the release is (version, issued, expires, every
    threshold with the signatures present), the added entries, the SHA-256 and
    version of the newest root file, and the exact `spam repo add NAME DIR
    --root-sha256 HEX` line to hand out (`add_command` in JSON). Why: the fingerprint
    has to reach other machines; printing the full command avoids copying errors.
- **Key files (agent design):** private: the 32 ASCII bytes
  `slopinux-ed25519-private-key-v1` and LF, then the RFC 8032 Ed25519 secret key
  (the 32-byte seed `repo_sign::sign` takes) as 64 lowercase hex digits and LF, 97
  bytes; public (`FILE.pub`): 64 lowercase hex digits and LF, the format `spam
  install --key` already reads. Why text with a header: it can never be mistaken for a
  public key (raw 32 bytes are what `--key` accepts, so a raw secret passed there
  would be treated as a public key), and a public key file is refused as a private
  one; publisher commands read public keys only in the hex form for the same reason.
  `key generate` takes 32 bytes from `slop_getrandom` (getrandom(2), the project's
  only source; any error is fatal), creates `FILE` with `O_CREAT|O_EXCL|O_NOFOLLOW`
  and mode 0600 from creation (`fchmod` to exactly 0600, never widened), then
  `FILE.pub` (0644; refused before anything is written if it exists); it never
  replaces a file; a failure after `FILE` was created removes that file. Seeds live
  in a type that `slop_wipe`s itself when dropped; every buffer that held key-file
  bytes is wiped; copies in registers or stack slots made by the compiler are outside
  the program's control (stated, not claimed away). No key byte reaches an error,
  `--json` or `--verbose` output (tested by searching every output of the host suite
  for each private key in hex and raw).
- **Key file paths (D-091 decision 5):** the path (relative to the working directory
  or absolute, no `..`) is opened component by component without following symbolic
  links under the `--key` rule of the local install (every directory owned by root
  or the caller and not writable by group or others, except a root-owned sticky
  directory such as /tmp). A private key read by a command must also be a
  single-link regular file of exactly 97 bytes, owned by the caller, with no
  permission bit for group or others (0600 or 0400). Refused as "inside a repository
  or SPAM state directory", for reading and for `key generate`: any directory on the
  key's path that contains `repository.json`, `metadata/root/1.json` or
  `pending/plan.json` (a repository), or `.lock` together with `profiles`,
  `repositories`, `store` or `cache` (a SPAM state directory), and for a command the
  repository directory it writes (by device and inode). Not detectable: a directory
  that becomes a repository later, a key copied into a repository afterwards, bind
  mounts, and state or repositories that have none of these files yet.
- **Trust when extending a repository (agent design):** every command except `create`
  needs `--root-sha256`, the fingerprint clients use: root files are hashed from
  version 1 up to it, the chain from it is walked with the client's own rules
  (`repo_trust::next_root`), and `repository.json`, its snapshot and its targets are
  verified under the newest root with the client's rules except expiry (an expired
  repository must stay renewable). Why an anchor and not "whatever the directory
  says": without one, someone who can write the directory could replace the whole
  chain with roots that list the publisher's public keys next to their own, and the
  publisher's next signature would cover their targets entries; with the anchor that
  chain is refused. Nothing is signed on top of metadata that did not verify. A
  versioned targets or snapshot file newer than the one `repository.json` references
  (an interrupted, foreign or rolled-back release) is refused, so a version is never
  reused. Limit: a `repository.json` replaced by an older, validly signed one with no
  newer versioned files left behind cannot be told apart from the real one without
  publisher-side state, which SPAM does not keep (clients still refuse it as a
  rollback).
- **Releases, thresholds and holders who sign separately (agent design):** each
  command makes one *release*: the new files (root N+1, targets, snapshot, timestamp,
  each the base version plus one; version 1 for `create`), closed under references
  (new targets need a new snapshot, a new snapshot a new timestamp). Every file is
  written through `repo_sign` (so the reader accepts it) and must meet its role's
  threshold under the new root; a new root must also meet the old root's root
  threshold (TUF). A rotated timestamp, snapshot or targets role's file needs only
  its new threshold (the root role delegates those keys; owner answer of
  2026-12-07, so a lost key can be replaced); its old keys may sign it too, and
  when they do the transition is seamless (see "Lost keys" below).
  A release whose thresholds are not all met is kept in `DIR/pending/` (`plan.json`
  with exact fields `format`, `repository`, `base` (SHA-256 of the `repository.json`
  it extends, null for `create`), `root` (the root version it extends), `roles`;
  `base.json`, a copy of that `repository.json`; and the role files), and `spam repo
  sign` run by other holders adds their signatures. A document is created by the run
  that is given its expiry date (decision 3) and only once the file it references is
  complete (the reference covers signatures); later runs only add signatures to
  documents that are not complete, so a complete document never changes. Before
  adding anything to a pending release, `sign` re-verifies it against the verified
  base: the plan matches, every file has its role's next version and the repository
  name, a root changes keys only as `rotate-key` does and the plan is exactly the
  one its command makes (a key change of role R: `closure([root, R])`; review round
  2), a targets file keeps every
  base entry unchanged and adds only entries whose archive is in `packages/` and
  passes `check_package`, a snapshot or timestamp references exactly the release's
  complete files, and every file already carries a valid signature of a key of its
  role (made by a holder). `create` needs the whole root threshold in its own run:
  the root file's SHA-256 is the repository's fingerprint and would change with every
  later signature. The fingerprint of an interrupted `create` is that of
  `pending/root.json`.
- **Write order and crash safety (agent design):** every file is written under a
  temporary name, synced, renamed, and its directory synced. Order: archives
  (`packages/<SHA-256>.slpkg`, content-addressed, never replaced, written before
  anything references them); the pending release (a temporary directory renamed to
  `pending`: the write-ahead record); new versioned targets then snapshot files;
  `repository.json`; the new root file `metadata/root/N+1.json`; then `pending/` is
  renamed to `.old-<hex>` and removed. Why this order: clients read file by file (over
  HTTP later). Until `repository.json` is replaced nothing they read has changed; the
  files it then references all exist and, being signed under the old and the new
  keys, verify for a client that has not walked to the new root as well as for one
  that has; the new root comes last because clients find it by existence alone. So
  every intermediate state is the complete old or the complete new release. An
  interrupted command leaves `pending/`; every command then refuses (`pending`) and
  `spam repo sign DIR --root-sha256 HEX` finishes it, repeating the steps and skipping
  files already in place with identical content (different content is refused).
  Leftover temporary and retired files are removed by the next command. Checkpoints:
  `archive-written` (per archive), `pending-written` (or `pending-signed` per
  changed pending file), `targets-written`, `snapshot-written`, `timestamp-written`,
  `root-written`, `pending-retired`, `pending-removed`.
- **Locking:** `DIR/.lock` (0644) with `flock(LOCK_EX|LOCK_NB)` for the whole command;
  a second publisher command fails `busy`. The kernel drops the lock when the process
  ends, also on SIGKILL, so the file is never a stale lock. Clients take no lock.
- **Modes:** repository directories 0755, files 0644 (readable by a web server and
  other users), set explicitly whatever the umask; key files 0600, public key files
  0644. The repository directory needs no particular owner (trust is in signatures);
  it may be writable by others, which can only make commands refuse.
- **Packages:** `publish` reads each archive (bounded, no-follow final component,
  single link), verifies it with the existing package reader against the given
  `--publisher-key`s (1–8), and derives its targets entry from the verified archive
  (`repository::describe`): name, version, description, architectures and
  dependency arrays come from the archive, length and SHA-256 from its bytes, the url
  is `packages/<SHA-256>.slpkg`, and the entry lists only the one publisher key that
  signed it. Several archives may be published in one release (at most 64).
- **Tests:** unit cases (dates, both key formats, plans, command lines, key changes,
  clashes, key files on disk including every refusal, flows checked by the client
  workflow, thresholds met separately, hostile directories), five fuzz families
  (dates, key files, plans and publisher command lines at the full count; COUNT/4
  publisher operations in sequences with an injected failure at a random checkpoint,
  after which a persistent client must accept the old or the new release and `sign`
  must finish or refuse), the host suite `spam-publish-test.py` through the real
  binary (inside `spam-core`), the QEMU suite `run-test-spam-publish`, and eleven
  single-change mutants (STATUS.md).
- **The owners' answers to the thirteen questions (received 2026-12-07, relayed by
  the project member who forwards the owners' decisions):** kept as built: `create`
  writes only into a new or empty directory (1); one key in several roles is
  refused, every role needs its own key (2); publishing a name and version the
  repository already has is refused, even with identical bytes (3); `publish` signs
  snapshot and timestamp in the same run when given their keys and dates, otherwise
  the release waits for `repo sign` (5); `rotate-key` replaces exactly one key and
  cannot change thresholds (6); revoking a key means rotating away from it (7);
  `key generate` never overwrites (9); private keys only from files (10); an expiry
  date must be in the future (11); each version is the previous plus one (12);
  giving up a half-signed release only by deleting `pending` by hand (13). Changed:
  **removing a package from a repository gets a command** (4): decided, its meaning
  still to be decided by the owners, not built in this PR; **replacing a role's key
  when the old key is lost is allowed when the root keys sign the change, as in
  TUF; clients that update follow the new root** (8): built in review round 2.
  Each kept answer is pinned by a named test (STATUS.md, TESTING.md).
  A client offline across several root rotations is not an open question: it walks
  every root in turn (D-091), since root files are never removed; tested.
- **Review round 2 (PR #126, 2026-12-07; an independent reviewer and the
  maintainer; agent design within the answers above):**
  1. *The commit step trusted stored pending state (R1, P1; the maintainer's P2).*
     Someone who can write the directory, with no key, could reduce a pending key
     rotation's plan to `["root"]` and delete its other files; the next holder's
     `repo sign` committed root N+1 alone, the old role file no longer verified, and
     every command and every new client refused the repository from then on. A
     pending release could also expire while waiting and be committed anyway. Two
     independent guards now hold: (a) structural: a pending root that changes the
     keys of role R is accepted only in the plan `closure([root, R])` that
     `rotate-key` makes; a root with unchanged keys only in a closed plan
     containing root (a renewal); (b) final: before anything of a complete release
     is written or put in place (a fresh command's archives and pending files, or a
     pending release's commit), the repository as it will be is read with the
     client's own `repo_trust::update` at the current time by a client that
     trusted the base release (bootstrapped at the base root and updated over the
     base as it was when issued; it walks to the new root, applies recovery and
     every rollback rule, including #109's parent-reference rule) and by a fresh
     client added with the publisher's fingerprint (for `create`, its own root).
     Both must accept it and get usable, unexpired targets; otherwise the command
     refuses and changes nothing. Together with the plan's base binding (a plan
     replayed from another release, or files swapped in from one, do not match the
     base), the version, reference, kept-entry and signer checks, no content of the
     pending area can make a command put in place anything but a complete release
     the reader accepts and that the holders' own invocations made; the other
     outcome is a refusal, or a release that keeps waiting (a deleted document is
     simply still to be created). An expired role is reported as code `expired`,
     naming the role and date; a pending document cannot be re-dated, so the way
     out is the owners' answer 13 (remove `pending/` and run the command again); a
     role the release does not renew must be given a date too.
  2. *A failed key file write left the file (R2).* Every failure after the
     exclusive open (permissions, a short write, no space, a failed sync, close)
     now removes the file the call created, by name in the same directory
     descriptor, so a retry works and no partial key stays on disk. The other files
     the publisher writes are temporary names renamed into place only after a full
     write; leftovers are removed by the next command.
  3. *Seeds in freed heap blocks (R3).* `keyfile::Seeds` holds the signing seeds of
     one command in a vector whose capacity (64, the command-line maximum) is fixed
     before the first seed is read; `push` refuses instead of growing, so no
     reallocation ever copies a seed and frees the old block unwiped. Audit of
     every buffer that holds key material: `Seeds` (the seeds of a command: fixed
     capacity, each `Seed` wipes itself on drop); `Seed` (32 bytes inline, wiped on
     drop; moves are stack copies, outside the program's control, as stated);
     `read_private`'s buffer (98-byte stack array, wiped on every path);
     `generate`'s file image (97-byte stack array, wiped after the write);
     `Seed::random` (fills the `Seed` in place); signatures in progress are public
     data (`repo_sign` passes a reference to the seed to C, whose internal buffers
     slopcrypto wipes, #79). No `Vec`, `String` or other growable container holds
     seed or key-file bytes.
  4. *Lost keys (owner answer 8).* `rotate-key --role R` for timestamp, snapshot or
     targets needs the root threshold (old and new root keys, TUF) and the new
     role key; the old key's signature is optional. With it the rotation is
     seamless as before. Without it, a client that updates in the moment between
     the new `repository.json` and the new root file (or after an interruption
     there, until `repo sign` finishes it) gets a signature error for that role and
     succeeds on its next update: no write order avoids that, since files signed
     only by the new key need the new root and the old root's clients must not
     accept them. A lost root key is replaced only under the threshold of the
     remaining current root keys; a root of threshold 1 whose key is lost cannot be
     recovered (TUF; nothing new is granted).
  5. *Tests that killed surviving mutants:* each of the six group and other mode
     bits on a private key file; `repository.json` replaced under a pending release.
- **Questions for the owners (review round 2):**
  1. Lost-key rotation: (a) implicit: the old key signs when given, otherwise it is
     not needed (implemented); (b) the old key's absence must be confirmed with an
     explicit option, so that a mistyped key path cannot silently give up the
     seamless transition.
  2. A pending release whose stored document expired: (a) given up by removing
     `pending/` and run again (implemented, from answer 13); (b) a way to re-date
     it, which means collecting every signature again.
  3. Recovering a repository damaged before this fix (root N+1 committed alone
     after a plan edit): today no command recovers it (every command first
     verifies the current metadata, which no longer verifies); (a) leave it
     (re-create the repository and hand out a new fingerprint; implemented); (b) a
     recovery command that accepts targets, snapshot and timestamp verified under
     the previous root when they fail under the newest, and re-signs them with the
     root and new role keys.

## D-118 — HTTP repositories in the `spam` commands: transport, mirrors, progress

- **Date:** 2026-12-07. **Status:** implemented on `stage8-10b-http-repos` (Stage 8
  #10 part 2), stacked on `stage8-9c-repo-publish` (PR #126, D-116) and containing
  `stage8-10a-http-client` (PR #111, D-092) until that is merged. The owner answered
  two questions of this item on 2026-12-07 (decisions 4 and 5, relayed by the
  project member who forwards the owner's decisions) and the open questions A–O
  later the same day (decisions 7–17, relayed the same way), after the independent
  review of PR #129. The questions still open are at the end, each implemented with
  the smallest literal reading. Validation is recorded in STATUS.md.
- **Problem:** the HTTP/1.1 download library (D-092) and the repository commands
  (D-114, D-116) existed separately; `repo add` refused `http://` URLs and an
  install refused archives at a URL. Stage 8 work item 10 and acceptance criterion 7
  ("installs … from an HTTP repository served by the test host") need HTTP
  repositories in the commands, without weakening any trust rule.
- **Binding decisions (from D-092, D-091 and D-114):** up to 5 redirects to any host
  and port; a redirect to `https://` fails that server until HTTPS exists; servers
  tried in order, a cut transfer resumed on the next one from the bytes received; the
  library is given the expected size and SHA-256 where known and a mismatch fails
  that server, the next starting from zero; per-attempt time limits only;
  close-delimited bodies accepted; synchronous name lookup; one process with
  non-blocking I/O. Repository rules do not change with the transport: first trust
  by name plus `--root-sha256`; refresh only by `repo update`/`update`; `install`
  uses the last trusted metadata and fails when it has expired; a package is
  installed only if its size and SHA-256 match signed targets metadata and its own
  signature verifies with a publisher key named there; the first repository that
  has a name wins, with the availability rules; scopes have only their own
  repositories; the cache keeps verified archives.
- **Owner decisions:**
  1. (D-092) Default number of parallel downloads: **5**.
  2. (D-114 decision 10, kept) `https://` is refused with a message, now naming the
     HTTPS work item.
  3. (D-092) Trust never comes from the transport.
  4. **Mirrors (2026-12-07):** `spam repo add NAME URL --mirror URL` (repeatable),
     stored with the repository.
  5. **Download progress (2026-12-07):** one updating line per download on a
     terminal; nothing when output is not a terminal; `--json` unaffected.
  6. (2026-12-07, for the HTTPS integration, not implemented here) `spam repo add
     NAME URL --ca FILE` stores a CA file for that repository.
  7. **Changing mirrors (A, 2026-12-07):** a command changes the mirrors and keeps
     the state: `spam repo set-mirrors NAME [--mirror URL …]` (spelling to be
     confirmed, question 1 below).
  8. **A stale copy (E):** the next server is tried (table below).
  9. **The next root (F):** a not-found from the main URL is final; the mirrors are
     not asked.
  10. **An overall limit (review question):** one limit per file across all its
      servers (derivation below).
  11. **Archives named by a full URL in an HTTP repository's metadata (M):**
      refused; archives come only from the repository's own servers.
  12. **Answered "as built" (each pinned by a named test, `as-built:NAME` in
      `spam-http-repo-servers.py` unless another place is given):** the scope lock
      is held for the whole command (`lock`); the progress display as built
      (`progress()` in the host suite); `install --dry-run` downloads the archives
      to check them (`dry-run-downloads`); a redirect into a loopback or private
      address is followed like any other (`redirect-to-private`).
  13. **Kept (B, C, D, G, H, I, J, K, N, O and two review questions):** mirrors of
      an `http://` repository are `http://` only (`basics()`); duplicate mirrors
      are refused (`basics()`, unit `mirror_rules`); `spam update` contacts
      repositories one after another (`sequential-update`); an interrupted
      download is not kept (`misbehaviour()`: the whole test directory unchanged);
      redirects are not remembered (`redirects-not-remembered`); proxy variables
      are ignored (`proxies-ignored`); numeric addresses are accepted
      (`basics()`, unit `urls`; number-like names such as `2130706433` are DNS
      names, `spam-http-test`); no progress for metadata
      (`no-metadata-progress`); a file without a known SHA-256 is never resumed
      across servers (`splice()`); after a failed archive no further download
      starts (`stop_after_failure()`).
- **Choices (agent engineering within the decisions; reference in SPAM.md "HTTP
  repositories"):**
  - **One selection point.** `repo_transport.rs` alone turns a stored URL into a
    transport (`RepoTransport::open`: local directory or `repo_http::HttpRepository`)
    and a targets entry into an archive source (`archive_source`). Why: the HTTPS
    integration changes these two functions, `repo_config::location`/`is_http` and
    the list format's `is_http` tests (`List::parse`/`encode`); this round changed
    none of their signatures (`archive_source` now refuses every full URL).
  - **URL rules.** The library's URL rules (D-092: DNS name, dotted IPv4 or bracketed
    IPv6, optional port, no user information) plus: no query or fragment (they could
    not be combined with file paths below the URL), no `.`, `..` or empty segments
    (as for directories, in every spelling: `%2e`, `%2E.` are refused too), no
    %-escape of a letter, digit or `-._~` (RFC 3986 §2.3: equal to the plain
    character; refused rather than decoded), other escapes in upper case, IPv6 in
    its RFC 5952 form, no IPv4-mapped IPv6 address (`::ffff:a.b.c.d` in any
    spelling) and no zone id. Stored as the library writes it (scheme and host lower
    case, port 80 omitted), without a trailing slash except the root path
    (`http://host/`). Why: one stored form per location, so duplicates are found and
    `repo list` is stable (review of PR #129, item 5). Number-like host names
    (`0x7f.1`, `2130706433`, `127.000.000.001`) are DNS names, never addresses.
  - **Metadata over HTTP.** The TUF client workflow of D-091 is unchanged; each file
    is one download with a fixed bound before any byte is parsed:
    `metadata/root/N.json` at most 64 KiB and `repository.json` at most 16 KiB (their
    length is unknown: `Content::Bounded`), `metadata/snapshot/V.json` and
    `metadata/targets/V.json` with exactly the length and SHA-256 their signed listing
    gives (`Content::Known`, through the new `Transport::fetch_listed`; the local
    transport's default reads at most that length). Why: with the expected content
    the library fails a server that serves a wrong file and tries the next mirror; a
    wrong file on every server is `FetchError::Mismatch`, which the workflow reports
    exactly as a wrong file read locally (`binding:ROLE`). Files are fetched one at a
    time, never in parallel: each is read only after the file that lists it.
  - **"Missing".** A file is missing (`NotFound`, which ends the root walk or gives
    `missing:ROLE`) when a server asked for it answered 404 or 410 and no server
    delivered it; otherwise the last attempt's failure decides. Why: a reachable
    server saying a file does not exist is an answer; trust does not depend on it.
  - **The next root (decision 9).** An update asks for `metadata/root/N+1.json`
    from the first server of the pass only (the main URL in the first pass; see
    "passes" below). A 404 or 410 from it is final: the walk ends at N and no
    mirror is asked. Any other failure of that server (no connection, a time limit,
    another status, a malformed or oversized answer, a redirect failure) asks the
    other servers in order; among them the first copy wins, and when all fail one
    404/410 among them makes the result "not found" (today's rule for "main URL
    unreachable, a mirror says not found": question 4). The freeze this allows is
    bounded by expiry (table under question 4).
  - **The pinned root at `repo add` (maintainer's finding, review of PR #129).**
    Bootstrap asks every server in turn for each root version until one copy has
    the given SHA-256; a different copy, an error or a body above 64 KiB (cut at the
    bound) moves on to the next server for the same version; when no server has a
    matching copy, the first copy received is used so bootstrap continues with the
    next version, and after at most 1,024 versions (D-091's bootstrap bound: 64 MiB
    of root files at most per server, and the version numbers of a real
    repository's root rotations are small) the error says that none of root
    versions 1 to 1,024 has the given SHA-256. Requests: at most 1,024 × the
    number of servers (9,216 with 8 mirrors); not under the scope lock.
  - **In-memory download files.** Every download goes into an anonymous in-memory
    file (`memfd_create`, added to sloplibc for this) that is in no directory and
    disappears with the process; the bytes are then read once and handed to the same
    checks as before. Why: a hostile server cannot make SPAM write anywhere; `repo
    add` creates nothing before its first update succeeded (D-114 open question 1);
    a dry run writes nothing; a kill at any moment leaves nothing behind, so there is
    nothing for `spam check` to remove. Archives still become cache entries only at
    commit, after `repository::check_package` (the read-once trust path of D-114).
    Cost: an install's archives are bounded by 128 MiB together (checked from the
    signed lengths before any download starts: no request is made otherwise). Each
    archive is read into one buffer allocated once at its size; its in-memory file
    is closed right after, so the peak while reading is all archives once plus the
    largest one twice: at most 128 MiB + 128 MiB = 256 MiB for an install at the
    bound (for 5 archives of 25.6 MiB: 128 + 25.6 MiB). Running out of memory aborts
    the process before anything is committed; that was not tested (in-memory file
    pages do not count against `ulimit -v`, so the limit cannot isolate it).
  - **Archives.** All archives of one install that are not in the cache and not in a
    local directory are downloaded in one run of the library, at most 5 at a time,
    each with its signed length and SHA-256, from the repository's URL and then each
    mirror. A full URL (any scheme) as an archive location is refused (decision 11):
    in an HTTP repository the update that reads such targets fails (`location`,
    like any other entry this version refuses: the whole update, the trusted state
    stays usable only through a later good release); in a local directory the
    install of that package is `unsupported` and no request is made (review item 7,
    M). `repo publish` writes only `packages/<SHA-256>.slpkg` (publish.rs), never a
    full URL. A redirect of an archive's own URL to another host is still followed
    (decision 12). After the first archive failed on every server, no further
    download starts (decision 13, the maintainer's finding): the running ones
    finish, the queued ones fail with no attempt (`FetchError::Io(ECANCELED)`, "not
    downloaded: another download failed first"), the install reports the archive
    that failed and installs and caches nothing. The library hook is
    `download::Options::stop_after_failure`. Checkpoints `download-started` (an
    archive's first attempt) and `download-finished` (its end, success or not) join
    the transaction matrices.
  - **One server's bytes never spoil another's (review item 1).** A file without a
    known SHA-256 (`repository.json`, root files: `Content::Bounded`) is never
    continued on another server: the next one is asked for the whole file (the
    bytes stay in the in-memory file only if no other server is asked). For a file
    with a signed length and SHA-256, a cut transfer continues on the next server
    with `Range`; when such a continued attempt ends in a mismatch, that says
    nothing about the server, so the same server is asked once more for the whole
    file (a 200 answer to a `Range` request is that server's own file and is not
    retried). Attempts per file: a pinned file at most 1 + 2 × (servers − 1) = 17
    with 8 mirrors (2 × servers if a caller passes a partial file; SPAM never
    does), an unpinned one at most one per server (9); up to 5 redirects within
    each attempt. This is this record's reading of D-092's "resume across mirrors",
    which was decided for archives; the owners confirmed it on 2026-12-07.
  - **Errors.** A transfer failure is stored in the repository's `result` as
    `transport:ROLE:CODE` with `CODE` one of `net-resolve`, `net-connect`,
    `net-connection`, `net-timeout`, `net-status-NNN`, `net-protocol`,
    `net-redirect`, `net-https`, `mismatch` (each reads back). Messages add every
    server tried and why, in words (`10.0.2.2:8000: connection failed (errno 101)`),
    only for an error a transfer caused (a transport failure, a missing file, a file
    above its bound or not matching its listing): the 404 that ends the root walk is
    never appended to, say, an expired root. No internal value is printed with
    `{:?}`. Archive failures are `fetch` (transfer) or `untrusted` (the last server
    gave a wrong length or SHA-256), naming each server with its own reason.
  - **Time limits.** Per attempt, the library's defaults: 15 s for lookup and
    connect, 30 s without data, 1 h per attempt (`http::Limits::DEFAULT`); no
    option. **Per file (decision 10):** one deadline over all its servers, attempts
    and redirects, counted from its first attempt (`download::Options::job_limit_ms`,
    error `job-timeout`, "the file took longer than its overall limit over all
    servers"): total + (servers − 1) × (connect + idle) = 3,600 s + 8 × (15 s +
    30 s) = 3,960 s (66 min) with 8 mirrors. Why this number: the largest accepted
    file at the slowest speed the per-attempt limits accept takes exactly the
    per-attempt total, and every other server can fail (unreachable or silent) in at
    most connect + idle, so a healthy last server is never cut after the others
    failed that way; a server that drips within the limits for the full hour does
    use up the others' share, which is the point. With one server no separate
    deadline is set (its one attempt has the same bound). No option (question 3).
    The limit belongs to the file, not to one download of it (review of PR #130's
    remark, 2026-12-07): `HttpRepository` counts the time spent on each metadata
    file over every server and every pass of an update (or of `repo add`) and
    gives each download only what is left, so the root lookups that ask one
    server at a time (the pinned root at `repo add`, the next root's main URL
    before the mirrors) and a timestamp, snapshot or targets file fetched again in
    a later pass share one limit. Each root version is its own file (question 12).
    Before this fix those fetches escaped it: the pinned root up to 1 h per server
    (9 h with 8 mirrors), the next root 1 h on the main URL plus the mirrors' own
    limit, and each pass started a fresh limit; the earlier worst-case figure of
    38 h assumed the per-pass limits. Archives are fetched once per install, in
    one download over all servers, so their limit was already per file.
    Only the test-only `spam-fault` program reads `SPAM_TEST_HTTP_LIMITS` and
    `SPAM_TEST_CONCURRENCY`, so the host suite tests slow servers in seconds and
    the scheduling at 1, 2 and 5 downloads.
  - **Mirrors (decisions 4 and 7).** At most 8 per repository (9 URLs per file
    within the library's 16), only for an `http://` repository, each an `http://`
    URL under the same rules, none equal to the URL or another mirror (after
    normalisation). The URL is tried first, then the mirrors in the order given, for
    metadata and archives alike: any server may serve any file, because trust comes
    from signatures. `spam repo set-mirrors NAME [--mirror URL …]` replaces the
    stored mirrors (none: clears them) with the same checks, under the scope lock,
    through the same crash-safe list commit as `repo add`/`remove` (checkpoints
    `locked`, `repo-list-written`, `before-commit`, `committed`, `commit-synced`),
    and changes nothing else: URL, root fingerprint, trusted state and version
    floors stay, so a replayed older release is still refused. The main URL cannot
    be changed (question 2).
  - **Passes over the servers (decision 8).** An update is a sequence of passes;
    pass k fetches every file from servers k, k + 1, … only. When the copy one
    server delivered fails a check that another server's copy could pass, a new
    pass starts after that server, from the state the failed pass left (only fully
    verified metadata is ever kept, so each pass is a complete, safe update by
    itself; nothing weaker is accepted). At most one pass per server. The failure
    message names each server whose copy failed, with its reason.

    | The failure (stored result) | What happens |
    |---|---|
    | `rollback:ROLE` (older than trusted), `expired:ROLE`, `signature:ROLE`, `version:ROLE`, `repository:ROLE` (another repository's file), `malformed:ROLE` (including a file above its bound), `root-rotation` (a new root that does not chain) | next server (a new pass) |
    | `transport:ROLE:…`, `missing:ROLE`, `binding:ROLE` (snapshot or targets of the wrong length or SHA-256) | ends the update: the download library already asked every remaining server for that file |
    | `clock`, `state` (local), `location` (a full archive URL: every server serves the same signed targets), the bootstrap bounds | ends the update |

    How this fits the splice fix: every pass fetches whole files, and a file without
    a known SHA-256 never continues on another server; snapshot and targets are
    taken only with the length and SHA-256 that the verified timestamp lists, so
    files of one release can come from several servers only when their bytes are
    exactly the signed ones. After a key rotation a stale mirror's timestamp fails
    as `signature:timestamp` (signed by the rotated-away key) and the recovery
    reset leaves no usable timestamp; the next pass from the next server then
    restores a usable state (reviewer's P2d, now `ok`).
  - **List format.** `list.json` stays in the format the local-only code writes
    (format 2 since #124's round: `retained` states of removed repositories) while
    every repository is a local directory; a list with an `http://` repository is
    **format 3**: format 2, and every entry also has `mirrors` (in order; empty for a
    directory) and `"ca": null`, reserved for decision 6 (this version refuses any
    other value with a message naming the CA file). A format 3 list without an HTTP
    repository is refused (not its stored form). Why: versions without HTTP keep
    reading lists that use no HTTP feature and refuse the others as an unsupported
    format; the HTTPS integration adds the CA file without another format change.
    Before #124's round was merged (2026-12-07) this branch called the HTTP form
    "format 2"; both branches had used that number, and this record's reading is to
    keep #124's format 2 and number the HTTP form 3 (question 10). `repo
    set-mirrors` and `repo add` carry `retained` through unchanged. The 64 KiB bound
    stays; `repo add` checks that the list it will commit still fits before it
    writes anything.
  - **Progress (decision 5).** Drawn on standard error, only when it is a terminal
    (`isatty`) and `--json` is not given; command output on standard output is the
    same byte for byte either way. Slopinux programs move the cursor only within one
    line so far (slopsh: CR, `ESC[nG`, `ESC[K`), so the owner's fallback is drawn: one
    permanent line per finished download (`downloaded NAME@VERSION (SIZE)` or
    `download failed: NAME@VERSION`) and a single updating line for the download that
    last made progress (`NAME@VERSION: DONE of TOTAL (P%), K of N done`). Each line is
    cut to the terminal's width less one column (`TIOCGWINSZ`; 80 when unknown);
    names go through `display::line`. Only archive downloads are shown.
  - **No network when none is needed.** `repo list`, `search`, `info` and `check`
    never open a transport; an install whose archives are all cached opens none
    either.
  - **Publishing stays local.** The publisher commands take only a local directory
    (`repo_config::directory`): no upload over HTTP.
  - **Descriptors and memory with 5 transfers:** at most 5 sockets, one in-memory
    file per archive of the install (at most the resolver's 512 candidates), the
    library's 32 KiB receive buffer and 64 KiB resolver buffer; downloaded bytes at
    most the 128 MiB install bound (metadata: one file at a time, at most 8 MiB).
  - **Descriptors and memory, once more:** each job has its own in-memory file
    (`memfd_create` makes a new inode each time), so the library's shared-sink
    refusal (PR #111: two jobs on one device and inode refuse the run) can never be
    reached from SPAM.
  - **Not supported:** HTTPS (#13), proxies (environment variables are ignored),
    content codings, resuming across runs, authentication.
- **Worst cases with these limits** (8 mirrors, 9 servers; recorded for the owner,
  review of PR #129, item 8, corrected after the per-file fix): one file at most
  66 min over every server and pass; an update reads each root version it walks,
  the timestamp, snapshot and targets, so without a key rotation 4 × 3,960 s ≈
  4.4 h for one repository, plus 66 min per further root version (36 h before
  this item, 38 h with per-pass limits), so `spam update` of 16 repositories
  ≈ 2.9 days; an install of up to 512 archives, 5 at a time, ≈ 4.7 days (39 days
  before); the `repo add` root probe at most 9,216 requests (above) and 1,024 ×
  66 min ≈ 47 days if every version used its whole limit (≈ 1 year before), not
  under the lock. All but `repo add` hold the scope lock throughout
  (decision 12); others fail at once with `busy`; `repo list`, `search` and `info`
  of uninstalled packages are unaffected. A silent last mirror no longer delays
  every update (the main URL's 404 for the next root is final).
- **The 404 rule's bound (question 4's background).** The root walk stops at N on a
  not-found. A hostile mirror gains nothing while the main URL answers; with the
  main URL unreachable (which an attacker on a plain-HTTP path can arrange), a
  mirror's 404 holds the client at root N. It then accepts only metadata signed by
  root N's keys, for as long as expiry allows: with no rotated-away key, until the
  trusted timestamp expires; with the old timestamp key, until snapshot and targets
  expire; with the old timestamp and snapshot keys, until targets expire; with all
  old online keys, until root N expires, and meanwhile packages signed by them can
  be installed. That is TUF's inherent bound and the same as for a hostile local
  directory. Tested: freeze (503 + 404: `ok`, versions unchanged), control (503 +
  503: `transport:root:net-status-503`), expiry ends it (`expired:timestamp`).
- **Open questions awaiting the owner** (the first option of each is implemented):
  1. The command's spelling: (a) `spam repo set-mirrors NAME [--mirror URL …]`,
     like `--mirror` at `repo add`; (b) `spam repo mirrors NAME [URL …]`; (c)
     `spam repo edit NAME --mirror …`.
  2. Changing the main URL too: (a) no (remove and add); (b) a command that changes
     it and keeps the state, like the mirrors.
  3. The per-file limit: (a) 3,960 s with 8 mirrors by the formula above, no
     option; (b) an option or scope setting.
  4. The main URL unreachable (or failing otherwise) and a mirror answering 404 for
     the next root: (a) "not found", the walk ends (today's rule); (b) the update
     fails unless a server delivers the file, so only the main URL's 404 can end
     the walk.
  5. A full archive URL in an HTTP repository's targets: (a) the whole update fails
     (`location`), as for other entries this version refuses; (b) only that
     package is unavailable.
  6. Later passes: (a) the first server of the pass is asked for the next root and
     its 404 is final there; (b) only the main URL's 404 is ever final, so in
     later passes every server is asked.
  7. An authentic copy equal to the trusted release (not older) while a later
     server may have a newer one: (a) "no change", no further server is asked
     (bounded by expiry); (b) ask the remaining servers for a newer timestamp.
  8. Time limits per attempt (L, not covered by the answers): (a) fixed defaults;
     (b) per-scope settings or options.
  9. Progress (the owners accepted what was built): moving the cursor up between
     lines would need a terminal model Slopinux does not have yet (cursor-up,
     redraw of N lines, width changes); (a) as built; (b) one updating line per
     download once the shell's terminal handling can do it.
  10. The list format number of a list with an HTTP repository: (a) 3, on top of
      #124's format 2 (implemented); (b) one format 2 that always has `retained`,
      `mirrors` and `ca`, so local-only lists also carry the HTTP fields.
  11. Mirrors of a removed repository added again with the same name and root
      fingerprint (#124 resumes its trusted state): (a) the mirrors given to the new
      `repo add` (none if none; implemented); (b) the retained mirrors unless new
      ones are given.
  12. The per-file limit for root files: (a) one limit per root version file
      (implemented: each `metadata/root/N.json` is a file); (b) one limit for the
      whole root walk of up to 1,024 versions, so a long but legitimate chain of
      rotations could be cut.
- **Evidence:** STATUS.md (Stage 8 #10 part 2) and TESTING.md list the suites, their
  numbers and the mutants.

## D-110 — Public-key primitives in slopcrypto: P-256 ECDH, ECDSA and RSA verification

- **Date:** 2026-12-07 · **Status:** implementation choices are the agent's, inside the
  owners' decisions of D-094; what is accepted (key sizes, exponent, hash pairs,
  encodings) is the owners' decision of 2026-12-07, recorded under *Owner answers*.
  (The number: D-098 to D-101 are taken on `main`, so this entry is D-110.)
- **Problem:** D-094 part 2: the TLS 1.3 client needs P-256 key exchange (RFC 8446
  sections 4.2.7, 4.2.8.2, 7.4.2) and, for CertificateVerify and X.509, ECDSA over
  P-256/P-384 and RSA signature verification.
- **Implementation (agent's choices):**
  - Public interface, in `slopcrypto.h`: `slop_p256_public_key`, `slop_p256_ecdh`,
    `slop_ecdsa_p256_sha256_verify`, `slop_ecdsa_p384_sha384_verify`,
    `slop_rsa_pkcs1_v15_verify` and `slop_rsa_pss_verify`. Verification only: no
    signing, no RSA private-key operation, no encryption. The internals (`bignum.h`,
    `ecp.h`, `rsa.h` in `slopcrypto/src/`) keep external linkage for the white-box
    tests and stay out of the public header, as D-094 settled for part 1.
  - Errors, following part 1's convention (0 or -1 with errno): `slop_p256_ecdh` gives
    EBADMSG for bad data from the peer (a key not in uncompressed form, a coordinate
    >= p, a point off the curve, a result at infinity: RFC 8446 requires an
    illegal_parameter alert, as for X25519's low-order values) and EINVAL for the
    caller's errors (NULL, a private key outside [1, n − 1]); the output is zeroed on
    every error with valid pointers. The verification functions give EBADMSG when the
    signature does not verify (r or s out of range, wrong RSA signature length,
    signature >= modulus, bad encoding, mismatch) and EINVAL when the key cannot be
    used (malformed or off-curve EC key; RSA modulus or exponent outside the policy;
    unknown hash; NULL): the key comes from a certificate, so EINVAL there means "this
    key is unusable", which the X.509 layer reports differently from a bad signature.
    Internally `ecdsa_verify_digest` and `rsa_verify` return a distinct reason for each
    failure, so the tests check why an input is refused, not only that it is.
  - Aliasing (stated in `slopcrypto.h`): the ECDH outputs may overlap any input (they
    are written last); verification only reads, so its inputs may overlap freely.
  - Files: `bignum.c` (bounded integers), `ecp.c` (P-256/P-384 points), `p256.c`
    (key pairs, ECDH), `ecdsa.c`, `rsa.c`.
  - Numbers: arrays of 64-bit limbs, at most 64 (4,096 bits), the limb count passed
    explicitly. Products in `unsigned __int128` (the x86_64 `mul`, no helper), no
    division anywhere. Modular multiplication is Montgomery's, interleaved limb by
    limb; one implementation serves the P-256 and P-384 fields and orders and every RSA
    modulus. R mod m comes from doubling 2^(bits−1), R² mod m from 64 more doublings and
    a short Montgomery power, so no division or precomputed table is needed. The curve
    constants p, n, b, G are converted from RFC 5903 section 3 by the committed
    `tests/slopcrypto/gen/extract-rfc-pubkey.py` (the test recomputes p from its
    formula, checks G on the curve and n G = O); the Montgomery constants are computed
    from them on every call (no cache).
  - Curves: Jacobian coordinates with formulas derived in `ecp.c` from the affine group
    law of SEC 1 2.2.1 (a = −3). `ec_point_add` always computes the sum and the doubling
    and selects among sum, 2p, p and q with masks, so it is correct for p = q, p = −q
    and the point at infinity without a branch. Public keys are accepted only in the
    uncompressed form 0x04 ‖ X ‖ Y (TLS 1.3 requires it); validation is SEC 1 3.2.2.1
    (coordinates below p, on the curve; cofactor 1 makes that sufficient).
  - P-256 private keys: 32 big-endian bytes from the caller (from `slop_getrandom`,
    like X25519's scalar), which must be in [1, n − 1]; otherwise EINVAL and the caller
    draws new bytes (probability below 2^−32): the rejection method of FIPS 186-5 A.2.2
    / SEC 1 3.2.1, with no reduction of a secret.
  - ECDSA (FIPS 186-5 6.4.2, SEC 1 4.1.4): r and s are fixed-width big-endian (DER is
    the X.509 layer's job), each in [1, n − 1]; the digest is truncated to the bit
    length of n and reduced once; u1 G + u2 Q at infinity fails; x is reduced mod n
    before the comparison. The double scalar multiplication interleaves the bits of u1
    and u2 (variable time: all inputs are public) on the same masked addition.
  - RSA (RFC 8017): the policy is one block in `slopcrypto.h`
    (`SLOP_RSA_MIN_MODULUS_BITS` 2048, `SLOP_RSA_MAX_MODULUS_BITS` 4096,
    `SLOP_RSA_PUBLIC_EXPONENT` 65537, hashes SHA-256/384/512) and is checked before any
    arithmetic: modulus minimally encoded (no leading zero byte), odd, of an accepted
    bit length (any length in the range); exponent exactly 01 00 01; signature exactly k
    bytes and below n. PKCS#1 v1.5 builds the entire expected block
    00 01 FF…FF 00 ‖ DigestInfo ‖ H (DER with NULL parameters, the RFC 8017 9.2
    prefixes) and compares all k bytes, so trailing data, short padding, other
    DigestInfo encodings and garbage are refused. PSS uses MGF1 with the message hash
    and a salt as long as the hash (RFC 8446 4.2.3), with every check of
    EMSA-PSS-VERIFY including emLen = k − 1 when the modulus bit length is 1 mod 8. The
    same functions serve `rsa_pss_rsae_*` and `rsa_pss_pss_*`; which X.509 key types map
    to them is the X.509 layer's decision.
  - **Which code is secret-dependent.** Only P-256 key generation and ECDH handle a
    secret (the private key and everything derived from it). That path is constant time
    by construction, not measured: the range check uses masks, `ec_scalarmult` runs 256
    double/add/masked-select steps for every scalar, the bignum functions branch only on
    the public limb count, and the inversion to affine coordinates is Fermat's with the
    public exponent p − 2. It is in the branch table of `slopcrypto-test.sh` (part 1's
    table, D-094): from `slop_p256_public_key` and `slop_p256_ecdh` down to every bignum
    function they reach, each with its exact count of conditional branches and its
    allowed callees (`ec_curve_init` on public constants and `ec_point_decode` on the
    peer's public key are allowed, not checked). The two public functions are marked
    as roots: the check derives the set of functions reachable from them from the
    objects' calls, jumps and relocations (not descending into allowed callees) and
    fails when a reachable function is missing from the table (20 reachable today), so
    the claim "every function the secret reaches is in the table" holds by construction
    for out-of-line code; inlined functions are counted in their callers and listed as
    helpers from the source (`ec_point_is_infinity`, `fmul`, `fadd`, `fsub`, `fcopy`,
    `reduce_once`). Mutants in a scratch copy: a branch on the scalar bit in
    `ec_scalarmult` and a short-circuit range check in `check_private_key` each made
    the table fail ("ec_scalarmult has 3 conditional branch(es), expected 2";
    "check_private_key has 2 … expected 0"); deleting the `bn_mont_from` row made it
    fail twice ("bn_mont_from: reachable from a root but missing from the table" and
    "ec_point_affine calls bn_mont_from, which is neither checked nor allowed").
    Wiping, for parity with `x25519.c`'s ladder: `ec_scalarmult` (its copy of the
    point, the accumulator and the sum), `ec_point_add` and `ec_point_double` (every
    coordinate temporary and intermediate point), `ec_point_affine` (the inverses) and
    `check_private_key` (the scalar) wipe with `slop_wipe` (volatile stores the compiler
    keeps). Not wiped: the limb buffers inside the bignum functions (`bn_mont_mul`'s
    accumulator, `reduce_once`'s difference, `bn_mont_pow_public`'s power), as
    `fe25519.c`'s field functions are not wiped either; wiping there would double the
    cost of every multiplication. Registers and stack spills are not wiped. **ECDSA and RSA
    verification handle only public data, are not constant time and are deliberately
    not in the table** (the ECDSA double scalar multiplication branches on u1 and u2;
    `ec_point_decode` returns early). Not guaranteed: what other compilers emit, and
    data-independent timing of `mul` on every CPU; timing has not been measured.
  - Not done: P-384 ECDH, compressed points, signing of any kind, RSA keys outside the
    policy. Performance is modest (generic limb loops): under the emulated test VM one
    P-384 verification takes about 8 ms; native x86_64 is several times faster.
  - Vectors: RFC 5903 8.1 (P-256 ECDH) and 8.2 (P-384 i G, r G, r i G through the
    internal multiplication); RFC 6979 A.2.5 and A.2.6 (U = x G and the SHA-256/384/512
    signatures of "sample" and "test" as verification vectors; the non-matching hashes
    through the digest-level function, which exercises truncation and short digests),
    converted from the RFC text by `extract-rfc-pubkey.py`. There is no short official
    RSA vector inside the accepted sizes (RFC 8448's RSA key has 1,024 bits), so RSA
    rests on cross-checks: `tests/slopcrypto/gen/gen-pubkey-cases.py` produces
    `pubkey-cases.h` from OpenSSL (the `openssl` command) and an exact-integer Python
    model written from the same specifications: bignum results for 1–64 limbs, 12
    OpenSSL ECDH pairs, 16 OpenSSL ECDSA signatures, ECDSA edge cases on chosen digests
    (the last addition a doubling, the sum at infinity, x >= n reduced, small s and
    s + n, e = 0, e = n, long and short digests, keys out of range or off the curve, r
    and s at 0, n, n + 1, 2^bits − 1), RSA keys of 2,048, 2,049, 2,050, 3,072 and 4,096
    bits with PKCS#1 v1.5 and PSS signatures for each hash, keys of 2,051–2,055 bits for
    the PSS top-bit classes, keys of 1,024, 2,047 and 4,097 bits, and malformed
    encodings signed with the private exponent (131 RSA rows). The
    generator records what happened in the header it writes: the committed run used
    "OpenSSL 4.1.1 1 Dec 2026" (`openssl version`), whose `genpkey` returned a modulus
    one bit short for 2,049, 2,051, 2,053, 2,055 and 4,097 bits; those keys come from
    the model's Miller–Rabin primes and are handed to OpenSSL to sign with. OpenSSL is
    also the oracle for every RSA row: `openssl pkeyutl -verify` (PKCS#1 v1.5, or PSS
    with salt length = digest length and MGF1 of the same hash) must accept exactly the
    rows expected valid; the generator stops on any disagreement except a named,
    counted exception class. In the committed run it agreed on 128 of 131 rows; the 3
    exceptions are the 1,024-, 2,047- and 4,097-bit keys, which OpenSSL verifies and
    the owners' answer 1 refuses. OpenSSL refused the DigestInfo without NULL and the
    BER long-form length, as D-110 does. PSS top bits: of the 8 emLen − emBits masked
    bits only the lowest can ever be set, because RSAVP1 gives m < n < 2^modBits; it is
    tested for every class from 1 to 7 masked bits (2,048 and 2,050–2,055 bits).
  - Test-only RSA entry (for RFC 8448's 1,024-bit key, the owners' answer 1): the Makefile
    compiles `slopcrypto/src/rsa.c` a second time with `-DSLOPCRYPTO_RSA_TEST_ENTRY`
    into `rsa-test-entry.o`, linked only into the test binaries. That object defines no
    public function and one symbol, `rsa_verify_test_entry` (internal `rsa.h`), with a
    minimum of 1,024 bits instead of 2,048; everything else is the same source.
    `libslopcrypto.a` and `libslopcrypto-ubsan.a` are built from the normal compilation
    only; `slopcrypto-test.sh` fails if either archive defines or references
    `rsa_verify_test_entry` (and checks that it does define `rsa_verify`, so the check
    is not vacuous) or if `slopcrypto.h` mentions it. A mutant that added the object to
    the archive failed that check in both archives. A test binary of another component
    (sloptls in part 3) reaches it the same way: compile `rsa.c` with the macro into the
    test binary, declare `rsa_verify_test_entry` (or include `slopcrypto/src/rsa.h`).
- **Owner answers (2026-12-07, relayed by the project member who forwards the owners'
  decisions).** Each is pinned by tests on both sides of the line, named "D-110 answer
  N" in `slopcrypto-test-pubkey-rsa.c` and `-ecdsa.c`; the code already behaved this way
  except answer 1's test-only entry, which was added.
  1. RSA keys only from 2,048 to 4,096 bits. RFC 8448's 1,024-bit test key does not
     change that; tests may bypass the limit through the test-only entry above, which
     production code cannot reach. Tests: 2,048 and 4,096 bits accepted; 1,024, 2,047
     and 4,097 refused (EINVAL); the test entry accepts 1,024 and 2,047 and still
     refuses 4,097.
  2. RSA public exponent only 65,537. Tests: 01 00 01 accepted; 3, 65,539, 2^24 + 1 and
     00 01 00 01 refused (EINVAL).
  3. ECDSA only as P-256 with SHA-256 and P-384 with SHA-384; mixed pairs refused. The
     public functions take no hash parameter. Tests: RFC 6979's matching signatures
     accepted; its P-256/SHA-384 and P-384/SHA-256 signatures refused (EBADMSG) by the
     public functions while the internal digest-level check shows them valid.
  4. PKCS#1 v1.5 DigestInfo without the NULL parameter refused. Tests: the model
     encoding with NULL accepted; without NULL, and with a BER long-form length,
     refused (EBADMSG).
  5. RSA-PSS with a salt length other than the hash length, or an MGF1 hash other than
     the message hash, refused. Tests: OpenSSL's PSS with salt = digest accepted; salt
     lengths 0, 20, 33 and maximum, and MGF1 with SHA-512 under SHA-256, refused
     (EBADMSG).
  6. Compressed EC points refused, uncompressed only. Tests: the RFC 6979 keys
     accepted uncompressed; their compressed forms (33/49 bytes, and the 02/03 prefix
     in a buffer of the uncompressed length) refused by ECDSA (EINVAL) and by P-256
     ECDH (EBADMSG).
  Against RFC 8446: no conflict found. TLS 1.3 requires uncompressed key shares
  (4.2.8.2), salt = digest length for RSA-PSS signatures (4.2.3), fixed curve/hash
  pairs for its ECDSA schemes (4.2.3), and mandates rsa_pkcs1_sha256 (certificates),
  rsa_pss_rsae_sha256 and ecdsa_secp256r1_sha256 (9.1), all supported; it sets no
  minimum RSA size that the 2,048-bit floor would contradict. A certificate chain
  using a smaller key, another exponent or a mixed pair will be refused by design.
- **Consequences:** like the rest of slopcrypto this code has had no independent
  review and is never described as secure or production-ready (AGENTS.md §8a).
  Validation is recorded in STATUS.md.

## D-115 — sloptls part 3: X.509 parsing, chain validation and host names

- **Date:** 2026-12-07 · **Status:** the owners' decisions below are binding, including
  their answers of 2026-12-07 to every former open question (O-1 to O-17, A to H; fix
  round 2); the implementation choices are the agent's, inside them.
  (D-110 to D-139 are reserved for Stage 8 #13; this entry is D-115.)
- **Problem:** Stage 8 #13 part 3 (D-094): the TLS client needs to parse the server's
  certificates, validate the chain against trust anchors the user supplies, and check
  the host name, before part 4 (TLS 1.3 records and handshake, RFC 8448 traces) and
  part 5 (`https://` in `spam`, `--ca FILE`) can use it.
- **Owners' decisions in force:** D-094 (TLS 1.3 only; certificate signatures and keys
  RSA, ECDSA P-256/P-384 and Ed25519; no CA certificates shipped, trust anchors only
  from a file the user names; no revocation checking; primitives in C slopcrypto, TLS
  and X.509 in Rust `sloptls/`) and D-110 (RSA keys 2,048–4,096 bits; exponent 65537
  only; ECDSA only P-256/SHA-256 and P-384/SHA-384; PKCS#1 v1.5 DigestInfo without NULL
  refused; RSA-PSS only with salt = hash length and MGF1 of the message hash;
  uncompressed EC points only).
- **Owner answers for this part (2026-12-07, relayed by the project member who forwards
  the owners' decisions):**
  1. Host name check: subjectAltName only, never the Common Name; a wildcard only as
     the whole leftmost label; IP-address hosts match iPAddress entries.
  2. Chains containing a SHA-1 signature or an RSA key under 2,048 bits are refused.
  3. A CA certificate with name constraints: the chain is refused with a clear error
     (name constraints are not implemented, and are never ignored).
  4. Longest accepted chain: 8 certificates.
  5. Validity dates are checked strictly against the clock, with no tolerance.
  6. A server certificate that is itself in the trust-anchor file (self-signed or
     pinned) is accepted if the host name matches.
  7. Not in the first version: session resumption, 0-RTT, client certificates, OCSP
     stapling.
  8. Accepted assumptions: unknown critical extensions refuse the chain; the CA flag
     (basicConstraints), path length, key usage and the server-authentication purpose
     (extendedKeyUsage) are enforced.
  Each is pinned by tests on both sides of the line (`tests/sloptls/`, the generated
  chain cases in particular).
- **Why Rust (AGENTS.md §4):** sloptls parses hostile input from the network
  (certificates now, TLS records next) and keeps intricate state (the handshake); D-094
  put TLS and X.509 in Rust. Overflow checks are on in every build (D-065).
- **Linking model:** as for `spam` (D-065): `sloptls/` is an rlib built by `rustc`
  without Cargo (`build/lib/libsloptls.rlib`); programs link it with the sloplibc crate,
  `libslopcrypto.a` and `libsloplibc.a` through `RUST_PROGRAM`. The slopcrypto functions
  are declared by hand in the shared FFI crate `sloplibc/rust/ffi.rs` (ECDSA P-256/P-384,
  RSA PKCS#1 v1.5/PSS added, matching `slopcrypto.h`; Ed25519 was there), with
  `EINVAL`/`EBADMSG`. All `unsafe` in sloptls is in `verify.rs`, one SAFETY comment per
  block.
- **Implementation choices (agent's):**
  - Modules as listed in SLOPTLS.md §1; parsing borrows from the input and never
    copies; nothing recurses on input.
  - A certificate whose algorithm or key is merely not accepted (SHA-1, DSA, a 1,024-bit
    RSA key) still parses; the reason is kept and validation reports it. Reason: RFC 5280
    appendix C and RFC 8448 certificates stay readable, and part 4 can take RFC 8448's
    1,024-bit key for its traces through slopcrypto's test-only entry (D-110).
  - Time is an argument (`UnixTime`, POSIX seconds); the library never reads the clock.
  - Public API for parts 4 and 5 (SLOPTLS.md §2): `TrustAnchors::from_pem`,
    `ServerName::parse`, `verify_server(list, anchors, name, now) -> ServerKey`,
    `ServerKey::schemes`/`verify` for CertificateVerify, `Certificate::parse` underneath.
  - Errors: one `ErrorKind` per refusal reason, a `Position` (which certificate), a
    fixed TLS alert per kind and a user message (SLOPTLS.md §2 has the table). EINVAL
    from slopcrypto is an unusable key (`InvalidPublicKey`), EBADMSG a bad signature,
    anything else `CryptoFailure` (internal_error).
  - Limits in `limits.rs` (SLOPTLS.md §3): 64 KiB per certificate, 8 certificates, 64
    extensions, 1,024 subjectAltName entries, 64 key purposes, 64 RDNs of at most 16
    attributes, OIDs of 64 bytes with arcs up to 128 bits (2.25 UUID OIDs fit), 4 MiB and
    1,024 certificates per anchor file, host names of 253 bytes.
  - Path building in the server's order with no search (SLOPTLS.md §5); the first
    anchor (file order) whose subject matches, whose key verifies and that passes its
    own checks ends the path (answer to D); certificates after that anchor point are
    ignored (answer to O-6).
  - Names are compared as DER bytes (the conservative choice; RFC 5280 7.1 allows
    string preparation).
  - Anchor checks beyond RFC 5280 6.1.1 (d) (version, validity, key, CA role,
    pathLenConstraint, critical extensions): the conservative reading of the owners'
    answers 2, 3 and 8, which name chains, not only received certificates, confirmed by
    their answer to O-9; the anchor's own signature and its algorithm are never judged
    (answers to O-16 and G).
  - CA certificates without keyUsage are refused: RFC 5280 4.2.1.3 requires CAs to
    include it (6.1.4 (n) alone would accept its absence); OpenSSL's strict mode agrees.
  - Every key is checked when the chain is validated, not first when it is used: the
    owners' policy, then slopcrypto's own key checks. slopcrypto has no key-check
    function, but its verification functions check the key before the signature: an
    ECDSA verification with r = s = 0 gives EINVAL for a bad point and EBADMSG (r out of
    range) otherwise, an RSA verification with an empty signature gives EINVAL for a bad
    encoding, size, even modulus or exponent and EBADMSG (wrong length) otherwise, both
    before any arithmetic. (Before the review of PR #123 only EC keys were checked; an
    even RSA modulus passed validation, finding 9.)
  - A refusal of an anchor's key found by name is reported at `Anchor`, not at the
    certificate it was tried for (review finding 7).
  - The anchor file (SLOPTLS.md §7): RFC 7468 PEM, strict inside blocks; outside them
    only well-formed BEGIN/END boundaries count and every other line is ignored text
    (RFC 7468 §2; before review finding 10 a dashed separator refused the file); a
    CERTIFICATE block the certificate parser refuses is skipped and reported with its
    line (answer to A); any other label, bad base64 or a malformed boundary refuses the
    whole file, a private-key label is named as such (H); errors carry line numbers
    only.
  - Parse-time strictness for every subjectAltName entry (maintainer's review of PR
    #123, P2; SLOPTLS.md §4a): each GeneralName form is checked when the certificate
    is parsed, and a malformed entry refuses the certificate instead of being skipped
    when names are matched. dNSName must be in the preferred name syntax (with `*` only
    as the whole leftmost label), which RFC 5280 4.2.1.6 requires; this also refuses
    certificates with partial wildcards or underscores in a dNSName, which RFC 9525
    6.3 would only have ignored (agent's choice, for consistency with the iPAddress
    rule the maintainer asked for; CA/Browser Forum rules forbid both in public
    certificates). Every BIT STRING has its unused bits zero (P3).
  - Tests (TESTING.md): hand-made cases for every parser and limit; 168 chains built
    field by field by `tests/sloptls/gen/gen-x509-cases.py`, signed with the `openssl`
    command and checked against `openssl verify` (125 agree, 43 counted exceptions in 18
    named classes, each backed by a decision; any other disagreement stops the
    generator); RFC 5280 C.1–C.3 and
    RFC 8448's certificates (`gen/extract-rfc-certs.py`); a fuzz program with a
    signature oracle and an oracle on accepted mutated chains (the generator's record of
    real signers, validity and names); the unit suite also linked with the UBSan-trap
    sloplibc and slopcrypto (`sloptls-test-ubsan`, checked by `ubsan-trap-test.sh`).
  - No QEMU suite: sloptls only computes (no system calls besides memory), so the host
    run executes the same static binary a VM would; system tests come with part 5,
    where `spam` uses it over the network (ROADMAP criteria 7 and 11).
- **The open questions and the owners' answers (2026-12-07, relayed by the project
  member who forwards the owner's decisions).** Each question was first implemented as
  its most conservative option and pinned by a test; the owners answered all of them on
  2026-12-07, and fix round 2 implemented the answers (tests on both sides of each line
  in `tests/sloptls/`, generated cases compared with `openssl verify`). Question, then
  the answer in the owners' terms, then what sloptls does:
  - O-1. A server certificate without extendedKeyUsage. **Answer: a server certificate
    without the extendedKeyUsage extension is accepted; if the extension is present it
    must include server authentication** (RFC 5280 §4.2.1.12). Changed: was refused
    with `NotServerAuth`. Cases `eku-absent`, `eku-and-key-usage-absent` (accepted),
    `eku-client-only`, `eku-any-only` (refused).
  - O-2. A server certificate with basicConstraints cA TRUE that is not itself a trust
    anchor. **Answer: refused, as implemented** (a pinned self-signed certificate with
    cA TRUE is accepted, answer 6). Case `leaf-is-ca`.
  - O-3. extendedKeyUsage beyond the server certificate. **Answer: as implemented: on CA
    certificates anyExtendedKeyUsage does not count, and an extendedKeyUsage extension,
    if present, must include serverAuth**; a CA without it is accepted.
  - O-4. Name comparison for chaining. **Answer: names are compared as exact bytes, as
    implemented.**
  - O-5. Paths. **Answer: no reordering and no alternative paths, as implemented.**
  - O-6. Certificates after the path. **Answer: certificates after the point where the
    path reaches a trust anchor are ignored.** Precisely: the path is built in the order
    sent; as soon as the certificate at position i is itself an anchor (byte-identical)
    or is issued by an anchor, the path is complete and positions after i are not
    examined at all: not parsed for policy, not counted against the 8-certificate limit
    beyond what O-12 says, but still bounded in size and count by the existing input
    limits. Certificates before that point that are unused (out of order, unrelated)
    stay refused (O-5). Changed: was refused with `UnusedCertificates`, which is gone.
    What is still done to ignored certificates (agent's reading of "bounded by the
    existing input limits"): the server's list has at most 8 entries in all, and each
    entry at most 65,536 bytes; nothing else, so they give no parsing surface. "Issued
    by an anchor" means an anchor with the certificate's issuer name whose key verifies
    its signature and that passes its own checks (D). Cases `extra-cert`,
    `extra-certs-after-root`, `ignored-*`, `unrelated-before-anchor`,
    `unparseable-before-anchor`, `anchor-point-*`, `chain-9-received-mostly-ignored`;
    unit tests in `chain-cases.rs` (garbage and oversized certificates after the anchor
    point).
  - O-7. An intermediate certificate in the anchor file. **Answer: every certificate in
    the anchor file is an anchor, as implemented.**
  - O-8. RSASSA-PSS subject keys. **Answer: refused, as implemented.**
  - O-9. Checks on the anchor itself. **Answer: anchors are checked like CA
    certificates, as implemented, except the self-signature (O-16).**
  - O-10. Policy extensions. **Answer: critical policy extensions refuse the chain, as
    implemented** (policyConstraints, policyMappings and inhibitAnyPolicy whenever
    present, certificatePolicies when critical).
  - O-11. Version 1 and 2 certificates. **Answer: refused, also as anchors, as
    implemented.**
  - O-12. Whether the 8-certificate limit counts the anchor. **Answer: it does, as
    implemented** (path plus anchor at most 8; the server's list at most 8).
  - O-13. Host names. **Answer: as implemented** (trailing dot, U-labels, other
    non-ASCII bytes and underscores refused as hosts; a wildcard needs two labels after
    `*`; no public suffix list).
  - O-14. A GeneralizedTime before 2050. **Answer: a date before 2050 encoded as
    GeneralizedTime is accepted** (RFC 5280 forbids producing it; one Mozilla root
    does). **Still strict otherwise: `YYYYMMDDHHMMSSZ` only, no fractions, no
    offsets.** Changed: was `Der(BadTime)`. Any year 0000–9999 is accepted (the
    proleptic Gregorian calendar; floor division makes year 0 correct). Cases
    `generalized-before-2050`, `generalized-not-before-2026` (accepted),
    `generalized-fraction`, `generalized-offset` (refused; OpenSSL refuses both too).
  - O-15. Serial numbers that are zero, negative or over 20 bytes. **Answer: a serial
    number that is zero or negative stays refused** (with A's answer such a root in an
    anchor file is skipped with a warning; six Mozilla roots are skipped for this
    reason, SLOPTLS.md §7).
  - O-16. A trust anchor's own SHA-1 self-signature. **Answer (together with G): a
    trust anchor's own self-signature is never judged: not its algorithm (SHA-1, a
    mixed ECDSA pair), and not its validity as a signature. An anchor is trusted by
    being in the file. Everything else about an anchor that O-9 covers stays checked
    (validity dates, CA flag, key usage, key size and type policy for its key).**
    Changed: a SHA-1 or otherwise refused self-signature algorithm on an anchor refused
    the chain. Cases `sha1-anchor-self-signature`,
    `anchor-self-signature-unsupported-algorithm`, `sha1-root-sent-as-intermediate`
    (accepted), `sha1-anchor-with-small-key` (refused for its key).
  - O-17. NIST PKITS. **Answer: NIST PKITS is not downloaded; generated certificates
    checked against `openssl verify` remain the method.**
  - A. An anchor file holds a certificate the parser refuses. **Answer: that
    certificate is skipped with a warning that names its line; the rest are used.**
    Changed: the whole file was refused. API change (SLOPTLS.md §2):
    `TrustAnchors::from_pem` returns `LoadedAnchors`, whose anchors come out only with
    the list of `SkippedAnchor { line, kind }` (`into_parts`), so ignoring the warnings
    needs a deliberate act; the list is bounded (skipped blocks count against the
    1,024-block limit). What "refuses" covers (agent's choice): a CERTIFICATE block whose
    bytes `Certificate::parse` refuses, or that is larger than a certificate may be, is
    skipped with the BEGIN line; base64 that does not decode, malformed boundaries and
    other labels are errors in the file and still refuse it whole (they are not a
    certificate the parser refused, and a damaged file should not silently lose
    anchors); a private key refuses the file (H); a file in which every block is
    skipped is `NoUsableCertificate`, never an empty trust set. Measured: the
    container's Mozilla bundle loads 107 of 113 roots (SLOPTLS.md §7).
  - B. A pinned server certificate sent together with its chain. **Answer: accepted when
    the server also sends its chain; the rest of the list is ignored** (O-6 with i = 0).
    Cases `question-b-*` (accepted).
  - C. A pinned certificate without extendedKeyUsage. **Answer: "refused", given under
    the stated condition "only matters if O-1 stays refused"; moot, because O-1's
    answer decides**: such a certificate is accepted like any other server certificate
    without the extension. Case `question-c-pinned-without-eku` (accepted).
  - D. Several anchors match by name and key and the first fails its own checks.
    **Answer: the next matching anchor is tried; the chain is refused only if none
    passes**, with an error the agent was asked to choose: **the error of the first
    anchor, in file order, whose key verified the certificate's signature** (it is the
    real issuer, so its error says what to fix; an anchor that only shares the name
    says nothing about this chain). If no anchor verified, the first error stands (a
    refused anchor key at `Anchor`, a bad signature at the received certificate), as
    before. Changed: the first verifying anchor ended the path. Cases
    `question-d-expired-anchor-first` (accepted), `question-d-all-anchors-fail*`,
    `question-d-wrong-key-then-failing` (refused, `Expired` or `NotCa` at the anchor),
    `question-d-refused-key-first` (accepted).
  - E. CA certificates without keyUsage. **Answer: refused, as implemented.**
  - F. Explicitly encoded DEFAULT values. **Answer: refused, as implemented.**
  - G. An anchor's own self-signature with a refused algorithm other than SHA-1.
    **Answer: never judged** (see O-16).
  - H. A private-key block in the anchor file. **Answer: the whole file is refused, as
    implemented.**
- **Review of PR #123, fix round 1 (2026-12-07):** the independent review found no
  wrong accept, no crash and no unsound `unsafe`; its findings were wrong refusals, test
  gaps and documentation. Fixed: an anchor's refused key is reported at `Anchor`
  (finding 7); RSA keys are checked by slopcrypto at validation, so an even modulus is
  `InvalidPublicKey` there (finding 9); malformed dashed lines outside PEM blocks are
  text (finding 10). Tests added for the anchor's role (finding 4), algorithm
  identifiers that differ only in their parameters (finding 5), and the positions and
  keys above; the issuer-name recheck in the validation loop is kept as defence in depth
  and named as an equivalent mutant (finding 11); the chain fuzz family has an oracle on
  accepted results (finding 12); TESTING.md, STATUS.md and SLOPTLS.md were corrected
  (findings 2 and 6). Public API unchanged; the behaviour changes are the error
  position of anchor key refusals, `InvalidPublicKey` for RSA keys slopcrypto refuses,
  and anchor files with dashed comment lines now loading.
- **Fuzz reports (2026-12-07):** a chain-oracle failure at 40,000 inputs on `9faa5c3`
  and an x509-oracle failure with seed 0x63 on `cfeef70` were both oracle false
  positives, checked on the failing bytes with OpenSSL: an anchor's own signature is
  never verified (RFC 5280 6.1.1(d), trusted by inclusion), so `inter-badsig` as anchor
  correctly ends a path its key signed; and a splice rebuilt another genuine certificate
  of the same issuer. No library change. The oracles now model these rules exactly (the
  tbsCertificate was signed by the key it verifies under; anchors judged by the anchor
  rules), count their uses with asserted minimums and print failing inputs; generated
  cases pin anchors and pinned certificates with a bad own signature and the
  verification of a link into an anchor that is in the received list.
- **Maintainer's review of PR #123 and fix round 2 (2026-12-07):** the maintainer
  (ZBager) asked for parse-time checks of iPAddress lengths in subjectAltName (P2: a
  certificate with a matching dNSName and a 5-, 0- or 8-byte iPAddress was accepted,
  because matching skipped the malformed entry) and of the unused bits of unique
  identifiers (P3). Fixed, and extended to every GeneralName form (see the
  implementation choices) and every BIT STRING (signature values and keys already took
  whole bytes only; keyUsage already refused trailing zero bits and set unused bits;
  OpenSSL checks neither, generator class `bit-string`). The same round implemented the
  owners' answers above. API changes: `TrustAnchors::from_pem` returns `LoadedAnchors`
  (`into_parts() -> (TrustAnchors, Vec<SkippedAnchor>)`); `AnchorErrorKind::Certificate`
  replaced by `NoUsableCertificate`; `ErrorKind::UnusedCertificates` removed. The
  generated chains went from 128 (97 agreeing with OpenSSL) to 168 (125 agreeing); the
  classes sha1-anchor, extra-certs, leaf-eku, time-encoding and anchor-order are gone
  because those cases now agree with OpenSSL; path-order, san-strict and bit-string are
  new. The fuzz driver seeds its generator with the seed as given (it used `seed | 1`,
  so an even seed ran the stream of the next odd one; of the seeds named in this
  record and STATUS.md only 0x2026 was affected, and it ran 0x2027's stream, distinct
  from the others).
- **Against the RFCs:** no conflict found with RFC 5280 §6, RFC 8446 4.4.2/4.4.2.2/
  4.4.3 or RFC 9525 §6; where an answer is stricter (SHA-1, key sizes, name
  constraints, policies, chain length, certificates out of order, malformed
  subjectAltName entries), the result is a refusal, which the RFCs allow a relying
  party. Ignoring certificates after the anchor point follows RFC 8446 4.4.2 ("be
  prepared to handle potentially extraneous certificates").
- **Consequences:** like the rest of Slopinux's crypto this has had no independent
  review and is never described as secure or production-ready (AGENTS.md §8a).
  Validation is recorded in STATUS.md.

## D-117 — sloptls part 4: the TLS 1.3 client (record layer, key schedule, handshake)

- **Date:** 2026-12-07 · **Status:** the owners' decisions below are binding; the
  implementation choices are the agent's, inside them; the open questions at the end
  await the owners, each implemented as the most conservative behaviour (refuse, abort
  with the RFC's alert, or do the least). (D-110 to D-139 are reserved for Stage 8 #13;
  this entry is D-117.)
- **Problem:** Stage 8 #13 part 4 (D-094): the TLS 1.3 client protocol (RFC 8446) on top
  of part 3's certificate validation (D-115), tested against the RFC 8448 example
  handshakes, before part 5 uses it for `https://` repositories in `spam`.
- **Owners' decisions in force** (D-094 of 2026-12-06 and the answers of 2026-12-07,
  relayed by the project member who forwards the owners' decisions): TLS 1.3 only (a
  server without it fails with a clear error; no TLS 1.2 code beyond the legacy fields
  and the downgrade sentinels RFC 8446 requires a 1.3 client to send and recognise);
  cipher suites TLS_AES_128_GCM_SHA256 and TLS_CHACHA20_POLY1305_SHA256, ChaCha20 offered
  first because the table-free AES is slow (D-094 answer 1); key exchange X25519 and
  P-256; server authentication by certificate only, with the key and signature policy
  of D-110 and D-115; the server name is always sent (SNI) for DNS names; ALPN offers
  "http/1.1"; not in the first version: session resumption, 0-RTT, client certificates,
  OCSP stapling (so no PSK modes; NewSessionTicket messages are consumed and ignored; a
  CertificateRequest is answered as RFC 8446 requires of a client without a
  certificate); no revocation checking.
- **Implementation choices (agent's), each with its reason:**
  - **Sans-I/O** (`client/`): the `Client` consumes received bytes (`receive`,
    `receive_eof`), produces bytes to send (`output`, `consume_output`) and plaintext
    (`read`), and encrypts (`write`, `close`); it never touches a socket or a clock.
    Reason: every byte of a handshake is reproducible from recorded traces, and the
    non-blocking HTTP client of PR #111 (one `poll` loop over many transfers) can drive
    it without threads.
  - **Modules:** `alert.rs` (descriptions, `Reason`, `TlsError`), `codec.rs` (RFC 8446 §3
    vectors), `crypto.rs` (every new FFI call), `suite.rs`, `keyschedule.rs`, `record.rs`,
    `extension.rs` (the §4.2 table and checks), `message.rs` (ClientHello builder and
    parsers), `client/` (state machine and API, split in fix round 1 without a change of
    behaviour: `mod.rs` types and construction, `io.rs` caller API, failure and sending,
    `records.rs` record intake, `hello.rs`, `flight.rs`, `post.rs`), `hooks.rs` (test
    builds only). Part 3 is used in exactly two places, both in `client/flight.rs`
    (`verify_server` on the Certificate, `ServerKey::verify` on the CertificateVerify),
    so its open questions can change without touching the protocol.
  - **Randomness:** always slopcrypto's `slop_getrandom` (getrandom(2) through sloplibc,
    D-074; vetted and already used by D-110): `Client::new(config)` takes no random
    source (fix round 1; the first version took a `Random` argument, so production code
    could have injected fixed bytes). Everything random is drawn when the connection is
    created: the client random, the X25519 scalar and a P-256 private key by rejection
    sampling (FIPS 186-5 A.2.2, at most 8 draws; the range check [1, n − 1] is
    branch-free). The connection never needs randomness later (a HelloRetryRequest for
    P-256 uses the key drawn up front), so the test build (`hooks.rs`,
    `Client::with_random`) replays handshakes by injecting fixed bytes.
  - **Time:** `Config.now` (`UnixTime`), given by the caller; the library never reads
    a clock. **Trust anchors:** `Rc<TrustAnchors>`, so part 5 loads a `--ca` file once
    and shares it among connections without a lifetime on its transfer state.
  - **Transcript:** a running SHA-256 (both suites use SHA-256) through slopcrypto's
    streaming context, declared `#[repr(C)]` in `sloplibc/rust/ffi.rs` with its size and
    field offsets asserted at compile time; the HelloRetryRequest substitution of
    RFC 8446 4.4.1 replaces ClientHello1 by `message_hash`.
  - **Secrets:** every secret (ECDH private keys, shared secret, handshake, master and
    traffic secrets, keys, IVs, finished keys) is a `Secret<N>` that `slop_wipe`s itself
    when dropped; private keys are dropped right after ServerHello, the handshake
    secrets after Finished, every key on failure; decrypted plaintext and the record
    scratch buffer are wiped (when read, and when the `Client` is dropped: `impl Drop`;
    the plaintext buffer grows by moving to a new allocation and wiping the old one, so
    no copy stays in freed memory). Decrypted data stays readable after a failure or
    the end of the transport until it is read or the `Client` is dropped. Not wiped:
    copies the compiler leaves in registers or in stack slots of moved values. Finished is compared with `slop_constant_time_equal`;
    AEAD tags are compared inside slopcrypto. The padding scan of RFC 8446 5.4 depends on
    the padding length (as every implementation of it does).
  - **Buffers and limits** (`limits.rs`, `record.rs`): at most one record's worth of
    received input (2^14 + 256 + 5 bytes) waits undecrypted, and records are decrypted
    only while no decrypted application data waits (one record), so `receive` takes no
    more while both are full (backpressure); at the end of the transport the waiting
    input is decrypted too (less than two records of plaintext in all). A handshake
    message may be at most 524,332 bytes (1 + 3 + 8 × (3 + 65,536 + 2): a Certificate with
    8 certificates of 64 KiB, part 3's limits; the first version of this entry said
    524,336, an arithmetic error; the code always had 524,332). `write` stops taking data
    while 4 records of output wait; pending output stays under `MAX_OUTPUT` (4 records +
    2 records) and the output buffer's allocation under `MAX_OUTPUT_BUFFER` (4 ×
    `MAX_OUTPUT`, 399,480 bytes) whatever the pattern of `consume_output` calls: the
    sent prefix is dropped once it is at least half the buffer (fix round 1; before, it
    was dropped only when the buffer was empty, so a caller that always left a few bytes
    unsent grew it without bound). The last sequence number of a key is kept for a
    closing alert. Reassembly handles messages in place and buffers only an incomplete
    tail: linear in the input.
  - **Errors:** one `Reason` per failure, each with exactly one alert (the one RFC 8446
    names for it, `TlsError::alert`) and a user message; certificate and
    CertificateVerify failures keep part 3's `Error` and its alert; a server alert is
    `PeerAlert` (no reply); a transport end before close_notify is `Truncated` (no
    alert); `close()` before the handshake completes is `Canceled` (user_canceled, then
    close_notify, RFC 8446 6.1; fix round 1: the first version sent close_notify and
    then still finished the handshake). `Client::alert_sent` is the alert actually
    queued, `None` when none could be (this side had sent close_notify, the key could not
    seal another record, the server's alert, the end of the transport). After a failure
    the output still holds the alert, nothing more is accepted or produced, and the
    application data authenticated before the failure is still delivered by `read`,
    then the error: no failure discards it (a later bad_record_mac cannot reach back),
    and nothing from a record at or after the failure is delivered.
  - **End of the transport and call order** (fix round 1): `receive_eof` first
    processes every complete buffered record, also those behind unread data, so
    `[data][close_notify]` in one segment is a clean close however the caller
    interleaves `receive`, `read` and `receive_eof`; `Truncated` only when no
    close_notify came after everything buffered was processed. `delivered()` counts
    the bytes `read` returned, so the caller of T-8 can tell "closed with close_notify"
    (`read` → `Ok(0)` and `is_read_closed`), "ended without close_notify after N bytes"
    (`Truncated`, `delivered() = N`, all N readable) and "fatal error" (any other
    error) apart without losing delivered bytes.
  - **Test hooks:** `hooks.rs` exists only with `--cfg sloptls_test_hooks`, in a second
    rlib (`build/lib/hooks/libsloptls.rlib`) linked only by `sloptls-trace` (and its
    UBSan build) and `sloptls-fuzz`. It injects random bytes (`Client::with_random`),
    replays recorded ClientHello bytes, replaces the certificate check (RFC 8448's
    1,024-bit key is verified through slopcrypto's test-only RSA entry, D-110; the
    handshake-message size test uses it for 8 certificates of 64 KiB), sets sequence
    numbers and reports buffer sizes. Reason: the production library offers no way to
    choose its random bytes, skip certificate validation or reuse a nonce.
    `scripts/tests/sloptls-hooks-probe.py` (fix round 1) proves it: every public item
    in its manifest (and every item whose attribute mentions the cfg in the source must
    be in the manifest) is used by a probe crate that must compile against the hooks
    rlib and fail to compile against the production rlib, with a control probe that
    compiles against both; un-gating, weakening (`cfg(any(..))`) or adding an unlisted
    gated item each made it fail in a scratch copy. (The first version only checked
    symbols named `sloptls::hooks::`, which gated methods elsewhere do not have.)
    `scripts/tests/sloptls-test.sh` still checks by symbol where `rsa_verify_test_entry`
    and the hooks' symbols are and are not.
  - **RFC 8448 testing:** the traces' clients offer more than this client (three suites,
    five groups, more extensions), and every secret depends on the exact ClientHello
    bytes through the transcript. So the full replay sends the trace's ClientHello
    bytes with its private keys and runs the normal state machine on the trace's server
    records; the key schedule and record layer are also checked directly from the
    trace's published inputs in the production test binary. `record_size_limit` (RFC
    8449) is recognised in EncryptedExtensions only because the traces offer it; this
    client never offers it.
  - **Scripted server** (fix round 1): the test server of the scripted-server tests and
    the fuzz has its own copy of every protocol constant, its own key schedule and its
    own record protection (`tests/sloptls/tls-proto.rs`, written from the RFC); only the
    slopcrypto primitives are shared. Reason: a wrong constant in the library (the
    CertificateVerify context string, say) was mirrored by a server that used the
    library's, and no scripted-server test could catch it.
  - **Interoperability testing:** `openssl s_server` over 127.0.0.1, with the bytes
    relayed between the TCP connection and the client program's standard streams (the
    program opens no socket). This makes the `openssl` command a `make check`
    dependency (required by `check-env`, installed explicitly in CI; DEPENDENCIES.md).
- **Questions to the owners** (each implemented as (a); all answered on 2026-12-07, T-3
  and T-8 changing or settling behaviour, the others keeping (a); numbered T-n in
  SLOPTLS.md to stay apart from part 3's O-n and A–H):
  - T-1. Middlebox compatibility mode (RFC 8446 D.4). **Answered 2026-12-07** (questions 109–112, relayed by the project member who forwards the owners' decisions): (a) kept. (a) off: empty
    legacy_session_id, no change_cipher_spec sent (a received one is dropped as 5
    requires) (implemented); (b) on: a random 32-byte session id and a change_cipher_spec
    before the second flight, as OpenSSL and browsers do; some middleboxes break
    TLS 1.3 without it.
  - T-2. Key shares in the first ClientHello. **Answered 2026-12-07** (questions 109–112, relayed by the project member who forwards the owners' decisions): (a) kept. (a) X25519 only; a server that wants
    P-256 sends a HelloRetryRequest (one extra round trip) (implemented); (b) X25519 and
    P-256 (one P-256 key generation per connection, no retry).
  - T-3. ALPN. **Answered 2026-12-07** (relayed by the project member who forwards the
    owners' decisions): "a server that completes the handshake without confirming the
    offered ALPN protocol "http/1.1" is accepted; the connection is used for HTTP/1.1
    anyway." Implemented: the client still offers `http/1.1`; EncryptedExtensions
    without an ALPN extension is accepted and `Negotiated::alpn` is
    `Alpn::NotConfirmed` (an enum, so a caller cannot read the missing answer as a
    confirmation); an ALPN extension naming exactly `http/1.1` gives
    `Alpn::Confirmed(b"http/1.1")`; a protocol the client did not offer is
    illegal_parameter, and more than one name or a malformed extension is decode_error
    (RFC 7301 names no alert for these; RFC 8446 6.2 gives decode_error for a message
    that does not follow the syntax and illegal_parameter for a well-formed but wrong
    value), all as before; the no_application_protocol refusal and
    `Reason::NoApplicationProtocol` are gone. (Before: (a) refuse with
    no_application_protocol; (b) accept, which was chosen.)
  - T-4. Signature schemes advertised. **Answered 2026-12-07** (questions 109–112, relayed by the project member who forwards the owners' decisions): (a) kept. (a) `signature_algorithms`: ecdsa_secp256r1_sha256,
    ecdsa_secp384r1_sha384, rsa_pss_rsae_sha256/384/512, ed25519 (what a
    CertificateVerify may use); `signature_algorithms_cert`: the same plus
    rsa_pkcs1_sha256/384/512 (what part 3 accepts in certificates) (implemented);
    (b) send only `signature_algorithms` and include the PKCS#1 schemes there (RFC 8446
    allows it for certificates; servers might then pick PKCS#1 certificate chains).
  - T-5. `record_size_limit` (RFC 8449) and padding. **Answered 2026-12-07** (questions 109–112, relayed by the project member who forwards the owners' decisions): (a) kept. (a) neither offered nor sent;
    records unpadded (implemented); (b) offer record_size_limit; (c) pad records.
  - T-6. KeyUpdate and the AEAD usage limits (RFC 8446 4.6.3, 5.5). **Answered 2026-12-07** (questions 109–112, relayed by the project member who forwards the owners' decisions): (a) kept. (a) a server's
    KeyUpdate is followed (and answered when requested, before any further data); the
    client never initiates one; after 2^24 records under one AES-128-GCM key (or 2^64 − 1
    under ChaCha20) the connection ends with internal_error (implemented); (b) send a
    KeyUpdate before the limit.
  - T-7. Limits on what a server may send. **Answered 2026-12-07** (questions 109–112, relayed by the project member who forwards the owners' decisions): (a) kept. (a) at most 32 NewSessionTicket/KeyUpdate
    messages in a row without non-empty application data in between, at most 16
    NewSessionTickets and at most 64 empty application data records per connection
    (unexpected_message beyond each); handshake messages of at most 524,332 bytes
    (illegal_parameter beyond); no limit on the number of dropped change_cipher_spec
    records before the server's Finished (5 requires dropping them; each costs 6 bytes
    of input) (implemented); (b) other numbers. Fix round 1 (2026-12-07): before, an
    empty record ended a run, so 32,000 tickets in runs of 32 separated by empty
    records were accepted; now only non-empty data ends a run, and the totals bound
    what is ignored. The numbers: OpenSSL sends 2 tickets after a handshake and other
    servers a few, so 16 leaves room and costs nothing (they are dropped); RFC 8446
    5.1 allows empty records but no TLS 1.3 server is known to send them routinely, and
    each costs a decryption for nothing.
  - T-8. The transport ends without close_notify. **Answered 2026-12-07** (relayed by
    the project member who forwards the owners' decisions): "an error only if the HTTP
    response was not complete by its own stated length; a complete response is
    accepted." The TLS library reports and the HTTP layer decides: nothing changes in
    the client, which still reports `Truncated` (no alert) after every buffered record
    was processed, with every authenticated byte returned by `read` before the error
    and counted by `delivered()`; the HTTP layer (part 5, `spam`) compares the body
    with its stated length and accepts a complete response. That every delivered byte
    comes before `Err(Truncated)` in every call order is tested in `tls-io-cases.rs`,
    "order independence (Nothing)" and "order independence (Partial)" (228 call-order
    combinations each), and by the fuzz's truncation mutations (exact prefix, final
    read `Err(Truncated)`).
  - T-9. Half-close. **Answered 2026-12-07** (questions 109–112, relayed by the project member who forwards the owners' decisions): (a) kept. (a) after the server's close_notify the client refuses further
    writes (it may still send its own close_notify) (implemented); (b) allow writing
    until the client closes (RFC 8446 6.1 permits it).
  - T-10. CertificateRequest. **Answered 2026-12-07** (questions 109–112, relayed by the project member who forwards the owners' decisions): (a) kept. (a) answered with an empty Certificate and Finished, as
    RFC 8446 4.4.2 requires of a client without a certificate; a post-handshake
    CertificateRequest is unexpected_message (no post_handshake_auth offered)
    (implemented); (b) abort the handshake as soon as a certificate is requested.
  - T-11. Alert edge cases. **Answered 2026-12-07** (questions 109–112, relayed by the project member who forwards the owners' decisions): (a) kept. (a) user_canceled and every other alert but close_notify
    end the connection, whatever their level; close_notify before the handshake
    completes is answered with close_notify and is an error; an unprotected alert or
    handshake record after the handshake keys are in place is unexpected_message; a
    change_cipher_spec inside a fragmented handshake message is unexpected_message
    (implemented); (b) treat a warning-level user_canceled as a closure; accept a
    plaintext alert after ServerHello for diagnostics.
- **Cost of each (a)** (the review of 2026-12-07, for the owners; T-3 and T-8 have
  since been answered, above): T-1 rare failures
  behind old middleboxes; T-2 one extra round trip with servers that only offer P-256;
  T-3 refuses RFC 7301-compliant servers that ignore ALPN, probably the costliest; T-4
  none known; T-5 record sizes are visible to traffic analysis; T-6 none in practice
  (2^24 records ≈ 256 GiB under one AES key); T-7 none known; T-8 every server that
  drops TCP without close_notify fails even when the HTTP length shows the body is
  complete, which is common (the caller can now see how much arrived: `delivered()`
  and the data stay available with `Truncated`, so part 5 can decide); T-9 none for
  HTTP/1.1; T-10 strictly better than aborting; T-11 diagnostics only.
- **Against the RFCs:** no conflict found with RFC 8446, RFC 6066 §3, RFC 7301 or RFC
  8449; where a choice is left open the client refuses or does the least, which the
  RFCs allow. The conformance table is in SLOPTLS.md. Fix round 1 corrected one place
  where the client was stricter than the text: a ServerHello whose legacy_version is
  0x0300 or lower was refused although it carried supported_versions; RFC 8446 4.2.1
  says legacy_version is then ignored, and now it is.
- **Fix round 1** (review of 2026-12-07; every item reproduced first, each with a test
  that fails with the old behaviour restored, see TESTING.md): the output buffer bound;
  KeyUpdate requests answered once, before the next data (RFC 8446 4.6.3), not once per
  request; the end of the transport and the call order; `close()` during the handshake;
  production randomness; the hooks probe; the fuzz oracles; three surviving mutants
  (change_cipher_spec after the server's Finished, application data inside a
  fragmented post-handshake message, the additional data taken from the received
  header); the scripted server's own constants; every limit tested at its value and one
  past; `alert_sent`; `Drop`; the post-handshake totals; legacy_version; the client
  split into modules.
- **The maintainer's findings of 2026-12-07** (two P2s on `record.rs`, each with a test
  committed first that fails on `7889d11`):
  - *AES-GCM limit on receive.* `Protection::open` refused only the sequence number
    2^64 − 1, so records past 2^24 under one AES-128-GCM key were accepted although
    T-6 limits the key to 2^24 records. Now a received record at sequence 2^24 is
    refused with `RecordError::Exhausted`, which the connection reports as
    `Reason::KeyExhausted` with an internal_error alert (the same error and alert as
    the sending side at the limit, T-6); ChaCha20-Poly1305 keeps its bound, the
    sequence space (2^64 − 2 is the last record opened). A server KeyUpdate installs a
    new read key whose count starts at 0. D-117 and SLOPTLS said nothing about the
    receive side before; this is the minimal behaviour consistent with the send side,
    for the owners to confirm.
  - *Plaintext in freed storage.* `Protection::seal` copied the plaintext and then
    pushed the content type, which could grow the vector (moving it and leaving a
    plaintext copy in the freed allocation), and its failure path truncated without
    wiping. Now the whole record is reserved before the plaintext is copied and the
    span is wiped before a failure truncates it. The audit of every buffer holding
    plaintext or secrets (SLOPTLS.md §10.9) also changed the handshake reassembly
    buffer (grows by moving to a wiped-behind allocation; each reassembled message is
    wiped once handled) and the client's Finished message (wiped once sealed).
- **Consequences:** like the rest of Slopinux's crypto this has had no independent
  security review beyond the project's own agents and is never described as secure or
  production-ready (AGENTS.md §8a). Validation is recorded in STATUS.md.

## D-119 — HTTPS in SPAM's HTTP client and download library (Stage 8 #13 part 5)

- **Date:** 2026-12-07 · **Status:** implemented as a library (branch
  `stage8-13e-https-download`, stacked on PR #125 with PR #111 merged in); no `spam`
  command uses it yet (part 6, D-120). The owners' decisions and answers below are
  binding; the implementation choices are the agent's, inside them; the owners
  answered the open questions on 2026-12-07 (below; question 1 changed the
  behaviour). (D-110 to D-139 are reserved for Stage 8 #13; this entry is D-119.)
- **Problem:** `https://` URLs in the download library of D-092, using the TLS 1.3
  client of D-117 (sans-I/O) under the one-process, non-blocking `poll` loop, without
  ever fetching an `https://` URL in plaintext or from an unverified server, and with
  the limits of D-092 still holding at both layers.
- **Owners' decisions in force:** D-094 (TLS 1.3 only; suites, groups, certificate
  signatures; no CA certificates shipped: trust anchors come only from a file the user
  names, in the library a `TrustAnchors` value the caller passes; no revocation),
  D-110, D-115 and D-117 (key and certificate policy; the server name is always sent
  for DNS names and always verified against the host of the URL being fetched), D-092
  (at most 5 redirects to any host and port; mirrors in order; resume across mirrors;
  expected size and SHA-256 enforced; per-attempt limits only; one process,
  non-blocking). D-092 answer 4 ("a redirect to `https://` fails that mirror") was for
  the time before HTTPS existed: an `https://` redirect target is now followed like any
  other, with full certificate verification for the new host name. Trust in package
  content never comes from the transport (signatures and hashes); TLS is defence in
  depth and privacy and must still be correct.
- **Owners' answers of 2026-12-07** (relayed by the project member who forwards the
  owners' decisions):
  1. **The server drops the TCP connection without close_notify: an error only if the
     HTTP response was not complete by its own stated length; a complete response is
     accepted.** Precisely: with `Content-Length`, that many body bytes delivered by the
     TLS client as authenticated plaintext; chunked, the last chunk and the end of the
     trailer section seen. In every other case it is an error: a close-delimited body
     that ends without close_notify is a truncation, as is a transport end in the head,
     in a `Content-Length` body or in a chunk.
     *The agent's reading (recorded as such):* the answer covers a missing
     close_notify, not an authentication failure. A fatal TLS error after a complete
     response (a record that fails authentication, a fatal alert, any protocol error)
     still fails the attempt. To see such an error regardless of how TCP splits the
     server's last bytes, the client reads on after the complete response (below).
  2. **A server that does not confirm ALPN "http/1.1" is accepted;** the connection is
     used for HTTP/1.1 anyway (implemented in the TLS client on PR #125:
     `Alpn::NotConfirmed`; a reply naming a protocol that was not offered is still
     refused). The HTTP layer never looks at the ALPN result.
  3. Where the CA file is given: `spam repo add NAME URL --ca FILE`, stored for that
     repository; mirrors as `--mirror URL` (repeatable). Part 6's business (D-120).
- **Implementation choices (agent's), each with its reason:**
  - **Transport** (`spam/src/transport.rs`): a `Socket` trait (non-blocking `send` and
    `recv` with would-block as `None`; `Fd` implements it, the tests use a fake) and
    `TlsStream<S>` that owns the socket and the `sloptls::Client`. `flush` sends queued
    TLS output until the socket would block; `fill` does at most one `recv` and passes
    the bytes to the client; `read` returns decrypted data, `Wait` or `End`
    (close_notify) and never touches the socket; `handshake` is flush, one fill, flush.
    Bytes the client does not take (its back-pressure while decrypted data waits) stay
    in a `pending` buffer, and no `recv` happens while they wait, so it never holds more
    than one `recv`. `Stream` is `Plain(Fd)` or `Tls(Box<TlsStream<Fd>>)`.
    *When `pending` is used (fix round 1 after the review):* the client refuses bytes
    only while decrypted data waits and its input buffer (one record, 16,645 bytes) is
    full. `download::run` passes a 32 KiB buffer, so each `recv` is at most 16,384
    bytes, and the transfer reads every decrypted byte before the next `fill`: then
    the record that completes first frees at least as many bytes as were buffered
    before the `recv`, and the client always takes all of it. So with `download::run`
    the buffer stays empty; it is kept because `Transfer::on_ready` takes any buffer
    size (a public function; the seam fuzz uses up to 64 KiB) and the client's
    contract allows a partial take. The unit test "back-pressure" fills it with one
    64 KiB `recv` of several full records.
    Reason: one `recv` per readiness keeps every transfer's step bounded (fairness, and
    the total limit is checked between steps); reading everything the client holds
    before going back to `poll` means a readable socket that yields no plaintext gives
    `Wait`, and `poll` wakes the transfer again only when bytes arrive: no spin, no
    stall. The trait makes the transport testable with short reads and writes,
    would-block at every call and the end of the stream after every byte.
  - **Readiness:** handshake and receiving wait for POLLOUT while TLS output is queued
    and for POLLIN while input can help; while the request is sent, POLLOUT only (the
    server's tickets wait in the kernel, so a readable socket cannot wake the transfer
    in vain). After the request is sent, the transfer reads once at once, because data
    the TLS client already holds would not wake `poll`: a server may send its response
    with its Finished, before the request (TLS 1.3 allows server application data
    then); it arrives in the handshake's `recv` and nothing more comes on the socket
    (tested by the fixed fuzz cases "early response …"). Fix round 1 audited every
    phase change that follows a `recv` for records left in the client: Connecting →
    Handshaking (nothing received yet); Handshaking → Sending (records after the
    server's Finished stay in the client: the immediate read takes them); Receiving →
    Closing (the server's close_notify or alert may already be buffered behind the last
    data: the transfer now reads what the client holds when the response completes,
    before it waits, so a close_notify sent with the last data ends the connection at
    once instead of after the 2 s wait); a redirect or a restart (the old connection is
    dropped, its buffered bytes no longer matter); Closing (each step reads until
    `Wait`). Within a step, the receive loop reads until `Wait` or the end of the
    response.
  - **Order:** the request is passed to `Client::write` only in the `Sending` phase,
    which the transfer enters only when `handshake` reports the client `Connected`
    (chain validated for the URL's host, CertificateVerify and Finished verified);
    `Client::write` refuses before that anyway. Every `https://` request opens a new
    TCP connection and runs a full handshake (no reuse, no resumption: D-094).
  - **Host name:** `ServerName::parse(url.host())`, set in `begin_request` for the URL
    being fetched, so after a redirect it is the target's. The URL parser lower-cases
    the host and refuses a trailing dot and empty labels; sloptls compares
    case-insensitively and also refuses a trailing dot. An IP literal is a
    `ServerName::Ipv4`/`Ipv6`: no server_name is sent (RFC 6066) and the certificate
    needs an iPAddress entry (D-115 answer 1).
  - **No fallback:** any TLS failure fails the attempt with `Error::Tls`; nothing
    reconnects in plaintext, and a TLS failure is not a reason to try the next address
    of the same name either.
  - **Ends of responses, one decision** (`http::judge_tls_end(complete, end)`):
    close_notify is a proper end (the response parser then judges the framing, as at a
    plain EOF); a transport end without it or a reset are accepted only when the
    response is complete by its framing (answer 1); any other TLS failure is an error
    even then. Silence is not judged there: before a complete response the idle limit
    applies, and after it the closing wait just runs out (fix round 1 removed the
    `TlsEnd::Quiet` variant, whose "incomplete" row could not occur). A `Content-Length` or chunked response that completes moves the
    transfer to `Closing`: it queues close_notify, reads on and drops plaintext for at
    most `TLS_CLOSE_WAIT_MS` = 2 s (and at most the idle limit and the total limit),
    and then judges the end. Reason: the outcome does not depend on how TCP splits the
    server's last bytes, a server that keeps the connection open costs at most 2 s, and
    the decision lives in one function that a future answer changes in one place.
  - **What the sink keeps:** only plaintext the TLS client delivered. A transport end
    without close_notify before the response was complete (`tls-truncated`) keeps the
    received prefix for `Range` like any cut (D-092 answer 7); every other TLS failure
    cuts the sink back to its length before the attempt. Reason: conservative; those
    bytes were authenticated but the connection ended in a failure.
  - **Module:** the TLS side of the transfer (`tls_text`, `TlsEnd`, `judge_tls_end`,
    receiving over TLS, the closing wait) is in `spam/src/http_tls.rs`, a child module
    of `http` whose public items are re-exported from `crate::http` (fix round 1; the
    move changed no behaviour).
  - **Trust anchors and clock:** `download::Options::anchors: Option<Rc<TrustAnchors>>`,
    shared by every connection (the library never reads a CA file). The certificate
    time is read from `CLOCK_REALTIME` (new `net::unix_time`) when each TLS connection
    starts, as the library already reads the monotonic clock for its limits. Reason:
    the check uses the time of the handshake, also in a long run, and callers cannot
    pass a stale time.
  - **Time limits:** the connect limit covers the lookup, the TCP connect over all
    addresses and the TLS handshake (`tls-handshake-timeout`), and the idle limit
    applies to the handshake too. Reason: a server that keeps the handshake alive
    (change_cipher_spec records are allowed before its Finished and reset the idle
    timer) is stopped by the connect limit, not only by the total limit.
  - **Errors** (`http::Error`): `NoTrustAnchors`, `Downgrade`, `TlsName`,
    `HandshakeTimeout`, `Tls { error: TlsError, handshake }`; codes `no-trust-anchors`,
    `https-downgrade`, `tls-name`, `tls-handshake-timeout`, `tls-certificate`,
    `tls-truncated`, `tls`. `http::tls_text` words the ones a user can act on:
    "unknown CA … (check the CA file)", "does not match the host name", "has expired",
    "is not yet valid (check the system clock)", "does not support TLS 1.3",
    "ended the TLS connection with the alert NAME (CODE)", the truncation; other
    certificate refusals name sloptls's reason (SHA-1, key size, …).
  - **Build:** the `spam` rlib links the production `sloptls` rlib (`--extern sloptls`,
    found by every spam program through `-L dependency`); never the test-hooks rlib.
    Every spam program already links slopcrypto. Binaries grow only where the HTTPS
    code is reachable: `spam-http-test` 144,840 → 320,904 bytes (with its new `--ca`),
    `spam-unit` 742,608 → 778,760, `spam-fuzz` 591,608 → 596,048; `spam` 524,312 →
    524,464 and the other spam programs within ±4,100 bytes (no command uses the
    download library yet); the new `spam-https-test` is 370,808 bytes and its UBSan
    twin 391,768. Every binary passes the ELF audit with no new finding.
  - **Memory and descriptors:** one socket per transfer and nothing else (TLS adds no
    descriptor): at most 5 sockets with 5 transfers. Per TLS connection at most about
    0.6 MiB: the client's handshake buffer (at most 524,332 bytes, a Certificate of 8
    certificates of 64 KiB; its capacity can stay allocated after the handshake), its
    record input and scratch buffers (2 × 16,645), decrypted data (one record,
    16,385), queued output (the request and alerts, under 5 KiB), the transport's
    pending bytes (at most one `recv`, 16,384) and about 1.4 KiB of state; with 5
    transfers at most about 3.1 MiB, plus the shared 32 KiB receive buffer and the
    caller's trust anchors (at most the 4 MiB file limit of sloptls).
  - **Secrets and resources:** dropping a `TlsStream` queues close_notify (or
    user_canceled during the handshake), sends what the socket takes without blocking,
    closes the socket and drops the client, which wipes its buffers and keys; the
    transfer drops its stream on every path (completion, failure, redirect, restart).
    A failing kernel random source is `TlsError::Random`: a final, local error.
- **Owners' answers of 2026-12-07 to the open questions** (relayed by the project
  member who forwards the owners' decisions; costs from the independent review of PR
  #127):
  1. and 9. A refused server certificate, on a mirror or on a server a mirror
     redirects to: **changed: only that mirror fails; the next one is tried** (was:
     the whole download stops). The refusal is still never transient: it is not
     retried on that server for that file, it is never relabelled as a socket error
     (see the fixes below), and it is what the report names for that mirror; when
     every mirror fails, each mirror's own reason is listed. Implemented:
     `Error::is_final` no longer includes `TlsError::Certificate`. *Not covered by the
     answer, kept as for every other permanent per-mirror failure (404, a refused
     redirect): for the next file of the same run the mirror is tried again; there is
     no memory of bad mirrors across jobs.* Cost of the old behaviour, for the record:
     an attacker on the path to one mirror, or one expired certificate, blocked every
     mirror.
  2. A mirror list that mixes `http://` and `https://`: **refused (as built).** Cost:
     no `http://` fallback next to `https://` mirrors. Pinned by loopback "a mirror
     list mixing http:// and https:// is refused".
  3. A redirect from `https://` to `http://`: **refused (as built)**, a mirror
     failure, on every hop. Cost: mirrors that redirect to plain-HTTP CDNs fail.
     Pinned by loopback "redirect https -> http" and the two-hop cases.
  4. `Range` resume across an `https://` and an `http://` attempt: **kept (as
     built)**: allowed; size and SHA-256 decide.
  5. `https://` without trust anchors: **kept (as built)**: refused before any
     connection. Pinned by loopback "https without trust anchors: refused before any
     connection" and "… redirect … the target saw no connection".
  6. A fatal TLS error after a complete response: **kept (as built)**: that attempt
     fails. Cost: the next attempt starts from byte 0. Pinned by loopback "a damaged
     record after a complete response" and the fuzz GarbageAfter cases.
  7. Connection reuse and session resumption: **kept (as built)**: none; every file
     uses a fresh connection and a full handshake.
  8. What the user sees for each alert (the alert's RFC name and number): not part
     of the answers; still open, implemented as described.
- **Fix round 2 (the maintainer's two P2 findings of 2026-12-07)**, each with a test
  committed before its fix that failed on `75fc1d5`:
  - *The connect limit on the ready path.* `download::run` handles a ready descriptor
    before an expired deadline, and `on_ready` checked only the total limit, so a
    server that keeps the handshake's socket readable (for example with
    change_cipher_spec records, which the TLS client drops without a count before the
    server's Finished) outlived the connect limit. Now `on_ready` ends the attempt
    with `ConnectTimeout` (TCP connect) or `HandshakeTimeout` once the connect limit
    has passed. Tests: the seam harness reports readiness at the limit
    (deterministic; failed before with `Ok`), and the loopback CCS flood (ended at
    2.26 s before, at 1.51 s now with a 1.5 s limit; tolerance 0.5 s for one receive
    step and process start-up under emulation). The deadlines audited, one row each:
    | Deadline | Before | Now |
    |---|---|---|
    | connect limit, handshake, ready socket | timer path only | both paths |
    | connect limit, TCP connect, ready socket | timer path only (a connect completes in one readiness event, so it could only be late, never prolonged) | both paths |
    | handshake write side (server never reads) | the ClientHello and Finished (< 1 KiB) never fill the send buffer; if they did, POLLOUT is not ready and the timer path runs | both paths |
    | after a HelloRetryRequest | same phase as the handshake | both paths |
    | idle limit while sending or receiving, plain and TLS | "no byte for idle_ms" (D-092): a ready socket brings bytes, so it is right that it resets the limit | unchanged |
    | total limit, every phase, plain and TLS | both paths | unchanged |
    | closing wait after a complete response | both paths (`closing_step` checks it first) | unchanged |
  - *A certificate failure must survive a failed alert.* After the TLS client refused
    the certificate, `TlsStream::handshake` flushed the queued alert with `?`; a reset
    from the server turned the refusal into `Error::Io`. Now the TLS failure the
    client recorded wins over every socket error of the same step, and sending the
    alert is best effort; the same ordering now holds when receiving (a step's socket
    error is reported only after what the client already holds was read) and in the
    closing wait (a fatal alert or failed record received before the error wins).
    Tests: a fake socket whose send fails after the ClientHello (unit; failed before
    with `Io(32)`), and a server that sends its certificate and resets at once, for
    each certificate class reported differently (expired, wrong name, unknown issuer,
    bad signature; loopback; failed before with `io:104`). The other places where a
    later socket error could replace an earlier, more specific error: other handshake
    failures and a fatal alert received during the handshake (same path, fixed); a
    fatal alert or `Truncated` while receiving (read before the socket error, fixed);
    errors while sending close_notify (best effort, fixed); a fatal alert the server
    sent just before resetting while the request is being written: still `io`, since
    nothing reads it before the write fails (a mirror failure either way; a point for
    the owners below); dropping a stream (errors ignored).
  - *`KeyExhausted` while receiving* (new in the TLS client: 2^24 records under one
    AES-128-GCM key): `read` returns `TlsError::Fatal(Reason::KeyExhausted)`, which
    the transfer reports as `tls` ("the connection's key usage limit was reached",
    internal_error sent): a mirror failure that keeps nothing, so the next mirror
    starts again from the attempt's start. Reachable with full records only after
    about 256 GiB, but a server that sends 1-byte records reaches it after 16 MiB of
    body. Not tested at this layer (only the TLS client's test hook can reach it).
- **Points for the owners to confirm** (decided by nobody yet; the code does (a)):
  - The next file of the same run after a refused certificate: (a) the mirror is
    tried again (as for every other per-mirror failure); (b) remembered as bad for
    the run.
  - A fatal alert sent by the server just before a reset, while the request is being
    written: (a) reported as `io`; (b) read what was received and report the alert.
  - `KeyExhausted` while receiving: (a) a failure that keeps nothing; (b) keep the
    authenticated bytes for `Range`, since the server did nothing wrong.
- **A known property of D-092, not of this decision** (recorded after the review): a
  body cut on one mirror and resumed with `Range` from another mirror that serves
  different content is accepted when the caller gives no expected hash
  (`Content::Bounded`): there is no `If-Range` or validator check. On the
  HTTP-repositories branch (`stage8-10b-http-repos`, read at its head on 2026-12-07,
  another agent's work in progress): `HttpRepository` fetches files listed in signed
  metadata with `fetch_listed` (`Content::Known`: size and SHA-256 enforced), and
  `fetch` (`Content::Bounded`) is used for the root and timestamp metadata
  (`repo_trust.rs`, `publish_repo.rs`), whose signatures are verified before use, and
  for archives in `repo_install.rs`, whose length and hash `check_package` checks
  against the signed targets entry. Every job starts with `resume: false`, but within
  one job a cut on one mirror is still resumed from the next (D-092 answer 7), so a
  bounded file can be mixed from two mirrors; the signature or hash check after the
  download refuses it, so mixed content does not reach trusted data.
- **Not implemented:** HTTPS proxies, client certificates, revocation, session
  resumption and keep-alive, pinning, a system CA store, and the `spam repo` commands
  (part 6, D-120).
- **Tests:** `make spam-https-run` (in `make check`): `spam-https-test unit` and its
  UBSan-trap twin (the transport over a fake socket against the scripted TLS server of
  `tests/spam/https-server.rs`, built from `tests/sloptls/tls-proto.rs`), `spam-https-test
  fuzz` (the real `Transfer` over loopback TCP against that server under random
  schedules), and `scripts/tests/spam-https-test.py` (against `openssl s_server` and
  Python's `ssl`); `spam-unit` checks URL parsing, the error classes and every row of
  `judge_tls_end`. The QEMU HTTPS system test belongs to part 6 with the commands.
  Evidence and mutants: STATUS.md and TESTING.md.
- **Consequences:** like all Slopinux crypto, HTTPS has had no independent review and
  is not described as secure or production-ready (AGENTS.md §8a). Part 6 (D-120) calls
  `download::run` with `Options::anchors` read from the repository's `--ca` file.

## D-120 — `https://` repositories in the `spam` commands (Stage 8 #13 part 6)

- **Date:** 2026-12-07 · **Status:** implemented on `stage8-13f-https-repos` (base: PR
  #129's `stage8-10b-http-repos`, D-118; it contains PR #127's `stage8-13e-https-download`,
  D-119, by merge). The owners' decisions below are binding; the choices after them
  are the implementing agent's (Claude Opus 5.5), each open, listed with options at the
  end. (D-110 to D-139 are reserved for Stage 8 #13; this entry is D-120.)
- **Problem:** join the HTTPS download library (D-119) and the repository commands
  (D-118): `spam repo add NAME https://… --ca FILE`, later updates and installs over
  TLS verified against that repository's CA certificates, without TLS ever adding to or
  replacing what is trusted about packages.
- **Owners' decisions and answers in force (2026-12-07, relayed by the project member
  who forwards the owners' decisions):**
  1. The CA file is given as `spam repo add NAME URL --ca FILE` and **stored for that
     repository; later updates and installs use it**. No CA certificates are shipped;
     there is no system trust store and no default.
  2. `https://` with no CA file is refused before any connection.
  3. A repository whose URL and mirrors mix `http://` and `https://` is refused.
  4. A redirect from `https://` to `http://` is refused, on every hop.
  5. A refused certificate fails that mirror only; the next is tried.
  6. Every file uses a fresh connection and a full handshake; a TLS error after an
     already complete response still fails that attempt; a download cut on an `https`
     server may be resumed from another server within D-118's rules (only a file with
     a known SHA-256 is continued on another server).
  7. Mirrors: `--mirror URL`, repeatable, stored with the repository; changed with `repo
     set-mirrors` (D-118).
  8. A server that does not confirm ALPN is accepted; a missing close_notify is an error
     only if the response was not complete by its own stated length (built in #125/#127;
     being re-confirmed; nothing here depends on the opposite).
  9. Repository trust does not change with the transport (D-091, D-114, D-118): name
     and `--root-sha256`, signed metadata, thresholds, rollback and freeze protection,
     expiry, the signed length and SHA-256 of archives, publisher signatures. TLS is
     defence in depth and privacy; no check is skipped because a connection was TLS.
- **Choices (the agent's; reference in SPAM.md "HTTPS repositories"):**
  - **Storage.** `repo add` copies the bytes of the CA file it was given into
    `STATE/repositories/c-<32 hex>.pem` (exclusive create with the scope's file mode
    and owner, synced, no symbolic link followed: the same rules as state files), and
    the list entry's `ca` field (reserved as `null` by D-118's format 3) becomes
    `{"file":"c-…","sha256":"…"}`. Every use reads the copy with the state files'
    checks (single-link regular file of the scope's owner and mode, at most 4 MiB) and
    compares its SHA-256 with the list's. Why: later commands must not depend on the
    original file (answer 1), and a copy bound by its hash cannot change under the
    repository without the change being noticed; no new list format (format 3 already
    has the field, and D-118's version refuses a non-null `ca` as unsupported).
  - **What `repo add` validates.** The `--ca` path under the rules of a trusted `--key`
    file (no symbolic link in the path; every ancestor and the file owned by root or
    the caller and not writable by group or others; a single-link regular file; at most
    4 MiB); then `TrustAnchors::from_pem`: a malformed file (base64, boundaries, a
    private key, no certificate, no usable certificate) is refused with its line; a
    certificate sloptls cannot use is skipped and shown as a warning
    `FILE:LINE: certificate skipped: REASON` (also `ca_skipped` in `--json`); finally
    the first update itself runs over TLS with those certificates. A refused add
    creates nothing.
  - **Later commands.** `repo list`, `search`, `info`, `check` and installs served from
    the cache only check the copy's presence, owner, mode and SHA-256 (no parsing, no
    connection); commands that connect parse it once per repository and command and
    share it with every connection (`Rc<TrustAnchors>`). Skipped certificates are not
    reported again (the copy is byte-identical to what was warned about at `repo add`).
  - **Damage.** A copy that is missing, changed, of another owner or mode, a symbolic
    link, or no longer parses makes the repository *damaged* like a damaged state
    (D-114): it blocks the names it may provide, nothing is fetched from it, `repo list`
    and `search` report it, `check` fails; the message names the file and the remedy
    ("remove the repository and add it again with --ca FILE; the same name and
    --root-sha256 resume its trusted state"). A damaged copy never turns into "no CA".
  - **Removal.** `repo remove` keeps the trusted state as retained (D-118) and deletes
    the CA copy after the commit (checkpoint `repo-ca-removed`); a later `repo add`
    uses only the CA file it is given. A copy no list names (a kill between writing it
    and the commit of `repo add`, or between the commit of `repo remove` and the
    deletion) is removed by `spam check` as a writer and by the next successful update.
  - **Scheme rules at the command line.** `--ca` exactly for an `https://` URL (usage
    error otherwise, also for a local directory); mirrors of the URL's scheme at `repo
    add` and `repo set-mirrors` (answer 3); archive locations are never full URLs
    (D-118 answer), so signed metadata cannot lead an `https://` repository to
    `http://` or to another host. An `https://` host (URL or mirror, at `repo add`, at
    `repo set-mirrors` and in a stored list) must be one `sloptls::ServerName::parse`
    accepts (fix round 1 of PR #130): the URL rules let through names whose last label
    is all digits but which are no dotted IPv4 address (`1.2.3.4.5`, `127.000.000.001`,
    `0x7f.0.0.1`); TLS reads them as IPv4 and refuses them, so they are refused at the
    command line with a usage error naming the host. `http://` keeps D-118's rule (such
    a host is a name for DNS). The reverse (a host TLS accepts and the URL rules refuse,
    e.g. an IPv4-mapped IPv6 address or an IPv6 address without brackets) stays refused.
  - **Installs.** All archives of `http://` repositories share one download run (as in
    D-118); each `https://` repository's archives have a run of their own with that
    repository's CA certificates, one after another; after a run with a failed archive
    no further run starts (D-118 O).
  - **Stored result codes.** `transport:ROLE:net-tls-NAME` and
    `package-transport:net-tls-NAME` with NAME one of `unknown-ca`, `host-name`,
    `expired`, `not-yet-valid`, `ca-expired`, `ca-not-yet-valid` (a certificate of the
    CA file itself), `certificate` (another refusal), `version` (no TLS 1.3),
    `truncated`, `downgrade`, `other`; a handshake timeout is `net-timeout`, a
    failing random source a local I/O error; `net-https` (an `http://` repository
    redirected to `https://`) keeps its code with new words. Messages add the
    library's words for each server (`http::tls_text`, which now tells an expired CA
    of the CA file from an expired server certificate).
  - **Warnings.** A server whose certificate was refused while a later server served
    the file is a warning: `repo add` and `repo update` print `warning: …` lines and
    give `tls_warnings` in `--json`; `install` writes them to standard error as
    `warning: REPOSITORY: …` (not with `--json`, whose output is one document). One
    warning per server and reason per command (fix round 1 of PR #130), however many
    files that server failed; the server is still tried again for each file (answer 6).
  - **Tests' own seam.** The test-only `spam-fault` reads `SPAM_TEST_HOSTS=FILE` (names
    from that file instead of /etc/hosts) so the host suite can use DNS names with
    certificates for them; `spam` itself never reads it.
- **Not supported:** a system trust store or default CA file, revocation, client
  certificates, proxies, connection reuse or session resumption, pinning beyond the
  CA file, changing a repository's CA except by remove and add.
- **Open questions awaiting the owners** (the first option of each is implemented and
  pinned by tests; the agent's recommendation is marked):
  - A. How the CA file is stored: (a) a copy of its bytes in the scope's state, bound to
    the list entry by its SHA-256 (recommended); (b) a reference to the user's path,
    re-read with the `--key` checks at each use.
  - B. Changing the CA of an existing repository (a CA that expires or is replaced):
    (a) only by `repo remove` and `repo add … --ca FILE`, which resumes the trusted
    state; (b) a `repo set-ca NAME --ca FILE` command that replaces the copy and keeps
    everything else (recommended, like `set-mirrors`).
  - C. A system-wide default CA file: (a) none (recommended, the owners' answer 1);
    (b) a scope setting used when `--ca` is not given.
  - D. A re-added repository and the CA: (a) only the CA file the new `repo add` gives
    (recommended); (b) the removed repository's CA kept with its retained state.
  - E. Skipped CA certificates on later commands: (a) silent (warned once at `repo
    add`; the copy cannot change unnoticed) (recommended); (b) warned on every command
    that parses the copy.
  - F. A damaged CA copy and offline commands: (a) the repository is damaged
    everywhere, also for installs from the cache (recommended: one rule for damage);
    (b) only commands that connect refuse it.
  - G. What `repo list` shows: (a) the copy's SHA-256 only (no parsing, no
    attacker-chosen text) (recommended); (b) also each certificate's subject and expiry.
  - H. Refused-certificate warnings of `install --json`: (a) not shown; (b) a
    `warnings` field in the JSON document (recommended).
  - I. Limits of the stored copy: (a) sloptls's 4 MiB and the scope's file mode
    (recommended); (b) a smaller bound.
  - J. What is stored: (a) the file's bytes as given (recommended: the user's file,
    what was validated); (b) only the certificates sloptls accepted, re-encoded.
  - K. (Review of PR #130, R1.) A refused certificate on a failed fetch. Today the
    stored code is the last attempt's class (D-118) and a refusal has no precedence:
    main server refused (unknown CA) and mirror unreachable is stored and shown as
    `transport:root:net-connect`, "the server could not be reached", `tls_warnings`
    empty; the other server order gives `net-tls-unknown-ca`; refused and a 404 gives
    `missing:…`. The certificate failure is only in that `update`'s error text. An
    on-path attacker who drops the mirror chooses what the user sees. Pinned as today
    by the host suite's section `certificate_visibility` (marked as awaiting this
    answer). Options: (a) a certificate refusal outranks transport failures (connect,
    resolve, timeout, connection, status, protocol) in `classify` and `combine`, but
    not "missing", a wrong file or a local error (recommended: small, ~20 lines and
    tests, no list or JSON change, the code no longer depends on mirror order; a 404
    keeps its precedence because the root walk ends on it, so [refused, 404] stays
    `missing:…`, with the refusal in the message); (b) each server's reason stored
    and shown in the row's message and `--json` (a new stored field and list
    handling, encode/parse/fuzz, rows and human text; largest); (c) a separate stored
    and JSON field for the servers refused on a failed fetch (a stored field too; or,
    not stored, only in that update's row, which `repo list` would then not show).
    None of the three changes #129's stored codes for `http://` repositories: their
    fetches never yield a certificate class (an `http://` repository redirected to
    `https://` stops at `net-https` before any connection); (b) and (c) would add an
    empty field to their rows.
- **Evidence:** STATUS.md and TESTING.md (`make spam-https-repo-run`,
  `run-test-spam-https`, the unit and fuzz additions, the mutants).
- **Consequences:** like all Slopinux crypto, the HTTPS path has had no independent
  review and is not described as secure or production-ready (AGENTS.md §8a); package
  trust is exactly that of D-091/D-114/D-118 on every transport.
