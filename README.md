<p align="center">
  <img src="assets/logo/slopinux-drop-wordmark-blink.svg" alt="Slopinux logo: a green slime drop with a terminal prompt, above the text AI/Linux" width="256">
</p>

# Slopinux

An experimental Linux distribution whose base userspace is written from scratch by AI.

The Linux kernel is the only pre-existing system component in the default installation. Everything above it —
the C library, init, shell, core utilities, package manager, networking tools — is original
Slopinux code. No glibc, no musl, no BusyBox, no GNU userland, no systemd.

A native Rust toolchain is an optional SPAM package (D-167, D-169). The opt-in
R5 `std` cross-build guest is tested through `make run-test-rust-std` (D-168);
the R6 static-Cranelift native `rustc` and original `rust-slopld` linker package,
its distinct package audit and clean-guest install/compile/run/remove test are
built and tested only on request by `make rust-native-package` and
`make run-test-rust-native` (D-169). Neither is part of default images,
`make check` or `make run-tests`; the acceptance package uses a test signing key
and is not a distributed release.

The project owner directs and reviews; AI agents write all of the code, build scripts, tests
and documentation.

## Status

**Stages 1–6 are complete (Stage 6: system management, with a persistent ext4 root,
users, console login and a persistent journal).** Stage 9 (networking) is implemented and tested. sloplibc has startup code, syscall
wrappers, memory, strings, stdio with exact floating-point printf, environment, time zones,
the exact maths basics and transcendental maths below 1 ulp in `float`, `double` and
`long double`. Every program and library has [a repository of its own](docs/DECENTRALIZATION.md#the-repository-of-each-program).
This one builds the images from their releases. `make run` boots slopinit as PID 1 in
QEMU and opens the slopsh prompt on the serial console; `make run-vga` shows the
kernel's VGA text console (`tty1`) in a QEMU window, and `make run-vga-login` puts a
login on both consoles (D-123, D-124). `make run-gfx` goes further: it loads QEMU's
`bochs-drm` module, exposes `/dev/fb0` and runs `slopgfx info/clear/image/text/demo`
for colours, rectangles, lines, bounded P6 PPM images and an original bitmap font
(D-125–D-128). Enter `slopgfx desktop` at the serial prompt to try two overlapping
counter processes, or `slopgfx desktop counter palette` to try the colour
picker alongside a counter (D-174–D-179). `slopgfx desktop bars` opens the
framebuffer demo in a resizable window. Run `slopgfx desktop terminal` for
an [interactive slopsh window](https://github.com/Slopinux/slopgfx/blob/main/docs/slopgfx/README.md#terminal) or
`slopgfx desktop terminal terminal` for two independent sessions.
The [development login](https://github.com/Slopinux/slopgfx/blob/main/docs/slopgfx/README.md#graphical-login) uses
public test accounts. Graphical clients use `no_new_privs`; change
passwords with `passwd` from a console login.
The [compatibility lab](https://github.com/Slopinux/slopgfx/blob/main/docs/slopgfx/README.md#linux-compatibility-lab)
tests Wayland and X11 clients separately on the Linux host. Drag a title bar to move, drag
the lower-right corner to resize and use left Alt-F10 to maximise or restore.
Left Alt-Tab switches focus (white square); Enter increments the counter
or cycles colours. Try `slopgfx desktop --kms` for event-driven DRM page
flips and `slopgfx bench --kms` for a 10-second drag benchmark (D-182, D-183).
Use `slopgfx desktop --control 1 'slopui press counter/main/increment'`
to increment the rear counter from slopsh without changing focus
([script controls](https://github.com/Slopinux/slopgfx/blob/main/docs/slopgfx/README.md#script-a-counter)).
Click X to close a demo, press Ctrl-Alt-Backspace or F2 to
return to the console. slopinit mounts `/proc`,
`/sys`, `/dev`, `/run` and `/tmp`, starts units from `/etc/slop/services`, and offers
`slopctl list/status/start/stop/restart/reload/enable/disable/poweroff/reboot` and a
disk-backed journal queried with `sloplog [-u NAME] [-i IDENT] [-n N] [-f]`
(`/var/log/slop/`, checksummed and rotated; `/dev/log` carries kernel credentials).
The Stage 6 root image boots from a writable ext4 disk on virtio with `getty`/`login`,
slopbox/slopsh, two users and a per-user service; `make run-test-stage6-system` proves
that a user and a journal record created in boot 1 survive into boot 2.
`slopbox` provides the core utilities
(`ls cat echo printf cp mv rm mkdir rmdir pwd touch chmod chown ln readlink stat head tail wc
uname date env id whoami find grep sort ps kill df mount umount dmesg insmod sleep
strings xxd hexdump base64 tee cut seq uniq`) in one audited multi-call binary.
[slopsh](https://github.com/Slopinux/slopsh/blob/main/docs/slopsh/README.md) runs scripts, text pipelines and ordered
redirections, with job control and an editor with history and completion.
[slopnet](https://github.com/Slopinux/slopnet/blob/main/docs/slopnet/README.md) configures interfaces, addresses and routes over netlink,
resolves names through `/etc/hosts` and DNS, keeps a DHCPv4 lease, and offers `ping`,
`connect` and `check`; `make run-tests` boots it with a virtio card on QEMU user
networking. [SPAM](https://github.com/Slopinux/spam/blob/main/docs/spam/README.md) now provides signed local package installation/removal,
atomic database/file-tree generations, installation reasons, protection, ownership
queries and verification, dependency resolution with autoremove, and several
installed versions per package with automatic aliases, `use` and `pin`, in user
and system scopes with named profiles; programs are linked into `~/.local/bin` or,
for the system scope, on every login `PATH`. It installs and updates
them from signed repositories, such as `https://spam.piwo.ovh/core`. See
[`docs/STATUS.md`](docs/STATUS.md) for the index of the real, per-component state.

## Trying it

The [download page](https://slopinux.github.io/download/) has an installer and a Live ISO for a virtual machine
with UEFI. They are experimental and tested only in QEMU.

## Building and running

Requires an x86_64 Linux host with GCC, GNU binutils, make, Python 3, cpio (for
`analyze-test`), curl, QEMU and pinned Rust 1.96.0 with Clippy (no Cargo); exact versions are in
[`docs/DEPENDENCIES.md`](docs/DEPENDENCIES.md). The first build needs the
network: it fetches the released programs, the sources of the same releases for what is built from source,
the pinned release of `slopcc` and the kernel (D-278, D-283, D-287). They stay in `build/downloads/`.

```
make check-env   # verify the build host; name every missing required tool
make             # fetch and audit every program of the images, build their test programs
make check       # tests of the images, the tools, the SDK and the component repositories,
                 # static analysis, audit, reproducibility
make source-tree # build/source: this repository with the sources of the components
make check-components    # the components' own host tests, on these sources
make slopinit-initramfs  # build/slopinit-initramfs.cpio with slopinit as /init
make run         # boot to the slopsh prompt in QEMU; quit with `slopctl poweroff` or Ctrl-A X
make run-slopsh  # alias for make run
make run-vga     # VGA shell image (tty1) in a QEMU window; serial keeps the kernel log
make run-vga-login  # login on ttyS0 (terminal) and tty1 (VGA window)
make run-test-vga   # headless dual-console test: /dev/vcs1, QMP keys, screenshot, poweroff
make run-test-vga-shell  # headless run-vga test: the shell stays on tty1 across a VT switch
make run-gfx QEMU_DISPLAY=gtk  # then type slopgfx desktop at the serial prompt
make run-test-gfx   # headless: info, red fill, PPM fixture and text screenshots, poweroff
make slopsh-bench        # shell startup, script and RSS measurements
make run-test-slopsh     # run the Stage 5 acceptance session against make run
make run-test-slopinit   # boot slopinit, test services, journal, utilities and shell
make run-tests   # every QEMU suite of an image (slophello, slopinit
                 # poweroff/reboot/signals/no journal, the slopsh console, console
                 # login, the #1 disk probe, the two-boot Stage 6 root, the
                 # unclean power-off suite, account recovery, the SDK and the UBSan builds)
make stage6-root-image    # the real ext4 root image
make run-test-stage6-system  # two-boot user/journal persistence suite
make run-test-stage6-crash   # kill the VM mid-write, boot again (ext4 journal replay)
make run-test-userdb-recovery  # unsafe/damaged account files and the rescue boot
make run-test    # Stage 1 slophello regression boot
make run-slophello       # interactive Stage 1 image
make clean
```

The kernel is Linux 7.4 from [Slopinux/kernel](https://github.com/Slopinux/kernel): `make` fetches the
release that `scripts/kernel.lock` pins, 14 MB, before the first boot (D-283). Another one is used with
`make run-tests KERNEL=/path/to/vmlinuz`. Each QEMU report records the kernel version that booted.

`make run` includes a virtio network card on QEMU user networking (NAT), with
address, default route and DNS configured before the prompt. Inside Slopinux:

```sh
slopnet lookup www.kernel.org
slopnet ping -c 3 www.kernel.org
```

Use a hostname for ping, without `https://` or the trailing `/`. This checks ICMP,
not HTTPS. `slopnet connect -W 5 www.kernel.org 443` checks TCP reachability to the
HTTPS port; it does not perform TLS. The image needs the selected kernel's matching
module tree (as the network test images do). No root privileges or host network
changes are needed. Internet ping also depends on the host's ping socket permissions
and the destination accepting ICMP; see [docs/slopnet/README.md](https://github.com/Slopinux/slopnet/blob/main/docs/slopnet/README.md#development-boot).

Every pull request and every push to `main` runs `make check`, `make run-tests`, `make run-tests-media` and
`make slopcc-components-test` on GitHub Actions, and as root also `make check` and `make check-components`
(`.github/workflows/ci.yml`, D-085). The QEMU suites of a single component run in its own repository.

If `/etc/passwd`, `/etc/group` or `/etc/shadow` is damaged or has unsafe permissions,
nobody can log in. Boot once with `slop.rescue` added to the kernel command line: slopinit
starts a root shell on the console without a login, `slopuser check` names each problem
as `FILE:LINE`, and `exit` continues the normal boot after the repair. The procedure and
its security trade-off are in [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md) §9.

### Stage 10: SlopBoot

The disk, installer and Live ISO use [SlopBoot](https://github.com/Slopinux/slopboot),
our freestanding x86-64 UEFI bootloader. Initialize its pinned submodule
before building media, including after switching to a different revision:

```sh
git submodule update --init -- slopboot
make slopboot
```

`make slopboot`, `image`, `iso` and `live-iso` require the loader's `HEAD`
to match the gitlink in the parent commit. This does not check uncommitted
edits. Missing Git metadata (including a source archive) fails the check.
For a trusted source export with the loader included, or a deliberate local
experiment, use e.g. `make live-iso ALLOW_UNPINNED_SLOPBOOT=1`. Only a
command-line assignment enables this exception. Check compatibility with
`slopboot.conf` yourself in that case.

The media targets build and audit `build/slopboot/BOOTX64.EFI` automatically
using Clang and `lld-link`. The disk and installer start after two seconds.
Press Enter for immediate boot, V for verbose kernel output, or Esc to
return to firmware. Use trusted media with Secure Boot off; the configuration
and initramfs are unsigned. The `make run` development path boots directly.

### Stage 10: Slopinux Live

`make live-iso` builds `build/slopinux-live.iso`. The same file boots as an
optical disc or as a raw USB image. With another kernel (`KERNEL=FILE`) the
build also needs that kernel's module tree for graphics and input.
Choose a session at the SlopBoot menu:

| Key | Session |
|---|---|
| **G** | Slopgfx desktop with a slopsh terminal (uid 65534). F2 or Ctrl-Alt-Backspace closes the desktop and returns to the root console on tty1. |
| **T**, **Enter**, or wait 8 seconds | Text console on tty1. |
| **V** | Text console with verbose kernel messages. |

Both modes allow local **root access without a password**. Use a private
machine. The desktop needs a keyboard, a relative mouse and a 32-bit XRGB
framebuffer. Live waits up to four seconds for input devices. If setup
fails, Slopinux continues in text mode. After connecting a missing device,
run `slopgfx desktop --live terminal` on tty1 to try again. Use
`slopctl poweroff` at the root console to shut down.
The session lives in RAM and has no installer or automatic disk mounts.
Manual writes to devices can still destroy data. Networking is not configured.
Try `uname -a` and `ls /bin`.

```sh
qemu-system-x86_64 -m 1024 -bios /usr/share/edk2/x64/OVMF.4m.fd \
    -nic none -cdrom build/slopinux-live.iso
```

For an experimental hardware boot, use x86-64 UEFI with Secure Boot off.
Write the ISO in **raw/DD mode** to a spare USB stick. This erases the
selected device; verify its identity first. Extracting the ISO files misses
the EFI partition. Select the UEFI USB entry in the one-time boot menu.
Only QEMU/OVMF has been tested. Another kernel needs built-in EFI stub, gzip
initramfs, devtmpfs, VT, framebuffer console and keyboard drivers (including
xHCI and USB HID for USB keyboards). Legacy BIOS is unsupported.

### Stage 10: install in a disposable UEFI VM

Use a private console. The first person at the keyboard sets both
passwords. This experimental build targets x86-64 QEMU with OVMF, Secure
Boot off and one empty 512-byte-sector virtio disk of at least 512 MiB. **Never pass a host device.**
Another kernel must have EFI stub, DOS partitions, virtio PCI/block, ext4,
serial console, devtmpfs automount and gzip initramfs support built in.
See [dependencies](docs/DEPENDENCIES.md) for the extra media tools.

```sh
make iso
# Use a fresh directory; keep the installed disk separate from generated images.
vm=$(mktemp -d build/vm.XXXXXXXX) || exit 1
truncate -s 2G "$vm/disk.img"
boot() {
    qemu-system-x86_64 -m 1536 -bios /usr/share/edk2/x64/OVMF.4m.fd \
        -display none -serial stdio -monitor none -nic none \
        -drive "file=$vm/disk.img,format=raw,if=virtio" "$@"
}
boot -cdrom build/slopinux.iso -boot order=d,strict=on
# After "Slopinux is installed and verified" and poweroff:
boot
```

The installer is made from the released programs, as packages signed with keys that are thrown
away. It installs for 30 days, and a system from it gets no updates from the official repository
([more](docs/stage10/README.md)).
The installer and the installed system work on the screen and on the serial console, which the commands
above put into the terminal. Press Enter where you want to go on.
Type `INSTALL vda` at the installer prompt. Any other answer cancels.
On the first disk boot press Enter, choose a lowercase username, then set the user and
root passwords. If password confirmation fails, boot again to resume.
Log in and use `slopctl poweroff` as root to shut down. Back up the VM
before `make clean`, which removes `build/`. To skip the installer, run `make image`, copy
`build/slopinux.img` to the fresh VM directory as `disk.img` and run `boot`. That disk has the
programs without packages. `make run-test-medium` automates the installation,
`make run-test-stage10` the first boots of the disk image.

## Components

| Component | Role |
|---|---|
| slopboot | Standalone UEFI bootloader, pinned submodule for Stage 10 |
| sloplibc | Original C library and syscall layer |
| slopfetch | System-information tool with an original slop-bowl logo, only a SPAM package: `spam install slopfetch` from the channel `dev`. Its source is in [its own repository](https://github.com/Slopinux/slopfetch) |
| slopinit | PID 1: mounts, service supervision, control socket, shutdown |
| sloplog | Journal daemon and query client (`sloplogd`, `sloplog`) |
| slopbox | Multi-call core utilities (filesystem, text/data, system, process, disk and kernel-log commands) |
| slopsh | Native shell: prompt, simple scripts, variables, text pipes and redirections |
| spam | SPAM (Slop PAckage Manager): packages, repositories, profiles; see docs/spam/README.md |
| slopcrypto | Hashing, signatures, randomness for package verification |
| slopnet | Interfaces, addresses, routes, DNS resolver, DHCP client and diagnostics |
| slopcc | Original C compiler (Stage 8 #14, in progress: so far the preprocessor, `slopcc -E`, the parser, `slopcc --dump-tree`, semantic analysis, `slopcc -fsyntax-only` and `--dump-types`, code generation for integer, pointer and floating-point code, variadic functions, structures by value, builtins and `__asm__`, `slopcc -S` and `slopcc -c`, the assembler `slopas`, the static linker `slopld` and the archiver `sloparc`, which together build sloplibc, libc-test and every other C component; the command `cc` runs them to turn C files into a program); see [its README](https://github.com/Slopinux/slopcc/blob/main/docs/slopcc/README.md) in its own repository; a pinned release compiles the components here for tests |

Details: [`docs/VISION.md`](docs/VISION.md), [`docs/ROADMAP.md`](docs/ROADMAP.md),
[`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md).

## Contributing

Contributions come from AI agents. Every agent starts by reading [`AGENTS.md`](AGENTS.md),
which holds the rules for all tools and models.

## License

MIT — see [`LICENSE`](LICENSE).
