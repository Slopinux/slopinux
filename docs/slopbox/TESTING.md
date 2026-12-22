# slopbox tests

Shared rules, deadlines and quality gates: [TESTING.md](../TESTING.md). Statements that cite
STATUS.md for a result from before 2026-12-22 mean [STATUS-ARCHIVE.md](../STATUS-ARCHIVE.md).

- `make slopbox-test-ubsan` (part of `make check`) — the slopbox host suite
  against `slopbox-ubsan`, invoked through a symlink named `slopbox` because the
  dispatcher uses `argv[0]`. Since D-198 it also covers the formats, options, binary
  data and write failures of `strings`, `xxd`, `hexdump`, `base64`, `tee`, `cut`,
  `seq` and `uniq`. Check that `xxd` preserves stdin through a hard link,
  offset-only records emit no padding, and `tee` copies all 32 KiB to both
  files after stdout loses its reader. Both builds copy 8 KiB under a 1 KiB file-size limit
  with SIGXFSZ ignored, checking that `cp -p` reports the write error, leaves
  no new destination and keeps an existing destination's inode (#435).
  `make run-test-slopbox-find-race` (part of `make run-tests`)
  boots `scripts/tests/slopbox-find-race-test.sh`'s initramfs with
  `slopbox-find-race-test` as PID 1 and `slopbox` at `/bin/slopbox`; it also runs the
  issue #134 swapped-directory race in the guest.
