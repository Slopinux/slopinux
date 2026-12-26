# slopctl status

Only verified facts, current state only: replace outdated text, do not add a log
(AGENTS.md §2). PID 1, which it controls, has [its own](../slopinit/STATUS.md), and
[its decisions](../slopinit/DECISIONS.md) are about both. Older evidence:
[STATUS-ARCHIVE.md](../STATUS-ARCHIVE.md).

## In progress

| Agent / model | Since | Task |
|---|---|---|

## State

### slopctl

- **State:** SYSTEM-TESTED
- **Implemented:** `list`, `status`, `start`, `stop`, `restart`, `enable [--now]`, `disable`, `reload [NAME]`, `poweroff` and `reboot`, through the control socket of `slopinit`
- **Missing:** output for programs, independent review
- **Builds:** ok 2026-12-26 (ELF audit, also with UBSan traps); package `slopctl` with `bin/slopctl`
- **Tests:** host `slopctl-test` 56 checks PASS 2026-12-26 in the regular and UBSan builds, 10 of them with the kept answers of `slopinit` (D-266); QEMU: `run-test-slopinit` and its variants
- **Known problems:** an answer that ends too early is printed as far as it came, and the exit status is 0; the same with one longer than 65,535 bytes

## Known issues

None recorded besides *Known problems* above.

## Next tasks

1. Move to its own repository ([the steps](../DECENTRALIZATION.md#moving-a-component), D-274). The
   files are ready; the first release there is 0.1.1. Its `slopinit.header` needs `slopinit`'s first
   release from its own repository (D-272). Nobody has created the repository yet.
