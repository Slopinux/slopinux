# stage6-journal-record tests

Shared rules, deadlines and quality gates: [TESTING.md](../TESTING.md).

- `make stage6-journal-record-test` (part of `make check`) — the program always uses the socket of
  `sloplogd`, so this runs its source with another one (`tests/stage6-journal-record/at-path.c`), on
  which the test listens. The header must have the service, the program's own process number, the
  time now and the length of the message, and exactly the message must follow: a short one, an
  empty one, one with line breaks that look like a header, and 100,000 bytes. Wrong arguments must
  be refused before it connects, and without a socket it must not say that it recorded something. It
  works in a new directory below `build/`; if `build/test` or an entry in it is a link, it must
  change nothing behind it.
- In its own repository `make run-tests` boots Slopinux in QEMU and runs
  `tests/stage6-journal-record/boot.sl`: root records two messages with the real program, and
  `sloplogd` must write both to its journal. Here `make run-test-sdk` runs it.

## Suites that stay in Slopinux/slopinux

They boot the Stage 6 image, with programs of many components ([TESTING.md](../TESTING.md)):

- `run-test-stage6-system` and `run-test-stage6-system-ubsan` record a message in the first boot
  and read it with `sloplog` in the second.
- `run-test-stage6-crash` records a message after each power cut. Both suites try again when
  `sloplogd` is not there yet, which they see by the exact text of the program's error.
- `run-test-stage6-system-slopcc` and `run-test-stage6-system-ubsan-slopcc` do the same with
  programs built by `slopcc`.
- `stage6-packages-test`, `locked-image-test` and `base-commands-test` check the package and its
  mark `test-only`.
