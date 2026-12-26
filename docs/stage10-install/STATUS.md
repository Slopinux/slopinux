# stage10-install status

Only verified facts, current state only: replace outdated text, do not add a log
(AGENTS.md §2). Older evidence: [STATUS-ARCHIVE.md](../STATUS-ARCHIVE.md).

## In progress

| Agent / model | Since | Task |
|---|---|---|

## State

### stage10-install

- **State:** SYSTEM-TESTED
- **Implemented:** `/init` of the installer medium: writes the disk image to a blank `/dev/vda`, reads it back and compares it (D-228)
- **Missing:** other disks than a virtio disk of exactly 321 MiB with 512-byte sectors
- **Builds:** `make stage10-install`; package `stage10-install` with `libexec/stage10-install`
- **Tests:** `stage10-install-test` 56 checks PASS 2026-12-24; whole medium: [stage10](../stage10/STATUS.md)
- **Known problems:** a fixed empty virtio disk only

## Known issues

None recorded besides *Known problems* above.

## Next tasks

1. Move to its own repository ([the steps](../DECENTRALIZATION.md#moving-a-component), D-264). The
   files are ready; the first release there is 0.1.1, because 0.1.0 was made here. Nobody has created the repository yet.
