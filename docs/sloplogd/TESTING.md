# sloplogd tests

Shared rules, deadlines and quality gates: [TESTING.md](../TESTING.md). Statements that cite
STATUS.md for a result from before 2026-12-22 mean [STATUS-ARCHIVE.md](../STATUS-ARCHIVE.md).

- `make sloplogd-test` (part of `make check`) — `tests/sloplogd/test_sloplogd.py` starts the daemon with
  its sockets and journal in `build/` and speaks the protocol itself: managed records, filters, queries by
  sequence number, clients that hang up or send nonsense, a fifth writer, restart, a torn record at the
  end, rotation, both rings and their quota, `/dev/log` with credentials, idents, spoofing, oversize and
  rate, a full disk and the configuration. The missing directories above the journal are created
  0755 and the journal's own 0700 despite the daemon's `umask(077)`, and one that exists keeps its mode
  (D-147).
- `make sloplogd-test-ubsan` (part of `make check`) — the same with `sloplogd-ubsan` (`SLOPLOG_LOGD`) and
  `ratelimit-test-ubsan` (`SLOPLOG_RATELIMIT_TEST`).
- Both run `journal-test` (the format, CRC32C, recovery, rotation, injected `ENOSPC` and `EIO`) and
  `ratelimit-test`: more than 64 `/dev/log` uids, slot reclaim and LRU eviction with an explicit clock,
  because the unprivileged suite cannot send foreign `SCM_CREDENTIALS` (#69).
- Both also send every message of `tests/sloplogd/messages.py`: managed records with and without
  `uid=`/`gid=`, `/dev/log` datagrams and each form of `QUERY`, and compare what is stored and returned. The
  file is only ever added to: every later version must accept these messages (D-266). `sloplog`'s suite has
  the answers that it must understand.
- `make journal-fuzz-run` (part of `make check`; `make journal-fuzz` only builds it) —
  generates 10,000 deterministic journal record files (seed `0x6A11`) with valid
  CRC-correct records, bad magic/length/field ranges/checksums, truncations, random bytes
  and concatenations, and feeds every file to
  `journal_decode` in the debug, UBSan-trap and default builds under a 90-second limit
  each. The harness advances by the decoded length so multi-record files are scanned like
  `journal_walk`; it requires every file and at least the same number of valid records in
  all three builds, and fails on a crash, trap or timeout. Report in
  `build/reports/journal-fuzz-*.txt` (D-058).
  In its own repository only the UBSan-trap and default builds run: the SDK has no `sloplibc` with the
  debug allocator (D-273).
- In its own repository `make run-tests` boots Slopinux in QEMU and runs `tests/sloplogd/boot.sl`:
  `slopinit` sends what the script prints; it must be in the journal in `/var/log/slop`, also after a
  restart of the daemon and after a torn record, and the journal and the sockets must have their modes.
  Here `make run-test-sdk` runs it.

## Suites that stay in Slopinux/slopinux

They run it with programs of other components. After the move they take the pinned package. It has no
UBSan build, so `journal-chain-test-ubsan` and the UBSan images then have the ordinary `sloplogd` (D-249).

| Suite | Needs |
|---|---|
| `journal-chain-test`, `journal-chain-test-ubsan` | `sloplog` and `slopinit`'s `logfwd-test` (D-273) |
| the journal checks of `run-test-slopinit` and its variants | `slopinit` and its selftest |
| `run-test-login` and its variants | the account programs, which write to the journal |
| the Stage 6 and Stage 10 suites | the images |
| `sloplogd-test-slopcc`, `sloplogd-test-ubsan-slopcc`, `journal-fuzz-slopcc`, `journal-fuzz-ubsan-slopcc`, `journal-chain-test-slopcc`, `journal-chain-test-ubsan-slopcc` | `slopcc` |
| `journal-fuzz-debug` in `journal-fuzz-run`, until the SDK has the debug allocator | `sloplibc` |
