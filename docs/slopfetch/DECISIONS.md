# slopfetch decisions

## D-148 — slopfetch: an original system-information tool

- **Date:** 2026-12-13 · **Status:** implemented on `slopfetch`; the exact field
  set is the agent's choice, awaiting the owners' confirmation.
- **Problem:** Slopinux needed a second test program that is installable through
  SPAM and exercises real system information, after `slophello`. neofetch and
  fastfetch are the obvious references, but the project may not copy their code
  or art and must not depend on external commands or runtime libraries.
- **Choice:** a C17 freestanding program (`slopfetch/main.c`, `info.c`, `info.h`,
  `logo.h`) linked against sloplibc with `-nostdlib`:
  - an original ASCII slop-bowl and the word `SLOPINUX`;
  - eleven bounded fields: OS, Host, Kernel, Uptime, Packages, Shell, User,
    Memory, CPU, Disk, Terminal;
  - reads `/etc/os-release`, `/proc/uptime`, `/proc/meminfo`, `/proc/cpuinfo`,
    `uname(2)`, `statfs("/")`, `getpwuid`, `getenv` and directory entries only;
  - color is automatic on a terminal, `--color` forces it, `--no-color` and
    `NO_COLOR` disable it; `--no-logo` prints only the fields;
  - `--help`, `-h` and `--version`; an unknown option exits 2;
  - `SLOPFETCH_SPAM_STORE` overrides the store used for the package count (a
    test seam; the default is `/var/lib/spam/store`, then the user store).
- **Alternatives:** write it in Rust (SPAM is Rust, but this program needs no
  allocator, parser or ownership; C is the project default); a shell script
  (would need external commands and would not be a static audited ELF); a close
  neofetch/fastfetch clone (copying art and code is forbidden and unnecessary); a
  JSON mode (not needed for a test tool and another parser to test).
- **Why:** the program is small, static, auditable, starts no command, opens no
  socket and can be packaged as one file. Bounded reads mean a hostile or
  truncated `/proc` file cannot overrun a buffer or turn a missing field into an
  error; control bytes from a file or the environment are replaced with `?`
  before printing. The package is built with the same `spam package` path as any
  other Slopinux package.
- **Limits and agent's choices:** the package count is store objects (one per
  archive), not distinct names or versions; the OS fallback is
  `Slopinux (<sysname>)` when no os-release exists; the logo is fixed; there is
  no GPU, resolution, JSON, remote fetch or non-Linux support. These are listed
  in `docs/slopfetch/README.md`.
- **Tests:** `make slopfetch-test` passes 42 checks (flags, labels, logo, color
  modes, `NO_COLOR`, package count, missing store, bounded lines, sanitized control bytes and no
  escape in plain output); `make analyze` passes over 235 C sources; the binary passes the
  ELF audit. The live repository installs `slopfetch` 0.1.2 on the host and in a
  QEMU Slopinux system (0.1.0 and 0.1.1 remain published as earlier builds); the QEMU root and `alice` both ran it over the live HTTPS
  repository, and `/var/lib/spam` reported two installed packages.
- **Owner question:** is a store-object count the wanted `Packages` field, or
  should it count installed names/versions from the SPAM database (which needs a
  database reader in this component)? The current choice avoids duplicating
  SPAM's parser and is documented.
