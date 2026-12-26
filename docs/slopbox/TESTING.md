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
- `tests/slopbox/boot.sl`, in a booted Slopinux in QEMU (D-240) — what needs root or the links
  in `/bin`: `mount`, `df` and `umount` of a tmpfs with two sets of options, `dmesg`, `insmod`
  of a file that is no module, `chown`, `ps` and `kill`, and simple uses of other
  commands. `make run-tests` runs it in slopbox's own repository. In `Slopinux/slopinux`,
  `make run-test-sdk` writes that repository and does the same, and `make split-test-slopbox`
  runs host suites and `make release` there (D-249).

## In slopbox's own repository

`make check` runs `slopbox-test`, `slopbox-test-ubsan`, GCC's analyzer for every
C source, a second build of `slopbox` and `slopbox-ubsan`, and the check that `slopbox-ubsan` has
traps and links the UBSan library. `make run-tests` boots `run-test-slopbox-find-race` and
`boot.sl`.

## Suites that stay in Slopinux/slopinux

They need other components or whole images. After the move they run with the pinned `slopbox`
package. It has no UBSan build, so the images of `run-test-slopinit-ubsan`,
`run-test-login-ubsan` and `run-test-stage6-system-ubsan` then have the ordinary `slopbox` beside
the UBSan builds of the components that are still there (D-249).

| Suite | Needs |
|---|---|
| `hostcaps-test` | nothing; it tests a program of the SDK |
| the slopbox checks of `run-test-slopinit` and its variants | `slopinit` and its selftest |
| `slopsh-test`, `slopsh-test-ubsan`, `run-test-slopsh` | `slopsh` |
| the `spam` sandbox and build suites | `spam`, `slopsh` |
| the login, network, graphics, Stage 6 and Stage 10 suites | the images |
| `base-commands-test` (commands, links and packages) | the images |
| `slopbox-test-slopcc`, `slopbox-test-ubsan-slopcc`, the `slopcc` builds and comparisons | `slopcc`; phase 3C of [DECENTRALIZATION.md](../DECENTRALIZATION.md) decides where they run |
