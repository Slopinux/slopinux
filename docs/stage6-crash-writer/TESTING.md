# stage6-crash-writer tests

Shared rules, deadlines and quality gates: [TESTING.md](../TESTING.md).

- `make stage6-crash-writer-test` (part of `make check`) — runs the program in a
  new directory below `build/`. It is killed while it writes: what it had called durable must be in its files, `verify` must accept
  them, and a second `write` with the same tag must change nothing. Files that the test makes itself, with the format
  written out again, must give the right numbers: whole ones, half a record at the end, a missing
  record, a changed byte, a record of another tag or place, zeros, and a missing or malformed state.
  Wrong arguments must be refused before anything is made. If `build/test` or an entry in it is a
  link, the test must change nothing behind it. The program that the recipe
  builds with `slopcc` must pass the same test.
- In its own repository `make run-tests` boots Slopinux in QEMU and runs
  `tests/stage6-crash-writer/boot.sl`, which kills the program while it writes and checks its files,
  then empties the log, which must be noticed. Here `make run-test-sdk` runs it.

Neither can show that `fsync` is called where it has to be: a killed program loses nothing that
it wrote.

## Suites that stay in Slopinux/slopinux

They boot the Stage 6 image, with programs of many components ([TESTING.md](../TESTING.md)):

- `run-test-stage6-crash` stops the virtual machine while the program writes, three times, and is
  the only test of what a power cut leaves on a disk (D-080).
- `stage6-packages-test`, `locked-image-test` and `base-commands-test` check the package and its
  mark `test-only`.
