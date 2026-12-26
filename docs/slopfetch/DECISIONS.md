# slopfetch decisions

`slopfetch` has [its own repository](https://github.com/Slopinux/slopfetch) (D-268). New decisions
about it are made there, in its `docs/slopfetch/DECISIONS.md`. This file stays because the
[index](../DECISIONS.md) names D-148; the files that it mentions are in that repository.

## D-148 — slopfetch: an original system-information tool

- **Date:** 2026-12-13 · **Status:** implemented on `slopfetch`; review
  corrections 2026-12-16. The exact field set is the agent's choice, awaiting the
  owners' confirmation.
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
  - color is automatic on a terminal, `--color` forces it, `--no-color` and a
    non-empty `NO_COLOR` disable it (empty `NO_COLOR` keeps color); `--no-logo`
    prints only the fields;
  - `--help`, `-h` and `--version`; an unknown option exits 2;
  - `SLOPFETCH_SPAM_STORE` overrides the store used for the package count and
    `SLOPFETCH_OS_RELEASE` overrides the os-release file (test seams; the
    defaults are `/var/lib/spam/store` then the user store, and
    `/etc/os-release` then `/usr/lib/os-release`); os-release values are trimmed
    before quotes are stripped, and an empty `PRETTY_NAME` falls through to
    `NAME`.
- **Alternatives:** write it in Rust (SPAM is Rust, but this program needs no
  allocator, parser or ownership; C is the project default); a shell script
  (would need external commands and would not be a static audited ELF); a close
  neofetch/fastfetch clone (copying art and code is forbidden and unnecessary); a
  JSON mode (not needed for a test tool and another parser to test).
- **Why:** the program is small, static, auditable, starts no command, opens no
  socket and can be packaged as one file. Bounded reads mean a hostile or
  truncated `/proc` file cannot overrun a buffer or turn a missing field into an
  error; every byte outside printable ASCII (`0x20`–`0x7e`), not only control
  bytes, is replaced with `?` before printing (non-ASCII UTF-8 names show as `?`
  per byte). The package is built with the same `spam package` path as any other
  Slopinux package.
- **Limits and agent's choices:** the package count is every SHA-256-named store
  object (one per archive), not distinct names, versions or installed packages:
  store objects are never removed by `spam clean`, build dependencies are stored
  there too, an upgrade adds one and a removal subtracts nothing. The OS fallback
  is `Slopinux (<sysname>)` when no os-release exists; the logo is fixed; there
  is no GPU, resolution, JSON, remote fetch or non-Linux support. The published
  0.1.2 archive was built outside this tree with `spam package` and the live test
  `packages` key, which are not committed, so it cannot be rebuilt byte-for-byte
  from the tree alone. These are listed in `docs/slopfetch/README.md`.
- **Tests:** `make slopfetch-test` passes 47 checks (flags, labels, logo, pipe
  default, pseudo-terminal default color, `NO_COLOR=1`, empty `NO_COLOR`,
  package count with wrong-length/uppercase-hex negatives, missing store,
  os-release whitespace trimming and empty `PRETTY_NAME` fallback, non-ASCII
  sanitization, bounded lines, sanitized control bytes and no escape in plain
  output); `make analyze` passes over 235 C sources; the binary passes the ELF
  audit. The live repository installs `slopfetch` 0.1.2 on the host and in an ad
  hoc QEMU Slopinux system image (not committed, so not a committed suite;
  `slopfetch` is UNIT-TESTED) (0.1.0 and 0.1.1 remain published as earlier
  builds); the QEMU root and `alice` both ran it over the live HTTPS repository,
  and `/var/lib/spam` reported two installed packages.
- **Owner question:** is a store-object count the wanted `Packages` field, or
  should it count installed names/versions from the SPAM database (which needs a
  database reader in this component)? The current count includes unreferenced
  objects and build-dependency objects, never falls on removal and rises on an
  upgrade; should the owners prefer the current generation's installed packages
  instead? The current choice avoids duplicating SPAM's parser and is documented.
