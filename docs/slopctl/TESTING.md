# slopctl tests

Shared rules, deadlines and quality gates: [TESTING.md](../TESTING.md).

- `make slopctl-test` (part of `make check`) — the program always uses the socket of PID 1, so this runs its
  source with another one (`tests/slopctl/at-path.c`), on which `tests/slopctl/test_slopctl.py` listens. It
  compares every byte that is sent and printed: the request for each command, with `--now` before and
  after the name; the longest request, and one that is a byte longer; answers of `slopinit` as they were
  sent when the test was written, which every later version must understand (D-266); an answer in single
  bytes, one of 400 lines, and names that look like its end; answers that begin wrongly; one that ends
  too early, at every byte after the first line, and one that is too long, of which nothing may be printed
  (#557); an output that cannot be written; no `slopinit`. After wrong arguments nothing may be sent. So
  the program that the recipe builds is only built by the tests of the repository, not run (D-274).
- `make slopctl-test-ubsan` (part of `make check`) — the same with UBSan traps.
- In its own repository `make run-tests` boots Slopinux in QEMU and runs `tests/slopctl/boot.sl`: root
  starts, restarts, enables, disables and stops a service, and each time `slopctl list` must show it. Here
  `make run-test-sdk` runs it.

## Suites that stay in Slopinux/slopinux

They run it with programs of other components. After the move they take the pinned package, which has no
UBSan build (D-249).

| Suite | Needs |
|---|---|
| `run-test-slopinit` and its variants | `slopinit` and its self-test (D-274) |
| the login, network, graphics, Stage 6 and Stage 10 suites | the images |
| `slopctl-test-slopcc`, `slopctl-test-ubsan-slopcc` | `slopcc` |
