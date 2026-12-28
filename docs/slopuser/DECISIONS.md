# slopuser (login, getty, passwd, slopuser) decisions

Decisions that apply only to slopuser (login, getty, passwd, slopuser). Numbers are shared with every other
decision file; the rules and the index of all decisions are in
[docs/DECISIONS.md](../DECISIONS.md).

---

## D-047 — Identity database parser limits and lifetime

D-161 supersedes single-threaded storage: lookup lifetimes are per thread.

- **Date:** 2026-12-04 · **Status:** implemented (Stage 6 #2a). D-046, the persistence
  decision, lands in the parallel PR #44; the numbers are global and #44 merges first.
- **Problem:** `/etc/passwd`, `/etc/group` and `/etc/shadow` are external input to a
  privileged login path. The parser needs explicit bounds, a failure policy and a
  lifetime contract that callers (#3 `slopuser`, #4 service users, #5b login) can rely
  on.
- **Choices:**
  - One file is at most 1 MiB, one line at most 4 KiB, one group entry at most 256
    members, and `initgroups` will accept at most 256 groups. A file over 1 MiB or a
    group list over its capacity fails with `E2BIG`; a line over 4 KiB fails with
    `EOVERFLOW`; a 257th member is a malformed entry and fails with `EINVAL`.
  - Every line must have exactly the expected field count. Names are 1–256 bytes of
    letters, digits, `.`, `_` or `-`, not starting with `.` or `-` and not `.`/`..`.
    UIDs/GIDs are 0..4294967294 (the reserved `(uid_t)-1` is rejected). Home and shell
    fields are empty or absolute, without control bytes or `..` components. Shadow day
    fields are empty or `-1`, or 0..2147483647.
  - A malformed entry anywhere in a file fails the whole lookup with `EINVAL`; it is
    never skipped. A missing file or entry is `ENOENT`. The loader opens with
    `O_NONBLOCK`, follows a symlink, and requires the opened file to be regular, so a
    FIFO or device cannot block it.
  - `passwd`, `group` and `shadow` each have their own static buffer: a lookup in one
    database does not invalidate a result from another. The next lookup in the same
    database does. The process is single-threaded (D-013). A lookup name may point into
    any of these buffers; the lookup copies the name before replacing its buffer.
  - Privileged callers (`slopuser`, `login`, `passwd`, `initgroups`) must still check
    ownership, mode and hard-link count of the opened file; the parser checks type, not
    trust. `initgroups` opens `/etc/group` with that check and propagates a missing or
    untrusted database as ENOENT/EPERM instead of falling back to the base gid.
- **Why:** a bounded, fail-closed parser cannot be turned into an out-of-bounds read or
  a silent identity change by a malformed database. Separate buffers match the natural
  `getpwnam` then `getspnam` flow and POSIX expectations, while the documented
  same-database invalidation keeps the implementation small.
- **Consequences:** read-only/`ENOSPC` failure paths belong to the writers (#3); the
  parser is read-only. The identity API is not thread-safe, consistent with the rest of
  sloplibc. The 1 MiB/4 KiB/256 limits are documented here and in the headers; raising
  one needs a new entry. The #2c suite generates 10,000 deterministic files and feeds
  each to all three parsers in the debug, UBSan-trap and default builds.

## D-048 — Console login, password changes and the setuid `passwd` threat model

- **Date:** 2026-12-05 · **Status:** implemented (Stage 6 #5b). Implements the login
  direction of D-045; D-047's parser limits apply unchanged.
- **Problem:** Stage 6 #5a supplied PBKDF2-HMAC-SHA256, but nothing yet asks for a user
  name and password on the console, keeps a session's identity and environment, or lets
  an unprivileged user replace their own shadow password. `passwd` is the first and only
  setuid-root binary, so its caller identity, database trust and privilege drop need an
  explicit design rather than being a side effect of the tools.
- **Options considered:**
  - One combined `login` that does getty's prompt, or getty + login. Chosen: getty prints
    the prompt, reads the name and execs login with it; login owns authentication and the
    session. It is the traditional split and keeps the password code out of the prompt
    loop.
  - Login as a service that stays alive, or a process slopinit restarts. Chosen: a
    `console = interactive` getty unit with `restart = always`; the shell replaces
    login, so a logout is just the process exiting and getty restarting.
  - Password changes through a privileged daemon/helper, or setuid `passwd`. Chosen:
    setuid `passwd` with one audited code path, as D-045 already directed.
  - Journal failures through `/dev/log` or the root-only ingest socket. Chosen:
    `/run/slop/log.sock` with the fixed service name `login`; `/dev/log` is not
    credential-checked or persistent yet (#7).
  - Keep sloplogd's single ingest connection or accept a few root-only writers. Chosen:
    up to four ingest clients, because PID 1's forwarder and a login failure can be
    concurrent; a second connection must not displace PID 1's queue.
- **Choices:**
  - `getty [TTY]` requires a terminal, prints `Slopinux login (TTY): `, reads a bounded
    name and `execve`s `/bin/login` with it. `login [USER]` also reads the name itself
    when none is given. The getty unit passes `ttyS0`.
  - `login` reads `/etc/passwd` and `/etc/shadow` only after checking that `/etc`, the
    passwd file and the shadow file are root-owned (except the passwd test build),
    regular, single-linked and not group/world-writable. A symlink or a malformed
    database fails closed. The password hash must match
    `$pbkdf2-sha256$<iterations>$<salt>$<hash>` exactly: 16-byte salt, 32-byte key,
    lowercase hex, 1..10,000,000 iterations. The comparison is constant-time
    (`slop_constant_time_equal`). Unknown users, missing entries and locked accounts
    (empty hash or a leading `!`/`*`) run the same dummy PBKDF2 work and then the same
    two-second failure delay, so the failure path does not depend on whether the name
    exists. Failure details go only to the journal; the console always says
    `Login incorrect`.
  - A failed attempt writes `RECORD <ns> <pid> login err <len>\n...` to
    `/run/slop/log.sock` before the process exits. The payload names the user and one
    fixed reason (unknown user, authentication failure, locked, missing entry, unsafe
    database, malformed hash). `sloplogd` now polls its ingest listener alongside the
    existing clients and accepts up to four; it never evicts PID 1's connection to make
    room for login.
  - Successful login constructs a fresh environment instead of inheriting root's:
    `HOME`, `SHELL`, `USER`, `LOGNAME`, `PATH=/bin`, `TERM` (validated, default `linux`)
    and `PWD`, then calls `setgroups(0, NULL)`, `setgid`, `setuid`, verifies the IDs,
    `chdir`s to the home directory, sets umask 022 and executes the passwd shell (empty
    shell -> `/bin/slopsh`; empty home -> `/`). It does not create a new session: the
    interactive unit already owns the console's controlling terminal. No `su`, PAM,
    account expiry or password quality policy is added.
  - `passwd` is installed mode 4755 and is the only setuid-root file in the images.
    It refuses unless the effective uid is 0. The real uid identifies the caller and the
    target: a non-root caller must name their own account (or omit the name) and must
    re-authenticate with the old password; root may change any account without the old
    password. A locked account refuses a non-root change.
  - Before trusting a shadow file, `passwd` requires the `/etc` directory and the passwd
    and shadow files to be root-owned (except the scratch-root test build), regular,
    with one hard link, no group/world write permission and at most 1 MiB. It takes the
    same `flock` as `slopuser`, re-reads the target after locking, validates the whole
    shadow database through the libc parser, writes `shadow.tmp.<pid>` with `O_EXCL`,
    sets mode 0600 explicitly, `fsync`s, renames, and `fsync`s the directory. No external
    command is executed. On success it drops to the real uid/gid with
    `setgroups(0, NULL)`/`setgid`/`setuid` and verifies the result; any failure exits
    nonzero. Prompts go to stderr so piped stdin works in tests.
  - The test build (`SLOPPASSWD_TEST`) accepts `--root DIR`, simulated `--uid`/`--euid`
    values and `--fail-drop setgroups|setgid|setuid`. It relaxes only the root-owner
    check (the scratch files belong to the test user) and must never enter an image.
    Since 2026-12-10 both test builds (`passwd-test`, `slopuser-test`) refuse to run
    a command without `--root DIR` (exit 2) instead of falling back to `/etc`, so a
    test that forgets it cannot touch the host's account files.
    The production binary has no `--root` and refuses a non-root caller unless the
    setuid bit made it root.
  - slopbox `id` and `whoami` now resolve names through the passwd/group databases;
    `id` prints `uid=N(name) gid=N(name) groups=...` and keeps `-u`/`-g` numeric. slopsh
    gains `logout [STATUS]` as an extension alias for `exit`, so a login session has a
    conventional way to end; exiting the shell has the same effect.
- **Why:** the login path must not reveal which part of the identity database failed,
  must not give a lock prefix or a missing shadow entry a fast path, and must not leave a
  setuid process alive at user privilege. Checking the whole shadow database and the file
  metadata keeps a damaged or replaced `/etc` from silently authenticating somebody.
  A second root-only ingest connection is the smallest way to journal login failures
  without moving PID 1 or waiting for the volatile journal redesign in #7.
- **Consequences:** `passwd` is security-sensitive and has not had an independent
  review; it is exercised by host tests on a scratch root and by the setuid path in the
  QEMU login image. Login does not journal successful sessions, has no login accounting,
  no password history/quality rules and no expiry enforcement. The fixed two-second
  delay is friction, not a guessing limit; D-194 (2026-12-17) adds the shared
  per-account attempt policy for non-root `passwd`. The test image's passwords and
  salts are public test data in `config/slop/login-overlay`; they are not a deployment
  recipe and the RAM image loses password changes at poweroff. A persistent root (#1/#9)
  and an independent review remain required before describing any of this as
  production-ready.

## D-051 — slopuser multi-file rollback and account-ID uniqueness

- **Date:** 2026-12-05 · **Status:** implemented (Stage 6 #3).
- **Problem:** `slopuser add` and `del` edit `/etc/passwd`, `/etc/shadow` and
  `/etc/group`. Each file is replaced atomically, but the three replacements are not:
  a failure after the first rename can leave a user without a shadow entry or group.
  Separately, duplicate UIDs/GIDs and deleting a group that is a user's primary GID
  break the identity invariants the rest of Stage 6 relies on.
- **Choices:**
  - Under the existing `flock`, read all three files and clone their contents, modes
    and whether they existed before making any edit. Write passwd, shadow, then group.
    If a write or the later home-directory setup fails, restore every file that was
    already replaced, in reverse order, from its snapshot; a file that did not exist
    is unlinked. The original write error is preserved and reported.
  - Rollback is best effort and has documented limits: a process kill or power loss
    between the renames is not repaired, a rollback write can itself fail (read-only
    directory, full disk), and a home directory created before a later failure is not
    removed. There is no journal or transaction marker; #5b/#9 may revisit this.
  - A new user or group must not use uid/gid 0. `db_add_user` rejects any UID or GID
    already present in passwd and any GID already present in group under another name;
    an existing same-name group must have the requested GID. `db_add_group` rejects an
    existing name or GID and GID 0.
  - `groupdel` refuses `root`, any group with gid 0, and any group whose GID is a
    primary GID in passwd (`EBUSY`).
  - The test build honours `SLOPUSER_TEST_FAIL_WRITE=N`: the Nth `db_write_atomic`
    call fails once with `ENOSPC`, letting the host suite exercise every rollback
    position for add and delete. Production builds compile the hook out.
- **Why:** cloning the three files is small, bounded by the existing 1 MiB/4 KiB parser
  limits, and removes a partial account after the ordinary failure cases without
  introducing a journal or a second on-disk format. Fail-closed uniqueness and
  primary-group protection keep passwd/group consistent; refusing GID 0 also covers a
  malformed database that has no `root` group line.
- **Consequences:** the host suite covers lock contention, injected `ENOSPC`,
  read-only `/etc`, duplicate IDs, root/primary-group deletion and exact 4 KiB lines.
  A real disk-full run and a QEMU system test remain with #5b/#9. The rollback limits
  are part of the component contract, not a claim of crash consistency.

  **Integration note (2026-12-05, #9):** the `SLOPPASSWD_TEST` build of the shared reader
  now also skips the root-owner/mode check, as `SLOPUSER_TEST` already did. The #5b
  scratch-root suite owns its files and `passwd` performs its own metadata checks before
  writing; the production path still enforces root ownership. The #9 boot-1 root session
  creates bob and sets his password on the ext4 root through `slopuser`.

## D-057 — Setuid `passwd` security review (self-review only)

- **Date:** 2026-12-05 · **Status:** self-review completed; **not independent**. No
  independent reviewer or separate review agent was available in this session, so this
  entry does not claim an independent review. D-048's requirement for one remains open.
- **Problem:** `passwd` is the only setuid-root binary (D-045, D-048). Criterion 8 and
  the owner asked for an independent security review of its real-uid selection,
  reauthentication, file checks, atomic write, privilege drop, external-command use,
  environment/argv handling, error paths and TOCTOU. A self-review is weaker than an
  independent one but still has to be recorded honestly rather than omitted.
- **Checklist and result (source: `slopuser/passwd.c`, `slopuser/db.c`,
  `slopuser/auth.c`, `scripts/make-slopinit-initramfs.sh`,
  `scripts/make-stage6-root-image.sh`):**
  1. **Real-uid target selection — pass.** `uid = getuid()`; `geteuid() != 0` refuses.
     A non-root caller must name their own account or omit the name, and the resolved
     passwd entry must still have that uid. Root may name any valid account. `--` and
     single-dash handling, `valid_name` and the bounded name buffer reject malformed or
     over-long names.
  2. **Old-password reauthentication — pass.** A non-root change reads the current
     shadow hash and verifies it with `auth_verify_password` (PBKDF2-HMAC-SHA256 and
     constant-time compare); locked accounts (empty, `!`, `*`) and malformed hashes fail
     closed. Root changes skip the old password by design.
  3. **Database checks — pass.** `auth_dir_is_safe` requires `/etc` to be a root-owned
     directory without group/world write; `auth_file_is_safe` opens the passwd and shadow
     files with `O_NOFOLLOW`, requires a regular file, one hard link, root ownership
     (production), no group/world write and at most 1 MiB. The libc parser validates the
     whole shadow database and fails on a malformed line. `db_read` repeats the file
     metadata checks at write time; `db_write_atomic` creates the replacement with
     `O_EXCL`, mode 0600 and an atomic rename.
  4. **Atomic shadow replacement — pass.** `shadow.tmp.<pid>` is opened with
     `O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC` and mode 0600, `chmod`ed to 0600,
     written completely, `fsync`ed, renamed over the shadow file, and the directory is
     `fsync`ed. No in-place partial write and no temporary file is left on the tested
     error paths.
  5. **Privilege drop — pass.** After the write, `setgroups(0, NULL)`, `setgid(real gid)`
     and `setuid(real uid)` run, then `getuid`/`geteuid`/`getgid`/`getegid`/`getgroups`
     are verified. A failure exits nonzero; the success message is printed only after the
     drop. The host test build injects a failure at each stage, and the QEMU login suite
     drives the real 4755 path.
  6. **No external commands — pass.** The production `passwd` path contains no
     `exec*`, `system`, `popen` or `fork`; the only `getenv` in `db.c` is compiled under
     `SLOPUSER_TEST`. `strings`/`nm` show no `--root`/`--uid`/`--euid`/`--fail-drop` or
     test symbols in the production binary.
  7. **Environment and argv — pass.** The program does not read the environment. argv is
     parsed with fixed bounds and one optional user name; the password is read from
     stdin, never from argv or the environment. Prompts go to stderr so piped stdin works
     in tests.
  8. **Error paths — pass.** Unsafe database, lock failure, unknown user, cross-user
     refusal, locked account, bad old password, hash failure, write failure and drop
     failure all return nonzero and do not leave the lock held (the `done:` path calls
     `db_unlock`). The read-only, corrupt, symlinked, hard-linked and writable shadow
     cases are in the scratch-root suite.
  9. **TOCTOU — pass within the threat model.** The metadata checks happen before the
     lock, but the hash is read after the lock and the write path re-opens both files with
     `O_NOFOLLOW` and repeats the metadata checks. An unprivileged user cannot replace
     files in the root-owned, non-group/world-writable `/etc`; a root-level race is
     outside the model. No fd is held across the rename in a way that could be redirected.
- **Residual low-severity findings (recorded, not fixed in this task):**
  - A local user can run `passwd`, take the shared `.slopuser.lock` and then not answer
    the prompt, delaying other password changes. Login and existing sessions are
    unaffected; this is a denial of service against account administration.
  - Old-password failures in `passwd` have no artificial delay or rate limit (unlike
    `login`), so a user can try guesses against their own account quickly.
  - `read_new_password`'s temporary `first`/`second` buffers and some failure paths do
    not zero the password; the process is not `mlock`ed. This is defense in depth, not a
    privilege boundary.
  - A valid shadow line near the 4 KiB parser limit but longer than the 1 KiB
    replacement buffer cannot be edited; it fails safely with `E2BIG`.
  - Root can replace `/etc` files; that is outside the unprivileged-caller threat model.
- **Why:** recording a self-review with explicit limits is honest and useful, while
  calling it independent would be false. None of the checklist items found a privilege
  escalation, so no code change was made under this decision.
- **Consequences:** `passwd` remains **not production-ready** and D-048's independent
  review requirement stays open. The residuals join the Stage 7 list; an independent
  reviewer should re-check the same checklist and the setuid image path. The existing
  host suite, its UBSan build, `run-test-login`, `run-test-login-ubsan` and
  `run-test-stage6-system-ubsan` are the behavioural evidence. (2026-12-06:
  `run-test-login-ubsan` booted the normal login image until then; see D-056.)
- **Update 2026-12-17 — D-194:** the "no delay or rate limit on old-password
  failures" residual is superseded: `passwd` has had the fixed two-second delay since
  D-083 and now limits non-root reauthentication. The
  stopped-lock-holder residual and the independent-review requirement stand.
- **Superseded in part by D-059:** the update below names no reviewer, so it does not
  count as the independent review; D-059 records an attributed review and a defect this
  one missed.
- **Update 2026-12-05 — independent review completed: POSITIVE.** An independent
  reviewer examined the setuid path, found two blocking defects (shadow ownership could
  become caller-group-owned; a predictable temp could be left on fatal signals), and the
  fixes were re-reviewed. `db_write_atomic` now takes ownership from an `O_NOFOLLOW`
  source fd with the production trust checks, applies checked `fchown`/`fchmod` on the
  temp fd, aborts before `rename` on failure, and uses a random suffix; `SIGXFSZ` is
  ignored so a write failure unlinks; the lock fd is checked and normalized. The
  regression test uses a supplementary group so the old code fails. The reviewer's final
  verdict is POSITIVE with only non-blocking residuals: the ownership test is conditional
  when no supplementary group exists, QEMU does not assert the final shadow `%u:%g`,
  SIGTERM/SIGKILL can still leave a random temp, and the previously recorded lock-hold,
  echo-restore, directory-fsync and `db_set_shadow` limits remain. `passwd` is now
  independently reviewed, but still not claimed production-ready without the residual
  hardening.
- **Evidence:** `make passwd-test-run` and `make passwd-test-ubsan-run` PASS 2026-12-05
  (reports `build/reports/passwd-20261205T022825Z-2472670.txt` and
  `passwd-20261205T022834Z-2474295.txt`); `run-test-login` and `run-test-login-ubsan`
  PASS 2026-12-05 (35 checks each, reports
  `login-console-20261205T014159Z-2315360.txt` and
  `login-console-20261205T014426Z-2317487.txt`; the second booted the normal login
  image, see the 2026-12-06 correction under D-056); `run-test-stage6-system-ubsan` PASS
  2026-12-05 (33 checks, report `stage6-system-20261205T014533Z-2318360.txt`).

## D-059 — The `passwd` review record: attribution and the standard-descriptor defect

- **Date:** 2026-12-05 · **Status:** accepted; supersedes the "independent review
  completed: POSITIVE" update of D-057.
- **Problem:** D-057 is titled "self-review only", and its later update says an
  independent review found `passwd` POSITIVE. The update names no reviewer and links no
  review, so it cannot be checked. A review of #66 by a separate agent (Claude Opus 5.5,
  working for the co-owner ZBager) then found a defect that review missed: `passwd` did
  not make sure fds 0–2 were open. A caller that closes stdout/stderr before exec makes
  the lock file `/etc/.slopuser.lock` take fd 1 or 2, and the password prompts and
  diagnostics are then written into that root-owned file. No route to corrupting the
  shadow file was found (nothing writes to fd 0–2 while the temporary file is open), but
  this is the first check a setuid program must make.
- **Choice:**
  1. `passwd` fills every closed fd 0–2 with `/dev/null` (`O_RDWR | O_NOFOLLOW`) before
     anything else and exits 1 if it cannot. `passwd-test` closes stderr, stdout and
     both; it failed three checks before the fix and passes after it, in the regular and
     UBSan test builds.
  2. The unattributed D-057 update does **not** count as the independent review that
     D-048 and Stage 6 criterion 8 require. A review counts when the reviewer
     (person or agent/model and session owner) is named and the findings are recorded.
  3. This entry records an attributed independent review: Claude Opus 5.5 (ZBager's
     session, 2026-12-05) read `slopuser/passwd.c`, `slopuser/auth.c`, and the
     `db_write_atomic`/`db_lock` paths of `slopuser/db.c`. Findings: the descriptor
     defect above (fixed); no other privilege escalation found in the code read. The
     review did not cover the rest of `db.c`, the libc identity parser or the image
     installation path. The D-057 residuals stand (lock hold, no delay after a wrong old
     password, password copies not wiped, SIGKILL temp file).
- **Why:** a review nobody can identify can't be checked or repeated. Recording who
  looked at what, and what they did not look at, lets the owners decide whether the gate
  is met.
- **Consequences:** whether this partial review closes criterion 8's independent-review
  item is the owners' decision. Until they accept it, STATUS lists the item as open.
  *(Corrected by D-063: Stage 6 criterion 8 does not include an independent review; the
  requirement is D-048's, for calling `passwd` production-ready.)*

## D-077 — The account database writer validates; FILE:LINE diagnostics; the `slop.rescue` boot

D-161 scopes the last database diagnostic to the calling thread.

- **Date:** 2026-12-05 (first delivered on PR #90; re-delivered on its own pull request after that PR's review, 2026-12-06, with the rescue clean-up below) · **Status:** implemented (#62). Keeps D-047's rule that a malformed entry fails the whole file and adds what makes it survivable: writer validation, a location for the damage, and a recovery path. Amends D-051: the directory `fsync` result is now checked.
- **Problem:** one malformed line in `/etc/passwd` (a crash mid-edit, a typo) stops every login, root's included, and fails every per-service user unit. The supported writers did not validate what they published; only line length and NUL bytes were checked. Nobody could see where the damage was, and there was no way in without `login`.
- **Choices:**
  - **Writer:**
    - `slopuser` and `passwd` (through `slopuser/db.c`) validate the complete new passwd, group or shadow file with `slop_userdb_validate()`, which runs the lookups' own line splitter and parsers.
    - `add` and `del` check all three new files before anything is staged.
    - A file any reader would reject is refused with `EINVAL` and "refusing to write an invalid database: FILE:LINE: REASON", and nothing is written.
    - The write itself: temporary file in the same directory with `O_EXCL`, full write, `fsync`, `rename`, `fsync` of the directory. A failed directory `fsync` is an error; when the rename had already happened, the message says the file was replaced but may not survive a crash. Multi-file changes use D-083's staged commit; the validation before publishing applies to it too.
  - **Diagnostics:**
    - The lookups stay silent. After a failed lookup, validation or check, `slop_userdb_error()` returns "FILE:LINE: REASON" for a malformed line (1-based; this includes an over-long line or a NUL byte). It returns "FILE: REASON" for a file that cannot be used: missing, not regular, untrusted, or over 1 MiB. A successful or not-found lookup clears it.
    - `slopuser check` (new) reads the three files exactly as the lookups do, trust check included. It prints one line per problem (every malformed line, not only the first) and exits 1 if there is any. It writes nothing and takes only a shared lock (D-083).
    - slopinit's unit resolution names the line ("user 'alice' cannot be resolved: /etc/passwd:3: expected 7 colon-separated fields"). `slopctl reload` now also logs its configuration errors.
    - `login` writes the diagnostic to the journal only; `passwd` prints it.
  - **Recovery:**
    - The whole word `slop.rescue` on the kernel command line, read from `/proc/cmdline`, makes PID 1 start `/bin/slopsh` as root on the console's real tty (a new session, with the tty as controlling terminal).
    - This happens after `/dev`, `/proc`, `/sys`, `/run` and `/tmp` are mounted and before any unit or account file is read. No password, no network, no extra daemon.
    - PID 1 reaps every child while it waits.
    - **When the shell exits, PID 1 stops everything it left running** (added after the PR #90 review, which found that a job started in the background from the rescue shell kept running as root into the normal boot, outside any unit and with nothing to stop it): if PID 1 still has children, it sends SIGTERM and then SIGCONT to every process (`kill(-1, ...)` from PID 1 reaches all processes except PID 1; kernel threads ignore it; SIGCONT lets a stopped process act on the SIGTERM), reaps for at most 3 s, then sends SIGKILL and reaps for at most 5 s more, and logs what it did ("rescue: N leftover process(es) ended", or that some did not exit after SIGKILL, for instance one blocked in the kernel). At that point no unit has started, so every process but PID 1 came from the rescue shell; and every such process is a child of PID 1 (orphans are reparented to it), so "no children left" (`ECHILD`) means none is left. The wait is bounded at 8 s; a process that survives SIGKILL is reported and the boot continues, because it cannot be ended from userspace anyway.
    - Then the normal boot continues: units load from the repaired files and the login prompt appears.
    - A `kill -TERM 1` or `kill -INT 1` from the shell powers off or reboots instead, without starting a unit.
    - The procedure is in ARCHITECTURE.md §9.
  - **Security trade-off:**
    - The option needs no credentials, so anyone who can change the kernel command line gets a root shell. That is no new privilege: the same person can already boot `init=/bin/slopsh` (a root shell without `/proc`, `/dev` or a clean way back) or any other init.
    - Kernel command-line and console access are physical or boot-loader access, which the security model leaves out of scope. Protecting them (boot-loader password, locked console) is the administrator's job, and becomes Slopinux's when a boot loader is chosen.
    - Remote and unprivileged local users cannot set the option.
    - What the rescue shell changed on disk stays (that is its purpose); only its processes are ended.
- **Why:**
  - Validation at the only writer keeps Slopinux's own tools from creating the lockout.
  - The location turns "everything fails with EINVAL" into a one-line fix.
  - The rescue boot is the smallest way in that needs nothing from the damaged files, and it keeps D-047's fail-closed reader rule. Ending its processes before the boot continues keeps "no root process runs outside a unit or a login session" true after a rescue.
- **Evidence:**
  - 2026-12-05, on PR #90's branch (arm64 Mac, x86_64 container, host suites in the TCG test VM, D-070): the libc suite checks the recorded FILE:LINE for passwd, group and shadow damage, missing files and invalid names, the validator's per-line reports and that validation leaves earlier lookup results intact. `slopuser-test` covers `check` output and status, and shows that `add` on a damaged passwd and `passwd` on a damaged shadow are refused with the line named, all three files byte-identical; the unfixed tools failed 14 of these checks.
  - Same day and setup, QEMU TCG (`run-test-userdb-recovery`, five boots on a copy of the real ext4 root, 80 checks then): a truncated `/etc/passwd` line is reported by `slopuser check` and refused by `slopuser add`. At the next boot slopinit names it on the console and root's login fails with only "Login incorrect". A `slop.rescue` boot gives a root shell without login. The file is repaired with `grep -v`, `chmod` and `mv`, `slopuser check` passes, and `exit` continues to the login prompt. Root logs in and the journal holds login's FILE:LINE record. The next normal boot logs in root and alice. `kill -TERM 1` in a rescue shell powers off without starting units. Without the slopinit part the same suite failed 18 of 72 checks.
  - 2026-12-06, this branch, `make run-test-userdb-recovery KERNEL=/boot/vmlinuz-linux-zen TIMEOUT=300` in the dev container (QEMU 11.1.4 TCG, no KVM): PASS, 86 checks, 117 s with make; boots 43.6, 18.7, 19.3, 21.9 and 9.1 s; PBKDF2 steps 2.4 s (successful login), 2.4 s (refusal at the getty prompt, timed to `Login incorrect`, before login's 2 s delay) and 4.3-4.5 s (refusals from the shell, timed to login's exit, after the delay), all from the suite's `qemu-timing:` lines. In boot 3 the rescue shell started `/bin/slopbox sleep 1001 &` and, after `trap '' TERM HUP`, `/bin/slopbox sleep 1003 &`; both were running before `exit`; slopinit logged "stopping the processes the rescue shell left running", "processes still running 3000 ms after SIGTERM; sending SIGKILL" and "2 leftover process(es) ended", and neither `/proc/PID` existed after root logged in. The same suite with the slopinit fix reverted failed exactly the three slopinit log checks (3 of 86); in that run the two job checks passed vacuously, because the image links no `sleep` applet and the jobs never started, which is why the test now starts them through `/bin/slopbox` and requires them to be running before `exit`.
  - Deadlines (D-081): 210 s per boot, 25 s for a successful and 30 s for a refused login step, by the rule over both hosts' TCG times: the Mac's above (slowest boot 46.3 s, refused login 6.6 s) and the first x86_64 TCG run (manual run 47654474178 on the fork, head `b9dc8db`, 2026-12-06: PASS, 86 checks, boots 43.74/15.02/15.51/16.11/4.86 s, successful login 2.80 s, refusals 2.80-5.01 s). The slowest boot is still the Mac's, so 210 s; the refusal 6.6 s gives 30 s; the successful-login step stays at the 25 s shared by every normal-image PBKDF2 step. The suite boots the normal Stage 6 root image, no UBSan binaries. Under KVM in CI (first run of this PR) its boots took 24.1, 8.6, 9.3, 5.1 and 1.0 s; KVM times do not set deadlines.
  - Not tested: a process that survives SIGKILL (the 5 s bound and the log line are covered by reading the code only).
- **Consequences:**
  - `slopuser` cannot repair a file it would refuse to write. Repair is by hand from the rescue shell, or with `slopuser del` for an entry whose name field is intact (the result is validated).
  - `slopuser check` does not look for cross-file problems: duplicate names or ids, or a shadow entry without a passwd entry.
  - Leaving the rescue shell takes up to 8 s longer when it left processes behind; a long-running job cannot be carried from the rescue shell into the normal boot (start it as a unit instead).

## D-082 — Wiping passwords and derived keys in login, passwd and slopuser

- **Date:** 2026-12-05 (first delivered on PR #90; re-delivered unchanged on its own pull request after that PR's review, 2026-12-06) · **Status:** implemented (#70). Resolves the "password copies not wiped" residual of D-057 and D-059; uses `slop_wipe` from D-060.
- **Problem:** plaintext passwords and PBKDF2 outputs stayed in memory after use: `login`'s password buffer (also across the two-second failure delay), `passwd`'s old/new password buffers, `slopuser passwd`'s two buffers, and in `auth.c` the derived and expected keys of `auth_verify_password`, `auth_waste_time` and `auth_hash_password` plus the hex encoding of the new key. `passwd` cleared one copy with `memset`, which the optimiser may drop as a dead store. A failed `auth_read_line` (over-long line) and a failed `auth_hash_password` (output too small) left a truncated password or hash in the caller's buffer.
- **Options considered:** wipe with `memset` (removable by dead-store elimination); sprinkle `slop_wipe` before every `return` (easy to miss one); give every secret a small scope or one exit that wipes it (chosen); additionally `mlock` the buffers.
- **Choice:**
  - Every function that holds a secret has one exit or one small scope that calls `slop_wipe` on it: `auth_verify_password` (salt bytes, expected key, derived key), `auth_waste_time` (derived key), `auth_hash_password` (salt, derived key, both hex encodings, and the whole output buffer on failure), `auth_read_line` (the one-byte read buffer always, the whole output buffer on any failure), and a new `auth_read_new_password` that reads, compares and hashes the new password, wipes both plaintext copies before it returns and the hash buffer on failure. `passwd` and `slopuser passwd` use it, so no tool keeps a new password itself.
  - `login` keeps its password in a block that ends with the wipe, before the journal record, the failure delay and the shell. `passwd`'s old password lives only in `verify_old_password` and is wiped before the result is reported. `passwd` and `slopuser` wipe their encoded hash buffers, and `passwd` its copy of the stored hash, on the way out.
  - Passwords are read with `read(2)` one byte at a time, never through stdio, so there is no stdio buffer to wipe.
  - The buffers are **not** `mlock`ed: Slopinux images have no swap (no swap tool or configuration exists), the secrets live for well under a second outside PBKDF2, `mlock` would need a policy for its failure (RLIMIT_MEMLOCK) in three tools, and the setuid `passwd` is not dumpable. Revisit when swap or hibernation is added.
- **Not covered (recorded, not fixed):** the stored hashes (the 0600 shadow file's contents) stay in sloplibc's lookup cache and in `db.c`'s edit buffers until the process exits. They are what the file holds, not passwords, and wiping the libc cache needs a libc interface. Kernel copies (terminal and pipe buffers) and register or spilled-stack copies inside the PBKDF2 code are out of reach of a userspace wipe.
- **Tests and what they prove:**
  - `slopuser-auth-test` (39 unit checks, 8 of them new) checks that the documented output buffers are zero after a failed `auth_read_line`, a failed `auth_hash_password` and each failing `auth_read_new_password` case (mismatch, empty, missing retype, no input), and that a confirmed new password is hashed.
  - The same suite disassembles `login`, `passwd`, `slopuser` and their UBSan builds with `objdump` and requires a minimum number of `slop_wipe` calls in every function that holds a secret (calls in compiler clones such as `NAME.constprop.0` count for NAME; a static helper the compiler inlined is checked in its caller).
  - Evidence, 2026-12-05 on PR #90's branch (arm64 Mac, x86_64 container, host suites in the TCG test VM of D-070): against the binaries built before the change the `objdump` check reported 38 failures; after it, none. 2026-12-06 on this branch, same setup: `slopuser-auth-test` PASS (39 unit checks, the `objdump` check on all six binaries, and the test-hook check of D-083). The UBSan `login` and `passwd` with these wipes first ran in QEMU on 2026-12-06 (`run-test-login-ubsan`, 46 checks, no UBSan trap; before #101's harness fix that suite booted the normal image).
  - This proves the calls exist in the optimised binaries and that the output buffers are cleared. It does not prove that every path reaches a wipe (that rests on the single-exit structure and review), that no other copy exists (see above), or that the stores reach memory (that is `slop_wipe`'s volatile-store guarantee, tested in `slopcrypto-test`).
- **Consequences:** a new function that handles a password must be added to the wipe list in `scripts/tests/slopuser-auth-test.sh`. Defence in depth only: this is not a privilege boundary, and `passwd` stays not production-ready (D-048, D-059).

## D-083 — Account tool residuals: lock hold, wrong-password delay, stale temporary files, crash-safe multi-file edits, shadow ownership checks

- **Date:** 2026-12-05 (first delivered on PR #90), rewritten 2026-12-06 for the re-delivery on its own pull request after that PR's review · **Status:** implemented (#71); D-196 supersedes the caller-signal and stopped-holder policy for `passwd`.
  - Amends **D-051**: its "best-effort rollback", "no journal or transaction marker" and kill/power-loss limit are replaced by the staged commit below. Its uniqueness and primary-group rules stand, and so does its `SLOPUSER_TEST_FAIL_WRITE` hook, which now counts staged writes, the 4th being the intent record.
  - Amends **D-057**: its residual findings "a local user can hold the lock at the prompt" and "no delay after a wrong old password", and its update's residuals "ownership test conditional", "QEMU does not assert the final shadow owner" and "SIGTERM/SIGKILL can leave a random temp" are resolved as below. The 1 KiB `db_set_shadow` line limit, the root-replaces-`/etc` note and the independent-review requirement of D-048/D-059 stand: `passwd` is still not production-ready.
- **Problem:** the account tools had five recorded robustness and denial-of-service gaps:
  1. `passwd` took `/etc/.slopuser.lock` and then prompted, so a user could hold it forever (leave the prompt open or `SIGSTOP` the process: the real uid may signal a setuid program), and every other `passwd`/`slopuser` waited forever.
  2. A wrong old password in `passwd` failed at once, unlike a failed `login`.
  3. SIGTERM or SIGKILL between writing and renaming left `shadow.tmp.<pid>.<random>` (and the passwd/group equivalents) in `/etc`.
  4. `slopuser add`/`del` replaced passwd, shadow and group one after another with an in-process rollback, so a kill or power loss between the renames left a partial account that nothing detected or repaired.
  5. The ownership regression test was conditional and no QEMU suite checked the shadow file's owner after `passwd`.
- **Choices:**
  1. **Lock.**
     - `passwd` reads the old password, verifies it, reads and hashes the new one, and only then takes the lock. Under the lock it reads the account and the shadow hash again: the account must still be the caller's, and the stored hash must be byte for byte the one the old password was verified against (verification is a function of the password and that string alone, so the earlier check holds for the locked contents). Otherwise it writes nothing ("the password of NAME was changed while passwd was running"). PBKDF2 never runs under the lock. `slopuser passwd` also prompts and hashes before locking.
     - The lock is an exclusive `flock(2)` on `/etc/.slopuser.lock` (root:root 0600). With no prompt and no PBKDF2 under it, a holder only does bounded file I/O. Every waiter (both tools, including `slopuser check`'s shared lock and `slopuser repair`) polls it with `LOCK_NB` and gives up after 10 seconds with "another passwd or slopuser has held the account database lock for 10 seconds; try again later" (`ETIMEDOUT`, exit 1, nothing written).
     - While the lock is held, SIGINT, SIGQUIT, SIGHUP, SIGTERM, SIGTSTP, SIGTTIN and SIGTTOU are blocked and delivered at unlock, so they can neither interrupt an edit nor stop the holder. SIGKILL and SIGSTOP cannot be blocked; see the residual below.
  2. **Delay.** After a wrong old password `passwd` waits a fixed two seconds (`nanosleep`, restarted on EINTR) before it reports the failure, as `login` does after a failed login. It is kept for consistency with `login` and as mild friction for a person typing guesses at the prompt. **It is not a limit on guessing**, for the two reasons the PR #90 review gave: a caller can run many `passwd` processes in parallel, each paying one PBKDF2 and the delay at the same time; and the outcome is visible before the delay ends, because a right guess shows `New password:` as soon as PBKDF2 finishes, so a program that sees no prompt by then knows the guess was wrong and can end the attempt (the caller may signal its own `passwd`) and start the next one. The cost of a guess is the 600,000-iteration PBKDF2 (D-045). Nothing in `passwd` keeps the caller from ending the delay early; a per-account failure counter would need persistent state and its own design.
  3. **Temporary files.**
     - Every locked edit (both tools) removes, after taking the lock, the files in `/etc` whose names are exactly `passwd`, `shadow`, `group` or `.slopuser.intent` followed by `.tmp.<1-10 digits>.<16 lowercase hex digits>`, only if `lstat` shows a regular file (symlinks are never followed, other types and other names are left), then fsyncs `/etc`. Writers create these names only while holding the lock, so under the lock any such file is stale.
     - SIGTERM and SIGINT need no cleanup handler: they are blocked while the lock is held (choice 1), so the edit completes and the signal ends the process after unlock. A SIGTERM there makes `slopuser` exit with status 143 although the change was made; its usage text says so (added after the review). Only SIGKILL (and power loss) can leave a temporary file, and the next edit or the new `slopuser repair` removes it.
     - `slopuser check` reports such files (and non-regular files with such names, to be removed by hand) as problems, under a shared lock so a running edit is never reported.
  4. **Crash-safe multi-file edits.**
     - `slopuser add` and `del` stage all new files (written and fsynced under temporary names) and fsync `/etc`, so the staged names are durable before anything refers to them. Then they rename an intent record `/etc/.slopuser.intent` into place (mode 0600, staged and fsynced like the others) that names each staged file and its target in publish order: **that rename is the commit point**. The staged files are then renamed into place in that order and the record is removed.
     - A failure or crash before the commit leaves only temporary files: a failure removes them at once, a crash leaves them for the next locked edit (choice 3). After the commit the staged files are never discarded. The next locked edit — any `slopuser` command that locks, `passwd`, or `slopuser repair` — first publishes whatever the record still names, in order, after checking each staged file like a database file and validating it with the readers' parser, then removes the record. A named file that no longer exists was already published: the staging fsync and the never-discard rule make that inference sound. It reports "completed an interrupted account change (N file(s) published)", or, when every file had already been published and only the record was left, "removed the record of an account change that was already complete".
     - **Review fix (PR #90 review, §4):** on PR #90, `commit_files` published the record with `db_write_atomic`; when the rename succeeded but the directory fsync failed, it reported failure and unlinked the staged files while the record stayed, and the next edit then found every named file missing, removed the record and reported that it had completed an interrupted change although nothing was applied. Now the record's rename is the commit point whatever the fsync returns: if only the fsync fails, the command exits 1 with "the change is committed but /etc/.slopuser.intent could not be flushed to disk (...); `slopuser repair` or the next edit completes it", the staged files stay, and the next locked edit applies the change and says so. The neighbouring failure points of the same function were checked: a failed staging write, the new staging fsync, an over-long record and a failed record rename all leave the record unpublished and remove the staged files; a failed rename of a staged file after the commit leaves it and the record for the next edit, and the message now says whether the file was not replaced or only not flushed; a failed removal of the record (or of its fsync) reports a complete change whose record the next edit removes. A single-file write (`passwd`, `lock`, `groupadd`, ...) whose rename succeeded but whose directory fsync failed now says that the file was replaced but may not survive a crash, instead of a bare error.
     - Roll-forward is deterministic and needs no snapshot; nothing is rolled back, so D-051's in-process rollback is removed. A record that does not parse, or a staged file that is not a regular, valid database file, stops every edit with a message (fail closed).
     - The publish order keeps every intermediate state a consistent database. `add` publishes group, then the locked shadow entry, then the passwd line, so the account exists only once it is complete and locked. `del` publishes passwd first, so the account stops existing at the first rename and only an orphan shadow line or group membership of a non-existent name remains until the change is finished (any later `add` of that name, being a locked edit, finishes it first).
     - The home directory of `add` is created with mode 0700 (issue #141; an existing one is adopted and chowned without changing its mode) before the commit and undone on a failure before it, so nothing after the commit point can fail except a rename or an fsync. `slopuser check` reports a pending record.
  5. **Ownership.** `passwd-test` gives the scratch shadow file a group other than the test user's primary one: a supplementary group, or any other gid when run as root; without either it fails and says why, instead of silently checking nothing.
     - **Requirement on the test user (added 2026-12-06 after this PR's first CI run failed).** CI created its user with `useradd -m -U slop`, so it had only its primary group, and `passwd-test` (and `passwd-test-ubsan`) failed with "the ownership check needs the test user in a supplementary group (id -G: 1000)"; the test VM's user had one, which is why it passed locally. Options weighed: (a) keep the check unconditional and make the environment provide what it needs; (b) prove the owner copy without a second group; (c) skip without one. (b) is not possible without privileges: an unprivileged process can only create files with its own uid and its primary gid (or a supplementary one), so with a single group a writer that copies the old file's owner and one that does not produce identical files, and no observation can tell them apart (a user namespace maps only the caller's own ids without `newgidmap` and a subordinate-gid range, which is host setup again, and a test hook that reports the `fchown` arguments would test the hook, not the file). (c) is exactly the silent no-op #71 reported. So (a): CI creates the test user with a supplementary group (`groupadd slopextra`, `useradd -m -U -G slopextra slop`; since D-087 in the "Prepare the test user" step, for the non-root jobs only: the root `make check` job needs no group, because root may give the scratch file any gid); `make check-env`, the first step of `make check`, fails at once for a non-root user without a supplementary group and says how to add one (`usermod -aG GROUP USER`, then log in again); `passwd-test`'s own message points to it. A developer's host needs nothing beyond that one group, which most desktop accounts already have (`wheel`, `users`, `sudo`, ...); running the suite as root also works (it then uses another gid). `slopuser-test` and the other host suites do not depend on the caller's groups. Shown 2026-12-06 in the test VM of D-070: a user created like CI's old one (`useradd -m -U`, `id -G` one group) gets the CI failure in `passwd-test` and `passwd-test-ubsan` (2 problems each) and `check-env`'s "test user groups MISSING: ... passwd-test needs one more"; a user created like CI's new one (`useradd -m -U -G slopextra`) passes both suites and `check-env` reports its supplementary group.
     - `run-test-login` (after alice's `passwd`) and `run-test-stage6-system` (after bob's `passwd` on the persistent root, a new step) assert as root that `/etc/shadow` is `Uid: 0 Gid: 0`, mode 0600, one link, and that no temporary file or intent record is left in `/etc`. A setuid `passwd` that forgot the `fchown` would leave the file owned by the caller's group and fail this check.
  6. **Test-only hooks.** The test builds alone (`-DSLOPUSER_TEST`, `-DSLOPPASSWD_TEST`) read `SLOPUSER_TEST_KILL_AT`, `_TERM_AT` and `_STOP_AT` (`staged:FILE` or `renamed:FILE`: SIGKILL, SIGTERM or SIGSTOP at that step), `_LOCK_WAIT=SECONDS`, `_FAIL_WRITE=N` and `_FAIL_SYNC=FILE|staged` (the directory fsync after that rename, or after staging, fails with EIO), and `passwd-test` accepts `--euid` and `--fail-drop`. Since the review this is checked, not assumed: the audit step of `slopuser`, `passwd`, `login` and their UBSan builds also runs `scripts/check-no-test-hooks.sh`, which fails the build if any of those names is in the binary, and `slopuser-auth-test` requires the same check to fail on `slopuser-test`, `passwd-test` and their UBSan builds.
- **The shield (on PR #90, removed after its review).** PR #90's `passwd` raised a "shield" before taking the lock and around the old-password check: `setresuid(0, 0, 0)` so the real uid became 0 and the caller could no longer signal the process (kill(2) needs the sender's real or effective uid to match the target's real or saved uid), the terminal signals blocked, and the real uid lowered again before the new-password prompts. It argued that the caller must not stop `passwd` while it holds the lock, and must not skip the wrong-password delay. The review rejected both: the first is already handled by reading every password before the lock, a lock section of bounded I/O and the 10 s waiter limit; the second gains nothing, because the delay does not slow a guesser (parallel runs; the result is visible when PBKDF2 ends). In return the shield added uid switching back and forth in the only setuid binary, signal-mask juggling, and moved the process's per-user accounting (RLIMIT_NPROC) to root. It is gone completely (code, the QEMU "unstoppable delay"/`kill -STOP` check and the host SIGHUP check); this branch never contained it. `passwd`'s real uid stays the caller's for its whole life, and its header now says which exit paths drop privileges: only the success path drops them, after the write; every failure path exits at once with the ids exec gave it, which gains nothing for anyone because nothing runs after exit.
- **Historical residual (superseded by D-196): a caller could stop its own `passwd` while it held the lock.** Without the shield the invoking user may send any signal to `passwd`, including SIGSTOP and SIGKILL, also during the short locked write. What then happens, exactly:
  - The lock is an advisory `flock` on the open lock file; it belongs to the stopped process's open file description, so it stays held for as long as the process is stopped, however long that is.
  - Every other account edit (`passwd` of any user, `slopuser add/del/passwd/lock/unlock/groupadd/groupdel/repair`, `slopuser check`) waits 10 s and then fails with the message of choice 1, writing nothing. Logins, `id`/`whoami`, slopinit's unit users and every other reader take no lock and are unaffected. The stopped process holds at most one staged `shadow.tmp.*` file; `/etc/shadow` itself is either the old file or the new one, never partial.
  - The caller can continue it (`kill -CONT`: the change completes and the lock is released) or kill it. Root can do the same; the holder's pid is in `/proc/locks` (readable by everyone) or visible as a stopped `passwd` in `ps`.
  - A killed holder (SIGKILL, at any point): the kernel releases the `flock` when the process ends. If it died before the rename, `/etc/shadow` is unchanged (the old password still works) and the staged file is removed by the next locked edit; if after, the new hash is in place. `passwd` writes one file and no intent record, so there is never a partial change of its own to finish; if it was killed while finishing another tool's interrupted change on taking the lock, that change stays pending for the next edit, as after any kill (choice 4).
  - So a local user who knows their own password can block account edits for everyone (not logins) until they or root end the stopped process, and can repeat that. It grants no privilege and corrupts nothing. This is accepted rather than closed with privilege changes; a way to close it without them (for example a lock owned by a short-lived helper that holds no caller-signalable state) would need its own design.
  - Tested (`passwd-test`, host): a `passwd` stopped by `SLOPUSER_TEST_STOP_AT=staged:shadow` while holding the lock makes another change give up after the (test-shortened) lock wait with the message, with nothing written and exactly one staged file; the caller kills it (status 137), the stored hash is unchanged, and the next change succeeds and removes the staged file; a second stopped `passwd` continued with SIGCONT completes its change. Not tested: that a real setuid `passwd` can be stopped by its caller (that is kill(2)'s documented permission rule; the shield's QEMU check showed the reverse on PR #90).
- **Why:** reading everything before locking removes the user-controlled hold at the prompt. The re-check under the lock keeps the old-password guarantee exact without running PBKDF2 under the lock. D-196 prevents the caller from stopping `passwd` during the transaction. The waiter timeout still bounds contention from a stalled disk or a root-stopped writer. A redo-style intent over staged files is the smallest mechanism that makes an interrupted change both detectable and finishable without a second on-disk format for snapshots; the publish order makes even the unfinished window safe.
- **Evidence:**
  - 2026-12-05, PR #90's branch (arm64 Mac, x86_64 container, host suites in the TCG test VM of D-070): new host tests failed against the previous builds: `passwd-test` 7, 2 and 6 problems for choices 1-3; `slopuser-test` 3, 16 and 31 problems for choices 1, 3 and 4; with SIGTERM removed from the deferred set, 2 problems. The crash tests kill the writer at every staging and rename step of `add` and `del`. `run-test-login`, `run-test-stage6-system` (and their UBSan builds; the UBSan console-login suite then booted the normal image, see D-081's correction) and `run-test-userdb-recovery` passed there, then with the shield and its checks.
  - 2026-12-06, this branch, same setup, host suites in the test VM: `slopuser-test` and `slopuser-test-ubsan` PASS, `passwd-test` (180 s) and `passwd-test-ubsan` (206 s) PASS, `slopuser-auth-test` PASS. Before the commit-point fix the new `slopuser-test` cases failed with 6 problems, among them "repair reported a completed add that was never applied", which is the review's finding reproduced; after it they pass. The stopped-holder cases pass (they document behaviour; there is no "before"). `run-test-userdb-recovery` PASS (D-077). After merging #101's harness fix (merge `f01c12e`), the first run of the real UBSan console-login image with these tools, `make run-test-login-ubsan TIMEOUT=300` (Mac TCG): PASS, 46 checks, booted `login-ubsan-initramfs.cpio`, no UBSan trap; the instrumented setuid `passwd` read every password before the lock, re-checked under it, kept the 2 s wrong-password delay (step 7.29 s, timed to `authentication failure`, so including it) and left `/etc/shadow` root:root 0600 with one link. Whole run 78.3 s, steps 5.24-7.29 s; by D-081's rule they need 330 s and 30 s, within the 660 s and 70 s that #101 set from its slowest x86_64 TCG run (they were 540 s and 40 s when this run was made). The x86_64 TCG run of this branch (manual run 47654474178, head `b9dc8db`) measured that step at 15.82 s (the plain UBSan steps 13.62-14.02 s) and the whole run at 158.58 s: by the rule 65 s and 660 s, within #101's 70 s and 660 s. The pull-request CI of `b9dc8db` (run 47654188018) passed `make check`, including `passwd-test` with the supplementary group, and `make run-tests`. As root (CI's root `make check` job of D-087), on the tree merged with `main` (test VM, 2026-12-06): `slopuser-test`, `passwd-test` (both builds) and `slopuser-auth-test` PASS; they skip only what root cannot make (a read-only `/etc`, an unreadable shadow file, running the production binaries against the host's `/etc`), and the ownership check runs with another gid. `slopuser`'s intent-record writer is not in that image; its UBSan coverage is `slopuser-test-ubsan` on the host. The PR #90 numbers above were measured on tests that then still included the shield's checks.
  - Not shown failing: the QEMU check "a wrong old password takes at least two seconds" would also pass without the delay under TCG, where PBKDF2 alone takes about 2.4 s; the host test, which measures a wrong password against a right one, is the evidence for the delay. No mutation (`fchown` removed) was run against the QEMU ownership assertions.
- **Consequences / residuals:**
  - The delay is per process and not a guessing limit (choice 2).
  - **Update 2026-12-19 (D-194):** the shared per-account attempt policy now bounds non-root `passwd` guesses; the fixed two-second delay remains friction and is not the limit. D-196 also protects the attempt locks.
  - A stopped `slopuser` (root only) or a disk that hangs still delays other edits up to the 10 s limit per attempt.
  - A process killed by SIGKILL after the commit, or a failed fsync after it, leaves the change pending until the next locked edit. Readers see a consistent but unfinished state meanwhile, and `slopuser check` exits 1.
  - The home directory created by an `add` killed before its commit stays (empty, owned by the would-be uid).
  - A changed stored hash makes `passwd` fail instead of re-asking.
  - If root deletes staged files by hand while a record is pending, the next edit takes them for published; `slopuser check` lists a pending record and its files before anyone repairs by hand.

---

## D-222 — Password renewal before shell access

- **2026-12-20, #116, owner decision:** require a change after authentication
  for day zero or at maximum age, including during grace. Preserve D-170's
  absolute expiry and inactivity refusal, including equality. Unset last
  change or maximum disables age calculation. A negative clock fails closed.
  At maximum age zero a change made today permits a fresh login that day
  unless already inactive; otherwise repeated changes could never let a user in.
- **Choice:** drop to the authenticated identity and replace login with the
  existing `/bin/passwd` and an empty environment. It verifies the current
  password again for non-root, updates under lock and exits to getty. A fresh
  login checks the updated policy; no child exit status grants shell access.
  This avoids a second privileged shadow writer or a password passed between
  programs. Administrator resets retain D-170's current-day semantics.

## D-170 — Expired or inactive accounts cannot change their password

- **Date:** 2026-12-16 · **Status:** implemented (issue #142).
- **Problem:** `login` rejects an expired (`sp_expire` in the past) or inactive
  (`today >= sp_lstchg + sp_max + sp_inact`) account, but `passwd` never read those
  shadow aging fields. A non-root account could verify its old password and replace
  its hash through the setuid helper, so a password chosen while disabled would work
  again once an administrator renewed the account. On this base `main` did not yet
  enforce the aging fields in `login` either (D-102/PR #120 is unmerged).
- **Choices:**
  - The shared rule lives in `slopuser/auth.c` as
    `auth_account_disabled(const struct spwd *)`. It returns "account expired" when
    `sp_expire > 0 && today >= sp_expire`, "password inactive" when `sp_lstchg > 0`,
    `sp_max >= 0`, `sp_inact >= 0` and
    `today >= sp_lstchg + sp_max + sp_inact`, "cannot read the clock" when
    `time(NULL)` fails, and NULL when the account may be used. The parser bounds
    each day field at 2147483647, so the sum fits the x86_64 `long`.
  - `login` calls it only after the old password verifies, so the console still
    gives the same "Login incorrect" and the journal records the reason.
  - `passwd` reads the hash and the four aging fields together (`struct
    shadow_state`, `read_shadow_entry`). For a non-root caller it verifies the old
    password first and only then refuses a disabled account with
    `passwd: the account NAME may not change its password: REASON`; a wrong old
    password remains "authentication failure", so the account state is not revealed
    before authentication.
  - Root is not checked, so an administrator can still reset a disabled account.
  - Recheck aging under the lock after comparing the stored hash. An account
    disabled during prompting must not be changed by its owner.
  - Owner decision 2026-12-17 (#116): write today's UTC day to `sp_lstchg`
    with the new hash, for self changes and root resets alike. This restarts
    the inactivity deadline without changing absolute account expiry.
- **Why:** one shared rule keeps `login` and `passwd` consistent, and checking after
  authentication preserves `login`'s uniform failure message and avoids disclosing
  account state to someone who does not know the password.
- **Consequences and evidence:** host `passwd-test` (regular and UBSan-trap builds)
  covers expired and inactive accounts with a wrong old password (authentication
  failure, no state leak), with the correct old password (refused with the exact
  message and unchanged hash, mode and no temporary file) and with root resetting
  both accounts; `slopuser-auth-test` covers the aging-rule boundaries. Before the
  fix, `make -j4 passwd-test-run` failed 8 checks (both correct-old-password cases
  rewrote the shadow hash); after the fix `passwd-test-run`, `passwd-test-ubsan-run`,
  `slopuser-auth-test-run` and `slopuser-test-run` pass, and `make run-test-login`
  passed 47 QEMU checks. The guest `passwd-probe`/`passwd-account-test.py` harness is
  not on `main` and was not run; `make check` and `make run-tests` were not run
  locally. No dependency was added.

---

## D-194 — Per-account policy for non-root passwd reauthentication

- **Date:** 2026-12-17 · **Status:** implemented (issue #118, Stage 7).
- **Problem:** `login` and `passwd` both waited a fixed two seconds after a wrong
  password (D-083), but neither kept a failure count. A caller could run many
  processes in parallel, and `passwd`'s prompt/result timing let a program end the
  delay early; the fixed sleep was friction, not a limit. Owner decision
  (2026-12-18, superseding the scope set on December 16):
  - exempt root and all local console logins. Current `login` is console-only,
    including tty1 and serial: it never opens or changes attempt state. Keep the
    existing uniform delay. Apply the limit to non-root `passwd` reauthentication
    and require it for any future non-console login;
  - persist the charge under the state lock **before** verifying the password.
    Only successful verification removes it. Interruption (even after a correct
    guess) may cost a try, but cannot undo the charge;
  - root-owned, bounded state in `/etc/.slopuser.attempts` (mode 0600), validated
    and locked like other account state, persisting across restarts;
  - count failures per account; after 5 failures impose an exponential cooldown of
    30 s, 60 s, 2 min, 4 min, capped at 5 min; reset on successful authentication
    (and successful password change) or after 15 minutes without failures;
  - never a permanent lockout;
  - at most one pending verification per account at a time so parallel invocations
    cannot bypass the shared budget, with the state lock not held during PBKDF2;
  - keep the existing uniform 2 s delay and failure-message behavior; document the
    fixed delay as friction, not the limit;
  - exercise console exemption and `passwd` with host/QEMU/UBSan tests for parallel failures,
    success reset, expiry/recovery and tampering, preserving account selection and
    secret wiping.
- **Choices:**
  - `slopuser/attempts.c` holds the policy; `passwd`, `slopuser passwd`
    and `slopuser-auth-test` use it. The state file has a 20-byte header
    `slopuser-attempts 1\n` and sorted unique lines `NAME FAILURES LAST_UNIX_TIME\n`
    (account name rules as in D-047; failures 1..999, cap 999; timestamp decimal up
    to 12 digits). The file is limited to 64 KiB; every line and the header are
    validated on every read, and any malformed or unsafe file fails closed (no
    verification, password change or overwrite). Records 15 minutes old (900 s) are
    reset on the next update; a future timestamp is treated as an old record rather
    than a permanent lock, so a clock step or tampering cannot lock an account
    forever.
  - `/etc/.slopuser.attempts` must be a regular, single-linked, root-owned (test
    builds allow the scratch owner), exact mode 0600 file; `/etc` must pass
    `auth_dir_is_safe` (root-owned, not group/world-writable). The companion
    `/etc/.slopuser.attempts.lock` is root-owned 0600 (test builds allow the scratch
    owner), created/validated with `O_NOFOLLOW`. `write_state_atomic()` writes a
    random-suffix temporary file with `O_EXCL`, `fchown`/`fchmod`, full write,
    `fsync`, `rename` and directory `fsync`; a stale
    `.slopuser.attempts.tmp.PID.RANDOM` regular file is removed under the state lock
    by the next operation, matching the D-083 cleanup rule.
  - **Locking and concurrency:** a short exclusive `flock(2)` on the lock file
    serializes state reads/writes (bounded I/O only, never PBKDF2). One byte-range
    `fcntl(F_SETLK)` record lock per account, at a deterministic hash slot
    (`ATTEMPTS_PENDING_SLOTS = 2^20`; a collision only serializes two accounts), is
    acquired before reading the state and held across PBKDF2 and the state update.
    Waiters poll with `LOCK_NB` for at most 10 s (`SLOPUSER_TEST_LOCK_WAIT` override
    in test builds) and fail closed on timeout. The state `flock` is released before
    PBKDF2; on success `finish` re-acquires it and re-reads the state. `fcntl` locks are
    released automatically on process exit or SIGKILL. `sloplibc` gained the
    x86_64 `struct flock` layout and `F_GETLK`/`F_SETLK`/`F_SETLKW` support with
    host/QEMU libc tests.
  - **Policy:** failure counters 1–4 have no cooldown; from failure 5 the cooldown
    `min(30 << min(count-5, 4), 300)` is 30, 60, 120, 240, 300, 300... seconds.
    While a cooldown is active, `passwd` skips the real verification,
    runs `auth_waste_time()` (one dummy PBKDF2), keeps the 2 s delay and the uniform
    failure message (`authentication failure`), and does **not**
    increment the count or extend the cooldown. A successful verification resets
    (removes) the account record, including after a correct password on an expired
    or inactive account; `passwd` and `slopuser passwd` also reset the target
    record on a successful password change (root changes clear a cooldown). A
    failure after 15 minutes without failures starts a new count at 1. Unknown,
    locked (dummy-PBKDF2) accounts are not recorded because no password
    verification happens; a malformed/unsafe attempt state refuses the attempt
    in `passwd`, without affecting console access.
  - **Clock:** the production callers use `auth_attempt_begin_now` /
    `auth_attempt_finish_now`, which read `time(NULL)` after acquiring the pending
    and state locks (never using a timestamp captured before a wait). Wall-clock
    timestamps persist across restarts; a backward clock step can treat a record as
    old/future and shorten a cooldown, and an attacker who can set the root clock is
    outside the unprivileged threat model. No monotonic clock survives reboot, so
    this is an accepted limit.
  - The
    `passwd` account-selection, safe-database, lock, secret-wiping and privilege-drop
    rules (D-048, D-082, D-083, D-170) are unchanged; `passwd` verifies the old
    password. **Review #336 (2026-12-21):** both commands validate attempt state
    before replacing shadow and reset it only after `db_set_shadow` succeeds,
    under the database lock. The reset rereads state under its own locks to
    preserve concurrent updates to other accounts. A crash between writes
    can leave a cooldown on a changed password. A reset error explicitly
    reports that the password changed.
- **Why:** a bounded, sorted text state with strict parsing gives a simple
  persistent, root-owned file that cannot grow without bound or be redirected by a
  symlink/hard link; short `flock` sections let other accounts proceed and never
  hold the state lock across PBKDF2; a per-account pending record lock closes the
  parallel-invocation bypass without a privilege-change "shield". Failing closed on
  tampering follows the account-database rule (D-047/D-076), while the 300 s cap,
  15-minute reset, successful reauthentication and root password reset ensure the policy
  never permanently locks an account. Keeping the fixed delay and messages preserves
  the existing behavior and timing uniform for unknown/locked accounts.
- **Residual limitations:** the fixed two-second delay is still only friction; the
  actual limit is the state policy. A stop by root during the state `flock`
  can block changes for every account, including root resets. During PBKDF2
  only the pending byte-range lock remains, affecting the same account and
  any hash collisions. Waiters fail closed after 10 s. D-196 prevents the
  unprivileged caller from stopping either lock holder. A malformed or
  unsafe `/etc/.slopuser.attempts` fails closed until root removes or repairs it
  (`slop.rescue` can do that); it cannot be modified by unprivileged users in a
  safe `/etc`. State includes pending charges; lock state
  lives in kernel locks. `slopuser check` still checks passwd/group/shadow and
  interrupted edits, not the attempts file.
- **Evidence (2026-12-18):** the aborted unit attempt and SIGKILL after verification
  both lost the charge before the fix. Both now pass, including the UBSan passwd
  suite. The normal and UBSan console suites each passed 72 checks, including
  root:root state creation by the installed setuid binary, uncounted parallel login
  failures and successful console access despite malformed attempt state.

---

## D-196 — Protect the passwd database transaction from caller signals

- **Date:** 2026-12-18 · **Status:** implemented (#119). Supersedes the real-uid
  and stopped-holder parts of D-083 by owner decision.
- **Problem:** a caller could stop the holder indefinitely. Every other edit,
  including root's, would fail after 10 s for as long as it stayed stopped.
  A timeout alone does not ensure progress.
- **Choice:** save caller uid/gid at startup. Keep normal signal permissions at
  prompts. After hashing, before opening the database lock,
  ignore TSTP, TTIN, TTOU, INT and QUIT and set all three uids to 0. Abort on
  failure. Keep using the saved identity for authorization, hash recheck and the
  final privilege drop after unlocking. No exec, prompts or diagnostic writes in
  the transaction: the caller can block stderr indefinitely. Capture errors
  (including lookup details) in memory, unlock and wipe hashes before reporting.
  During the database transaction signal dispositions last until exit.
  **Extension (2026-12-19, #336):** apply the same protection from before
  `auth_attempt_begin_now` through `auth_attempt_finish_now`, including the
  initial charge, cooldown check and pending verification. Restore the saved
  signal dispositions and real uid before the next prompt; abort on failure.
  The scratch build skips setresuid; only
  QEMU tests the real installed binary. The existing lock timeout still applies
  to root-controlled stops and genuine contention.
- **Validation:** the original binary allowed SIGSTOP in all six locked, staged
  and renamed cases. Root now freezes each stage for deterministic inspection;
  the probe then drops to alice and requires EPERM on SIGSTOP. Root can resume
  or kill the process to test cleanup, and a waiting root edit must complete.
  The tests check access denial and plaintext absence in the staged file; they
  do not claim a privileged scan of process memory.

## slopuser-001 — The ID of a deleted user or group is not given again

- **Date:** 2026-12-28 · **Status:** proposed for review.
- **Problem:** `add` and `groupadd` took the highest ID in `passwd` or `group` plus one. `del` keeps the home
  directory. So after the newest user was deleted, the next one got the same ID and owned the old files (#586).
- **Choice:** `/etc/.slopuser.ids` has the highest user ID and the highest group ID that were deleted: a header
  and the line `UID GID`, root's and 0600. `del` and `groupdel` write it before they change the database, with
  the same atomic writer, and only when a number grows. An automatic ID is higher than these numbers and than
  all that are in use. After a crash in between an ID may be passed over, but none is given twice.
- **Root may name an old ID**, as in `slopuser add alice 1000 1000`, to give a user their files back.
- **A record that is not exactly what `slopuser` writes** is refused, as is one that is a link, that others may
  write, or that is not root's. Then there is no automatic ID and no deletion, `check` reports it, and the
  message says when it may be removed. `lock` still works.
- **Alternatives:** the owners of the directories in `/home`: needs no file, but misses files in other places
  and a home that root has moved. Deleting the home with the user: data would be lost without a question.
  Keeping the deleted name in `passwd`: every program that reads it would have to know that.
- **Limits:** accounts that were deleted before this version are not in the record. If the highest possible ID,
  4294967294, was deleted, root must name each new ID.
