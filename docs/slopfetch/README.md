# slopfetch

`slopfetch` is Slopinux's original system-information tool, in the spirit of
neofetch and fastfetch: an ASCII slop-bowl, a column of system facts and optional
ANSI color. It is not a clone of either program: the logo, layout and field
choices are this project's, and it starts no external command.

It is the second test program (after `slophello`) and is packaged and published
through SPAM. The reference below is the complete user-visible behaviour.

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
| `--version` | `slopfetch 0.1.2` |

The default uses color only when stdout is a terminal and `NO_COLOR` is not set.
An unknown option prints a message and the usage to standard error and exits 2.

## Information

| Field | Source |
|---|---|
| OS | `PRETTY_NAME=` or `NAME=` from `/etc/os-release` or `/usr/lib/os-release`; without one, `Slopinux (<uname.sysname>)` |
| Host | `uname().nodename` |
| Kernel | `uname().release` |
| Uptime | the seconds in `/proc/uptime`, as days/hours/minutes |
| Packages | the number of SHA-256-named entries in `/var/lib/spam/store`, else `$HOME/.local/share/spam/store`; `n/a` if neither exists. These are store objects (one per package archive), not distinct names |
| Shell | `$SHELL`, then the passwd entry, then `/bin/slopsh` |
| User | the passwd name of `getuid()`, then `$USER`, then the numeric uid |
| Memory | `MemTotal:` and `MemAvailable:` (or `MemFree:`) from `/proc/meminfo` |
| CPU | `model name`, `Processor` or `Hardware` from `/proc/cpuinfo`; otherwise `<machine> CPU` |
| Disk | `statfs("/")`: used and total space, and the percentage |
| Terminal | `$TERM`, then `tty` or `unknown` |

Every read is bounded; a missing or malformed file makes its field `n/a` or
`unknown`, never an error. Control bytes from a file or the environment are
replaced with `?`, so a hostile `TERM`, host name or os-release value cannot send
a terminal escape through the fetch output. `SLOPFETCH_SPAM_STORE` overrides the
store path used for the package count (tests use it); it is not needed in normal
use.

## Build and tests

```sh
make slopfetch          # build and audit
make slopfetch-test     # host suite: 42 checks
make analyze            # C and Rust analysis, including this component
```

The host suite covers `--help`, `--version`, an unknown option, plain/color
output, `NO_COLOR`, `--no-logo`, the last color flag winning, every label, the
logo, a known package count, an absent store, bounded line lengths and the
absence of escape bytes in plain output. The binary is static and passes the ELF
audit; it is linked with `-nostdlib` against sloplibc and has no `PT_INTERP` or
`DT_NEEDED`.

## Published package

The live test repository `main` at `https://spam.piwo.ovh` now carries:

| Field | Value |
|---|---|
| Package | `slopfetch` 0.1.2, `x86_64` (0.1.0 and 0.1.1 remain as earlier builds; 0.1.2 is the default) |
| Archive SHA-256 | `c41a025855e8238a640224188d3c876a4925445c922be6b9080866e184f2f9b9` |
| Repository root SHA-256 | `3f787ea82c732012deffe4aba8425709f19231c2b957defa76821b8ef04cd6fb` |
| Targets/snapshot/timestamp | version 5, expiring 2027-12-31 |
| Key | the existing test `packages` key; `hello` 1.0.0 remains published |

Install it with the live repository's CA copy:

```sh
cp -L /etc/ssl/certs/GTS_Root_R4.pem ~/gts-root-r4.pem
chmod 0444 ~/gts-root-r4.pem
spam repo add main https://spam.piwo.ovh \
    --root-sha256 3f787ea82c732012deffe4aba8425709f19231c2b957defa76821b8ef04cd6fb \
    --ca ~/gts-root-r4.pem
spam update
spam install slopfetch
slopfetch
```

In the system scope use `spam --system` as root; the program is installed at
`/var/lib/spam/profiles/default/current/tree/bin/slopfetch` and the login `PATH`
includes it. The live `hello` 1.0.0 package is unchanged.

## Limits

- Linux `/proc` and `statfs` only; no BSD/macOS support.
- The package count is store objects, not names or versions; it does not parse
  the SPAM database.
- No GPU, resolution, window manager, theme, JSON output or remote fetch.
- The default values (OS, memory, disk, host) are those of the running system,
  not a snapshot of the package's build host.
- This is test infrastructure: Slopinux crypto has had no independent review; do
  not treat the live repository as a production trust root.
