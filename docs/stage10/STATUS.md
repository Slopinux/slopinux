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

Their two programs: [slopsetup](../slopsetup/STATUS.md) and
[slopinstall](../slopinstall/STATUS.md).

- **State:** SYSTEM-TESTED
- **Implemented:** UEFI disk, installer ISO and first-boot accounts (D-228); these and Live also from a lock file (D-250), each with a report of its contents, the installer also with one of the disk in it (D-251)
- **Missing:** stable release; real lock files, which need the first release of our kernel (D-257)
- **Builds:** `image`, `iso`; `image-locks`, `locked-images`
- **Tests:** `locked-image-test`, `run-test-locked-media` PASS 2026-12-25 (KVM); `stage10-test` PASS 2026-12-25; `run-test-stage10` (seven boots) PASS 2026-12-25 (KVM) and 2026-12-23 (TCG)
- **Known problems:** QEMU only, fixed empty virtio disk, private ttyS0 required; no Secure Boot or hardware validation

### Installer from packages

What it does: [README.md](README.md) (D-284).

- **State:** SYSTEM-TESTED with the released programs
- **Implemented:** the medium `slopinux-medium.iso` from a lock, the template of the disk, the renewal of `/bin/passwd` at boot
- **Missing:** a make target for a real medium, whose packages must first be in `core`; a CI job
- **Builds:** `locked_image.py write|build medium`
- **Tests:** `run-test-medium` 132 checks PASS 2026-12-29 (KVM), with the released `spam` 0.2.0, `slopdisk` 0.1.0, `slopinstall` 0.2.0, `slopuser` 0.1.1 and `slopbox` 0.1.2
- **Known problems:** an empty virtio disk `vda` and a private ttyS0 only; no way to update the kernel; no boot entry for the packages before an upgrade

## Known issues

None recorded besides *Known problems* above.

## Next tasks

1. SlopBoot: review before release.
2. Live: physical console compatibility.
3. Media: release input and redistribution review.
4. Installer from packages: when `spam`, `slopdisk` and `slopinstall` are released, pin them for
   `run-test-medium` and add it to `run-tests-media`; then replace `slopinux.iso` and D-228.
