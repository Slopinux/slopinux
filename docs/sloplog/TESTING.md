# sloplog tests

Shared rules, deadlines and quality gates: [TESTING.md](../TESTING.md). Statements that cite
STATUS.md for a result from before 2026-12-22 mean [STATUS-ARCHIVE.md](../STATUS-ARCHIVE.md).

`tests/sloplogd/` has the tests of the sources in `sloplogd/` and the messages of its protocol.
`sloplog-test` and `sloplog-test-ubsan` need both `sloplogd` and `sloplog`, and also run the program
`logfwd-test` of `slopinit`. `sloplog` has no test that runs without `sloplogd`'s programs or messages.

- `make sloplog-test-ubsan` (part of `make check`) — the journal host suite of `make sloplog-test`
  against `sloplogd-ubsan` (`SLOPLOG_LOGD` in `scripts/tests/sloplog-test.py`) and
  the UBSan build of the rate-limiter unit test `ratelimit-test-ubsan`
  (`SLOPLOG_RATELIMIT_TEST`). `make sloplog-test` runs the regular `ratelimit-test`:
  more than 64 `/dev/log` uids, slot reclaim and LRU eviction with an explicit clock,
  because the unprivileged suite cannot send foreign `SCM_CREDENTIALS` (#69). Since
  D-147 it also starts the daemon with a nested journal directory that does not
  exist and checks `/var`/`/var/log`-style parents are created 0755 and the journal
  directory 0700 despite the daemon's `umask(077)`, and that a pre-existing 0700
  parent keeps its mode.
- Both also send every message of `tests/sloplogd/messages.py` to the real `sloplogd`: managed
  records with and without `uid=`/`gid=`, `/dev/log` datagrams and each form of `QUERY`, and compare
  what is stored and returned. A socket of the test then gives the kept answers to the real
  `sloplog`, also with fewer and with more fields than today, and its output is compared. The file is
  only ever added to: every later version must understand these messages (D-266).
- `make journal-fuzz-run` (part of `make check`; `make journal-fuzz` only builds it) —
  generates 10,000 deterministic journal record files (seed `0x6A11`) with valid
  CRC-correct records, bad magic/length/field ranges/checksums, truncations, random bytes
  and concatenations, and feeds every file to
  `journal_decode` in the debug, UBSan-trap and default builds under a 90-second limit
  each. The harness advances by the decoded length so multi-record files are scanned like
  `journal_walk`; it requires every file and at least the same number of valid records in
  all three builds, and fails on a crash, trap or timeout. Report in
  `build/reports/journal-fuzz-*.txt` (D-058).
