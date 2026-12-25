# slopauth tests

Shared rules, deadlines and quality gates: [TESTING.md](../TESTING.md).

`slopuser-auth-test` (`tests/slopauth/auth-test.c`, 176 checks) tests the functions of the library. The
suite around it also checks the programs that link the library. The rest is tested through the
programs: `slopuser-test` and `passwd-test` ([slopuser's tests](../slopuser/TESTING.md)) compile the
sources of the library again with their hooks and try the writer of the account files (`db.c`) and
the limit of attempts, and `run-test-login` tries `login_verify`.

- `make slopuser-auth-test-run` (part of `make check`) — the D-045 hash format against
  fixed PBKDF2 vectors, malformed iteration/salt/digest fields, the `!`/`*` lock
  convention, a hash round trip with a maximum-length password and the CR/LF/over-long
  line reader; the output buffers wiped after failed reads and hashes, and an `objdump`
  check that every function holding a password or derived key in `login`, `passwd`,
  `slopuser`, `login-verify` and their UBSan builds still calls `slop_wipe` (D-082).
  It checks `login_verify` in both login paths and `main` on console read failure.
  It also runs `getty-test` and `login-verify-test`
  ([slopuser's tests](../slopuser/TESTING.md)). Without root,
  `login-verify` must answer nothing; that case is skipped when the suite runs as root,
  because the program would read the host's accounts. The suite also checks
  `scripts/check-no-test-hooks.sh` on the eight regular and UBSan account tools and both
  builds of `libslopauth.a`, passing on them and failing on `slopuser-test`, `passwd-test`,
  their UBSan builds and the objects of slopauth's sources in them (D-083, D-270).
  The rule for an account name is tried with every byte as the first and as a later
  character, and with the shortest and the longest name.
  The shared attempt-policy section (D-194) covers the cooldown
  schedule, failed/parallel pending-lock serialization with fork and poll, success
  reset, the 15-minute expiry boundary, future-timestamp liveness, stale temporary
  cleanup and malformed/mode/symlink/hard-link/oversize/lock tampering.
  The check itself is tested on small crafted files: clean (status 0), with hooks (1), with
  only the name of the hook that fails a privilege drop (1),
  missing or unreadable (2), names that start with `-` and contain a space, and a file
  named exactly `-` (with hooks: 1; clean while standard input carries hooks: 0); and
  it must fail closed with status 2, never printing "no test-only hooks", when `grep`,
  `sort` or `tr` is missing from `PATH` or exits with status 2 (twelve cases). The
  unreadable case is skipped, with a SKIP line counted in the report, only when
  `chmod 000` leaves the file readable (root, or a filesystem that does not enforce
  modes such as the Docker Desktop bind mount).
  Report in `build/reports/slopuser-auth-*.txt` (#5b).
