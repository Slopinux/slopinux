# test-crash-writer status

Only verified facts, current state only: replace outdated text, do not add a log
(AGENTS.md §2). Older evidence: [STATUS-ARCHIVE.md](../STATUS-ARCHIVE.md).

## In progress

| Agent / model | Since | Task |
|---|---|---|

## State

### test-crash-writer

- **State:** SYSTEM-TESTED
- **Implemented:** `write` appends records and says which are on the disk, `verify` finds what is missing (D-080)
- **Missing:** nothing known
- **Builds:** `make test-crash-writer`; package `test-crash-writer` with `bin/test-crash-writer`, `test-only`: never in an official channel (D-265)
- **Tests:** `test-crash-writer-test` 73 checks PASS 2026-12-25; power cuts: `run-test-stage6-crash`
- **Known problems:** none recorded

## Known issues

None recorded.

## Next tasks

1. Move to its own repository ([the steps](../DECENTRALIZATION.md#moving-a-component), D-265). The
   files are ready; the first release there is 0.1.0. Nobody has created the repository yet.
