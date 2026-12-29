# slopinit status

Only verified facts, current state only: replace outdated text, do not add a log
(AGENTS.md §2). Its client `slopctl` has [its own](https://github.com/Slopinux/slopctl/blob/main/docs/slopctl/STATUS.md). Older evidence: [STATUS-ARCHIVE.md](../STATUS-ARCHIVE.md).

## In progress

| Agent / model | Since | Task |
|---|---|---|

## State

### slopinit

- **State:** SYSTEM-TESTED
- **Implemented:** PID 1 mounts `/proc` `/sys` `/dev` `/run` `/tmp`, opens `/dev/console` for fds 0–2, sets `PATH`/`HOME`/`USER`/`SHELL`/`TERM`/`PWD`, blocks signals and reads them through `signalfd`, reaps children and orphans, with the word `slop.rescue` on the kernel command line runs a root slopsh on the console before any unit or account file is read and ends whatever it left running when it exits (D-077), names the `FILE:LINE` of a damaged account database when a unit's user or group cannot be resolved (D-077), loads units through sloplibc's shared parser from available/ and enabled/ symlinks (D-049), orders `after`/`requires`, starts `simple`/`oneshot`/`notify` units, restarts per policy with backoff, enforces `start_timeout` (oneshot default 30 s, 0 disables) and `ready_timeout` (notify default 30 s, 1–3600 s; a missed deadline is final, D-052, D-061), abandons a start wait when SIGTERM/SIGINT is pending (D-061), drains every service while waiting, stops process groups with SIGTERM then SIGKILL after `stop_timeout`, forwards stdout/stderr to sloplogd through a non-blocking queue (16 KiB per service, 64 KiB total; flush before dropping and name affected services in the loss note) (non-root units carry their resolved uid/gid, D-171), serves `/run/slop/control.sock` (`slopctl list/status/start/stop/restart/enable/disable/poweroff/reboot/reload/--now`), hands `console = interactive` units the selected tty as stdin/stdout/stderr and controlling terminal (the active console, or an explicit `tty = ttyN|ttySN`, D-025/D-124), resolves per-unit `user`/`group` names through `getpwnam`/`getgrnam` at load, sets the child's `HOME`/`USER`/`LOGNAME`/`SHELL` from the passwd entry and drops identity with `setgroups` from the load-time sorted supplementary group snapshot, `setgid`, `setuid` before `exec` (Stage 6 #4, D-050/D-052), compares the unit `user`/`group`, resolved uid/gid/home/shell and group snapshot in reload definitions (keeping a running valid snapshot when a fresh non-E2BIG lookup fails), stops a running dependent when its required unit fails after boot (D-052), and powers off/reboots on command or SIGTERM/SIGINT; at shutdown stops services, unmounts `/run`, `/sys`, `/proc` and `/tmp` normally, detaches `/dev` lazily with `MNT_DETACH` while PID 1 keeps the console descriptors (D-172)
- **Protocols:** `slopinit/include/slopinit.h`: the control of services, which `slopctl` uses, and readiness (D-269)
- **Missing:** socket activation, targets, cgroups
- **Builds:** ok 2026-12-05 (ELF audit)
- **Tests:** `slopinit-test` 203 host checks (console/user/group parsing, resolution, missing accounts, duplicate keys, invalid names, `type = notify`, `ready_timeout`, the `tty` key for `tty1`..`tty63`/`ttyS0`..`ttyS3` including invalid and duplicate values, definition equality including identity and sorted supplementary groups, the reload group-snapshot reconciliation and E2BIG/changed-user/gid/stopped failures, the reload plan, the required-unit depth limit and its dependent cascade); `logfwd-test` 12 checks; `slopinit-control-test`, which sends the kept requests in a boot test (D-274); QEMU `run-test-vga` PASS 11 checks 2026-12-10 (dual-console image: serial root login, `tty1` login prompt in `/dev/vcs1`, alice login/`id`/`slopbox echo` through QMP `send-key`, screenshot, clean poweroff; D-123/D-124); QEMU `run-test-slopinit` (poweroff) PASS 2026-12-17 (183 selftest checks including identity reload, sorted/reordered groups, a malformed unrelated group line keeping the pid and logged reason, and restart with the kept snapshot); `run-test-slopinit`, `-reboot`, `-sigterm`, `-sigint`, `-nolog` and `run-test-slopsh` PASS 2026-12-05, including start times out, busy-output drain, restart cancellation, slopbox smoke, `sloplog -f`, notify readiness/timeout, cross-session rejection, reload, required-unit failure, `enable --now`, the 0600 readiness socket, and service identity/environment checks; `run-test-slopinit-ubsan` PASS 2026-12-05 (144 selftest checks); the Stage 6 #9 ext4 image runs logger, getty and a per-user service PASS 2026-12-05; 2026-12-16: `run-test-slopinit`, `-reboot`, `-sigterm`, `-sigint` and `-nolog` PASS under KVM with `UNEXPECTED_PATTERN="slopinit: umount "` and 0 unexpected lines; 2026-12-17: all six slopinit QEMU targets PASS under KVM including the sloplogd mid-run outage queue flush and dropped-bytes checks (#163); reports in `build/reports/`
- **Known problems:** root-only control/journal sockets; no cgroups

## Known issues

- **PID 1 allocates (D-121, owner rule of 2026-12-07):** code running as PID 1 must not
  allocate, because the allocator ends the process on detected heap corruption, but
  slopinit does: `logfwd.c` mallocs and frees each journal record it forwards,
  `main.c` calls `setenv` for the default environment, and unit loading calls
  `opendir`, `slop_config_parse_file`, `getpwnam` and `getgrnam`, which allocate in
  sloplibc. Until this is removed, a detected heap corruption in PID 1 ends PID 1 and
  the kernel panics. The owners' answers (relayed by the project member who forwards
  the owners' decisions, 2026-12-11): until then, PID 1 "ends like every other process
  (the system stops)", which is what is built; making slopinit allocation-free: "Do it
  now", as a separate pull request in `slopinit`. **That work has not been started.**
  No build-time check yet (it would fail); see *Next tasks*.
- PID 1's fallback when `sloplogd` is absent is covered by the `slopinit-nolog` QEMU image:
  a `logger` unit points at the missing binary with `restart = always`, and PID 1 records
  the failed exec and keeps retrying with backoff; a `console = no` oneshot writes 80 KiB,
  exceeding its 16 KiB share of the 64 KiB forwarding queue, and completes without blocking PID 1; PID 1
  keeps serving the control socket and supervising `selftest`; `sloplog` exits 1 with
  "cannot connect". Mutation-checked: `restart = no` on `logger` and a queue that waits
  for room instead of dropping both fail the boot.
- slopinit runs units without `user` as root, exposes control and journal sockets only
  to root (mode 0600), and stops a service tree by process group, not a cgroup.
  Per-service users (Stage 6 #4, D-050) resolve their IDs at unit load, so a database
  change needs the Stage 6 #8 reload; cgroups wait for a later stage. The self-test
  image's fixed test accounts are fixtures, not the Stage 6 #9 system database.
- A `oneshot` is waited for during boot and is killed after `start_timeout` (default
  30 s; `0` disables the timeout). A `notify` unit is waited for up to `ready_timeout`
  (default 30 s; `0` disables) and a missed deadline is final: it is not retried by the
  restart policy, and its running dependents are stopped and failed (D-052). While PID 1
  waits for a oneshot or notify readiness, it drains service output but does not serve the
  control socket or `signalfd`; a `slopctl start` of such a unit can wait up to that
  timeout. Socket activation and targets are not implemented; reload and `enable --now`
  are (D-052). A failed reload action is reported but not retried automatically.
- The notify readiness socket is owned by the unit's uid/gid (per-unit users, Stage 6
  #4, D-050); units that share a uid, including every root unit, are kept apart only by
  the session check. `/run/slop/notify/` is root-owned 0711 so an
  unprivileged unit can reach its own socket without listing the directory.
- `mount`/`umount2` have no host test because the host must not be mounted; slopinit's
  QEMU suites exercise them.

## Next tasks

1. Move to its own repository ([the steps](../DECENTRALIZATION.md#moving-a-component), D-274). The
   files are ready; the first release there is 0.1.1. Its `sloplogd.header` needs `sloplogd`'s first
   release from its own repository, and `slopctl` waits for this one (D-272). Nobody has created the
   repository yet.
2. Make slopinit allocation-free in PID 1 (owner rule, D-121; the owners' answer of
   2026-12-11: "Do it now", a separate pull request; not started): a fixed-size queue for
   forwarded journal records instead of `malloc`, the default environment without
   `setenv`'s heap copy, and unit loading without `opendir`, the configuration parser's
   and the user database's heap use (or those made allocation-free in sloplibc). Then
   add the build-time check: slopinit's linker map must not include sloplibc's
   `malloc.o` (ARCHITECTURE.md §2).
