# sloplog status

Only verified facts, current state only: replace outdated text, do not add a log
(AGENTS.md §2). The daemon that writes the journal has [its own](../sloplogd/STATUS.md). Older
evidence: [STATUS-ARCHIVE.md](../STATUS-ARCHIVE.md).

## In progress

| Agent / model | Since | Task |
|---|---|---|

## State

### sloplog

- **State:** SYSTEM-TESTED
- **Implemented:** reads the journal from `sloplogd`: `-u`, `-i`, `-n`, and `-f`, which asks only for what is newer; shows the counters of what was lost; escapes everything in a message that could control a terminal or pass for another record
- **Missing:** output for programs, a time range, structured priorities, independent review
- **Builds:** ok 2026-12-26 (ELF audit); package `sloplog` with `bin/sloplog`
- **Tests:** host `sloplog-test` 55 checks PASS 2026-12-26, 5 of them with the kept answers of `sloplogd` (D-266), and `journal-chain-test` with `sloplogd` and `slopinit`'s forwarder; QEMU: `run-test-slopinit`, `run-test-stage6-system`
- **Known problems:** a failed connection names `/run/slop/logq.sock` also when `SLOPLOG_SOCKET_DIR` names another directory, which only tests do

## Known issues

None recorded besides *Known problems* above.

## Next tasks

1. Move to its own repository ([the steps](../DECENTRALIZATION.md#moving-a-component), D-273). The
   files are ready; the first release there is 0.1.1. Its `sloplogd.header` needs `sloplogd`'s first
   release from its own repository (D-272). Nobody has created the repository yet.
