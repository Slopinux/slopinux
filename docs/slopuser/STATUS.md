# slopuser status

Only verified facts, current state only: replace outdated text, do not add a log
(AGENTS.md §2). Older evidence: [STATUS-ARCHIVE.md](../STATUS-ARCHIVE.md).

## In progress

| Agent / model | Since | Task |
|---|---|---|

## State

### slopuser

- **State:** SYSTEM-TESTED
- **Implemented:** `slopuser` add/del users and groups, lock/unlock, PBKDF2 password set (prompted and hashed before the lock), `check` (every problem as `FILE:LINE: REASON`, D-077) and `repair`; every new file validated with the readers' parser before it is published (D-077); atomic `fsync`+rename writes under `flock` with a 10 s waiter limit and deferred termination signals; multi-file edits committed through an intent record and finished by the next locked edit, stale temporary files removed (D-083); successful `slopuser passwd` resets the target `/etc/.slopuser.attempts` record and malformed attempt state refuses the change (D-194); the ID of a deleted user or group is not given again (slopuser-001); duplicate UID/GID and primary-group protections; passwords and hashes wiped (D-082); test binary with `--root` and fault hooks that the audit of the installed binary rejects (D-083)
- **Missing:** a real disk-full run
- **Builds:** ok 2026-12-05 (ELF audits)
- **Tests:** `slopuser-test` host suite in the regular and UBSan-trap test builds: users, groups, password hash, lock/unlock, duplicate names/UIDs/GIDs and a second uid/gid 0, root/primary-gid/group-gid-0 deletion refusal, held-`flock` contention, modes, read-only `/etc`, exact 4 KiB line and rejection above it, injected-`ENOSPC` add and delete that change nothing, `add`/`del` killed at every staging and rename step, a failed directory fsync before and after the commit point, lock wait limit, missing-user `passwd`/lock/unlock, attempt-record reset and malformed-state refusal, new IDs after a deletion and a damaged record of them, exact production non-root diagnostic and the usage text's exit status 143; `libc-test` also covers the 4 KiB parser boundary and 256/257-group lists; the Stage 6 #9 boot-1 root session creates bob (uid 1001) and sets his password on ext4; reports in `build/reports/`
- **Known problems:** a home directory created by an `add` killed before its commit stays; a committed change interrupted by a kill or a failed fsync stays pending (consistent, `check` exits 1) until the next locked edit (D-083); `ENOSPC` and fsync failures are injected, not a full or failing disk; test build only for `--root`

### getty/login

- **State:** SYSTEM-TESTED (RAM initramfs and ext4 root)
- **Implemented:** `getty` prompt on `ttyS0` and, in the VGA image, on `tty1` (D-124), complete terminal baseline reset before every prompt (`reset_terminal`, `TCOON` and IXON-off `TCSANOW` under N_TTY before `TCSAFLUSH`, D-195), `login` strict PBKDF2 verification with constant-time compare, unknown/locked/malformed failures with dummy work and a two-second delay, expired/inactive refusal after a correct password via the shared rule (D-170), root-only `login` journal records, fresh `HOME`/`SHELL`/`USER`/`LOGNAME`/`PATH`/`TERM`/`PWD` (`PATH` = `~/.local/bin`, the system SPAM profile's bin, `/bin`; D-093), `setgroups`/`setgid`/`setuid`, home chdir, controlling-terminal shell exec, getty restart after logout (D-048); the ext4 root image boots the same getty/login and requires credentials before any shell
- **Missing:** successful-session journal records, the rest of the password-aging policy (#116), independent review
- **Builds:** ok 2026-12-05 (ELF audits; getty and login re-audited 2026-12-17)
- **Tests:** `slopuser-auth-test` 158 checks (including the D-194 attempt policy, Ctrl-S with and without N_NULL, CR and CRLF regressions, 13 aging-rule boundary cases and the 14 login `PATH` checks, D-093); `run-test-login-termios` 37 QEMU checks (2026-12-19, issue #135: Ctrl-S, Ctrl-C at `Password:`, ECHO, `no-icrnl`, `verase-a`, `iuclc`, `tcooff`, complete baseline after all fields changed, `no-cread`, clean poweroff; before the fix 11 of 19 failed); `run-test-login` 74 QEMU checks including the D-194 console exemption (2026-12-17, 2026-12-16, 2026-12-05: unknown/wrong/locked, timing, no echo, environment, passwd-backed `id`/`whoami`, `pwd`, `/dev/ttyS0`, setuid `passwd`, password change, logout, root login, `sloplog -u login`, clean poweroff), and `run-test-login-ubsan` repeats them with the UBSan login/passwd/shell (2026-12-17 PASS 51; it booted the normal image until 2026-12-06, D-056 correction; first run of the UBSan image with this branch's tools: see STATUS-ARCHIVE.md); `run-test-stage6-system` 46 checks on ext4: login prompt before any shell, a typed command is refused, bob (created in boot 1) and alice both log in, `id`/`whoami`, and root-only journal queries after reboot; `run-test-vga` 11 checks on the dual-console image (2026-12-10): serial root login, VGA tty1 prompt in `/dev/vcs1`, alice login and command on tty1 through QMP keys, screenshot, clean poweroff (D-123/D-124)
- **Known problems:** test accounts/salts are public test data; no `su`, PAM or session accounting; a Ctrl-S blocking the previous session from exiting or a leftover tty descriptor (#117) is outside this reset

### login-verify

- **State:** SYSTEM-TESTED (RAM initramfs)
- **Implemented:** the password check of the graphical login as its own program, not setuid and for root only; strict request, IDs or a refusal as the answer, journal entry and two-second delay as in `login` (D-239)
- **Missing:** independent review
- **Builds:** ok 2026-12-23 (ELF audits, normal, UBSan and slopcc builds)
- **Tests:** 2026-12-23, #478: `slopuser-auth-test` in the normal, UBSan and both slopcc builds (hostile requests, wiping, refusal without root); under KVM `run-test-login`, its UBSan build and both slopcc builds, 136 checks each, and `run-test-gfx`, 356 checks (as the graphical login uses it, and with false programs in its place)
- **Known problems:** none known

### passwd

- **State:** SYSTEM-TESTED (RAM initramfs and ext4 root)
- **Implemented:** only setuid-root binary, mode 4755; real-uid target selection, old-password re-authentication for non-root, root any-account changes, locked refusal, expired/inactive refusal after old-password verification (D-170), safe `/etc`/passwd/shadow metadata checks, whole-database validation, `flock`, random-suffix temp with checked `fchown`/`fchmod`, `fsync`+rename+directory `fsync`, privilege drop and ID verification after a successful write, no external commands (D-048, D-057); every password read before the lock, account and stored hash re-checked under it, 10 s waiter limit, two-second delay after a wrong old password (friction, not the limit), shared per-account failure policy with cooldown reset on successful authentication/password change and 15-minute expiry (D-194), stale temporary files removed by the next edit, passwords and hashes wiped (D-082, D-083); installed 4755 in the Stage 6 #9 ext4 image
- **Missing:** root can still stop a transaction (D-196); no password-quality/length policy
- **Builds:** ok 2026-12-05 (ELF audit)
- **Tests:** `passwd-test` scratch-root suite (regular and UBSan-trap test builds): setuid refusal, wrong/correct old password, cross-user refusal, root change, locked account, expired/inactive accounts (wrong old password stays authentication failure with no state leak, correct old password refused with the exact reason and unchanged hash/mode/no temporary file, root can still reset), symlink/hard-link/writable/unreadable/corrupt shadow, mode 0600/no temp file, injected `setgroups`/`setgid`/`setuid` failures, no lock while prompting, lock wait limit, stored hash re-checked under the lock, the 2 s delay, blocked changed-hash and attempt-reset diagnostics, six parallel wrong attempts bounded to one recorded failure after count 4, cooldown bypass refusal, 30/60 s expiry, 15-minute reset, success/root reset, and symlink/malformed/mode/hard-link/oversize/lock/root-state tampering; `run-test-login` and `run-test-login-ubsan` exercise the real 4755 path and password change and assert root:root 0600 shadow afterwards (`run-test-login-ubsan` booted the normal image until 2026-12-06, D-056 correction); `run-test-stage6-system` has bob change his own password on ext4 and asserts the same; `run-test-stage6-packages` 10 checks (2026-12-23, D-243): with the `slopuser` package installed, updated and rolled back, `passwd` stays `/bin/passwd` and works
- **Known problems:** test build relaxes the root-owner checks for its scratch files (D-051 integration note); production successful drop is checked by `auth_check_privileges`; closed fds 0–2 are filled with `/dev/null` first (D-059); attributed partial independent review D-059; a full review is required before calling it production-ready (D-048)

## Known issues

- **`passwd-test` on the slopcc build: a check with little room (2026-12-20, not
  observed).** It requires a wrong password to take at least 1.4 s longer than a right one
  (`passwd`'s 2 s delay), so two password hashes may differ by 0.6 s; with slopcc's code
  one hash takes 4.7 to 13.6 s on CI's runners and up to 81 s in the D-070 VM. No run has
  failed on it; the test is unchanged (D-149 question C).
- Stage 6 #5b `passwd` is security-sensitive and has not had an independent review
  (D-048, D-057). A rigorous self-review on 2026-12-05 covered real-uid target selection,
  old-password reauthentication, symlink/hard-link/owner/mode checks, atomic shadow
  replacement, privilege drop, external commands, environment/argv, error paths and
  TOCTOU; it found no privilege-escalation defect and recorded low-severity residuals
  (a user can hold the password-database lock while being prompted; no rate limit on
  old-password guesses against one's own account; some password buffers are not zeroed;
  a shadow line longer than the 1 KiB replacement buffer cannot be edited but fails
  safely). Since #70/#71 (D-082, D-083) no prompt holds the lock and the buffers are
  wiped; the 1 KiB limit stands. Since #118 (D-194) non-root `passwd` enforces the
  bounded per-account policy in `/etc/.slopuser.attempts` (root:root 0600, validated,
  atomic writes, short `flock` updates, one per-account pending verification lock
  during PBKDF2): five failures impose 30/60/120/240/300 s cooldowns, reset by
  successful authentication/password change or after 15 minutes, never permanently
  locking the account. The fixed two-second delay remains friction, not the guessing
  limit. Tampered or malformed attempt state fails closed until root removes it (for
  example from `slop.rescue`); cooldowns use wall-clock timestamps, so root clock
  changes can shorten them. The host suite runs `passwd` from a scratch root with simulated IDs and
  injected privilege-drop failures, including a UBSan-trap test build; the QEMU login
  image exercises the real 4755 setuid path and password change, but the successful
  post-write drop itself is only observed indirectly (the process exits). The test build
  relaxes the root-owner check for scratch files and must never be installed. An
  independent review is still required.
- The Stage 6 #5b login image is an initramfs and loses `/etc` and home changes at
  poweroff; the Stage 6 #9 ext4 image and the two-boot suite now exercise the same
  getty/login path on a persistent root. Both images use public test salts
  (`config/slop/login-overlay`, `config/slop/stage6-overlay`). Login journals failures
  only; there is no successful-session accounting, `su`, PAM or password-quality policy;
  the shared attempt policy is D-194.
- `slopuser`'s lock-contention, `ENOSPC` and fsync-failure paths use a held `flock`,
  a stopped holder and injected failures, not a full or failing filesystem. `passwd`
  covers the shared lock and read-only/unsafe-file paths. Multi-file edits are committed
  through an intent record and finished by the next locked edit (D-083, replacing
  D-051's rollback); if root deletes the staged files of a pending change by hand, the
  next edit takes them for published (`slopuser check` lists them first).
- D-196 protects the account lock from caller signals. Root can still stop a
  holder, in which case every waiting edit times out after 10 seconds until root
  continues or kills the process. Readers and console login do not need this lock.
- Root can also stop `passwd` while it holds the shared attempt lock (all
  accounts) or the pending verification lock (one hash slot). Waiters fail
  closed after 10 s. D-196 protects both from the caller.
- **`slop.rescue` (D-077):** a kernel command-line word gives a root shell on the
  console without credentials. It adds nothing for someone who can already edit the
  kernel command line (`init=/bin/slopsh`), but protecting the boot loader and the
  console is left to the administrator until Stage 10 chooses a boot loader. Processes
  the shell leaves running are ended (SIGTERM, then SIGKILL; at most 8 s) before the
  boot continues; one that survives SIGKILL (blocked in the kernel) is only logged.
- **A group- or world-accessible `/etc/shadow` locks every login (D-076, intended).**
  Every image the project builds has it root:root 0600, and `make-disk-image.sh`
  refuses a disk image where it is not; an administrator's `chmod 644 /etc/shadow` is
  repaired from a `slop.rescue` boot.

## Next tasks

1. Move to its own repository together with `slopauth`
   ([the steps](../DECENTRALIZATION.md#moving-a-component), D-282). The files are ready; the first release there
   is 0.1.1. It needs a review of its own, because the programs check passwords. The recipe can be built when
   `slopcrypto`'s package is in the channel. Nobody has created the repository yet.
2. A full independent review before `passwd` is called production-ready (D-048, D-059).
   It should cover the D-196 signal protection, the attempt state's fail-closed and
   wall-clock limits (D-194), the `slop.rescue` boot (D-077) and the refused shadow
   modes (D-076).
3. Stage 7: the real disk-full case and the residuals recorded in D-057.
