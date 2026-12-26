# stage10-firstboot status

Only verified facts, current state only: replace outdated text, do not add a log
(AGENTS.md §2). Older evidence: [STATUS-ARCHIVE.md](../STATUS-ARCHIVE.md).

## In progress

| Agent / model | Since | Task |
|---|---|---|

## State

### stage10-firstboot

- **State:** SYSTEM-TESTED
- **Implemented:** `/init` of a fresh disk: makes the user account, sets both passwords, puts `slopinit` in its place (D-228)
- **Missing:** nothing known
- **Builds:** `make stage10-firstboot`; package `stage10-firstboot` with `libexec/stage10-firstboot`
- **Tests:** `stage10-firstboot-test` 66 checks PASS 2026-12-24; whole disk: [stage10](../stage10/STATUS.md)
- **Known problems:** a wrong user name powers the machine off instead of asking again; the question is repeated at the next boot

## Known issues

None recorded besides *Known problems* above.

## Next tasks

1. Move to its own repository ([the steps](../DECENTRALIZATION.md#moving-a-component), D-264). The
   files are ready; the first release there is 0.1.1, because 0.1.0 was made here. Nobody has created the repository yet.
