# stage10 tests

The programs of the first boot and of the installer have tests of their own:
[slopsetup](https://github.com/Slopinux/slopsetup/blob/main/docs/slopsetup/TESTING.md), and
[slopinstall](https://github.com/Slopinux/slopinstall) and
[slopdisk](https://github.com/Slopinux/slopdisk) in their own repositories.

Shared rules, deadlines and quality gates: [TESTING.md](../TESTING.md). Statements that cite
STATUS.md for a result from before 2026-12-22 mean [STATUS-ARCHIVE.md](../STATUS-ARCHIVE.md).

- `make slopboot-pin-test` (in `stage10-test` and `check`) uses local Git
  repositories to exercise the Make target with the pinned loader, a loader
  one commit behind, missing metadata and explicit override cases. It needs
  neither the real submodule nor firmware tools.
- Stage 10 media require `git submodule update --init -- slopboot`. `make slopboot`
  builds and audits the EFI image; `make -C slopboot firmware-test` exercises
  eight failure paths in OVMF. `run-test-live` checks the SlopBoot title,
  automatic start and USB keyboard selection of verbose mode against
  `/proc/cmdline`. `run-test-stage10` and `run-test-medium` check SlopBoot output on every
  boot.
- `make run-tests-media` runs `run-test-stage10`, `run-test-live`, `run-test-locked-media` and
  `run-test-medium`, which can run side by side. It is a CI job of its own and not part of
  `run-tests`, which must not need the media tools (D-244). The first two write the serial output of
  every boot to `build/logs/stage10-*.log` and `build/logs/live-*.log`, and `run-test-live` its
  screenshots to `build/logs/live-*.ppm`; CI keeps them.
- `make run-test-locked-media` publishes the base packages with keys made for the run and
  uses the owners' targets `make image-locks` and `make locked-images` (D-250). The disk
  and Live must be byte for byte those of `make image live-iso`, which two other
  suites boot, and all reports must be what the images hold (D-251). When one of the three is
  refused, or the last replacement fails, the images and locks of before must all stay, and a
  place outside the allowed ones must be refused before anything there is changed. A second pair of
  valid locks gives the installer another version of `slopnet` than the disk image beside it:
  `slopinux.iso.disk.report` must describe the disk that is installed, and `image_contents.py` must
  refuse the installer without that report, with that of `slopinux.img` in its place and with a
  changed one. It boots the disk built from its lock to the first question of the setup. What
  must stop such a build is tested by `make locked-image-test` in `check`. `TIMEOUT` is 180 s
  as in `run-test-stage10`; the boot takes 3 s with KVM and the whole suite about a minute. The console
  is in `build/logs/locked-disk.log`.
- `make run-test-medium` tests the installer (D-284), with the released programs that
  `releases/programs.lock` names (D-286, D-287). It signs all
  packages with keys made for the run, writes a lock, builds the medium twice with the same bytes, and
  compares its reports. Metadata that is missing, incomplete, repeated or not that of the lock must be
  refused. So must signed packages that could not be installed or started: a program of the disk that is no
  program or not executable, and a `slopbase` that does not name one of its packages. Then it boots the
  medium: a used disk, a small one, a wrong answer, Ctrl-C and a medium whose metadata has expired must leave
  the disk as it was, and the message must stay until somebody presses Enter. Enter pressed too early must not
  answer a later question. With two disks the person names one, and the other must stay as it was. If the computer
  stops in the middle, the disk must have no loader that a firmware finds. On a blank 512 MiB disk it installs, sets up the accounts, lets a user change the
  password, upgrades every package, rolls back, and boots after each step. `/bin/passwd` must follow both
  ways. With a network
  and a web server of the test in the place of `spam.piwo.ovh`, the installed system must add the repository by itself, upgrade from it,
  and not add it again after somebody removed it (D-291). Before that boot `core` is a repository in `/media/core`, as after
  a power cut in the installation, and the system must replace it. The disk must also start at an IDE controller and after
  another disk, and have the settings of D-292. Three boots with other files for the
  interface must give the addresses that slopnet plans for them, and a DHCP client only where the plan has one. After
  a file with a mistake the service must be `failed`, with the reason in the journal, and work once the file is
  correct. A USB network card that Linux calls `usb0` must get an address without a file of its own. With `slopgfx` installed from
  the repository, a user must be able to log in on the graphical screen. After the
  confirmation, QMP counts what is read from the disk: at least the size of all programs must come
  back from it when the packages are verified. On a second disk it does the installation and the first setup
  in a computer without a serial port, with the virtual keyboard alone (D-290). A person would read the screen; the test
  waits until nothing on it changes. Afterwards the login on both consoles must be there, and without a port no process
  may have been started again and again. It makes 266 checks in about six minutes with KVM; `TIMEOUT` is 180 s per boot. The consoles are in
  `build/logs/medium-*.log`.
- `run-test-live` and `run-test-medium` first check that the files in their ISO belong to user and group 0, so
  that the ISO does not depend on who builds it (#491).
- `make run-test-live` boots the Live ISO six times through OVMF. Optical
  boots cover the timeout and `G`; a 1 GiB USB stick with xHCI keyboard
  and PS/2 disabled covers `T`, `V` and `G` with and without a USB mouse.
  `T` must start loading within four seconds of the countdown. Graphical
  cases check terminal pixels, run `id -u` inside the PTY, exit with
  Ctrl-Alt-Backspace (optical) or F2 (USB) and check the result (65534) from tty1. Without a
  mouse, tty1 must return automatically with the missing-mouse diagnostic
  in `/run/live-desktop-started/error`. The test retries manually and
  hotplugs a USB mouse one second after launching Slopgfx. The optical boot without a key starts the desktop by hand, and
  its terminal must work too (D-292). QMP
  sends commands to tty1, captures the screen and checks the response
  via serial redirection. Each boot samples `/proc/mounts` between serial
  markers, requires one root of type rootfs, ramfs or tmpfs and rejects
  every `/dev/` source. After poweroff, SHA-256 must match the pre-boot
  value for the ext4 sentinel and, on USB, the entire writable stick.
  This snapshot cannot detect earlier transient read-only mounts.
  Default `TIMEOUT` of each boot: 240 s, by D-081's rule from the slowest TCG boot,
  55.2 s on the developer host (2026-12-23; 29 to 49 s with KVM).
- `make stage10-test` (in `check`) checks the partition table, staged file modes under different
  source and builder umasks, and slopbox links against `BASE_COMMANDS` in
  `scripts/release.py` without `COMING_COMMANDS`. For the Stage 6 image, the disk and Live, with programs
  from a `bin` directory and from an installed profile, the list of files that
  `prepare_tree` returns must match the tree in path, content and mode, and a
  missing program must leave the old tree alone (D-247). A copy of `config/slop` with
  other modes must give the same modes in all three trees. It also checks that the
  Stage 6 image has every unit of `config/slop/services-stage6` and refuses
  output outside `build/`.
  It also replays Live mount tables and tests detection of a USB tail write. With a fake
  QEMU that hangs at power-off it checks that `run-test-stage10` and `run-test-live` keep the
  last output.
  `make run-test-stage10` is a
  separate media gate requiring the optional UEFI tools (D-228). It boots a copy of the
  disk image with OVMF, without `-kernel`. Three boots check resuming provisioning after
  mismatched passwords, both logins and a persistent marker. `TIMEOUT`
  bounds each boot (default 180 s; the slowest TCG boot took 12.3 s on the developer
  host, 2026-12-23).
