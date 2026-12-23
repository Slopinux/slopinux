# slopfetch tests

Shared rules, deadlines and quality gates: [TESTING.md](../TESTING.md). Statements that cite
STATUS.md for a result from before 2026-12-22 mean [STATUS-ARCHIVE.md](../STATUS-ARCHIVE.md).

- `make slopfetch-test` (part of `make check`) — 47 host checks for the second
  test program: `--help`, `--version`, an unknown option, plain/color output, a
  pipe defaulting to no color, pseudo-terminal default color, `NO_COLOR=1`,
  empty `NO_COLOR`, `--no-logo`, the last color flag, every field label, the
  original logo, a known store count from `SLOPFETCH_SPAM_STORE` (three SHA-256
  names with 63/65-character, uppercase-hex and non-hex negatives), an absent
  store as `n/a`, `SLOPFETCH_OS_RELEASE` whitespace trimming and empty
  `PRETTY_NAME` fallback, non-ASCII bytes sanitized, bounded line lengths,
  control bytes from the environment sanitized and no escape byte in plain
  output. The binary is static and passes the ELF audit; the ad hoc live-repo
  QEMU install is recorded in STATUS.md and is not a committed suite.
- `tests/slopfetch/boot.sl`, in a booted Slopinux in QEMU (D-240) — the OS, kernel, shell and
  user lines, and status 2 for an unknown option. `make run-tests` runs it in slopfetch's own
  repository. In `Slopinux/slopinux`, `make run-test-sdk` writes that repository and does the
  same, and `make split-test-slopfetch` runs `make check` and `make release` there (D-246).
