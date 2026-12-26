# sloplogd decisions

## D-223 — Separate trusted and untrusted journal retention rings

**Date:** 2026-12-20 (#115). **Owner policy:** trusted records use their own
ring, untrusted traffic uses its own; default split `keep_files/2`, with at
least one trusted file. Total storage remains `max_file_size * keep_files`.

- `journal.log*` remains the trusted ring (root-managed services and login/auth
  records). `/dev/log` and explicit non-root unit records live under
  `untrusted/journal.log*`. Each ring rotates independently. Queries merge
  both by sequence number; old pre-split trusted files are trimmed at startup.
- Untrusted storage is additionally charged against a per-uid byte token bucket
  (64 KiB/s, 128 KiB burst) so message-count limits cannot exhaust a ring with
  oversized datagrams while allowing ordinary log volume. Applied before write;
  over-budget records are counted and dropped without disturbing trusted data.
- Drop counters keep their old order and append `trusted_drops`,
  `untrusted_drops`, `byte_drops`. A failed write stays counted in the
  existing `disk_drops` and also names its ring. Root-only ingest records
  without a non-root identity stay in the trusted ring.
- A restart recovers the higher sequence from either ring, preserving global
  order across the split.
- **Validation:** `sloplog-test` and `sloplog-test-ubsan` cover split rotation,
  trusted marker survival under untrusted floods, byte quotas, merged ordering
  and restart sequence recovery. QEMU `run-test-slopinit` checks isolated
  private files and survival of managed `hello` output.

Decisions that apply only to sloplog. Numbers are shared with every other
decision file; the rules and the index of all decisions are in
[docs/DECISIONS.md](../DECISIONS.md).

---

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
    stream. *(Amended by D-171: non-root units send optional `uid=`/`gid=` header fields;
    `sloplogd` records that identity and applies the per-uid token bucket, while absent
    fields and uid 0 stay unlimited.)*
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

  **Ingest refusal counter (2026-12-16, #162):** the END footer gains a final
  `<refused_ingest>` field counting root-only ingest connections accepted on
  `/run/slop/log.sock` and closed because all four slots were in use. It is cumulative
  since startup like the other counters, and `sloplog` prints its increase on stderr.
  `sloplogd` writes one stderr line per refusal burst (consecutive refusals until an
  ingest connection is accepted) instead of one per refused connection. The field is
  appended: an older client ignores it, and a newer client keeps its previous value when
  an older daemon omits it.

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

## D-147 — sloplogd creates missing journal parents 0755 and keeps the journal directory 0700

- **Date:** 2026-12-13 · **Status:** implemented on `sloplog-journal-parent-modes`;
  review correction 2026-12-16. A bug found while testing the interactive QEMU
  image; no owner decision is needed for the fix, and no existing on-disk format
  changes.
- **Problem:** `sloplogd` sets `umask(077)` before `journal_open`, so
  `ensure_directory`'s `mkdir(..., 0755)` created `/var` and `/var/log` with mode
  0700 whenever they were missing (an initramfs has no `/var`). A system-scope
  SPAM state at `/var/lib/spam` then correctly failed with "system state path must
  be searchable by every user", even though SPAM creates `/var/lib/spam` itself
  with 0755. Simply chmodding every created component to 0755 also opened
  `/var/log/slop` itself, conflicting with D-053, which records the journal
  directory as root-only 0700 (any user could list `journal.log*`).
- **Choice:** after a successful `mkdir`, set the new directory's mode through
  `open(O_DIRECTORY|O_NOFOLLOW)` + `fchmod`: missing intermediate parents (`/var`,
  `/var/log`) are 0755, while the journal directory itself is 0700 per D-053
  (reopened existing journal directories are also kept 0700). Existing parent
  directories keep their mode. The journal file is still opened 0600 under the
  daemon's umask 077, so its contents stay private.
- **Alternatives:** temporarily set `umask(022)` around `ensure_directory` (a
  process-wide state change that is easy to leak); supersede D-053 and make the
  journal directory 0755 (exposes file names and sizes to every user); `chmod` by
  path (a symbolic link swapped in after `mkdir` could redirect it); `chmod`
  existing system directories (changing them behind the administrator's back);
  require `/var` and `/var/log` to exist (works for the test image only, not for
  a minimal root).
- **Why:** `/var` and `/var/log` are searchable on a normal Linux system, and a
  system-scope SPAM state under `/var/lib/spam` must be reachable by every user.
  Only those parents need to be 0755; the journal directory and its files stay
  private to root.
- **Tests:** host cases start `sloplogd` with a nested journal directory that
  does not exist and check `/…/deep` and `/…/deep/log` are 0755 while
  `/…/deep/log/slop` is 0700, and that a pre-existing 0700 parent keeps its mode
  while creating 0755/0700 children. The initial version created the journal
  directory 0755, so the check now requires 0700; after the correction
  `sloplog-test` and `sloplog-test-ubsan` pass 58 checks each in the normal and
  UBSan builds (2026-12-16). An interactive
  QEMU run with the initial version (before the 0700 correction) showed `/var`
  and `/var/log` at 0755, logged in, reached `slopnet check result=ok`, added the
  live HTTPS repository in the system scope, installed `hello` and ran it; the
  corrected version was not rerun in QEMU in this round.
- **Limits:** a `/var` or `/var/log` already created 0700 by an older daemon on a
  running system is not repaired; the administrator must fix it (`chmod 0755`).
  The journal directory `/var/log/slop` is 0700 and the files in it remain 0600.
