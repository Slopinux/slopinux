# sloppkg and the `.slpkg` format

Reference for the Slopinux package manager (Stage 8, D-060, D-062). This file is the
specification: the C implementation (`sloppkg/`) and the Python reference builder
(`scripts/slpkg.py`) both follow it, and the tests check that they agree byte for byte.

## 1. Package file layout (format 1)

All integers are little-endian. Offsets are in bytes.

| Offset | Size | Field |
|---|---|---|
| 0 | 8 | magic `SLPKG01\n` (`53 4c 50 4b 47 30 31 0a`) |
| 8 | 4 | manifest length `M`, 1 ≤ M ≤ 1,048,576 |
| 12 | 32 | Ed25519 public key of the signer |
| 44 | 64 | Ed25519 signature |
| 108 | M | manifest (§2) |
| 108 + M | P | payload: the contents of every `file` and `config` entry, in manifest order, with nothing between them |

The signature (RFC 8032 Ed25519, D-061) covers bytes 0–11 followed by the manifest:
`sign(magic ‖ M ‖ manifest)`. The payload is covered by the SHA-256 of each file in the
manifest. The file ends exactly at `108 + M + P`, where P is the sum of the entry sizes;
a shorter file is *truncated* and a longer one has *trailing data*. Both are refused.

Order of checks. A reader checks the magic and the length, then that the signer's key is
one of the trusted keys (§5), then the signature, and only then parses the manifest.
Payload bytes are hashed while they are read and a file is never placed before its hash
matched. The manifest parser still treats signed input as hostile: a signing key can leak.

## 2. Manifest

ASCII text. Every line ends with `\n`; there are no blank lines, no `\r`, no tabs and no
bytes outside 0x20–0x7e. The manifest is in **canonical form**, and a reader refuses any
other form, so one package content has exactly one byte representation.

```
format = 1
name = hello
version = 1.2-1
arch = x86_64
summary = Prints a greeting
depends = slopbase >= 1.0
conflicts = oldhello
dir 0755 0 0 bin
file 0755 0 0 18432 3f0c…(64 hex) bin/hello
dir 0755 0 0 etc
config 0644 0 0 12 9a1b…(64 hex) etc/hello.conf
```

Header, in this order, each exactly `key = value` with one space on each side of `=`:

| Key | Count | Value |
|---|---|---|
| `format` | 1 | `1` |
| `name` | 1 | a package name (§3) |
| `version` | 1 | a version (§4) |
| `arch` | 1 | `x86_64` or `noarch` |
| `summary` | 1 | 1–200 bytes, printable, no leading or trailing space |
| `depends` | 0–256 | a relation (§4); sorted bytewise, no duplicates |
| `conflicts` | 0–256 | a relation (§4); sorted bytewise, no duplicates |

Entries follow the header, sorted bytewise by path, every path at most once:

| Line | Meaning |
|---|---|
| `dir MODE UID GID PATH` | a directory |
| `file MODE UID GID SIZE SHA256 PATH` | a regular file |
| `config MODE UID GID SIZE SHA256 PATH` | a regular file the administrator may edit; kept on upgrade and removal when modified (§7) |

- `MODE` is four octal digits from `0000` to `0777`. Set-user-ID, set-group-ID and sticky
  bits are refused in format 1; a setuid package needs a new decision.
- `UID`, `GID` and `SIZE` are decimal without leading zeros (`0` itself is allowed).
  `UID` and `GID` are at most 65,535; `SIZE` is at most 268,435,456 (256 MiB) and the
  sum of all sizes at most 1 GiB.
- `SHA256` is 64 lowercase hex digits.
- At most 65,536 entries.
- Every parent directory of an entry is itself a `dir` entry of the same package.
  Symlinks, devices, FIFOs and sockets cannot be packaged in format 1.

Paths are relative to the installation root:

- 1–1,024 bytes; components separated by single `/`; no leading or trailing `/`;
- each component 1–255 bytes of `A–Z a–z 0–9 . _ + @ -`, and neither `.` nor `..`;
- no component contains `.slpkg` (reserved for sloppkg's temporary and `.slpkgnew` files);
- not `var/lib/slop/pkg` or anything below it (the package database, §6).

## 3. Names

A package name is 1–64 bytes of `a–z 0–9 + . _ -`, starting with a letter or digit.

## 4. Versions and relations

A version is 1–64 bytes of `0–9 a–z A–Z . + ~ -` that starts with a digit. It is read as a
sequence of tokens: a run of digits, a run of letters, or one of the separators
`.` `+` `-` `~`. A digit run longer than one digit must not start with `0`, so two
versions are equal exactly when their strings are equal.

Two versions are compared token by token from the left; the first difference decides:

1. Each position holds a token or the end of the string. Classes rank
   `~` < end < `-` < `+` < `.` < letters < digits.
2. Two tokens of a different class compare by that rank.
3. Two digit runs compare as numbers: the longer run is larger; equal lengths compare
   bytewise.
4. Two letter runs compare bytewise (`A` < `Z` < `a`), a shorter run that is a prefix of
   the other being smaller.

So `1.0~rc1 < 1.0 < 1.0-1 < 1.0+b < 1.0.1 < 1.0a < 1.1 < 1.10`.

A relation is `NAME` or `NAME OP VERSION` with one space on each side of `OP`, and `OP`
one of `=` `<` `<=` `>` `>=`. `depends = a >= 2` means a version of `a` satisfying
`>= 2` must be installed; `conflicts = b < 3` means no version of `b` below 3 may be.

## 5. Keys

- A secret key file holds the 32-byte Ed25519 seed as 64 lowercase hex digits and `\n`
  (65 bytes); `sloppkg keygen` creates it with mode 0600 and `O_EXCL`.
- A public key file holds the 32-byte public key the same way.
- Trusted keys are the `*.pub` files in `/etc/slop/pkg/keys/` (below `--root`). The
  directory and each key file must be regular, not writable by group or others, and
  owned by root or by the user running sloppkg; anything else is refused, not skipped.
- `tests/sloppkg/keys/test.sec` is a **test key committed to the repository**. It signs
  test packages only. An image that trusts `test.pub` trusts anyone with this repository.

## 6. Commands (Stage 8 #3)

Global option `--root DIR` (default `/`): keys and the package database are read below
`DIR`. Host tests always pass a `--root` under `build/` (AGENTS.md §7).

| Command | Effect |
|---|---|
| `sloppkg keygen SECRET PUBLIC` | create a new key pair from `getrandom` |
| `sloppkg build -k SECRET -o OUT SPEC DIR` | build a package from the spec file `SPEC` and the staging tree `DIR` |
| `sloppkg verify FILE` | check the signature, manifest, sizes and every hash; print `FILE: OK` |
| `sloppkg info FILE` | verify the signature and print the signer and the manifest |
| `sloppkg vercmp A B` | print `<`, `=` or `>` for two versions (§4) |

Exit status 0 on success, 1 on a refused input or failed operation, 2 on a usage error.
Every refusal prints `sloppkg: ` and the reason on standard error.

### Spec file

The input of `build` uses the manifest's `key = value` syntax:

```
name = hello
version = 1.2-1
arch = x86_64
summary = Prints a greeting
depends = slopbase >= 1.0
config = etc/hello.conf
```

`name`, `version`, `arch` and `summary` are required once; `depends`, `conflicts` and
`config` may repeat. The builder walks `DIR`, adds a `dir` entry for every directory and
a `file` entry (or `config`, when listed) for every regular file, takes `MODE` from the
staging tree, sets `UID` and `GID` to 0, sorts everything as §2 requires and signs the
result. Symlinks and special files in `DIR` are refused. Building the same input twice
gives the same bytes: Ed25519 signatures are deterministic and nothing else varies.

## 7. Installation (Stage 8 #4, planned)

Database, ownership, transactions and config-file handling are specified when #4 lands.
