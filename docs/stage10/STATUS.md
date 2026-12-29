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

What the installer does: [README.md](README.md) (D-284). Its script and the program for the disk have their own
repositories, [slopinstall](https://github.com/Slopinux/slopinstall) and
[slopdisk](https://github.com/Slopinux/slopdisk). The program of the first boot is [slopsetup](../slopsetup/STATUS.md).

- **State:** SYSTEM-TESTED
- **Implemented:** UEFI disk and first-boot accounts (D-228), the installer from packages with the template of the disk and the renewal of `/bin/passwd` at boot (D-284); these and Live also from a lock file (D-250), each with a report of its contents, the installer also with one of the disk that it installs (D-251)
- **Missing:** stable release; real lock files, which need `slopinstall` 0.2.0 in `core` and the metadata of the server
- **Builds:** `image`, `iso`; `image-locks`, `locked-images`
- **Tests:** `run-test-medium` 138 checks, `run-test-stage10`, `run-test-locked-media` 124 checks and `locked-image-test` 462 checks PASS 2026-12-29 (KVM), with `slopdisk` 0.1.0, `slopinstall` 0.2.0 and the fixed `spam` of [Slopinux/spam#8](https://github.com/Slopinux/spam/pull/8)
- **Known problems:** the installer: an empty virtio disk `vda` and a private ttyS0 only, no way to update the kernel, no boot entry for the packages before an upgrade. `slopinux.img` still has copies of the programs in `/bin` and no packages. No Secure Boot or hardware validation

## Known issues

None recorded besides *Known problems* above.

## Next tasks

1. SlopBoot: review before release.
2. Live: physical console compatibility.
3. Media: release input and redistribution review.
4. `slopinux.img` with the layout of an installed disk, from the same template and packages.
