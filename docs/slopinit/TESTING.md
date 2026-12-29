# slopinit tests

Shared rules, deadlines and quality gates: [TESTING.md](../TESTING.md). Statements that cite
STATUS.md for a result from before 2026-12-22 mean [STATUS-ARCHIVE.md](../STATUS-ARCHIVE.md).

`slopinit-test-run`, `logfwd-test-run` and `slopinit-control-test` test only the sources in `slopinit/`.
None of them runs `slopinit` itself, which is PID 1. So the program that the recipe builds is only
built by the tests of the repository, not run (D-274).
The program of the QEMU suites below, `tests/slopinit-selftest/selftest.c`, runs slopinit with `slopctl`,
`sloplogd`, `sloplog` and others. They stay in `Slopinux/slopinux` (see the end).

- In its own repository `make run-tests` boots Slopinux in QEMU with this build as PID 1, twice; here
  `make run-test-sdk` runs it. `tests/slopinit/boot.sl` checks the mounts, `slopinit-control-test` (the next
  item), a `notify` unit that says it is ready and one that does not, the restart after a failure,
  `requires` and `after`, and that a stopped service has no process. `tests/slopinit/reboot.sl` sends the
  kept `REBOOT`, and the machine must restart.
- `slopinit-control-test` runs as root in a booted Slopinux and sends PID 1 the requests of
  `tests/slopinit/control-messages.c` without `slopctl`. It checks the answer and the effect on a unit. As a
  `notify` unit it sends the kept `READY=1`. The list is only ever added to: every later version must
  understand these messages (D-266).

- Stage 6 #8 adds readiness, reload and `enable --now` coverage. On the host,
  `slopinit-test-run` (203 checks on 2026-12-25) parses `type = notify` and
  `ready_timeout` (default, explicit, duplicate, wrong-type and invalid values), checks
  `console = interactive` on notify, parses the display workstream's `tty` key
  (`tty1`/`tty63`/`ttyS0` valid; `tty0`, `tty64`, `ttyS4`, `ttyS00`, empty, duplicate
  and `tty` without `console = interactive` rejected; a changed tty is a definition
  change; two enabled interactive units with the same explicit tty are rejected while
  a disabled duplicate or two different ttys are allowed, D-124), compares definitions
  field by field (including user/group names, uid/gid, home, shell and supplementary
  groups), and checks the reload group-snapshot reconciliation: a running unit with a
  valid list keeps it when the new lookup fails for a reason other than `E2BIG` (the
  named pass is restricted to that unit, the callback receives the `FILE:LINE` reason,
  and both full and named plans are unchanged), while `E2BIG`, a changed user or gid
  and a stopped unit keep the failure and still plan a restart. The guest changes only
  a membership, verifies the replacement's `Groups:` after exec, reorders the group
  lines and checks the pid and sorted groups are kept, and writes a malformed unrelated
  group line to check a no-group unit keeps its pid and group list, logs the reason,
  and restarts with the kept snapshot after repair. The host also exercises
  the pure reconciliation plan: new/newly enabled → start, disabled/removed → stop,
  changed running → restart, unchanged → untouched, changed stopped → definition only,
  dependent cascades, and `RELOAD NAME` for unchanged/start/restart/disabled/unknown.
  Since #59 it also drives the required-unit recursion of `supervise_start_unit_with`
  through a fake start function (nothing forks): a `requires` loop whose cycle flags
  are clear and a self-requiring unit fail without starting anything, and a chain of
  64 required units (the table limit) starts deepest first. A unit the depth limit
  fails takes its running dependents down, even when they sit after a loop in the
  table, and a failure cascade crosses a `requires` loop and still fails a diamond of
  dependents once each (D-079). `slop_write_all`, which slopctl and sloplog use to send
  requests (#60), is in sloplibc and tested there
  ([its tests](../sloplibc/TESTING.md), D-266).
  `libc-test-socket` checks `getsockopt(SO_PEERCRED)` on an accepted Unix connection.
  `run-test-slopinit` and its four variants additionally check: a notify unit that sends
  `READY=1` reaches running; a notify unit that never sends is killed after
  `ready_timeout` and failed; the readiness socket is mode 0600 owned by the unit's
  uid/gid and removed on stop; a readiness message from a process outside the unit's
  session is rejected; full reload starts/stops/restarts and lists actions while leaving
  unchanged units with their pid and stopping a removed running unit; `RELOAD NAME`
  rejects disabled and unknown names; identity reload changes restart a running unit
  with the resolved uid/gid/home/shell and supplementary groups while reordering the
  group lines leaves it unchanged, and a malformed unrelated group line keeps a running
  unit's pid and logs the lookup reason;
  a required unit that fails after starting stops and fails its dependent while PID 1
  keeps serving; and `slopctl enable --now` (both argument orders) enables and starts
  while an unknown name fails. The no-journal image keeps its own three-unit config and
  skips the normal-mode checks.
- `make run-test-slopinit` — boot slopinit and run the end-to-end service, journal,
  orphan, stop-timeout, oneshot start-timeout, busy-output drain, per-service identity
  (uid/gid/groups, passwd environment, root-only file denied, no root regain, missing
  user/group units fail) and poweroff checks, plus the slopsh `-c`, kernel shebang and
  text pipeline tests against real slopbox commands. The journal checks also kill
  `sloplogd` mid-run and start the `outage` oneshot while PID 1 waits to restart it
  (`restart_delay = 2` in the test logger unit); after the restarted daemon answers,
  the queued record and the overflow drop note must be in the journal (#163).
- Every boot with a journal also sends the kept requests, with the code of `slopinit-control-test`.
  `POWEROFF` and `REBOOT` end the `-nolog` and the `-reboot` boot. The kept answers are in
  [slopctl's suite](https://github.com/Slopinux/slopctl/blob/main/docs/slopctl/TESTING.md).
- `make run-test-slopinit-reboot` / `-sigterm` / `-sigint` — the same boot with a
  `REBOOT` request, SIGTERM poweroff or SIGINT reboot ending. In the SIGTERM boot the
  selftest first leaves PID 1 waiting for `notify-hang` (`ready_timeout = 3600`), so the
  poweroff must interrupt a start wait (D-061); `scripts/run-qemu.sh`
  accepts `EXPECT=poweroff|reboot` and records it in the report. Every slopinit
  runner target also sets `UNEXPECTED_PATTERN="slopinit: umount "` so any shutdown
  unmount failure fails the suite (#161; D-172).
- `make run-test-slopinit-nolog` — the slopinit boot without the `sloplogd` binary
  (see above).
- `make run-test-slopinit-ubsan` (part of `run-tests`) — the slopinit self-test image
  rebuilt with `slopinit-ubsan`, `slopctl-ubsan`, `sloplogd-ubsan`, `slopbox-ubsan` and
  `slopsh-ubsan`; it must print the normal `slopinit-selftest: PASS` banner,
  power off and show no kernel panic or UBSan trap (D-056).

## Suites that stay in Slopinux/slopinux

They run it with programs of other components, from `slopinit-selftest/` and `tests/slopinit-selftest/`
(D-274). After the move they take the pinned package, which has no UBSan build (D-249).

| Suite | Needs |
|---|---|
| `run-test-slopinit` and its variants, described above; `slopinit-initramfs-test` | eight components and the self-test |
| `journal-chain-test`, `journal-chain-test-ubsan` | `sloplogd`, `sloplog` and `logfwd-test` (D-273) |
| the login, network, graphics, Stage 6 and Stage 10 suites | the images |
| `slopinit-test-slopcc`, `logfwd-test-slopcc`, `run-test-slopinit-slopcc`, `run-test-slopinit-ubsan-slopcc` | `slopcc` |
