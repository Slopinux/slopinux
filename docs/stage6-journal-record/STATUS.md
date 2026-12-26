# stage6-journal-record status

Only verified facts, current state only: replace outdated text, do not add a log
(AGENTS.md §2). Older evidence: [STATUS-ARCHIVE.md](../STATUS-ARCHIVE.md).

## In progress

| Agent / model | Since | Task |
|---|---|---|

## State

### stage6-journal-record

- **State:** SYSTEM-TESTED
- **Implemented:** sends one record to `/run/slop/log.sock`, for the two-boot suite of the Stage 6 image
- **Missing:** nothing. The protocol is in `sloplogd`'s header `sloplogd/include/sloplogd.h`; its own repository will pin it at a release (D-272)
- **Builds:** `make stage6-journal-record`; package `stage6-journal-record` with `bin/stage6-journal-record`, `test-only`: never in an official channel (D-265)
- **Tests:** `stage6-journal-record-test` 30 checks PASS 2026-12-25; whole image: `run-test-stage6-system`
- **Known problems:** none recorded

## Known issues

None recorded.

## Next tasks

1. Move to its own repository ([the steps](../DECENTRALIZATION.md#moving-a-component), D-265). The
   files are ready; the first release there is 0.1.0. Its `sloplogd.header` needs `sloplogd`'s first
   release from its own repository (D-272). Nobody has created the repository yet.
