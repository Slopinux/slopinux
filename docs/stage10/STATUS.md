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
[slopdisk](https://github.com/Slopinux/slopdisk). The program of the first boot is [slopsetup](https://github.com/Slopinux/slopsetup/blob/main/docs/slopsetup/STATUS.md).

- **State:** SYSTEM-TESTED
- **Implemented:** UEFI disk and first-boot accounts (D-228), the installer from packages with the template of the disk and the renewal of `/bin/passwd` at boot (D-284), `/etc/spam/channels.toml` and background DHCP networking on the installer medium (D-295); these and Live also from a lock file (D-250), each with a report of its contents, the installer also with one of the disk that it installs (D-251)
- **Real locks:** `packages/disk.lock`, `installer.lock` and `live.lock` of 2027-01-01, from the packages of `core` that were made with SDK 5 (including `spam` 0.3.0 and `slopinstall` 0.3.0, D-295); the installer from them installs until 2027-02-01
- **Published:** the installer and the Live ISO of the locks of 2026-12-31, on the [website](https://slopinux.github.io/download/) (D-289). The first ones were published in the afternoon, before two reviews that were due: of the release inputs with the terms for passing them on, and of SlopBoot. Both were made on the same day, and ZBager confirmed them. The ISOs of the evening, from #643, contain the licence texts that the first ones lacked (#641, D-294)
- **Missing:** stable release
- **Builds:** `image`, `iso`; `image-locks`, `locked-images`
- **Tests:** `run-test-medium` 323 checks (offline menu, custom-medium DHCP isolation, online `core` + `extra` channel and `slopgfx` install, `add-core` lookalike regression) and `locked-image-test` 492 checks (including committed lock checkout drift checks) PASS 2027-01-01 (KVM), with `slopdisk` 0.1.1, `slopinstall` 0.3.0 and `spam` 0.3.0; `make locked-images` built all three images from the 2027-01-01 locks PASS. Earlier 2026-12-31 KVM runs: `run-test-stage10` and `run-test-locked-media` 140 checks PASS, a second build on another file system gave the same bytes, and a system installed from the ISO added `core` over the network, installed `slopcc` and `slopgfx` from it, built a program, and was repaired from the Live ISO after `slopinit` had been removed
- **Known problems:** the installer: only an empty disk, no way to update the kernel, no boot entry for the packages before an upgrade. `slopinux.img` still has copies of the programs in `/bin` and no packages. No Secure Boot or hardware validation

## Known issues

None recorded besides *Known problems* above.

## Next tasks

1. SlopBoot: read the initramfs in pieces, because some firmware cannot read it at once (Slopinux/slopboot#3), in the loader of the next ISOs.
2. Live: physical console compatibility.
3. `slopinux.img` with the layout of an installed disk, from the same template and packages.
