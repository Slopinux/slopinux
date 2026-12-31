# Slopinux — goals and vision

## What we are building

A complete, bootable x86_64 Linux system where the kernel is stock Linux and every base userspace
program and library is original, AI-written Slopinux code. It should be small, understandable
and honest about what works.

## Goals

**Primary**
- Boot a Linux kernel into Slopinux's own PID 1 in QEMU.
- An original C library (sloplibc) sufficient for all Slopinux C components.
- A usable interactive command-line environment: slopinit, slopsh, slopbox.
- A build system that produces auditable static binaries and a bootable image from one command.

**Secondary**
- Users, groups, permissions, logging, configuration and service management.
- A VGA text console beside the serial console, and later a small framebuffer
  graphics layer (colours, shapes, bitmaps) with original fonts (D-123).
- A package manager, SPAM (`spam`, [docs/spam/README.md](https://github.com/Slopinux/spam/blob/main/docs/spam/README.md)), with signed, verified `.slpkg`
  packages, per-user and system installs, multiple versions and repositories.
- Networking: interface and address configuration, routes, DNS, diagnostics.

**Long-term**
- Bootable ISO and an installer; running on real x86_64 hardware.
- An original Slopinux compiler, so packages can be built from source on Slopinux
  itself, is the last item of Stage 8 (D-064). Until then the compiler is a build-time
  tool.

## Non-negotiable requirements

- Kernel is the only pre-existing system component in the default installation
  (AGENTS.md §3). The native Rust toolchain is planned as an optional SPAM
  package only (D-167).
- All base userspace code is AI-written, implemented from specifications, not ported from other projects.
- Every claim about the system is backed by a test that was actually run.

## Forbidden approaches

- Basing on or assembling from an existing distribution (Debian, Arch, Alpine, …).
- Using or bundling any existing libc, BusyBox/toybox, GNU userland, existing shell, init,
  package manager, crypto library or other third-party runtime library outside D-167.
- Copying or transliterating source from other projects.
- Inventing cryptographic algorithms. Slopinux implements established standards only.

## The finished system

- **Boot:** firmware → bootloader (existing, outside userspace) → Linux → slopinit as PID 1 →
  early setup (`/proc`, `/sys`, `/dev`, `/run`) → services → login or slopsh.
- **Command line:** slopsh with Unix pipes, structured pipelines, redirection, job
  control, history, and scripts;
  slopbox providing the familiar core commands, each as a standalone binary or via a
  multi-call `slopbox` binary.
- **System management:** slopinit supervises services described in plain config files;
  sloplog collects logs; users and groups are managed by Slopinux tools.
- **Packages:** SPAM installs, removes and upgrades `.slpkg` packages with dependency
  resolution, file ownership tracking and signature verification via slopcrypto, for
  one user or the whole system, with several versions side by side. Slopinux is a rolling
  release: an installed system follows the `core` repository, and an ISO is only a starting
  point (D-284).
- **Networking:** slopnet configures interfaces, addresses and routes through kernel
  netlink, resolves DNS, and offers basic diagnostics.

## Components

| Component | Purpose | Notes |
|---|---|---|
| sloplibc | Syscall layer, memory, strings, stdio, malloc, env, errno, time, ctype, maths (exact basics; transcendental functions in three types, D-018) | Clearly marks implemented / partial / unsupported functions. No claim of POSIX/ISO C compliance without tests. |
| slopinit | PID 1 | Mounts, env, service supervision, control socket, orphan reaping, signals, shutdown/reboot |
| sloplog | Journal | `sloplogd` persistent checksummed files under `/var/log/slop/`, rotating with `keep_files`, plus the `sloplog` query client and credential-checked `/dev/log` (D-048) |
| slopbox | Core utilities | Implemented: ls cat echo printf cp mv rm mkdir rmdir pwd touch chmod chown ln readlink stat head tail wc uname date env id whoami find grep sort ps kill df mount umount dmesg strings xxd hexdump base64 tee cut seq uniq sync clear. Narrow command subsets are recorded in D-022 and D-198. |
| [slopsh](https://github.com/Slopinux/slopsh/blob/main/docs/slopsh/README.md) | Shell | Unix and structured pipelines, redirection, environment, jobs, builtins, history, signals, scripts |
| [SPAM](https://github.com/Slopinux/spam/blob/main/docs/spam/README.md) (`spam`) | Package manager | `.slpkg` format, metadata, versions, dependencies, profiles, repositories, building, transactions; Rust (D-065) |
| slopcrypto | Crypto | SHA-256/HMAC/PBKDF2 for login in Stage 6 #5a; signatures (e.g. Ed25519), kernel randomness (`getrandom`) and package verification in Stage 8 |
| slopnet | Networking tools | Uses kernel interfaces (netlink, sockets) |
| slopuser | Users, groups and login | `slopuser` account tool (Stage 6 #3); `getty`, `login`, `passwd` in #5b |
| slopgfx | Framebuffer graphics | `info`/`clear`/`image`/`text`/`demo`, 32 bpp colours, fills, rectangles, lines, bounded P6 PPM blits and an original 5x7 bitmap font on `/dev/fb0` (D-126–D-128); image scaling, input and a GUI are later |
| Later | slopservice, slopconf, slopinstaller, slopupdate, sloptest | Only after the core is working |

Package downloads work over a local directory, then plain HTTP, then HTTPS with an
original TLS implementation, all inside Stage 8 (D-064). Authenticity always comes from
signatures, never from the transport.

## Measurable success criteria

1. `make run` boots to a slopsh prompt in QEMU, with every binary in the image passing
   the ELF audit (static, no interpreter, no dynamic dependencies).
2. All slopbox commands listed above pass their test suites inside the booted system.
3. SPAM installs and removes a signed package inside the booted system, and refuses a
   tampered one.
4. The system reaches a working network configuration in QEMU using only slopnet.
