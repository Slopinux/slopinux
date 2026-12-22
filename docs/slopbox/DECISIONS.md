# slopbox decisions

Decisions that apply only to slopbox. Numbers are shared with every other
decision file; the rules and the index of all decisions are in
[docs/DECISIONS.md](../DECISIONS.md).

---

## D-224 — Symlink-safe cp targets and descriptor-anchored rm recursion

**Date:** 2026-12-20 (#131, #132).

- **cp (review #435, 2026-12-21):** open existing destinations in place.
  For a new name, pin the directory and write an anonymous `O_TMPFILE`.
  `linkat(AT_EMPTY_PATH)` publishes it only after successful copying and
  mode changes. This replaces the original `O_CREAT | O_EXCL` approach:
  no partial file on write failure and no check-then-unlink race. A name
  created concurrently, including a dangling symlink, blocks publication.
  Creating a new file requires filesystem support for anonymous files and
  permission to link the open inode; otherwise fail without publishing it.
  Existing files retain their inode and can be partially overwritten on error.
  Reject non-regular destinations, clear set-ID bits before
  transferring data, and preserve `-p` permissions with mode 01777 (ownership
  is not copied, so set-ID bits are never granted).
- **rm -r:** open the parent and each directory with `O_DIRECTORY | O_NOFOLLOW`
  and verify dev/ino before reading; remove children relative to the open
  directory descriptor (`unlinkat`/`fstatat`) and reject a trailing slash on a
  non-directory rather than following a symlink. A swap during traversal then
  unlinks the link itself and never descends into its target. Ancestors named
  by the caller are resolved by the kernel before the first open (path name
  semantics), but no descendant lookup or removal uses the mutable pathname.
- **Tests:** host `slopbox-test` covers live and dangling destination symlinks,
  set-ID clearing with `cp -p`, trailing-slash directory symlinks and nested
  symlinks; run in regular and UBSan builds.

## D-021 — slopbox is a multi-call binary with a narrow first command set

- **Date:** 2026-12-03 · **Status:** accepted (owner started Stage 4 while Stage 3
  follow-ups remain open).
- **Problem:** Stage 4 needs the utility set from docs/VISION.md, but one binary per
  command would duplicate argument parsing, error formatting and dispatch, and the
  project has no shell yet.
- **Choice:** one `slopbox` binary. `slopbox CMD ARGS...` dispatches; a symlink named
  `CMD` pointing at `slopbox` invokes the same command. Each command is a separate
  source file returning an SSI exit code; shared helpers live in `slopbox/common.c`.
  **2026-12-17 (#288):** finish stdout at dispatch, including help paths. Check
  both the final flush and sticky stream errors, since an earlier line flush
  can already have discarded the buffer. Report one write error per invocation
  and preserve command-specific failures such as grep's status 2.
  The first increment implemented:
  - filesystem: `ls mkdir rmdir rm cp mv ln readlink stat touch chmod chown`
  - text: `echo cat head tail wc printf`
  - system information: `uname env date id whoami`
  Stage 4 #5 added the remaining VISION commands (`find grep sort ps kill df mount
  umount dmesg`) with the narrower semantics recorded in D-022. `cp` copies regular
  files only; `rm -r` implements recursion; `chown` accepts numeric IDs; `id`/`whoami`
  do not read a user database until Stage 6.
- **Why:** a multi-call binary keeps the image small, gives every command identical
  diagnostics and exit-code handling, and is what slopsh invokes. The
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
  slopsh's first scripts; the omitted features need components that arrive later
  (a regex engine, users, fstab/disk management).
- **Evidence:** `make check` (191 `slopbox-test` checks plus the guard unit test,
  `libc-test` host and UBSan runs), `make analyze` (86 sources) and the QEMU
  `run-test-slopinit` suite, which mounts and unmounts tmpfs and exercises every new
  command.
- **Consequences:** `grep` is not POSIX BRE/ERE; `sort -n` does not parse exponents;
  `ps` shows only the short command name; `kill` cannot signal a process group by a
  negative id; `df` does not resolve mount sources; `mount`/`umount` are privileged
  commands with host tests limited to usage errors.

## D-190 — slopbox applet help is declared per command

- **Date:** 2026-12-17 · **Status:** accepted.
- **Problem:** the dispatcher answered both `--help` and `-h` for every applet before
  running it, so `df -h` printed usage instead of human-readable sizes and `echo -h` /
  `echo --help` printed usage instead of their text (issue #313).
- **Choice:** each command table entry declares which lone second argument the
  dispatcher answers as help. Most applets keep both `--help` and `-h`; `df` declares
  only `--help` and handles `-h` itself; `echo` declares neither because its non-option
  arguments are text. The dispatcher still answers top-level `slopbox --help` and `-h`.
- **Why:** the shared help path avoids duplicating usage handling in every applet while
  letting applets whose options or operands use `-h` or `--help` own those arguments.
- **Consequences:** an applet that adds its own `-h` option or treats `--help` as data
  must clear the matching flag in its command table entry. Other applets keep printing
  `usage: NAME ...` on stdout with status 0 for `-h` and `--help`.

## D-198 — slopbox adds data and pipeline applets

- **Date:** 2026-12-19 · **Status:** accepted (owner request: more slopbox functions,
  for example `strings`, `xxd`/`hexdump`).
- **Problem:** Stage 4 covered the core filesystem, text and system commands, but
  inspecting binary data, encoding/decoding, splitting input and the usual small
  pipeline filters required missing programs or a shell script.
- **Choice:** eight new applets, each with a narrow documented subset:
  - `strings [-n LEN] [-t d|o|x] [FILE...]`: printable ASCII is 0x20–0x7e plus tab;
    default minimum 4; offsets start at zero for each file and are printed
    7-wide in decimal, octal or hex; no operands or `-` reads standard input.
  - `xxd [-l LEN] [-s OFFSET] [-c COLS] [-g GROUP] [-p] [-r] [-u] [FILE [OUTFILE]]`:
    columns default 16 (30 with `-p`), groups default 2, columns/group 1–256;
    `-p` is continuous hex, `-u` uppercases hex digits (the offset stays lowercase),
    and `-r` reverses the normal dump or plain hex with `-p`. `-s` and `-l` apply
    only forward. Reverse refuses backwards/overlapping offsets, malformed lines,
    odd or invalid plain hex, and zero-fills gaps up to 16 MiB only after
    decoding the record's first byte. Compare the open descriptors with
    `fstat` (including stdin) before truncating a regular output file, so
    aliases and path changes cannot bypass the device/inode check.
  - `hexdump [-C] [-b] [-x] [-n LEN] [-s OFFSET] [-v] [FILE]`: `-C` is the canonical
    byte/ASCII form, `-x` two-byte little-endian words with wide columns, `-b`
    octal bytes, and the default two-byte little-endian hex form; 16 bytes per line,
    duplicate full rows squeeze to `*`, `-v` disables that, and the final offset line
    appears after any shown data. Only one format flag may be selected.
  - `base64 [-d] [FILE...]`: encodes with 76-column wrapping and a final newline only
    for non-empty input; `-d` ignores ASCII whitespace, accepts an unpadded final
    group of two or three characters, and rejects invalid characters, misplaced
    padding and a one-character remainder. Files are concatenated; `-` is stdin.
  - `tee [-a] [FILE...]`: copies raw bytes from stdin to stdout and each file; `-a`
    appends; a failed open or write is named, the other outputs keep receiving data
    and the status is 1. The applet ignores SIGPIPE so a closed pipe takes
    the same write-error path. With stderr closed, the dispatcher reserves descriptor 2
    so that no output file collects messages.
  - `cut [-s] [-d DELIM] (-b LIST | -c LIST | -f LIST) [FILE...]`: lists accept
    `N`, `N-M`, `N-`, `-M` separated by commas or blanks, 1-based and ascending;
    `-b`/`-c` select bytes, `-f` fields with a one-byte delimiter (tab default),
    `-s` drops delimiter-less lines in field mode. Attached forms `-d:`, `-f1,3`,
    `-b1-3` are accepted. Lines without a delimiter pass unchanged unless `-s`;
    an unterminated last line stays unterminated; overlapping positions print once.
  - `seq [FIRST [INCREMENT]] LAST`: signed 64-bit integers only, defaults
    `FIRST=1` and `INCREMENT=1`, zero increment is an error, and the loop checks
    bounds so `INT64_MIN`/`INT64_MAX` endpoints terminate.
  - `uniq [-c] [-d] [-u] [FILE]`: filters adjacent equal lines; `-c` prefixes a
    7-wide count and space, `-d` keeps duplicate groups, `-u` keeps single lines
    (`-d` with `-u` is refused); emitted lines end in a newline, as in the common
    tool.
  All applets share the dispatcher, validate their input, report write failures once
  and need no new sloplibc functions. The symlink lists of the slopinit initramfs,
  login initramfs and Stage 6 root image include every new name.
- **Why:** these are everyday inspection, encoding and pipeline tools. Their narrow
  subsets fit the project's small-command model without new libraries, regexes or
  locale tables, and they are available both as `slopbox CMD` and through symlinks.
- **Consequences:** unsupported options and forms fail with status 2 (usage) or 1
  (data/I/O) rather than being ignored. Specific limits: `strings` has no encoding
  or `-a`/`-f` modes; `xxd` has no `-i`, bit order or diff mode, needs the normal
  dump syntax (ASCII is not checked), and caps reverse offset gaps at 16 MiB;
  `hexdump` has no custom format strings or multiple files; `base64` has no wrap
  width option; `cut` has one-byte delimiters and no output delimiter option;
  `seq` has no floating point; `uniq` has one input file and no `-i`/`-s`/`-w`;
  `tee` has no `-p` flag. Negative `xxd -s` offsets are not supported (offsets
  are non-negative).
- **Evidence:** `make slopbox-test` and `make slopbox-test-ubsan` PASS 402 checks
  each; `make analyze`, `make decisions-check`, `make object-deps-test`,
  `make slopinit-initramfs-test` and `make login-initramfs-test` PASS (see
  STATUS.md for the run output).
