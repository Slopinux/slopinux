# slopfetch status

Only verified facts, current state only: replace outdated text, do not add a log
(AGENTS.md §2). Older evidence: [STATUS-ARCHIVE.md](../STATUS-ARCHIVE.md).

## In progress

| Agent / model | Since | Task |
|---|---|---|

## State

### slopfetch

- **State:** UNIT-TESTED
- **Implemented:** C17 system-information tool: original logo, OS/Host/Kernel/Uptime/Packages/Shell/User/Memory/CPU/Disk/Terminal, color and flags; `SLOPFETCH_OS_RELEASE` test seam and trim-before-unquote os-release parsing
- **Missing:** a committed QEMU suite of the package's installation (it is ad hoc); no GPU/resolution/JSON; package count is store objects including unreferenced/build-dependency objects (D-148 owner question)
- **Builds:** ok 2026-12-13 (ELF audit)
- **Tests:** host `slopfetch-test` 47 checks (PTY color, `NO_COLOR` empty/non-empty, os-release trimming/empty fallback, negative store names, non-ASCII sanitization); `make analyze` PASS; host and ad hoc QEMU live-repo installs PASS (root and alice); its boot test in the SDK's test image, the trial release and the recipe's commands on the host PASS 2026-12-23
- **Known problems:** `/proc`/`statfs` Linux only; values are those of the running host; the published 0.1.2 archive was built outside the tree

## Known issues

None recorded besides *Known problems* above.

## Next tasks

1. Finish the move to its own repository
   ([the steps](../DECENTRALIZATION.md#moving-a-component), D-246). It is in no image and is
   removed from `Slopinux/slopinux` after its first release (D-268).
2. Owner answer on the Packages field (D-148).
3. Add a committed QEMU suite if the owners want one.
