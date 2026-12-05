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
- each component 1–245 bytes (so that `COMPONENT.slpkg-new` fits in 255) of `A–Z a–z 0–9 . _ + @ -`, and neither `.` nor `..`;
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

## 7. Installation (Stage 8 #4)

### Commands

| Command | Effect |
|---|---|
| `sloppkg install FILE...` | install packages that are not installed yet, one transaction each, in the order given |
| `sloppkg upgrade FILE...` | replace installed packages with a newer version |
| `sloppkg remove NAME...` | remove installed packages |
| `sloppkg recover` | complete or roll back an interrupted transaction |
| `sloppkg list` | print `NAME VERSION` for every installed package |
| `sloppkg files NAME` | print the paths of an installed package (directories end in `/`) |
| `sloppkg owner PATH` | print the package that owns `PATH`, or fail |

### Database

Below `ROOT/var/lib/slop/pkg/` (directories 0755, files 0644, owned by root or the user
running sloppkg, never group- or world-writable — checked on every run):

| Path | Contents |
|---|---|
| `lock` | `flock`ed exclusively by every writing command; a second writer fails at once |
| `installed/NAME` | the exact signed manifest of the installed package |
| `created-dirs` | one path per line, sorted: directories sloppkg created |
| `journal` | the plan of the transaction in progress; absent otherwise |
| `cache/` | package files being downloaded (§8); emptied after each run |
| `repos/NAME` | the stored signed index of each repository (§8) |

### Rules

- **Paths are never followed.** Every path is resolved from the root one component at a
  time with `O_NOFOLLOW | O_DIRECTORY`; a symlink anywhere on the way refuses the
  transaction.
- **Ownership.** A file belongs to exactly one package. `install` refuses a path that
  another package owns and a path that exists without an owner. Directories may be
  listed by many packages; an existing directory is shared, never changed.
- **Dependencies.** `install` and `upgrade` refuse a package whose `depends` are not
  met by the installed packages, or whose `conflicts` match an installed package (or
  that an installed package conflicts with). `remove` refuses a package another installed
  package depends on. Repositories and dependency resolution are §8.
- **Upgrade.** Only to a newer version (§4). Files of the old version that the new one
  dropped are removed, directories as below.
- **Config files.** On upgrade, a config file whose content still matches the old
  manifest is replaced; one the administrator changed is kept and the new version is
  written next to it as `PATH.slpkgnew`. On removal a changed config file is kept.
  sloppkg prints a line for every file it keeps. A `.slpkgnew` file is left for the
  administrator to merge; sloppkg never owns or removes it.
- **Directories** are removed when the package being removed or upgraded lists them, no
  other installed package lists them, sloppkg created them (`created-dirs`), and they
  are empty.
- **Ownership and modes.** Files get the manifest's mode. The manifest's uid and gid are
  applied only when sloppkg runs as root; otherwise files belong to the caller (host
  tests).

### Transactions

Each install, upgrade or removal is one transaction:

1. The plan is written to `journal` and `fsync`ed: `mkdir`, `put` (write a file),
   `putnew` (write `PATH.slpkgnew`), `delete`, `rmdir` and `db` lines.
2. New directories are created. Every new file is written to `NAME.slpkg-new` next to
   its target, its SHA-256 checked against the manifest, and `fsync`ed. The new
   database entry and `created-dirs` are staged the same way.
3. A `commit` line is appended to the journal and `fsync`ed.
4. The staged files are renamed into place, dropped files and directories are removed,
   the database entry is renamed into place (or removed), and the journal is deleted.

If sloppkg stops before step 3, the next writing command (or `recover`) rolls the
transaction back: staged files and new directories are removed and the old state is
untouched. If it stops after step 3, the next run completes step 4. Every step of the
roll-forward is idempotent. Read-only commands report a pending journal.

The UBSan test build (`sloppkg-ubsan`) is compiled with a fault-injection hook: with
`SLOPPKG_FAIL_AT=N` it exits after the N-th step. The production binary has no hook.

## 8. Repositories (Stage 8 #5)

### Index file

A repository is a directory (local or served over HTTP, §9) holding `index.slpidx` and
the package files it lists. `index.slpidx` has the layout of §1 with the magic
`SLPIDX1\n`, a text length of 1 to 8,388,608 bytes, the signer's key and the signature
over `magic ‖ length ‖ text`. The text is canonical, like a manifest:

```
format = 1
serial = 7
package = hello 2.0
file = hello-2.0.slpkg 18640 9f2c…(64 hex)
depends = slopbase >= 1.0
package = slopbase 1.0
file = slopbase-1.0.slpkg 9012 47ab…(64 hex)
conflicts = oldbase
```

- `serial` is a decimal without leading zeros, at most 2^63-1.
- Each `package = NAME VERSION` is followed by exactly one `file = FILENAME SIZE SHA256`
  and then its `depends` and `conflicts` lines (each sorted bytewise, no repeats), which
  must equal the package's own manifest.
- Packages are sorted by name (bytewise), then by version (§4); a name and version pair
  appears once. At most 65,536 packages.
- `FILENAME` is 1–245 bytes of `A–Z a–z 0–9 . _ + -`, ends in `.slpkg` and is not `.`
  or `..`; `SIZE` is at most 1 GiB plus 1,048,684 (the largest possible package).

`sloppkg index -k SECRET -s SERIAL -o OUT DIR` builds the index from the `*.slpkg` files
in `DIR` (each must carry a valid signature by its own embedded key);
`scripts/slpkg.py index` is the reference implementation, byte-identical.

### Configuration

`/etc/slop/pkg/repos.conf` (owner and mode checked like the keys) has one repository
per line, in priority order; blank lines and lines starting with `#` are ignored:

```
repo = main file:///srv/repo
repo = net http://10.0.2.2:8080/repo
```

`NAME` is 1–32 bytes of `a–z 0–9 -`. A `file://` URL names an absolute directory; an
`http://` URL is described in §9. Any other line is refused with `repos.conf:LINE`.

### Commands

| Command | Effect |
|---|---|
| `sloppkg update` | fetch, verify and store every repository's index |
| `sloppkg available` | print `NAME VERSION REPO` for every package in the stored indexes |
| `sloppkg install NAME...` | resolve and install packages by name |
| `sloppkg upgrade` | upgrade every installed package that has a newer version |
| `sloppkg upgrade NAME...` | upgrade the named packages |

An argument that contains `/` or ends in `.slpkg` is a package file (§7); anything else
is a package name.

`update` refuses an index with a bad or untrusted signature, an invalid text, or a
`serial` lower than the stored one, and the same serial with a different text (rollback
and replay protection). Stored indexes are kept in `/var/lib/slop/pkg/repos/NAME`.

### Resolution

1. The requested names and, recursively, their `depends` are resolved against the stored
   indexes (the first repository listing a name and version wins). For each name the
   highest version satisfying every relation that names it is chosen. An installed
   package that satisfies all of them is kept; one that does not is refused (upgrade it
   first). There is no backtracking: if a later relation excludes a version already
   chosen, the request is refused naming both relations.
2. Missing packages, unsatisfiable relations, conflicts (between the chosen packages, or
   with installed ones in either direction) and dependency cycles among the packages to
   install are refused before anything is fetched or changed.
3. Every package file is fetched into `/var/lib/slop/pkg/cache/`, and its size and
   SHA-256 are checked against the index. Then its signature is verified, and its name,
   version, `depends` and `conflicts` must equal the index entry.
4. Packages are installed (or upgraded) in dependency order, one transaction each (§7).
   A failure in one stops the run; the packages before it stay installed, each in a
   consistent state.

## 9. HTTP (Stage 8 #6)

`http://HOST[:PORT]/PATH` repositories are fetched with `GET PATH/NAME HTTP/1.1`,
`Host`, `Connection: close` and `Accept-Encoding: identity`. Plain HTTP gives no secrecy
and no authenticity: everything fetched is checked by the index signature and the size
and SHA-256 from the index (§8), so a tampered response is refused exactly as from
`file://`.

- `HOST` is a numeric IPv4 address until the Stage 9 resolver is merged (D-065); `PORT`
  is 1–65535 (default 80).
- The response must be `HTTP/1.0` or `HTTP/1.1` with status 200. The status line and
  headers together are at most 16 KiB and 100 headers; header names are tokens and
  values have no control bytes.
- The body is delimited by `Content-Length` (one, decimal), by `Transfer-Encoding:
  chunked` (the only transfer coding accepted; chunk sizes at most 15 hex digits,
  extensions ignored, trailers bounded), or by the connection closing. A response with
  both `Content-Length` and chunked is refused.
- The body may not exceed the limit the caller gives: the size from the index for a
  package, 8 MiB plus the header for an index. A body that ends early is refused.
- A server that sends nothing for 10 s, while connecting, sending or receiving, is given
  up.
