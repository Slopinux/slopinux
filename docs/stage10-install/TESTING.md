# stage10-install tests

Shared rules, deadlines and quality gates: [TESTING.md](../TESTING.md).

- `make stage10-install-test` (part of `make check`) — the program writes to a disk and may never run on
  the build host, so this runs its source with every function that would reach a file or the system
  replaced (`tests/stage10-install/steps.c`): the image and the disk exist only as positions. Before
  it starts, its object file must not use any other function of the C library than a short list of
  harmless ones, nor have a `syscall`, `sysenter` or `int $0x80` of its own, so a new system call in
  the program cannot reach the host unless it is hidden from `objdump` on purpose. Small programs
  that must be refused are compiled for this, and never linked or run. The cases: a good disk;
  an image or a disk of the wrong kind, size or sector size, one that cannot be opened or read, and
  one whose first or last byte is not zero; 11 wrong answers; and a failed question, seek,
  read, write, `fsync`, cache flush, comparison and `close`. Nothing may be written before the right
  answer, the comparison must come after the cache flush, and no failure may be called an
  installation. As another process than PID 1 it must do nothing.
- In its own repository `make run-tests` boots the program twice in QEMU:
  `boot-test-stage10-install` has only the program, as `/init`, which gives up without an image and a disk and powers off, and
  `boot-test-stage10-install-refused` runs `tests/stage10-install/boot.sl`: root starts the program in
  a running Slopinux and it does nothing.
  Here `make run-test-sdk` runs both.

## Suites that stay in Slopinux/slopinux

They boot whole images with programs of many components, and need SlopBoot and the media tools
([stage10](../stage10/TESTING.md)):

- `run-test-stage10` boots the installer medium with disks of the wrong size, with a used one and with a
  blank one, cancels once, and compares every byte of the installed disk. It is the only test of
  this program that writes to a (virtual) disk.
- `run-test-locked-media` compares the installer medium built from its lock with the ordinary one.
- `base-commands-test` checks that the medium has the program as `/init`.
