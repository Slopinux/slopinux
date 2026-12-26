# stage10 status

Only verified facts, current state only: replace outdated text, do not add a log
(AGENTS.md §2). Older evidence: [STATUS-ARCHIVE.md](../STATUS-ARCHIVE.md).

## In progress

| Agent / model | Since | Task |
|---|---|---|

## State

### SlopBoot

- **State:** SYSTEM-TESTED
- **Implemented:** UEFI x86-64 kernel loader, LoadFile2 initramfs and menu
- **Missing:** physical hardware validation
- **Builds:** `make slopboot`
- **Tests:** PE audit, firmware error cases, installer, disk and Live boots PASS
- **Known problems:** unsigned; trusted ESP required

### Slopinux Live

- **State:** SYSTEM-TESTED
- **Implemented:** RAM-only tty1 shell and graphical terminal (D-229, D-231)
- **Missing:** hardware validation
- **Builds:** `live-iso`
- **Tests:** `run-test-live`: six boots PASS 2026-12-23 (KVM and TCG)
- **Known problems:** unauthenticated local root, UEFI only

### Stage 10 media

Their two programs: [stage10-firstboot](../stage10-firstboot/STATUS.md) and
[stage10-install](../stage10-install/STATUS.md).

- **State:** SYSTEM-TESTED
- **Implemented:** UEFI disk, installer ISO and first-boot accounts (D-228); these and Live also from a lock file (D-250), each with a report of its contents, the installer also with one of the disk in it (D-251)
- **Missing:** stable release; real lock files, which need the first release of our kernel (D-257)
- **Builds:** `image`, `iso`; `image-locks`, `locked-images`
- **Tests:** `locked-image-test`, `run-test-locked-media` PASS 2026-12-25 (KVM); `stage10-test` PASS 2026-12-25; `run-test-stage10` (seven boots) PASS 2026-12-25 (KVM) and 2026-12-23 (TCG)
- **Known problems:** QEMU only, fixed empty virtio disk, private ttyS0 required; no Secure Boot or hardware validation

## Known issues

None recorded besides *Known problems* above.

## Next tasks

1. SlopBoot: review before release.
2. Live: physical console compatibility.
3. Media: release input and redistribution review.
