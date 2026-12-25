# slopfetch

`slopfetch` is Slopinux's original system-information tool, in the spirit of
neofetch and fastfetch: an ASCII slop-bowl, a column of system facts and optional
ANSI color. It is not a clone of either program: the logo, layout and field
choices are this project's, and it starts no external command.

It is the second test program (after `slophello`). See
[Package availability](#package-availability) for its SPAM status.

## Usage

```sh
slopfetch [--color|--no-color] [--no-logo] [--help] [--version]
```

| Option | Effect |
|---|---|
| `--color` | use ANSI colors even when stdout is not a terminal (for pagers and screenshots) |
| `--no-color` | never emit ANSI escapes (stable for tests and scripts) |
| `--no-logo` | print only the information lines |
| `--help`, `-h` | usage |
| `--version` | `slopfetch` and the version |

The default uses color only when stdout is a terminal and `NO_COLOR` is unset or
empty (the NO_COLOR convention disables color only for a non-empty value). An
unknown option prints a message and the usage to standard error and exits 2.

## Information

| Field | Source |
|---|---|
| OS | `PRETTY_NAME=` or `NAME=` from `/etc/os-release` or `/usr/lib/os-release`; without one, `Slopinux (<uname.sysname>)` |
| Host | `uname().nodename` |
| Kernel | `uname().release` |
| Uptime | the seconds in `/proc/uptime`, as days/hours/minutes |
| Packages | the number of SHA-256-named entries in `/var/lib/spam/store`, else `$HOME/.local/share/spam/store`; `n/a` if neither exists. This counts store objects (one per package archive), not installed names or versions: store objects are never removed by `spam clean`, build dependencies are stored there too, an upgrade adds one and a removal subtracts nothing |
| Shell | `$SHELL`, then the passwd entry, then `/bin/slopsh` |
| User | the passwd name of `getuid()`, then `$USER`, then the numeric uid |
| Memory | `MemTotal:` and `MemAvailable:` (or `MemFree:`) from `/proc/meminfo` |
| CPU | `model name`, `Processor` or `Hardware` from `/proc/cpuinfo`; otherwise `<machine> CPU` |
| Disk | `statfs("/")`: used and total space, and the percentage |
| Terminal | `$TERM`, then `tty` or `unknown` |

Every read is bounded; a missing or malformed file makes its field `n/a` or
`unknown`, never an error. Every byte outside printable ASCII (`0x20`–`0x7e`)
from a file or the environment, not only control bytes, is replaced with `?`, so
a hostile `TERM`, host name or os-release value cannot send a terminal escape
through the fetch output; non-ASCII UTF-8 names therefore show as `?` per byte.
`SLOPFETCH_SPAM_STORE` overrides the store path used for the package count and
`SLOPFETCH_OS_RELEASE` overrides the os-release file read for the OS field (tests
use them); neither is needed in normal use. os-release values are trimmed of
trailing whitespace before quotes are stripped, and an empty `PRETTY_NAME` falls
through to `NAME`.

## Build and tests

```sh
make slopfetch          # build and audit
make slopfetch-test     # host suite: 47 checks
make analyze            # static analysis
```

`tests/slopfetch/boot.sl` runs it in Slopinux in QEMU: with `make run-test-sdk` in
`Slopinux/slopinux`, with `make run-tests` in slopfetch's own repository. The move there is
described in [DECENTRALIZATION.md](../DECENTRALIZATION.md#moving-a-component).

The host suite covers `--help`, `--version`, an unknown option, plain/color
output, a pipe defaulting to no color, pseudo-terminal default color,
`NO_COLOR=1`, empty `NO_COLOR`, `--no-logo`, the last color flag winning, every
label, the logo, a known package count with wrong-length and uppercase-hex
negatives, an absent store, os-release trimming and empty `PRETTY_NAME`
fallback, non-ASCII sanitization, bounded line lengths and the absence of escape
bytes in plain output. The binary is static and passes the ELF audit; it is
linked with `-nostdlib` against sloplibc and has no `PT_INTERP` or `DT_NEEDED`.

## Package availability

As of 2026-12-22, none of the [current SPAM channels](../spam/LIVE-REPO.md)
(`core`, `extra`, `community`, `dev`) lists `slopfetch`. To build it from this
tree, see [Build and tests](#build-and-tests). The next release is 0.1.3, from slopfetch's own
repository, first in `dev` and later in `extra`. It is only a SPAM package: no Slopinux image
contains it (D-268).

### Historical package on `main`

The `main` test repository and its archives were retired on 2026-12-20.
These details identify the old release. Do not use this root fingerprint
for any current channel.

| Field | Value |
|---|---|
| Package | `slopfetch` 0.1.2, `x86_64` (default; earlier builds: 0.1.0 and 0.1.1) |
| Archive SHA-256 | `c41a025855e8238a640224188d3c876a4925445c922be6b9080866e184f2f9b9` |
| Repository root SHA-256 | `3f787ea82c732012deffe4aba8425709f19231c2b957defa76821b8ef04cd6fb` |
| Targets/snapshot/timestamp | version 5, expiring 2027-12-31 |
| Key | test `packages` key |

Packaging was done outside this tree with
`spam package STAGING --sign-key packages --output OUT`, where
`STAGING/package.toml` is the package metadata and
`STAGING/payload/bin/slopfetch` is `build/bin/slopfetch`; the old test `packages`
key and the staging tree are not committed, so the 0.1.2 archive cannot be
rebuilt byte-for-byte from this repository alone.

## Limits

- Linux `/proc` and `statfs` only; no BSD/macOS support.
- The package count is store objects, not names or versions; it does not parse
  the SPAM database. It includes unreferenced objects left by removals and
  build-dependency objects, never decreases on removal and increases on upgrade;
  whether to count the current generation's installed packages instead is
  D-148's open owner question.
- No GPU, resolution, window manager, theme, JSON output or remote fetch.
- The default values (OS, memory, disk, host) are those of the running system,
  not a snapshot of the package's build host.
- This is test infrastructure: Slopinux crypto has had no independent review; do
  not treat the test repositories as production trust roots.
