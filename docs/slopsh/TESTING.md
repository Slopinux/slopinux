# slopsh tests

Shared rules, deadlines and quality gates: [TESTING.md](../TESTING.md). Statements that cite
STATUS.md for a result from before 2026-12-22 mean [STATUS-ARCHIVE.md](../STATUS-ARCHIVE.md).

- `make slopsh-test` (part of `make check`) — command-list syntax, word expansion,
  process and environment behavior, POSIX subset comparisons with the host's
  `/bin/sh`, malformed inputs, prompt recovery using a PTY, concurrent text pipes,
  ordered fd redirections and descriptor exhaustion during pipeline setup. PTY
  coverage also includes mid-line and multiline editing, terminal mode restoration,
  history recall, incremental search, persistent history permissions and eviction,
  command/path completion and the `TERM=dumb` fallback (D-040), along with syntax
  highlighting, explicit history-suggestion acceptance and editor configuration
  (including byte-identical script output and status with and without it, D-042).
  A separately audited host shell uses linker wrappers to inject script-close,
  backup-close, stderr-restoration, `setsid`, `fork`, history-lock and window-size
  failures. It is not in the boot image. One test requires that slopsh's sources include
  only slopsh's own headers and those in `sloplibc/include`. The suite also runs the real
  `slopbox` and `spam`.
- `make slopsh-ubsan` — build and audit slopsh and its fault-injection variant
  with `-fsanitize=undefined,float-cast-overflow -fsanitize-trap=all` and
  instrumented sloplibc. `make slopsh-test-ubsan` reruns the whole host suite
  against those binaries (part of `make check`).
- `make slopsh-fuzz` (part of `make check`) — feed 12,288 seed-generated inputs
  to the UBSan build's `-n` syntax-only stdin path. Byte and token sequences,
  valid and deliberately incomplete grammar, and truncated and mutated
  commands exercise the lexer and parser without running the input. The test
  requires at least 10,000 distinct inputs and enforces 2 seconds per input
  and 90 seconds overall (`SLOPSH_FUZZ_TOTAL_LIMIT=N` overrides it; the slopcc build's
  target passes 300). The report lists the seed, counts and run time;
  failures include the case number and literal input bytes (D-041).
- `make slopsh-bench` — optional host benchmark: startup, one slopbox command,
  a 1,000-line script, a 4.25 MB text pipeline and RSS from `/proc/PID/smaps_rollup`.
- `make run-test-slopsh` — launches `make run` and types into its serial console
  (`scripts/tests/slopsh-console-test.py`). It checks the prompt, history recall,
  multiline input, a redirected pipeline, a sorted glob, a function with an
  expanding here-document, Ctrl-C at the prompt and during `cat`, an INT trap,
  background jobs with `jobs` and `fg`, Ctrl-Z and `fg`, and `slopctl status`.
  `slopctl poweroff` must end the VM cleanly without a kernel panic (D-043). The first
  check is that QEMU got the requested image (from run-qemu.sh's `run: booting` line);
  the report records the requested and the booted image.
- `tests/slopsh/boot.sl`, in a booted Slopinux in QEMU (D-240) — what needs the real system: a
  script with a `#!` line that the kernel starts, `~root` from `/etc/passwd`, root's access to
  a file with mode 0, `/dev/console`, and signals, traps and a background job. `make run-tests`
  runs it in slopsh's own repository. In `Slopinux/slopinux`, `make run-test-sdk` writes that
  repository and does the same, and `make split-test-slopsh` runs `slopsh-fuzz`, `make release`
  and `slopsh-test` with the recipe's program there (D-249).

## In slopsh's own repository

`make check` runs `slopsh-test`, `slopsh-test-ubsan`, `slopsh-fuzz`, GCC's analyzer for every C
source, a second build of `slopsh` and its two UBSan builds, and the check that those have traps
and link the UBSan library. The two host suites run alone, because they depend on timing.
`slopbox` comes from the SDK's test image and `spam` from the SDK's `bin/` (slopsh-001).
`make run-tests` boots `boot.sl`.

## Suites that stay in Slopinux/slopinux

They need other components or whole images. After the move they run with the pinned `slopsh`
package.

| Suite | Needs |
|---|---|
| `run-test-slopsh` (`scripts/tests/slopsh-console-test.py`) | the `make run` image: `slopinit`, `sloplog`, `slopuser`, `slopbox`, `slopnet` |
| `smoke.sl`, `posix.sl` and the other slopsh checks of `run-test-slopinit` and its variants | `slopinit` and its self-test; `posix.sl` also runs in `slopsh-test` |
| `slopsh-left-out-test`, `slopsh-spam-path-test` | the rules of `slopcc`'s slopsh suites, which they check |
| `slopsh-test-slopcc`, `slopsh-test-ubsan-slopcc`, `slopsh-fuzz-ubsan-slopcc`, `slopcc-slopsh-opt-test`, the `slopcc` builds and comparisons | `slopcc`; phase 3C of [DECENTRALIZATION.md](../DECENTRALIZATION.md) decides where they run |
| the slopsh limits in `component-limits-test` | the `slopcc` targets |
| the `spam` sandbox and build suites | `spam`, `slopbox` |
| the login, network, graphics, Stage 6 and Stage 10 suites | the images |
