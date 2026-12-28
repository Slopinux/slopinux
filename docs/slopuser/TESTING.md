# slopuser tests

Shared rules, deadlines and quality gates: [TESTING.md](../TESTING.md). Statements that cite
STATUS.md for a result from before 2026-12-22 mean [STATUS-ARCHIVE.md](../STATUS-ARCHIVE.md).

- The account-database issues #61 and #62 add `run-test-userdb-recovery` (part of
  `run-tests`), five boots of a copy of the Stage 6 root image: root-owned files that
  are group-writable, hard-linked or not owned by root (passwd) or group-readable or
  hard-linked (shadow) are refused by `login` and by a reload of the `user = alice` unit,
  each with its reason in the journal or on the console, and by `slopuser check`; a
  truncated `/etc/passwd` line is reported as `FILE:LINE` by `slopuser check`, refused by
  `slopuser add`, named by slopinit at the next boot where root cannot log in; after
  that boot's power cut, a `slop.rescue` boot replays the ext4 journal, gives a root
  shell, the file is repaired with `grep -v`/`chmod`/`mv`, two background jobs are
  left running (one ignores SIGTERM and SIGHUP), and when the shell exits slopinit must
  log that it stops them, that it sent SIGKILL, and that both ended; the boot then
  continues to a working login, neither job's `/proc` entry exists, and the journal
  holds login's `FILE:LINE` record (D-077); a final normal boot logs in root and alice,
  and `kill -TERM 1` in a rescue shell powers off without starting units. Each boot
  has the per-boot deadline of D-081 (210 s), and the suite prints `qemu-timing:` lines
  for every boot and PBKDF2 step. On the host the libc suite covers POSIX
  not-found `errno`, the trust rules (in a child that opts in with
  `slop_userdb_require_trusted`, and as root in `run-test-libc`), `slop_userdb_error`,
  the validator and the file check; `slopuser-test` covers `slopuser check` and refused
  writes of a damaged database.
- `make slopuser-test-run` (part of `make check`) — add/delete users and groups,
  lock/unlock, PBKDF2 password set, duplicate names/UIDs/GIDs (including a second
  uid/gid 0), root/primary-gid/group-gid-0 deletion refusal, a held-`flock`
  contention case, exact 4 KiB and over-long database lines, and missing-user
  `passwd`/lock/unlock failures on a scratch `/etc` under `build/`. The test build's
  `SLOPUSER_TEST_FAIL_WRITE=N` hook fails the Nth staged write with `ENOSPC` once,
  so the suite can check that a failed add or delete changes nothing and leaves no
  file; the production binary must refuse a non-root caller with the exact diagnostic,
  and both test builds must refuse to run without `--root DIR` rather than read the
  host's `/etc` (the `slopuser-test` and `passwd-test` suites check this).
  Since D-083 it also checks the 10 s lock wait limit (`SLOPUSER_TEST_LOCK_WAIT`),
  that `slopuser passwd` prompts before locking, the removal of stale temporary files
  (exact names, regular files only), SIGTERM deferred until a change is complete, and
  `add`/`del` killed at every step (`SLOPUSER_TEST_KILL_AT=staged:FILE|renamed:FILE`):
  the files parse, the account is absent or complete, `check` reports the interrupted
  edit and the next edit or `slopuser repair` finishes or discards it, saying which
  (files published, or only an already-complete change's record removed). After the
  PR #90 review: a directory fsync that fails right after the intent record's rename
  (`SLOPUSER_TEST_FAIL_SYNC=.slopuser.intent`) leaves a committed change that `repair`
  really applies (before the fix the staged files were discarded and `repair` reported
  a change that was never applied); one that fails after staging
  (`SLOPUSER_TEST_FAIL_SYNC=staged`) changes nothing and leaves nothing; and the usage
  text explains exit status 143. It also checks that a successful `slopuser passwd`
  resets the target's `/etc/.slopuser.attempts` record and that malformed attempt
  state refuses the change untouched (D-194). A refused shadow edit and
  SIGKILL at `staged:shadow` must preserve both shadow and the attempt file.
  A new user or group must get a higher ID than any deleted one, unless root names the ID (#586,
  slopuser-001). `/etc/.slopuser.ids` must be what `slopuser` writes, byte for byte; otherwise `add`, `del`,
  `groupadd`, `groupdel` and `check` refuse it and change nothing. A `del` that fails or is killed at that
  file leaves the account as it was.
  Report in
  `build/reports/slopuser-*.txt` (#3).
- `make slopuser-auth-test-run` (part of `make check`) — the D-045 hash format against
  fixed PBKDF2 vectors, malformed iteration/salt/digest fields, the `!`/`*` lock
  convention, a hash round trip with a maximum-length password and the CR/LF/over-long
  line reader; the output buffers wiped after failed reads and hashes, and an `objdump`
  check that every function holding a password or derived key in `login`, `passwd`,
  `slopuser`, `login-verify` and their UBSan builds still calls `slop_wipe` (D-082).
  It checks `login_verify` in both login paths and `main` on console read failure.
  The request of `login-verify` (D-239) is read from a pipe, whole and byte by byte:
  the longest name and password are accepted, and every missing terminator, extra byte
  or string and over-long field is refused with the buffer wiped. Run without root,
  the program must answer nothing; that case is skipped when the suite runs as root,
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
  `getty` is started without a terminal and must refuse that (D-282).
  Report in `build/reports/slopuser-auth-*.txt` (#5b).
- `make passwd-test-run` (part of `make check`) — `passwd` on a scratch `/etc`: the
  shadow aging boundary (#440) uses `SLOPUSER_TEST_AGING_DAY` in `passwd-test`
  only. The same entry must be refused unchanged on its inactivity deadline
  (day 20001) and renew successfully on day 20000, moving the deadline by one
  day. Checks and writes use this clock; attempt policy and delays do not.
  The suite also covers the
  production binary's setuid refusal, wrong and correct old passwords, old-password
  revocation after a change, cross-user refusal, root changing another account, a
  locked account, symlinked/hard-linked/writable/unreadable/corrupt shadow files, mode
  0600 and no temporary file, injected `setgroups`/`setgid`/`setuid` failures, and a
  change with stdout, stderr or both closed that must not write into the lock file
  (D-059), and a missing user or uid reported as "does not exist", not as an `errno`
  text (D-075); that no prompt holds the lock, the lock wait limit, the stored hash
  re-checked under the lock, another edit commits while a changed-hash or attempt-reset
  diagnostic is blocked on a full stderr pipe, the two-second delay after a wrong old password (blocked time measured
  against a right one), stale-temporary-file removal and SIGTERM deferral, and the
  test-only stops of scratch `passwd` at each transaction stage (issue #119, D-083): at
  the first prompt (no lock, another edit succeeds, SIGCONT completes, SIGKILL leaves
  the hash and no temp), at `SLOPUSER_TEST_STOP_AT=staged:shadow` (lock held, another
  change times out and writes nothing, the staged file is 0600 and holds no plaintext
  password, SIGKILL leaves the old hash and staged file for the next edit to remove,
  SIGCONT completes), and at `SLOPUSER_TEST_STOP_AT=renamed:shadow` (new hash active,
  no temp, another change times out, SIGKILL keeps the new hash, SIGCONT completes).
  D-194 checks ignored terminal signals while stopped just after charging,
  a root reset of another account after resume, and charge retention after
  SIGKILL following verification. Killing root `passwd` at `staged:shadow`
  must preserve both the old hash and the account's cooldown.
  Six parallel wrong attempts are bounded to
  one recorded failure after a seeded count of four. Only this burst freezes
  policy time (`SLOPUSER_TEST_ATTEMPT_TIME` in the passwd test build) and
  allows one `PASSWD_TEST_STEP_LIMIT` for the pending lock: a slopcc hash can
  outlast the 30 s cooldown. Real-time cases cover cooldown refusal of a correct
  password with unchanged state, the 30 s/60 s expiry boundaries, success reset,
  15-minute reset, root reset, and symlink/malformed/mode/hard-link/oversize/lock
  tampering with unchanged shadow and state. The shadow-ownership check needs a group
  other than the test user's primary one: a supplementary group, or root; without one
  the suite fails and says so, and `make check-env` (the first step of `make check`)
  already fails for such a user and says how to add a group. CI's test user has the
  supplementary group `slopextra` for this (D-083), also in the CI of a component's repository.
  Report in `build/reports/passwd-*.txt` (#5b).
- `make slopuser-test-ubsan-run` and `make passwd-test-ubsan-run` (part of
  `make check`) — the same scratch-root suites with the UBSan `slopuser-test`/`passwd-test`
  builds and the UBSan production `slopuser`/`passwd` refusal paths (D-056).
- `make login-initramfs-test` (part of `make check`) — checks the console-login
  archive's exact list of files (with `login-verify`, mode 0755), passwd/group/shadow
  entries, mode 0600 shadow, 4755 `passwd`, getty unit
  symlinks, the test home directory modes and owners (0700 under 0755 `/home`,
  `.profile` 0644 owned 0:0) and fixed metadata. Report in
  `build/reports/login-initramfs-*.txt` (#5b, issue #140).
- `make run-test-login-termios` (part of `run-tests`) — boots
  `build/login-survivor-initramfs.cpio`, the console-login image plus the test-only
  helper `tests/login-images/tty-survivor.c`, through `make run-login-survivor`
  (`scripts/tests/login-termios-test.py`). It checks that each session's terminal
  state is reset by the next getty: Ctrl-C at `Password:` (ECHO), `no-icrnl`,
  `verase-a`, `iuclc` with an upper-case password, suspended output (`tcooff` and Ctrl-S),
  a hostile value in every termios field checked against the complete baseline,
  and `no-cread`; it also checks that a login succeeds after each case, logs in as
  root and powers off cleanly (issue #135). The host authentication suite also
  verifies Ctrl-S recovery on a private pty and two successive CRLF reads.
- `make run-test-login` — launches `make run-login` and drives the Stage 6 #5b console
  (`scripts/tests/login-console-test.py`) through the shared D-216 verifier:
  unknown user, wrong password, the two-second
  failure delay, no password echo, a locked account, the successful session's environment
  and passwd-backed `id`/`whoami`, `pwd`, terminal, setuid `passwd` with cross-user and
  wrong-old-password refusals, a password change, logout back to the login prompt,
  old/new password verification, root login, `/etc/shadow` read as root (every hash,
  the fixtures and the one `passwd` just wrote, carries `$pbkdf2-sha256$600000$`; the
  shipped count, D-045), a wrong old password refused only after at least 1.8 s and
  not echoed, the new password not echoed, and,
  after alice's `passwd`, `/etc/shadow` root:root, mode 0600, one link, with no
  temporary file or intent record left in `/etc` (D-083), the `login` failure records
  in `sloplog`, and a clean poweroff (D-048). D-194 adds checks through the real
  `login`/`passwd` binaries: `/etc/.slopuser.attempts` root:root 0600 single-link with
  no temporary file and no leftover records, six parallel login failures with no state,
  successful login despite expired, malformed, symlinked and non-root-owned state,
  and no mutation by login. The image also has `login-verify` (D-239): as root it
  must answer with alice's IDs, refuse a wrong password and root's right one after two
  seconds with a journal entry, and refuse malformed requests and an argument without
  an answer; for alice it must check nothing. The report records the
  accelerator, the deadlines and the time of each PBKDF2 step (D-081), and the
  requested and booted image; the first check is that they are the same file. Since D-188 it also
  checks surviving same-session and detached `setsid` descendants after normal
  logout and SIGKILL, refused unprivileged console reopens, the new session's
  controlling terminal and PID 1 console logs after `vhangup`.
- `make run-test-passwd-lock` (part of `run-tests`) — boots the test-only
  `passwd-lock-initramfs.cpio` (the console-login image plus `slopuser` and the audited
  `passwd-lock-probe` test helper, two QEMU CPUs) and drives
  `scripts/tests/passwd-lock-console-test.py`. The probe runs the unmodified
  production `/bin/passwd` (asserted mode 4755, root:root) as alice, uses the
  caller's permission to SIGSTOP it at the prompt, then root to freeze it while
  holding the pending verification lock, locked, staged and renamed. After dropping
  to alice the probe must receive EPERM for SIGSTOP at all four protected stages.
  After verification resumes root must be able to reset another password.
  A waiting root group edit must finish
  after root resumes the holder. After `waitpid` confirms a stop, the probe
  checks the lock and, for database updates, the shadow inode and staging
  state again. If the child advanced past the target, root resumes it and
  waits for a successful update. The staged kill case forces both an exit
  before SIGSTOP and a stop after rename (#451). The probe must undo each
  completed change with another real `passwd` before retrying, so readers
  and the next edit still use the original password.
  The test also checks:
  at the prompt a concurrent edit succeeds without waiting for the lock;
  at the three lock-holding stages a concurrent edit gives up after the real 10 s
  timeout with the exact message and writes nothing; readers (`id`, `whoami`,
  `/etc/passwd`), a stopped-holder root inspection (the staged file is root:root
  0600, readable by root only, and contains no plaintext password) and the real
  `/bin/login` work while the lock is held; alice cannot read `/etc/shadow` or
  `/proc/PID/mem` or the staged file, and cannot change root's password; SIGCONT and
  SIGKILL recover to the documented state and cleanup at every stage; the new hash is
  active at the rename and the old password is rejected afterwards; final
  `/etc/shadow` metadata is root:root 0600 one link with no temp files; clean poweroff
  (issue #119, D-196). The report and log are
  `build/reports/passwd-lock-*.txt` and `build/logs/passwd-lock-*.log`.
- `make run-test-login-ubsan` (part of `run-tests`) — the console-login image with
  `login-ubsan`, `passwd-ubsan`, `slopbox-ubsan`, `slopsh-ubsan`, `slopinit-ubsan` and
  `sloplogd-ubsan`, booted through its own target `make run-login-ubsan`
  (`RUN_TARGET`); every login/passwd/console-session check must pass, including
  that QEMU got the UBSan image. Both UBSan console suites get 70 s per PBKDF2 step instead of 25 s (see
  "QEMU accelerator and deadlines"). Until 2026-12-06 this suite started `make
  run-login`, whose recipe sets the normal image itself, so it booted the normal login
  image (found by the PR #101 review; D-056 correction).
- `make boot-test-slopuser` in the component's own repository, and `make run-test-sdk` here (D-282) — runs
  `tests/slopuser/boot.sl` as root in the SDK's test image, with the five released programs:
  - without a shadow file no user can be added, and `check` refuses one that others can read;
  - `slopuser` adds a user, sets a password, locks, unlocks and deletes. The three files keep owner
    root and the modes 0644, 0644 and 0600, the home directory is the user's and 0700, no password is in
    `/etc/shadow`, and no temporary file is left;
  - `login-verify` answers with the user's IDs for the right password, and with zeros for a wrong, an old and an
    empty one, an unknown, a locked and a deleted user;
  - `login`, with a pipe in the place of a terminal, refuses a wrong password and starts the user's shell with
    the user's IDs after the right one;
  - in that session `/etc/shadow` cannot be read, `slopuser` and `login-verify` refuse the user, and `passwd`,
    which the script made set-user-ID root as an image has it, refuses another account and a wrong old
    password and changes the user's own;
  - `getty` refuses to run without a terminal;
  - after the user and the group are deleted, the next user gets another ID, and the old home directory
    is not theirs (#586).

## Suites that stay in Slopinux/slopinux

They run the programs with those of other components, from `login-images/` and `tests/login-images/`
(D-282). After the move they take the pinned package, which has no UBSan build (D-249).

| Suite | Needs |
|---|---|
| `run-test-login`, `run-test-login-termios`, `run-test-login-ubsan`, `run-test-passwd-lock`, `login-initramfs-test` | the images with the console login: `getty` on a real console, a session and its end, `passwd` under signals of its caller |
| `run-test-userdb-recovery`, `run-test-stage6-system`, `run-test-stage6-crash` and `run-test-stage10` | the Stage 6 and Stage 10 images |
| `run-test-gfx` | `slopgfx`, which starts `login-verify` |
| `slopuser-test-slopcc`, `slopuser-auth-test-slopcc`, `passwd-test-slopcc`, their `-ubsan-slopcc` twins, `run-test-login-slopcc`, `run-test-login-ubsan-slopcc` | `slopcc` |
| `component-selectors-test` | also the suites of `sloplogd` and `slopcrypto` |
