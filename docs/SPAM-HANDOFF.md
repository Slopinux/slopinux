# SPAM handoff

Written 2026-12-05 by Claude Code (Claude Opus 5.5) at the end of the session that
did Stage 8 work items #1–#3, and updated the same day after PR #67 (Stage 9
networking) was merged. It is for the next session working on SPAM: what exists,
how to work on it, what comes next, and what is still open. The repository stays the
truth; if this file and the tree disagree, trust the tree and fix this file. When its
content is out of date (after #4 or so), fold what is still useful into SPAM.md and
STATUS.md and delete it.

## 1. Read first

1. `AGENTS.md`, then `docs/STATUS.md` (Stage 8 paragraph at the top, the SPAM,
   slopcrypto and Rust-interface rows, *Next tasks*).
2. `docs/SPAM.md`: the owners' specification (part 2, unchanged text) and the
   implementation notes (part 1: decisions, the 14 work items, the format and version
   rules of #3).
3. `docs/ROADMAP.md` Stage 8: work items and the **13 acceptance criteria confirmed by
   the owner** on 2026-12-05. Every work item is judged against them.
4. `docs/DECISIONS.md` D-064 (scope and order), D-065 (Rust and the build), D-066
   (SHA-512/Ed25519), D-067 (formats, versions, `bcmp`).

## 2. Where things stand

| # | Work item | State | Where |
|---|---|---|---|
| 1 | Rust in the build | done (#75) | `sloplibc/rust/`, `tests/rust/`, Makefile `RUST_PROGRAM`, `scripts/elf-audit.py` |
| 2 | SHA-512, Ed25519 in C slopcrypto | done (#76) | `slopcrypto/src/{sha512,fe25519,ge25519,sc25519,ed25519}.c` |
| 3 | TOML subset, JSON, versions, constraints | done (#77) | `spam/src/{toml,json,version}.rs`, `tests/spam/` |
| 4–14 | everything else | planned | ROADMAP.md Stage 8 |

There is no `spam` command yet; `spam/` is a library crate (`build/lib/libspam.rlib`).

Stage 9 networking (PR #67, diffiii) is merged too: `slopnet`, and in sloplibc the
name resolver and TCP connect that SPAM needs (see §4). `main` at `8c02245` is
byte-for-byte the tree that passed `make check` and `make run-tests` (**19 QEMU
suites**, including the two network images) natively on x86_64 on 2026-12-05.

Owner decisions already made (do not re-ask): Stage 8 before Stage 7; Stage 8 is the
**whole** specification; Rust calls the C sloplibc and slopcrypto (no second runtime);
crypto stays in C; TOML subset + JSON; **gzip** compression; trust from Ed25519
signatures, transports in the order local directory → HTTP → HTTPS (HTTPS is #13);
an **original** Slopinux compiler is #14 (its scope still to be agreed with the
owners before it starts).

## 3. How to work on it

**Toolchain.** stable rustc **1.96.0 or newer**, with matching Clippy (D-099).
`make check-env` verifies the minimum version and the selected toolchain's rlibs.
CI uses 1.96.0 to test the minimum. No Cargo, no crates.

**Adding Rust code.**
- Library code goes in `spam/src/` (the `spam` crate; `#![no_std]` + `alloc`). The
  rlib rule picks up every `spam/src/*.rs`.
- A program is one line in the Makefile:
  `$(eval $(call RUST_PROGRAM,name,path/to/main.rs,$(SPAM_RLIB)))`. That gives the
  binary, its audit stamp `$(BUILD)/.audit-name` and `clippy-name`. Add the stamp to
  `all:` and the binary to `scripts/tests/repro-test.sh`.
- Every `#![no_std]` crate root must have a Clippy target, or `make analyze` fails.
- Clippy runs with `-D warnings -D clippy::undocumented_unsafe_blocks`.
- Programs start with `sloplibc::entry!(main_fn)` (`fn(Args) -> i32`). Output goes
  through `outln!`/`errln!`, which return `Result<(), Errno>`; handle the result, don't
  ignore it. Arguments are byte strings, not `str`.
- C functions are reached through `sloplibc/rust/ffi.rs`. Declarations are written by
  hand and must match `sloplibc/include/` exactly. Add declarations as you need them.

**Gotchas met in these sessions.**
- Makefile targets use **absolute** paths (`$(BUILD)` is absolute). `make
  build/bin/x` silently does nothing; use the phony target or `make $PWD/build/...`.
  This hid a broken build once.
- rustc may emit calls to compiler helpers (`memcpy`, `memset`, `memcmp`, `bcmp`,
  `strlen`, …). If a link fails with an undefined helper, add it to C sloplibc with a
  libc-test case and a DECISIONS note (as for `bcmp`, D-067). Never let
  `compiler_builtins` supply it: audit check 7 rejects that.
- With the `rust-src` component installed, rustc writes absolute sysroot paths into
  panic locations. `RUSTFLAGS` remaps them, and `rust-test-run` checks for leaks.
  Keep both.
- zsh does not word-split `$VAR`; run multi-flag rustc experiments under `bash -c`.

**Testing pattern that worked** (and that the reviews expect):
- a unit program with hand-made cases, including the exact error kind and position
  for every malformed input;
- a fuzz program in `make check`, at least 10,000 generated inputs per parser
  (criterion 3), checking invariants, not just "no crash";
- a runner script in `scripts/tests/` writing a report to `build/reports/`;
- a QEMU boot of the test program as `/init` (`make-initramfs.sh`, `run-qemu.sh
  test`);
- for every fix, a regression case that failed before it;
- before claiming a test protects something, break the code on purpose and watch it
  fail. Twice in these sessions the first attempt did not fail: the fuzzer's generator
  had a gap, and GCC compiled a deliberate branch away. Both were fixed.

**Full test runs:**
`make check` (about 3 minutes) and
`make run-tests KERNEL=/usr/lib/modules/7.3.6-zen1-2-zen/vmlinuz TIMEOUT=180`.
The kernel version changes with host updates; check `/usr/lib/modules`. Both can run
at once if `run-tests` gets its own `BUILD=$PWD/build/rt`. Record results in
STATUS.md with the date.

**Workflow.** `main` is protected: branch, PR, the owner merges. Stack a PR on an
unmerged one only when the docs would conflict, and say so in the PR. Retarget the
stacked PR to `main` **before** its base branch is deleted. Never rebase pushed
commits; merge instead. The owners also post critic-style reviews: answer each point
in a PR comment, with the commit and the evidence.

## 4. Next: work item #4, the `.slpkg` format

Scope (ROADMAP #4, criterion 4): reader, writer, gzip, safe extraction, format
version 1 documented in SPAM.md. Design decisions to make and record (D-068 onward),
none taken yet:

- **Container layout.** The specification gives a logical structure
  (`metadata/package.toml`, `files.json`, `checksums.sha256`, `payload/`,
  `signatures/package.sig`) and asks for security, random access and future versions.
  Choose an own simple container or an existing archive layout written from its
  specification; tar parsing is a known source of bugs. The signature must cover
  everything that is extracted, and be checked **before** any byte reaches the
  target.
- **gzip:** DEFLATE (RFC 1951) and gzip (RFC 1952) in Rust, both directions, written
  from the RFCs. The decoder reads hostile input: bound the output size (a
  decompression bomb is a test case), and fuzz it.
- **Safe extraction** (criterion 4 lists the cases): absolute paths, `..`, symlink
  escapes, hard links, device nodes, set-ID bits, duplicate and oversized entries. A
  changed byte in a signed package must leave the disk unchanged.
- **Missing system calls.** sloplibc has `fsync`, `flock`, `fchmod`, `fchown`,
  `O_NOFOLLOW` and `O_DIRECTORY`, but **no `*at` calls** (`openat`, `mkdirat`,
  `renameat`, `unlinkat`, `fstatat`, `symlinkat`, `readlinkat`). Extraction without
  following symlinks needs them; add them to C sloplibc with libc-test cases.
- **Missing crypto API.** slopcrypto's public SHA-256 is one-shot only
  (`slop_sha256`); the streaming context lives in the internal `sha256.h`. Hashing
  large files needs `init/update/final` made public (and declared in `ffi.rs`).
  Ed25519 and SHA-512 are public already.

Work items #5–#8 build on #4 (database, installation reasons, resolver, versioned
store, profiles). Design the database for atomic updates from #5 on: D-064 says #12
adds history and rollback, it does not make an unsafe database safe later.

**Networking for #10 (HTTP repositories) is ready** in sloplibc
(`sloplibc/include/slopresolv.h`, D-074):
- `slop_resolve()` reads the hosts file and then DNS. It is re-entrant, with
  caller-supplied buffers, one overall time limit and distinct statuses.
- `slop_tcp_connect()` resolves and connects with a time limit, and returns a plain
  blocking socket. It sets **no read or write time limit**, so SPAM's HTTP client must
  set `SO_RCVTIMEO`/`SO_SNDTIMEO` or poll (#87).
- `struct slop_resolve_buffer` is 64 KiB; allocate it on the heap in Rust.
- Declare these functions in `sloplibc/rust/ffi.rs` when #10 starts. Mind #85: the
  resolver refuses a `resolv.conf` not owned by root or the caller, which affects
  SPAM on other distributions.

## 5. Open items to know about

- **PR #78 (diffiii), open, conflicting.** It is a *different* Stage 8: a C package
  manager `sloppkg`, written before the SPAM plan merged, with its own `.slpkg` format,
  roadmap and decision numbers. It also duplicates SHA-512/Ed25519, now on `main`. Its
  description says it is offered as tested reference code: sloplibc `*at` calls,
  `fsync`/`flock`/`fdopendir`, a journalled database with one atomic commit point,
  fault-injected transactions, a FIFO-hang bug and its fix, an HTTP/1.1 client. What
  happens to it is **the owners' decision**: close it, take parts (the sloplibc calls
  would fill the gap in §4) or something else. Ask before building on it or
  duplicating its sloplibc work. Its evidence comes from an emulated arm64 setup, with
  no native x86_64 run.
- **Follow-up issues from the re-review of #67** (all non-blocking, filed
  2026-12-05; the networking code is diffiii's, so check with the owners or diffiii
  before taking one, except where SPAM is directly affected):
  - #84 (**host safety**): the slopnet and slopbox host tests skip their "without
    privilege" cases only for root. A non-root user with `CAP_NET_ADMIN` or
    `CAP_SYS_MODULE` (some containers) would really change the host network or load
    a module. Fix before running those suites anywhere but a plain user account; until
    then check `grep CapEff /proc/self/status` shows all zeros.
  - #85: the resolver refuses a `resolv.conf` owned by a service account (as
    systemd-resolved may set it up). This matters for SPAM on other distributions.
  - #86: `slopnet` should create `/etc/resolv.conf` with an explicit 0644 mode and
    `fsync` before `rename`.
  - #87: document that `slop_tcp_connect`'s socket has no I/O time limit.
  - #88: an overlong comment line in `slopresolv.h`.
- **Follow-up issues from the re-reviews of #76 and #77** (all non-blocking, filed
  2026-12-05; small, good warm-ups before #4):
  - #79 (resolved): `slop_ed25519_sign` left its local `result` (public R and S)
    unwiped; it is now wiped with the other locals.
  - #80 (resolved): `2024.01.15-1` was rejected as `BadSemver` with a message about
    the pre-release part, when the cause is the leading zero. `BadSemver` now carries
    a `SemverFault` naming the cause; the example is in SPAM.md and in `spam-unit`.
  - #81: `2.4.1-1` (a Debian/RPM-style revision) is valid SemVer, so it is a
    pre-release that `spam install` never selects. Either document "no `-N`
    revisions" or add a revision field. **The second option changes the
    specification and is the owners' call.**
  - #82 (resolved): `>=2.0.0-rc.1` does not match `2.0.0~rc2`. This is working as
    intended under D-067's single order; SPAM.md "Constraints" now says so and
    `spam-unit` pins it.
- **D-067** was accepted by the agent within D-064's scope. The owners can still
  change its choices; the review of #77 already changed three of them.
- **Stage 7** (known issues) is deferred until after Stage 8. A bug that blocks SPAM
  work is still fixed in that work.
- The `experiments/rust-rewrite` branch is not accepted. Its build and audit pieces
  were taken in #75; nothing else from it should be merged.
