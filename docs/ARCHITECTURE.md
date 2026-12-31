# Architecture

Status of this document: **draft**. Sections marked *proposed* have not been verified yet;
verify them in the stage noted and then remove the marker.

## 1. Boundaries

```
 ┌──────────────────────────────────────────────┐
 │ Slopinux userspace (all original code)        │
 │  slopinit · sloplog · slopsh · slopbox ·      │
 │  spam · sloptls · slopnet · slopcrypto · …     │
 │  └── sloplibc (C)  /  Rust no_std components  │
 ├──────────────────── syscall ABI ──────────────┤
 │ Linux kernel (stock, only pre-existing part)  │
 ├───────────────────────────────────────────────┤
 │ Bootloader (existing, allowed) / QEMU -kernel │
 └───────────────────────────────────────────────┘
```

The only interface between Slopinux and the kernel is the x86_64 Linux syscall ABI plus the
initial process state the kernel sets up (stack with argc, argv, envp, auxv).

## 2. Boot flow

- **Stages 1–5 (development):** QEMU loads the kernel directly (`-kernel`, `-initrd`),
  kernel unpacks the initramfs, runs `/init` (slopinit). Serial console on `ttyS0`;
  the kernel's VGA text console is available as `tty1` and can be shown with
  `make run-vga` (D-123).
- **Stage 6:** the system image boots an ext4 root on a virtio disk (`root=/dev/vda`,
  D-046, D-054) so `/etc` and `/var` persist; the Stage 1–5 regression, shell and login
  suites keep their initramfs images. `make stage6-root-image` builds the real root from
  `config/slop/services-stage6` and `config/slop/stage6-overlay`; the #1 probe remains a
  smaller disk-path regression. `make run-test-stage6-system` boots that image twice:
  boot 1 creates a user and a journal record, boot 2 logs the user in and reads the
  record after the reboot. The root image has the ext4 journal and
  `errors=remount-ro` as its default error behaviour; the kernel replays the journal
  when it mounts `/` after an unclean power-off (Slopinux has no `fsck`), and
  `make run-test-stage6-crash` kills the VM mid-write three times to check it
  (D-080). The #1 probe image has no journal.
- **Stages 7–9:** system tests use the Stage 6 disk root; the shell and Stage 1–5
  regression suites keep their initramfs images.
- **Stage 10 (D-228, D-229, D-230):** OVMF → SlopBoot on FAT32 → EFI-stub kernel.
  The `/slopboot.conf` file selects the title, initramfs mode and command
  line. SlopBoot loads `/vmlinuz` via UEFI and supplies `/initrd.gz` through
  the Linux initrd media device path and `LoadFile2` for both ISO variants.
  The Live initramfs runs slopinit with a local session in RAM. SlopBoot
  passes `slop.live=text` or `slop.live=graphical` to the same kernel.
  The tty1 session reads `/proc/cmdline` and starts the desktop once if
  requested, then hands the console to slopsh (D-231).
  The installer ISO boots a purpose-built initramfs. The disk boots directly
  into its second partition (ext4), found by `PARTUUID` (D-292); one-time account setup hands PID 1 to slopinit.

Sequence: firmware → bootloader or QEMU `-kernel` → kernel → `/init` (PID 1, slopinit) →
mount `/proc` `/sys` `/dev` `/run` `/tmp` → open `/dev/console` and set the environment →
start enabled units in `after`/`requires` order → sloplogd receives service output →
slopsh or login. `make run` (also `make run-slopsh`) boots the development initramfs with networking (D-098), whose
`shell` unit (`console = interactive`, D-025) gives a root slopsh prompt; `make run-login`
boots the Stage 6 #5b initramfs with `getty ttyS0` and `login` (D-048). The Stage 6 #9
ext4 image (`make run-test-stage6-system`) uses the same getty/login but keeps `/etc` and
`/var` across boots; the console is a login prompt and never a root shell without
credentials. `slopctl` controls services and shutdown at runtime; `sloplog` queries the
persistent journal under `/var/log/slop/` (D-053). The kernel command-line word
`slop.rescue` makes slopinit start a root slopsh on the console after the mounts and
before any unit or account file is read, to repair a broken account database; exiting
it ends whatever the shell left running and continues the normal boot (D-077, procedure
in §9).

**Rule for PID 1 (the owner, 2026-12-07, D-121): code that runs as PID 1 does not
allocate from the heap.** The allocator ends the process with status 134 when it detects
heap corruption (D-121), and PID 1 ending makes the kernel panic. Code that runs in a
child after `fork` is not PID 1. **Not met yet:** slopinit links the allocator and calls
it in PID 1 (`logfwd.c` queues each forwarded journal record with `malloc`; `main.c`'s
`setenv`; unit loading's `opendir`, `slop_config_parse_file`, `getpwnam`, `getgrnam`).
Making slopinit allocation-free is a task in STATUS.md; when it is done, a build-time
check is cheap and sound (slopinit's linker map must not include sloplibc's `malloc.o`)
and goes into the ELF audit or the slopinit suite. It is not there yet because it would
fail today.

### 2.1 Display and terminals

The kernel owns the display drivers and the text console. Slopinux uses only the tty
interface for text; it never writes the legacy VGA text buffer at `0xB8000` (D-123).

- `console=ttyS0` and `console=tty0` may both be present. The kernel writes its own log
  to every registered console; `/dev/console` follows the last `console=` parameter.
  A unit that needs a specific terminal names it with `tty = ttyN` or `tty = ttySN`
  under `console = interactive` (D-124), so userspace does not depend on that order.
- The VGA text console is the kernel's `vgacon` at 80x25: the kernel draws characters,
  owns the font, cursor, scrolling, VT switching and the PS/2 keyboard. slopsh and
  getty/login see an ordinary tty and their ANSI/termios code is unchanged.
- `make run-vga` boots `vga-initramfs` (logger plus slopsh on an explicit `tty1`, no
  network) with `console=tty0` for the kernel log and requires a QEMU GTK/SDL window
  (`QEMU_DISPLAY=none` is accepted only for its headless test);
  `make run-vga-login` boots the login image with one getty on `ttyS0` and one on
  `tty1`. The test mode of `run-qemu.sh` starts QEMU without a display and without
  `-nographic`, so the BIOS does not write to the serial console. The plain
  `run`/`run-login`/`run-slophello` recipes clear inherited `QEMU_DISPLAY`,
  `QEMU_QMP` and `APPEND_EXTRA` so a developer's shell cannot change them.
- `make run-test-vga` uses `-display none` and a QMP socket. It logs in as root on the
  serial console, reads `/dev/vcs1` (the kernel's snapshot of `tty1`), sends keys to the
  VGA console with QMP `send-key`, checks a screenshot, and powers off cleanly.
- `make run-test-vga-shell` boots the `make run-vga` image the same way. With no serial
  shell, commands typed on `tty1` redirect their output to `/dev/ttyS0`; it switches the
  foreground VT to `tty2`, lets the shell exit and requires the restart on `tty1`.
- **Graphics (phase G0/G1a, G2a and G3):** `make gfx-initramfs` stages QEMU's `bochs`
  module from the booting kernel (D-071), loads it with `slopbox insmod` and ships
  `slopgfx` (D-126). The kernel exposes `/dev/fb0` (1280x800, 32 bpp in the normal
  QEMU mode) and `/dev/dri/card0`. `slopgfx` reads the mode through
  `FBIOGET_VSCREENINFO`/`FBIOGET_FSCREENINFO`, maps with `mmap`, packs colours from the
  driver's bitfields and writes pixels. Before drawing it puts `/dev/tty0` into
  `KDSETMODE KD_GRAPHICS` so `fbcon` does not repaint, and restores `KD_TEXT` on exit.
  `make run-test-gfx` proves the path with QMP `screendump`. G2a adds a bounded P6 PPM
  decoder (16M pixels/64 MiB, comments, `maxval` scaling), centered RGB blits,
  Bresenham lines and `slopgfx image FILE.ppm --hold N` (D-127). G2b adds
  `--fit` and `--scale 1..16` with direct nearest-neighbour sampling into
  the framebuffer (D-204). G2c decodes 24/32-bit Windows BMP and resolves
  explicit V4/V5 alpha over a solid background before scaling (D-205).
  G2d `view` uses the tty1 supervisor with a keyboard-only renderer. It
  samples a bounded viewport of the decoded bitmap on input (D-206).
  G3 adds an original
  5x7 bitmap font (95 printable ASCII glyphs, 6x8 advance, `?` fallback, clipped
  rendering and saturating dimensions) and `slopgfx text [--] TEXT [--color RRGGBB]
  [--scale 1..16] [--hold N]`, centered on black (D-128). G2e adds PNG and
  fixed-workspace DEFLATE to both image commands (D-207). Standalone
  Unicode text is later. A PTY-backed terminal is available (D-186).
  `0xB8000` is still text memory, not a graphics framebuffer.
- [Display session design (D-173)](ROADMAP.md#display-session-design-d-173):
  G4b (`slopgfx desktop`, D-174) renders `scene.c` into RAM and presents dirty
  rectangles to fb0. A supervisor owns tty1 and restores text on renderer death.
  The renderer reads evdev, raises and drags windows. G5a (D-175) adds
  client IPC below; G6 adds scoped Counter automation (D-180, D-181).

### G5 private display channel

`slopgfx desktop [APP [APP]]` resolves exact names from `slopgfx/app.c`
before acquiring tty1 (D-179). No arguments means two counters. One app
starts centred; two start back to front in argument order. Unknown names
or extra arguments exit 2. Each catalogue entry binds a command name, a
server-side title and a frame callback. The renderer starts each selected
instance as `/bin/slopgfx` with `counter`, `palette`, `bars` or `terminal`, an empty environment,
no new privileges, a private `AF_UNIX/SOCK_SEQPACKET` on fd 3 and a fixed
memfd on fd 4 with two 4092×2086-pixel XRGB8888 slots (D-178).
Clients verify the size and seals before
mapping writable. The compositor maps read-only. The title, focus square,
border and X are outside the client image. No device or serial fds survive
exec. The socket itself selects the window; a client cannot name its sibling.
`slopgfx/client.c` handles the handshake, slot ownership, resize, input
validation and exit. On CONFIGURE, PRESS or ACTIVATE the app updates its
own state and redraws the entire free slot. The next frame may use a
different slot, so clients cannot assume any prior contents.

Packets start with six little-endian 32-bit words on x86_64: byte length,
opcode (upper 16 flag bits zero), object (0 for HELLO, 1 otherwise), nonzero
serial and two arguments. Truncated, oversized, ancillary or out-of-state
packets disconnect that client. The internal profile is deliberately narrower
than the proposed public v1. Packets are exactly 24 bytes except the
fixed-size text operations below (D-210).

1. Client sends HELLO (1, arguments 3/3); server sends CONFIGURE (2, width
   and height, initially 356×182 except a single terminal, up to 968×392),
   both at serial 1. Later CONFIGUREs use
   the next serial and change packed stride to width × 4 bytes. Dimensions
   must fit both the slot and the desktop work area. Each requires step 2;
   superseded sizes are released without display and followed by the latest
   target. A matching resize replaces the entire interior and decorations.
   The title square and left Alt-F10 reuse this path to maximise below the
   panel and restore. Saved bounds belong to the client ID, not stack order.
   A drag or resize in flight inhibits toggling; maximised windows cannot drag.
2. Client fully draws slot 0 first, then the free slot, and sends COMMIT
   (4, slot/snapshot). Counter supplies a 30-bit value, paused bit 30 and
   Polish label bit 31 (D-180); Palette supplies zero. The server publishes
   the snapshot and revision only with the accepted frame. It checks the outstanding serial and expected writable
   slot before sampling. The first frame holds slot 0 without a RELEASE.
   Replacement snapshots damage the bounding rectangle of changed pixels
   and release the old slot with its original serial (5, slot/0). A discarded
   resize instead releases the incoming slot and serial (5, slot/1), preserving
   the visible frame. Never write a submitted slot until released.
3. Each subsequent PRESS (3, local x/y) or ACTIVATE (6, 0/0, focused Enter)
   advances the serial and requires step 2. Never wrap to zero. A title drag
   uses the retained image and requires no round trip. Left Alt-Tab rotates
   the stack outside a drag; the top window owns keyboard focus.
4. The server uses nonblocking sends, reads at most one packet per peer per
   poll turn and queues up to 16 inputs per busy peer. While full, discard
   new input and keep the peer connected. Deliver queued events in order as
   frames arrive. A protocol error, transport failure or client death removes
   just that window and cancels its grab.
   The parent reaps its child and unmaps both slots. There is no global listener.
5. X or left Alt-F4 starts a one-second close deadline (D-176). Drop queued
   input and ignore new client input. After the outstanding frame, send CLOSE
   (7, 0/0) with the next serial instead of another input. The client exits
   without a COMMIT. Repeated requests do not extend the deadline. The server
   watches for exit via signalfd and forces termination on timeout.

### Terminal client (D-186, D-201, D-202, D-203)

The graphics boot service mounts devpts at `/dev/pts`. The unprivileged
client opens `/dev/pts/ptmx`, unlocks its slave and sets `TIOCSWINSZ`.
The child uses `setsid` and `TIOCSCTTY`, clears the signal mask, attaches
all three standard streams to the slave and closes higher fds before exec.
The shell inherits `no_new_privs`. No VT, display channel or graphics
memory fd reaches the shell. The serial shell remains independent.

Private terminal-only messages extend the built-in profile. TERM_KEY
carries length 1–4 and packed little-endian bytes. TERM_SCROLL carries
direction (1 up, 0 down) and zero. TERM_READY uses a separate increasing
nonzero notice serial and zero arguments. The server may receive it during
an outstanding key or configure. TERM_READ carries the notice number and
zero, following queued input and pending resizes. Like TERM_KEY and
TERM_SCROLL, it consumes a display serial and requires a COMMIT. The
terminal polls the PTY only when no notice is outstanding. With no
output or input the renderer and client both sleep.
Right Alt selects Polish letters sent as two UTF-8 bytes. The client decodes
PTY output across reads and reflows automatically wrapped lines across the live
grid and its 256-row history on resize. The terminal font extends printable
ASCII with Polish letters, Latin-1 and arrows. Supported Latin base/mark
pairs compose in place before automatic wrap. Box strokes and block graphics
use the full 12×16 cell, including the space between text glyphs.

### G6 private application automation

The graphics image links `/bin/slopui` to `slopgfx`. Only an explicitly
selected `--observe N SCRIPT` or `--control N SCRIPT` session runs
`/bin/slopsh -c SCRIPT` (up to 4096 bytes). N is the one-based launch
position, never a stack index. Validate N and application before taking
tty1. After dropping privileges, exec with no new privileges, a fresh signal
mask, `PATH=/bin`, stdin from `/dev/null`, serial output and fd 9 connected
to the renderer. Other inherited fds are closed. There is no filesystem
socket or token in argv. Only the selected `--control` client gets fd 5,
the read end of a pipe whose writer is held by the renderer (D-181).

Use the same bounded packet envelope on the separate script channel.
INSPECT, ENABLED, PAUSED, EQUALS and PRESS carry an independent request ID,
an argument (zero, desired value or expected generation) and a 1–10000 ms
timeout. A reply echoes the ID and returns the visible generation and
snapshot. The renderer checks one pending request against the current
frame before sleeping and again on events, with the earliest close,
request or grant deadline limiting `poll`. No polling loop for changes.
An authorised press uses INVOKE, INVOKE_PAUSE or INVOKE_LANGUAGE on the selected display channel with the
next frame serial, expected front serial and low word of the deadline.
Only a matching committed increment or toggle completes the request successfully.
`slopui get` reads a single label or value from INSPECT (D-208).
The client treats a revoked or expired invoke as an unchanged frame.
F8 closes the grant and the script channel; no grant survives session exit.

The `fields` client receives FIELD_KEY (evdev code and modifier mask).
FIELD_COMMIT replaces COMMIT for this client. FIELD_PASTE, FIELD_COMMIT, FIELD_SET_FIRST,
FIELD_SET_LAST, UI_SET_FIRST, UI_SET_LAST and the two UI_FIELDS inspection
replies are exactly 284 bytes: append two lines of 65 little-endian 16-bit
cells, each terminated and padded with zeros. Reject unsupported characters
and nonzero padding. Only accepted frames publish text. SET uses the same
generation, deadline and grant checks as a press. It changes one line without
switching focus. FIELD_COMMIT's second argument packs the selection start and
exclusive end in bits 0–6 and 7–13, with row in bit 14. Reject higher bits
and ranges outside the committed line. Physical Ctrl+C/X copies from that
snapshot; Ctrl+V sends the desktop clipboard in FIELD_PASTE's first line,
with zero second line and arguments. Recheck focus on dispatch (D-211).

SlopFiles (D-212) uses the same fixed 284-byte layout for FILES_COMMIT,
FILES_PATH, FILES_SELECT, UI_PATH, UI_SELECT, UI_FILES and UI_FILES_READ.
The lines are the absolute path and selected basename. The commit's last
word is 1 only for an applied script request. Check the requested line
against the committed result. Up and Refresh use 24-byte action packets.
The renderer routes navigation; only the client reads directory metadata.

SlopPad reuses FIELD_COMMIT for active text and the decimal line number.
Selection is restricted to row zero. UI_PAD, UI_PAD_READ and UI_PAD_SET
use the 284-byte text envelope. Only UI_PAD_SET can request a change, and
only to the active line. The save operation stays client-local (D-213).

### G7 presentation

The default fbdev presenter copies dirty regions from retained RAM and
restores the previous cursor. A replacement window invalidates its new
footprint and only the old strips outside it (D-182). `slopgfx bench`
separates scene composition from synthetic input-to-copy latency.

On `--kms` (D-183), the renderer opens `/dev/dri/card0` and queries the
single active CRTC before dropping credentials. Require the existing fbdev
dimensions and zero offsets. Create two 32 bpp dumb buffers, each at most
64 MiB with a checked pitch and mapping range. Register them as XRGB8888
framebuffers and request legacy event-bearing page flips without modesetting.
Only the renderer owns this private DRM fd. The interactive poll loop
collects input and commits while a flip is pending but submits no other
flip and writes neither display page until its matching completion arrives.
The benchmark instead waits for each event to time it separately.

On first use copy the entire retained output. With strict alternation, each
subsequent page needs the previous frame's dirty regions, the current ones
and removal of its own old cursor. An overflow already invalidates the
whole scene. The completion cookie, event length, type and nonzero CRTC ID
must match; zero CRTC is allowed for older event formats. A timeout or
unexpected event ends the session rather than guessing which page is free.
On normal teardown restore the initial framebuffer with a final confirmed flip.

### G8 source port and host compatibility lab

Bars uses the same drawing routine as the full-screen demo. A fixed
320×180 software canvas survives slot rotation; `surface_frame` maps
presses and output pixels with the same integer aspect-fit transform.
Only the selected application receives local input (D-184).

The Linux lab (D-185) is separate from the boot image. One inherited
stream connects one client to one adapter. A second private stream carries
only little-endian `u32 x,y,width,height` and packed XRGB8888 rows toward
the relay and a local test click (`u32 x,y`) back. The companion compares
full snapshots with the last acknowledged image and suppresses identical
frames; X11 PutImage supplies its rectangle directly. The relay checks
the entire record before passing it to the native RAM desktop fixture.
Only the test harness reads the composed interior for pixel comparison.
No object IDs, shared memory handles, screen contents or input devices
are exported to another window. No network transport.

## 3. Kernel

The images have Linux 7.4 from kernel.org, without a patch and with every driver built in (D-257).
Its configuration and build scripts are in [Slopinux/kernel](https://github.com/Slopinux/kernel);
the kernel's source is never committed. `scripts/kernel.lock` pins a release from there, and
`scripts/kernel-pin.py` fetches it and checks it before the first rule that uses it (D-283).
QEMU loads the same file with `-kernel -initrd` for the test images.

`KERNEL=FILE` takes another kernel. `scripts/kernel-module.py` then looks for its drivers in
`/usr/lib/modules`, or in `MODULES_ROOT`. Every QEMU report records the booted version, read from
the bzImage header by `scripts/kernel-version.py`. A missing or unset kernel fails with a message
naming `KERNEL=`.

A component's repository boots the same kernel from SDK 5 on: the SDK has the lock and the program
(D-288). With an older SDK it still boots the build host's `/boot/vmlinuz-linux-zen` (D-010).

## 4. Toolchain

*Verified in Stage 0 (D-009).* C with GCC, the only compiler the build uses:

```
compile: -std=c17 -O2 -ffreestanding -fno-builtin -nostdinc
         -fno-stack-protector -fno-pie -fno-asynchronous-unwind-tables
         -U_FORTIFY_SOURCE -Wall -Wextra -Werror -ffile-prefix-map=<repo>=.
link:    -static -no-pie -nostdlib -nostartfiles -nodefaultlibs
         -Wl,-Map=<binary>.map            (no libgcc)
```

- `-nostdinc` keeps host headers out; sloplibc provides its own headers, including the
  freestanding ones (`stddef.h`, `stdint.h`, `stdarg.h` — `stdarg` via compiler builtins).
- The build host's GCC defaults (PIE, stack protector, CET, unwind tables) and how each is
  overridden or accepted are recorded in D-009.
- Stack protector is off at first; it may be enabled later once sloplibc provides
  `__stack_chk_guard`/`__stack_chk_fail` (from `AT_RANDOM`).
- Static non-PIE first; static-PIE can be considered later (needs self-relocation in `_start`).
- Stage 0 builds a probe (`tests/toolchain/`) with these exact flags; `make check` proves
  they still produce an audited, dependency-free binary on the current host.

### 4.1 ELF audit (required for every runtime binary)

*Implemented in Stage 0 (`scripts/elf-audit.py`, D-008); every finding fails the build.*
The build fails unless every runtime binary passes all of these checks. The only exception
is the opt-in Rust toolchain package permitted by D-167, which is never part of default
images or base binaries and has a separate package audit
(`scripts/rust-package-audit.py`). The base audit also rejects linker inputs under
`build/rust-port/` and `build/rust-native-toolchain/` (see below).

1. **Linker map allowlist (primary check):** every binary is linked with `-Wl,-Map=…`.
   GNU ld prints one `LOAD <path>` line per input object or archive; the rest of the line
   is the path (spaces and any suffix included) and it must resolve inside the Slopinux
   `build/` directory (relative paths are resolved from the repository root, where `make`
   runs). Any host file (`crt*.o`, `libgcc*.a`, `libc*`, `libclang_rt*`, …) → reject. A
   map with no `LOAD` lines, an empty `LOAD` line or a malformed `LOAD` line is an error;
   an unreadable map or a path that cannot be resolved (for example one containing NUL)
   is a finding.
   Section and archive-member lines are not used for the allowlist: their
   whitespace-separated fields cannot represent paths containing spaces, and every input
   object/archive already has a `LOAD` line. Linker scripts, response files, version
   scripts and linker plugins never get a `LOAD` line; they are build-time inputs outside
   this check. Slopinux uses none of them today; any future linker script must live in the
   repository and is reviewed as source, because a script can inject bytes with
   `BYTE`/`FILL`.
2. **Program headers:** no `PT_INTERP`, no `PT_DYNAMIC`; `e_machine` is x86_64; `e_type`
   is `ET_EXEC` (or `ET_DYN` only once static-PIE is an accepted decision). Every segment and
   the section headers end within the file, so a program that was cut off is refused.
3. **Dynamic and relocation sections:** none present — no `.interp`, `.dynamic`, `.dynsym`,
   `.dynstr`, `.gnu.hash`/`.hash`, and no relocation section (any `.rel.*`, `.rela.*`,
   `.relr.*`); therefore no `DT_NEEDED`, `DT_RPATH`, `DT_RUNPATH`. A relocation section in a
   static `ET_EXEC` would need self-relocation that Slopinux does not implement.
4. **Symbols:** no undefined symbols, including weak undefined ones
   (e.g. `__gmon_start__`, `_ITM_*`, `__cxa_finalize`).
5. **Known foreign-runtime symbols and sections:** undefined names such as `__libc_*`,
   `__glibc_*`, `__libc_csu_*`, `__stack_chk_fail`, `__udivti3`-style helpers are reported
   by name; a *defined* foreign-named symbol is accepted only when check 1 proves every
   input came from Slopinux code. Version-needed sections (`.gnu.version_r`) and `.interp`
   are rejected.
6. **Strings sanity:** no embedded paths to host libraries or loaders
   (`ld-linux`, `libc.so`, `ld-musl`).
7. **Compiler helpers** (D-065): every definition of `memcpy`, `memmove`, `memset`,
   `memcmp`, `bcmp` and `strlen` in the binary must be attributed by the linker map's
   memory map, at the symbol's address, to an input under `build/` (`E_HELPER_FOREIGN`,
   `E_HELPER_UNKNOWN`), so neither the Rust `compiler_builtins` nor a host library can
   supply them silently. A file-local or unlisted helper is a finding.

With `--rust-sysroot DIR` (every Rust binary), check 1 also admits exactly
`DIR/lib/rustlib/x86_64-unknown-linux-gnu/lib/lib{core,alloc,compiler_builtins}-<hash>.rlib`,
judged by resolved path; `std`, `libc`, `panic_unwind`, `unwind` and every other file
stay foreign, and the report names the Rust runtime libraries it accepted.

Check 1 rejects `rust-port` and `rust-native-toolchain` directories anywhere
under `build/` (D-167, D-168, D-169, D-227). In legacy `r6` directories it still
rejects `src`, `pkg`, `host-sysroot`, `test-sysroot` and immediate `.rlib` files.
Ordinary outputs such as `build/r6/obj` are allowed.
`--rust-std-guest` lifts that rejection only for the R5 guest audit whose
resolved binary path ends in `rust-port/guest`; the base build never passes it.

The audit is itself tested by `make check`: `scripts/tests/map-parser-test.py` unit-tests
the map and symbol parsers (dotted paths, repeated slashes, archive members, linker script
patterns, hex sizes, malformed lines), and `scripts/tests/elf-audit-test.sh` must accept the
Stage 0 probe while rejecting (a) a normal dynamically linked host binary, (b) a static host
binary that pulls in CRT objects, libc.a and libgcc, (c) a binary whose map is missing,
unreadable or has no `LOAD` lines, (d) a static `ET_EXEC` carrying relocation sections,
(e) maps whose foreign inputs use dotted, repeated-slash, unknown-suffix or
space-containing paths, contain an empty or malformed `LOAD` line or an unresolvable path,
and (f) a defined host-runtime symbol whose size readelf prints in hex. It must also
accept a legitimate input path containing a space. Its Rust cases (Stage 8 #1) accept the
Rust probe and `rust-test`, and reject a Rust program with `std` linked dynamically and
statically (each foreign input also on its own), the runtime rlibs without or with a
wrong `--rust-sysroot`, look-alike, `..`, symlinked and fake-sysroot paths, a helper the
map attributes to a host file or to `compiler_builtins`, an unlisted or file-local
helper, and a probe without its `memcpy` (which must not link).

Rust (D-065, first used by SPAM): `#![no_std]`, `#![no_main]`, `panic = "abort"`,
overflow checks on, stable `rustc` >= 1.96.0 (D-099) called by `make` without Cargo, target
`x86_64-unknown-linux-gnu` with the toolchain's prebuilt `core`/`alloc`/
`compiler_builtins` only, linked by GNU `ld -static -nostdlib`. Rust programs start in
sloplibc's `_start` and call the C sloplibc and slopcrypto through hand-written
`extern "C"` declarations. The audit admits exactly those three rlibs of the selected compiler
sysroot and requires `memcpy` & co. to come from `build/` (D-065).

The Rust interface to sloplibc is the crate `sloplibc/rust/` (crate name `sloplibc`,
built as `build/lib/libsloplibc.rlib`): `ffi` (the C declarations, kept identical to
`sloplibc/include/`), `heap` (the global allocator), `rt` (panic handler, aborting
`rust_eh_personality`/`_Unwind_Resume`), `io` (`write_all`, `outln!`/`errln!`, which
return `Result<(), Errno>`), `args` and `entry!`. A program is one `rustc` invocation
(`RUST_PROGRAM` in `scripts/toolchain.mk`) that links the crate, sloplibc's `start.o` and
`libsloplibc.a` with `ld -static -nostdlib --strip-debug`, writes a map and is audited.
`--remap-path-prefix` maps the repository to `.` and the toolchain's sysroot to
`/rust-sysroot`, so no host path is baked in. Clippy (`make clippy`, part of
`make analyze`) runs on every crate with warnings as errors and
`clippy::undocumented_unsafe_blocks`; `analyze.sh` fails if a `#![no_std]` crate root
has no Clippy target.

The Rust interface to slopcrypto is a crate of its own, `slopcrypto/rust/lib.rs` (crate name
`slopcrypto`, `build/lib/libslopcrypto.rlib`, D-263): only declarations, kept identical to
`slopcrypto.h`. What calls slopcrypto is compiled with it and links `libslopcrypto.a`.

The Rust TLS library is `sloptls/` (crate `sloptls`, `build/lib/libsloptls.rlib`,
D-115): X.509 parsing, chain validation and host names, later the TLS 1.3 client. It
links like `spam` (rlib plus `libslopcrypto.a`) and keeps all its `unsafe` code in
`sloptls/src/verify.rs` and `sloptls/src/crypto.rs`.
Its API, limits and RFC 5280 step table are in [docs/sloptls/README.md](https://github.com/Slopinux/sloptls/blob/main/docs/sloptls/README.md).

### Rust host workstream: initial x86_64 contract

D-167 confines the upstream port to an explicitly installed SPAM package.
The base build, its link-map rules and its `std` rejection tests stay in force.
Port experiments use separate targets and guest fixtures; an opt-in package
audit must validate the exact toolchain inputs before publication.

Use the CI minimum **Rust 1.96.0** as the first porting reference (D-099);
newer compilers can still build the existing programs. The current bootstrap
target selects prebuilt `core` and `alloc`, **not** a GNU libc ABI. Use the
x86_64 SysV C calling convention, little-endian LP64, ELF64 static executables
and Slopinux startup/link inputs above. An application enters through `entry!`
and C `main`; no host CRT, dynamic loader or unwinder. A future target must
rebuild platform-dependent Rust libraries rather than link a GNU `libstd`.

The shared interface is the Slopinux headers and the `ffi` and `net` modules.
`rust-test` compares independently compiled C and Rust layouts (see TESTING).
Key constraints for the opt-in platform layer (R5, D-168):

| Area | Current contract | R5 status |
|---|---|---|
| Allocation | 16-byte `malloc`, `posix_memalign` for larger alignments, shared `free` (D-153), private heap lock (D-157) | `rust-port/alloc.rs` uses the contract |
| Virtual memory | `AT_PAGESZ` from `getauxval`, private anonymous `mmap`, `mprotect`, `munmap`, configurable worker guard pages | Adapter does not install a `std` SIGSEGV overflow handler |
| Threads and errors | Static TLS (D-154), shared C/Rust `__errno_location()` (D-155), workers (D-156), private mutex (D-157), keys (D-158), static TLS destructors and public pthread lifecycle (D-163/164) | pthread create/join, futex sync and TLS destructors tested from upstream `std` |
| Shared libc state | Per-thread tokenizer/calendar results (D-159); synchronized environment (D-160); per-thread account records and diagnostics (D-161); per-stream stdio locks (D-162); serialized exit (D-163) | Adapters use the synchronized calls; raw environment/zone globals still need caller coordination |
| Signals | `sigaction`, `sigaltstack`, `raise`, worker stack queries (D-165) | Direct C/no_std use is tested; upstream `std` overflow reporting is not connected |
| Files and processes | Signed 64-bit `off_t`, native `stat`/`dirent`, readv/writev, pread/pwrite, preadv/pwritev, realpath and fork/execvp (D-166) | `rust-port` fs/pipe/Command adapters tested; unsupported operations return errors |
| Networking | Slopinux socket layouts, `getaddrinfo`/`freeaddrinfo`, `gai_strerror` (D-166) | TCP/UDP loopback and `ToSocketAddrs` tested; multicast returns Unsupported |

R4/R5 reference: Rust 1.96.0 sources were inspected for the initial contract,
while the verified R5 cross-build uses official Rust 1.100.1 (matching the
installed host rustc). `rust-port/build.py` extracts only the checked
`rust-src-1.100.1.tar.xz` under `build/`, injects `rust-port/*.rs` into the
target-specific selectors and builds a separate `std` sysroot; `rust-port/platform.c`
is the original C ABI shim. The link map is checked against the exact 13
target rlibs plus the port objects/start/libc, and a guest must pass the
normal ELF audit. No upstream `libc` crate implementation or GNU `libstd` is
linked. The target deliberately has no `cfg(unix)`: `std::os::unix` APIs and
libc bindings remain absent, and unsupported platform methods report errors.

The shared static contract remains for base `no_std` components. Host import
counts alone do not define required entry points. R5 is verified in the
dedicated guest described in TESTING. R6 (D-169) adds the opt-in native
compiler: `rust-port/compiler.py` extracts the checked
`rustc-1.100.1-src.tar.xz` under `build/rust-native-toolchain/src`, applies the R6 source patches
from the repository without vendoring upstream code, and builds a static
`rustc` with the in-tree Cranelift backend and a built-in
`x86_64-unknown-slopinux` target (`Os::Slopinux`, panic abort, static
relocation, local-exec TLS). The original `rust-port/rust-slopld.rs` static ELF
linker replaces GNU `ld` for guest links and appends the package's
`self-contained` startup/platform/sloplibc objects. The `rust` package carries
stripped `rustc` and `rust-slopld`, the public target rlibs, gzip-compressed
standalone `.rmeta` files (decompressed by the patched metadata loader) and the
native objects; the separate `scripts/rust-package-audit.py` checks its static
ELF inputs, archive members (D-227) and payload size. Default images, `make`, `make check` and
`make run-tests` do not build, install or link this package. Limits: no
proc-macro loading, Cargo, self-hosting, unwinding or guest inline assembly
(no assembler is packaged); the acceptance package uses a test signing key.

R3 shared-state review (2026-12-15, C sources and writable objects in
`libsloplibc.a`): heap, environment, keys, thread handles, timezone cache,
streams and process callbacks have internal locks. IDs, live count, hooks
and account trust policy use atomic publication; startup auxv is immutable.
Callers must still coordinate raw `environ` traversal, direct timezone globals,
standard stream pointer replacement, stream close and shared caller-owned
objects such as directory iterators. Credential changes are Linux per-thread
syscalls: do not use them for a process-wide privilege change after spawning.

## 5. Syscall layer

- Lives in `sloplibc/` (C), `arch/x86_64/` subdirectory for the arch-specific parts.
- Raw entry `slop_syscall6(number, a1…a6)` in `arch/x86_64/syscall.S`, with inline
  `slop_syscall0`…`slop_syscall4` wrappers; arguments in `rdi rsi rdx r10 r8 r9`, number
  in `rax`, `rcx` and `r11` clobbered.
- Return values in `-4095..-1` are errors, checked with `slop_syscall_failed()`. The raw
  layer returns them as negative errno; the libc-level functions set `errno` and return
  `-1` per the usual C conventions.
- `_start` captures `argc`, `argv` and `envp` from the initial stack and calls
  `slop_start_main` (C), which sets `environ`, points the internal `slop_auxv` at the auxv
  array and installs the initial thread's static TLS if `PT_TLS` is present
  (D-154). Only then does it call `exit(main(argc, argv, envp))`: `exit` runs
  the caller's static TLS destructors, the `atexit` handlers, then
  the `slop_exit_flush` hook if stdio has set it (D-015, D-016), then `_exit`.
- Syscall numbers and kernel structures are defined by Slopinux itself (no UAPI headers),
  in one table per architecture, each with a reference to the kernel documentation.
- Besides the POSIX-style headers, sloplibc has Slopinux headers for shared services:
  `slopconfig.h` (the configuration parser, D-049), `slopresolv.h` (name resolution and
  TCP connect with a time limit, re-entrant, for C callers and Rust through FFI, D-074),
  `slopcursor.h` (the bounds-checked reader the network parsers use) and `slopio.h`
  (`slop_write_all`, which writes a whole buffer, D-266).
- SPAM's build sandbox (D-112) adds `sched.h` (`CLONE_NEW*`, `unshare`, and the
  Slopinux call `slop_clone(flags)`: a fork whose child starts in new namespaces; any
  flag other than a namespace flag is refused with EINVAL), `pivot_root` in
  `sys/mount.h`, `chroot`, `sethostname` and `close_range` in `unistd.h`,
  `sys/prctl.h` (`prctl` with four explicit arguments), `sys/capability.h`
  (`capget`/`capset`, version 3 structures), `sys/resource.h`
  (`getrlimit`/`setrlimit`), `O_PATH` and `EUSERS`.
- The heap (`sloplibc/src/malloc.c` with `malloc-debug.h` and `malloc-test-hooks.h`,
  D-013 as amended by D-121): one arena grown with `brk(2)`, 32-byte headers with
  boundary tags (own size, previous block's size), free blocks on 171 size-class lists
  with a bitmap, links inside the free payload. Every call examines a bounded number of
  headers (at most 24 for `malloc`, 5 for `free`, 59 for `realloc`): `malloc` probes 8
  entries of its own class, then takes the first block of a larger class, else grows
  the heap; `free` merges with free neighbours at once; `realloc` keeps an eighth of
  headroom and grows a block that ends the heap in place. Blocks of 64 KiB or more are
  cut from the top of a free block. No size read from a header is used before the
  boundary tags on both sides agree, and every list link is checked against the arena
  and its back link; detected corruption (and `realloc` of a freed block) ends the
  process with a diagnostic and status 134 (`_exit`, not SIGABRT). `-DSLOP_MALLOC_DEBUG=1`
  adds canaries, poisoning and per-call re-checks (64-byte headers);
  `-DSLOP_MALLOC_TEST=1` adds the visit counters and the consistency checker that only
  the `malloc-test` programs link.

## 6. Slopinux System Interface (SSI) — draft conventions

Common conventions every component follows. Expanded as components appear.

- **Exit codes:** 0 success, 1 general failure, 2 usage error, 126 cannot execute,
  127 not found, 128+N killed by signal N.
- **Diagnostics:** to stderr as `program: message`, or `program: path: message` for file
  errors. Usage errors print a short usage line.
- **Options:** short options `-x`; `--` ends options; `--help` prints usage and exits 0.
- **Environment:** `PATH`, `HOME`, `USER`, `SHELL`, `TERM`, `PWD` set by slopinit/login.
  Services started by slopinit get `PATH=/bin`. Login sessions get
  `PATH=$HOME/.local/bin:/var/lib/spam/profiles/default/current/tree/bin:/bin`: the
  user's SPAM programs, then the system SPAM profile, then `/bin` (D-093; the user
  entry is left out for a home that is not absolute or contains `:`). So a package
  must not have another package's command in `bin/`, and none may have `passwd` there (D-243).
- **Configuration:** plain text under `/etc/slop/<component>/`; format `key = value`,
  `#` comments. One documented parser in sloplibc (`slopconfig.h`, D-049) is used by
  slopinit's unit files, `/etc/slop/sloplog.conf` and slopnet's
  `/etc/slop/slopnet/IFACE.conf` (D-072). It splits at the first `=`, trims
  spaces/tabs/CR around the key and value, ignores blank lines and lines whose first
  non-blank byte is `#`, and treats inline `#`, `=`, quotes and escapes as ordinary
  value bytes. A file is at most 65,535 bytes, a line at most 4,096 bytes; embedded NUL
  bytes, empty keys, missing `=` and non-regular files fail closed with a `path:line:`
  (or path-only read) diagnostic. Repeated keys are delivered in file order; the
  consumer decides whether a repeat is allowed (D-049). slopsh reads per-user editor
  preferences from `$HOME/.slopsh.conf` with its own small parser (D-042); that format
  accepts inline comments and is not the shared grammar.
- **Runtime state:** `/run/slop/<component>/`. **Persistent state:** `/var/lib/slop/<component>/`.
  Exception: SPAM's system scope keeps its state in `/var/lib/spam/` (D-093), because
  SPAM is meant to run on other distributions too.
- **Logging:** slopinit captures each service's stdout/stderr through non-blocking pipes
  and sends framed records to `sloplogd` over `/run/slop/log.sock`. Each record carries a
  timestamp, pid, service name and stream, and for a unit with a non-root resolved
  identity its uid and gid in optional `uid=`/`gid=` header fields (D-171).
  `sloplogd/include/sloplogd.h` describes the protocol and is what every writer and reader
  includes (D-269). `sloplogd`
  attributes and, for a non-root uid, rate-limits those records through the same per-uid
  table as `/dev/log`, while root writers stay unlimited. `login` writes failed-attempt records to the
  same root-only socket with the fixed service name `login` (D-048); `sloplogd` accepts
  up to four concurrent ingest connections so no writer displaces PID 1. `sloplog`
  queries `/run/slop/logq.sock` and supports service filtering, the last N records and
  follow mode. `sloplogd` writes checksummed records to `/var/log/slop/`, `fsync`s each
  one, rotates and recovers a truncated tail (D-053); trusted root-managed/login records
  use `journal.log*`, untrusted `/dev/log` and non-root unit records use
  `untrusted/journal.log*`, with independent rotation within the configured total and a
  per-uid byte quota for untrusted data (D-223). A `login` writer cannot set a
  managed service name through `/dev/log`. `sloplogd` is an ordinary service; if it is
  absent or dies, PID 1 never blocks: it queues up to 64 KiB of records
  (at most 16 KiB per service name across both streams), tries one non-blocking flush
  before dropping, drops and counts the rest, names the affected services in its loss
  note, and still echoes the output of `console = yes` units to the console. The
  journal survives a daemon restart and, on the ext4 root, a reboot (D-054).
- **Process conventions:** programs never assume fds 0–2 are open (slopinit guarantees them
  for its children; others check). Children inherit only intended fds (`O_CLOEXEC` by
  default). `SIGTERM` means clean shutdown; `SIGHUP` means reload config for daemons.
  Daemons do not double-fork — slopinit supervises them in the foreground.
- **Component communication:** prefer plain mechanisms: exit codes, pipes, files in
  `/run/slop/`, and Unix-domain sockets with a documented line-based text protocol. The
  program that listens owns the protocol and describes it in one header that needs no
  other header of the program, `NAME/include/NAME.h` for a program with its own directory; the
  others include it and never write the format out again. The protocol has no version:
  it only grows, and something incompatible gets a new first word. The owner's tests keep
  messages that every later version must understand (D-266, D-269).
  No custom binary IPC without a DECISIONS.md entry. *To be specified in Stage 6.*
- **Services:** one unit per file, `key = value`, under
  `/etc/slop/services/available/<name>.conf`. Every available unit is a definition; a
  symlink in `/etc/slop/services/enabled/<name>.conf` pointing at
  `../available/<name>.conf` selects it for boot. `slopctl enable`/`disable` manage that
  link through PID 1, which validates the target. Keys: `description`, `exec`, repeated
  `arg`, `type = simple|oneshot|notify`, `restart = no|on-failure|always` (`oneshot`
  accepts only `no`), `restart_delay` (seconds), `stop_timeout` (seconds), `start_timeout`
  (seconds; oneshot only, default 30, `0` disables; a pending SIGTERM/SIGINT ends
  any start wait, D-061), `ready_timeout` (seconds; notify
  only, default 30, 1–3600, D-061; the unit receives `/run/slop/notify/<name>.sock` mode
  0600 owned by its uid/gid as `NOTIFY_SOCKET` and becomes running after a `READY=1`
  line; PID 1 also requires the sender's session to be the unit's, D-052), `workdir`
  (absolute path), `user` and `group` (Stage 6 #4; names resolved through the passwd
  database at unit load with `getpwnam`/`getgrnam`; `group` without `user` is invalid;
  the child sets `HOME`/`USER`/`LOGNAME`/`SHELL` and drops identity with
  `setgroups` from the load-time group snapshot, `setgid`, `setuid` before `exec`,
  D-050/D-052), `console = yes|no|interactive` (`interactive`: the console's tty is the
  service's stdin/stdout/stderr and controlling terminal, output is not journaled;
  simple units only, D-025), `tty = ttyN|ttySN` (interactive only; `tty1`..`tty63`
  or `ttyS0`..`ttyS3` selects an explicit terminal instead of the active console,
  D-124), `after` and `requires` (space-separated names). `after`
  orders startup; `requires` also gates it.
  PID 1 starts enabled units in topological order, treats a `oneshot` as started when it
  exits 0, waits for `notify` readiness up to `ready_timeout`, restarts according to
  policy with exponential backoff, and stops a service's process group with SIGTERM then
  SIGKILL after `stop_timeout`. A required unit that ends failed (or a simple unit that
  exits with `restart = no`) stops its active transitive dependents deepest first and
  marks them failed; PID 1 keeps running (D-052). Per-service users are Stage 6 #4;
  socket activation, targets and cgroups remain deferred.
- **Control protocol** (`slopinit/include/slopinit.h`): `/run/slop/control.sock`, Unix stream,
  mode 0600. One line per request (`LIST`, `STATUS NAME`, `START NAME`, `STOP NAME`, `RESTART NAME`,
  `RELOAD [NAME]`, `ENABLE NAME [NOW]`, `DISABLE NAME`, `POWEROFF`, `REBOOT`); the
  response is `OK`, for `LIST`, `STATUS` and `RELOAD` plus a body ending in `END`, or
  `ERR message`. `RELOAD` re-reads the
  unit files and starts new/newly enabled units, stops removed/newly disabled units,
  restarts running units whose definition changed and leaves unchanged units alone; its
  body lists `name<TAB>started|stopped|restarted|unchanged|failed` per unit. `RELOAD NAME`
  restricts that to one unit and rejects an unknown or disabled name. It is not a blanket
  `SIGHUP`. `ENABLE NAME NOW` enables and then starts the unit (`slopctl enable --now`
  sends it). `slopctl` is the client.
- **Packages:** defined in Stage 8.

The shared D-170 rule covers D-102 account-expiry and password-inactivity checks after
password verification; forced password changes are not implemented. Interactive
service startup explicitly hangs up and reopens the same selected tty as defense in depth
(D-188): on the reviewed kernel, session-leader exit already revokes surviving
descendants' tty descriptors after logout and SIGKILL, so this is not a
demonstrated pre-patch exploit fix. The journal client escapes control/non-ASCII
message bytes and literal backslashes and indents embedded newlines without
changing stored payloads.

D-103 mounts `/run` as tmpfs with mode 0755 and a capacity limit of 10% of RAM.
Ordinary users cannot create entries in its root. A service requiring writable
runtime state needs its own suitably owned subdirectory. Mount errors retain the
existing log-and-continue behavior; this is not a fail-closed boot guarantee.

## 7. Filesystem layout (target)

```
/bin            all Slopinux executables (no /usr split); command names may be
                symlinks to the multi-call slopbox
/sbin -> bin
/lib            reserved (static binaries; nothing required here)
/etc/passwd     user database (0644)
/etc/group      group database (0644)
/etc/shadow     password hashes (0600, root)
/etc/slop/      configuration
/etc/slop/services/available/  unit definitions
/etc/slop/services/enabled/    boot set (symlinks into available/)
/etc/slop/slopnet/IFACE.conf   network configuration per interface (D-072, docs/slopnet/README.md)
/etc/resolv.conf  nameservers, written by slopnet up/dhcp, read by sloplibc's resolver
/etc/hosts      static names, read before DNS
/etc/slop/sloplog.conf         journal limits (Stage 6 #7)
/etc/localtime  the system time zone (TZif), used when TZ is unset (D-016)
/usr/share/zoneinfo  TZif zone files, the default TZDIR (D-016)
/dev            devtmpfs
/dev/log        service-facing journal datagram socket (credential-checked, Stage 6 #7)
/proc /sys      kernel filesystems
/run            tmpfs, runtime state
/run/slop/control.sock  slopinit control socket (0600)
/run/slop/log.sock      sloplogd ingest socket (0600)
/run/slop/logq.sock     sloplogd query socket (0600)
/run/slop/notify/       per-unit readiness sockets (0711 root, not listable; each
                        socket 0600, owned by the unit's uid/gid)
/tmp            tmpfs
/var/lib/slop/  persistent state (package database, …)
/var/lib/spam/  SPAM system scope (D-093): store/, profiles/NAME/{current,generations},
                repositories/ (list.json, trusted states) and cache/ (D-114);
                root-owned, directories 0755, files 0644, .lock 0600;
                profiles/default/current/tree/bin is on every login PATH
~/.local/share/spam/  SPAM user scope (same layout, private 0700/0600)
~/.local/bin/   symlinks SPAM created for the user's default profile (links.json)
/var/log/slop/  persistent journal: trusted journal.log* and untrusted/ journal.log* (0600, D-223)
/var/log        logs
/home  /root    user homes
```

The Stage 6 #9 test root (`config/slop/services-stage6`, `config/slop/stage6-overlay`)
carries `/init` (slopinit), `/bin` with the audited tools and slopbox symlinks,
`/etc/passwd` (root and alice), `/etc/shadow` (0600), `/etc/slop/services` (logger,
getty and the alice `userdemo` service), `/etc/slop/sloplog.conf`, `/var/log/slop`,
`/var/lib/slop`, `/home/alice` and `/root`. Boot 1 adds bob and his home through
`slopuser`; the image itself contains only fixed fixture accounts and is reproducible.
The test-only `/bin/test-journal-record` writes a managed record for the two-boot
suite, and the test-only `/bin/test-crash-writer` appends fsynced records for the
unclean power-off suite; neither is part of a production layout.

## 8. Build system

GNU make drives the build; Python 3 is used for helper scripts (ELF audit, newc writer,
kernel-version reader, several test drivers) and POSIX sh for wrappers and the QEMU
runner (`scripts/run-qemu.sh`).

The components are not here: each has a repository of its own (D-258). So the Makefile works in two
trees (D-287), and the file `SOURCES` tells them apart:

- **This repository** builds images. `releases/programs.lock` has the SHA-256 and the address of the
  `release.tar` of each component, and `scripts/released-programs.py` puts the programs into `build/bin/`.
  It stops if the lock does not have exactly the programs in `RELEASED` (`releases/vars.mk`), because an old file
  could still be there. Nothing is compiled.
- **`build/source`** is for what needs sources: the SDK, the UBSan builds and their images, the
  components as compiled by `slopcc`, the Rust package, the test programs of the images, the static
  analysis and the reproducibility check. `make source-tree` writes it: the files of this repository as they are,
  changes that are not committed included, and beside them those of the components at the commits in
  `releases/sources.lock`. Never edit anything there: the next `make` writes it again. Git keeps the
  commits in `build/downloads/sources.git`.

`make check`, `make run-tests` and the targets that `SOURCE_TARGETS` in `releases/vars.mk` names run there
by themselves; for any other one use `make source-tree && make -C build/source TARGET`. All downloads stay in
`build/downloads/`, so only a new pin needs the network.

To try a component in the images before its release, copy its `build/release/release.tar` or CI's file to
`build/downloads/SHA256` and write that SHA-256 into `releases/programs.lock`. The line in
`releases/sources.lock` can name any commit that the repository on GitHub has. `make check` refuses to
merge a version without a record in `packages/released.txt`.

The rules are split by directory (D-235). `NAME/vars.mk` holds the variables of one
and `NAME/rules.mk` its rules, `.PHONY` names, `-include` lines for `.d`
files, and what it adds to the main targets: `ALL_TARGETS` (`all`), `IMAGE_CHECKS` and `SOURCE_CHECKS`
(`check` in this repository and in the other tree), `IMAGE_SUITES`, `SOURCE_SUITES` and
`SLOPCC_QEMU_SUITES` (`run-tests`). A component's own suites are in `CHECK_TARGETS` and `QEMU_SUITES`, as
in its repository; `make check-components` runs the first of these here. `releases/` has the rules for the
released programs and the other tree, and `sources/` those that need sources of several components. The tools, flags
and shared macros are in `scripts/toolchain.mk`. The top `Makefile` holds the whole-image
rules (Stage 6, `make run`) and the build's own tests. It reads every `vars.mk` before any `rules.mk`, because make expands a rule's
prerequisites when it reads the rule. So a variable that another directory's rules use
belongs in `vars.mk`. `COMPONENTS` in the top `Makefile` lists the directories of each tree.
`slopcc-build/` holds the rules for the
components as compiled by `slopcc` (D-253). `slopcc-build/slopcc.lock` pins the release of `slopcc`, which make fetches, checks and unpacks to
`slopcc-packages/` (D-278). `SLOPB_TOOLS` names the compiler's directory, that package's `bin`
by default.

A component can also be built and tested without this repository (D-238, D-240). `make
sdk-archive` writes `build/slopinux-sdk-N.tar.gz`. Unpacked as `sdk/` beside the component's
directory, with a Makefile that includes `sdk/sdk.mk` and the component's `vars.mk` and
`rules.mk`, it builds and audits the same programs. The C files then find only public
headers. Two macros in `sdk.mk` add boot tests: `BOOT_TEST` runs a script in the SDK's test
image, `BOOT_INIT` boots a program as PID 1. If there is a `sloplibc/` with a `library.mk` beside `sdk/`, as
in `sloplibc`'s own repository or with a `sloplibc.lock`, that one is built and linked, and nothing
of the SDK's own is found (D-260). `slopcrypto/` and a `slopcrypto.lock` work the same way (D-263),
so the header and the Rust crate of `slopcrypto` have their own directory in the SDK. The SDK's `test/` holds what only test programs
may link: the UBSan builds of `sloplibc` and `slopcrypto` and one test object of `slopcrypto`.
Its `source/` holds the source of `sloplibc`, which `slopcc` compiles itself (D-248), with the
list of its objects, `sloplibc/objects.mk`. The driver of such builds is in the SDK too (D-255).
`scripts/make-sdk.py` lists the SDK's contents,
and [DECENTRALIZATION.md](DECENTRALIZATION.md#what-this-repository-takes-from-the-components)
what the SDK does not cover.

A component's own repository pins the archive in `sdk.lock` and calls the reusable workflow
`.github/workflows/component.yml`, which runs `make check`, `make run-tests` and `make
release` there (D-242). A `NAME.lock` pins the source of a library the same way (D-254), and a
`NAME.header` the header `NAME/include/NAME.h` of another program at the tag of its release (D-272).
These targets are the same for all components, in the SDK's
`component.mk`; the repository's `settings.mk` has what differs (D-249), and for `slopcc` a
`release` of its own and the suites that need a checkout of this repository (D-255).

Files that every component's repository has are in `scripts/component-repository/`. `make
repository-tests` tries them and the SDK made here with each component's repository at its pinned
commit. A rule that works in both places names a shared script as `$(SCRIPTS)/NAME`: `scripts` here, `sdk`
there.

`scripts/release.py` makes a component's release inputs, in this repository for `slophello` and
in any other from a copy of the file, and tries the release with keys it makes and removes
(D-241). For a library it writes the source archive that users pin (D-254) and, if
`settings.mk` lists its files, a package (D-261). With `RELEASE_RECIPE` there, `run-recipe.py` first makes
these files with the package's own recipe and the `slopcc` that `slopcc.release` pins (D-280). The release of a package that is only for tests
has a file `TEST-ONLY` that says so; `settings.mk` and a line in `package.toml.in` must agree on it
(D-265).
It refuses a package that would hide a command of the system (D-243). Its first
lines describe the arguments. Real releases are signed by an owner
([LIVE-REPO.md](spam/LIVE-REPO.md#publishing)).

`packages/base.toml` lists the packages of the images and their programs (D-245). A program added to an
image needs a place there, or `make check` fails. All come from the components' repositories except
`slopbase`, which `scripts/base_packages.py` writes here. It has no programs: it depends on every package
of an installed disk (D-284), and signing it needs a `spam` with
[spam-004](https://github.com/Slopinux/spam/blob/main/docs/spam/DECISIONS.md). `packages/released.txt` says which
commit each published archive was made from, and `scripts/released_inputs.py` checks with it
which SDK and libraries the packages of an image contain (D-259). For a package made here that is
the commit of its tag `NAME-vX.Y.Z` (D-267).

Targets, created as the stages need them:

| Target | Does | Stage |
|---|---|---|
| `make check-env` | Verify required tools, name missing ones | 0 |
| `make` / `make all` | Fetch the components' released programs, build the test programs of the images from source | 0–1 |
| `make source-tree` | Write `build/source`, the tree with the components' sources (D-287) | — |
| `make check-components` | The components' own suites on their pinned sources; CI runs them as root (D-287) | — |
| `make check` | Host-safe tests (TESTING.md) | 0–1 |
| `make analyze` | GCC `-fanalyzer` over the C sources (part of `make check`) | 2 |
| `make libc-test-debug` | Build and audit the libc test suite against the debug allocator (run by `make check`) | 2 |
| `make malloc-debug` / `make malloc-debug-run` | Build and audit / run the allocator debug-mode probes (run by `make check`) | 2 |
| `make malloc-test` / `make malloc-test-run` | Build and audit / run the allocator scaling, differential and corruption tests in all four allocator builds and through Rust (D-121, run by `make check`) | 2 |
| `make libc-test-ubsan` / `make libc-test-ubsan-debug` / `make malloc-debug-ubsan` | Build and audit the libc test suite (default or debug allocator) and the allocator probes with sloplibc built with UBSan traps, D-017 (run by `make check`) | 2 |
| `make ubsan-trap` / `make ubsan-trap-run` | Build and audit / run the UBSan trap probes (run by `make check`) | 2 |
| `make math-consts-check` | Regenerate the maths constant tables and compare with the committed file, D-018 (run by `make check`) | 2 |
| `make initramfs` | Assemble the slophello `/init` test image | 1 |
| `make libc-test-initramfs` / `libc-test-ubsan-initramfs` | Assemble the images of `run-test-libc` and `run-test-libc-ubsan` | 2 |
| `make slopinit-initramfs` | Assemble the Stage 3 image (slopinit, tools, units, `/dev/console`) | 3 |
| `make slopinit-initramfs-test` | Inspect the Stage 3 archive: entries, modes, device, symlinks | 3 |
| `make slopinit-nolog-initramfs` / `run-test-slopinit-nolog` | Boot without `sloplogd`: missing-logger restart loop, journal-queue overflow, control socket and `sloplog` failure | 3 |
| `make slopinit-reboot-initramfs` / `-sigterm-` / `-sigint-` | Variants that exercise `slopctl reboot`, SIGTERM and SIGINT | 3 |
| `make slopinit-ubsan-initramfs` | Assemble the image of `run-test-slopinit-ubsan`: the Stage 3 image with the UBSan trap builds | 6 |
| `make slopinit-test-run` / `slopctl-test` / `sloplogd-test` / `sloplog-test` / `journal-chain-test` | Host tests for units, the journal's daemon with the audited `journal-test` record/recovery/rotation suite, its client, and both with `slopinit`'s forwarder | 3, 6 |
| `make slopbox` / `slopbox-test` / `slopbox-guard-test` / `slopbox-ps-race-test` | Build/audit slopbox; run its host command suite, the rm path-guard unit test and the ps exit-race unit test | 4 |
| `make slopsh` / `slopsh-test` / `slopsh-bench` | Build/audit slopsh; run its host suite (with the fault-injection test shell); optional host benchmark | 5 |
| `make slopsh-ubsan` / `slopsh-test-ubsan` / `slopsh-fuzz` | Build/audit the host-only UBSan trap shells; run the full host suite or the bounded lexer/parser corpus against them | 5 |
| `make slopcrypto-test` / `slopcrypto-test-ubsan` / `slopcrypto-test-run` | Build/audit the slopcrypto vector suite (SHA-256/HMAC/PBKDF2; SHA-512/Ed25519, D-066; the TLS 1.3 primitives, D-094; P-256 ECDH, ECDSA and RSA verification, D-110) in normal and UBSan-trap builds; run it with the disassembly branch checks | 6 |
| `make sloptls-test-run` / `sloptls-fuzz-run` | Build/audit the sloptls suite (normal, and over the UBSan-trap sloplibc and slopcrypto) and fuzz program; run them (D-115) | 8 |
| `make slopauth` | Build the library of the account programs, normal and with UBSan traps; it is refused if it contains a test-only hook (D-083, D-270) | 6 |
| `make slopuser` / `slopuser-test` / `slopuser-test-run` | Build/audit the account tool and its scratch-root test build; run the host suite | 6 |
| `make getty` / `login` / `login-verify` / `passwd` / `slopuser-auth-test` | Build/audit the console prompt, session login, password check for the graphical login (D-239), setuid password tool and hash test binary | 6 |
| `make passwd-test-run` / `slopuser-auth-test-run` | Run the scratch-root `passwd` suite and the D-045 hash/lock host tests | 6 |
| `make passwd-lock-probe` / `passwd-lock-initramfs` / `run-test-passwd-lock` | Build/audit the test-only lock-holder probe, assemble the console-login image plus the probe, and test caller signal denial and root-controlled recovery with the real setuid `passwd` in QEMU (issue #119, D-196) | 6 |
| `make login-initramfs` / `login-initramfs-test` | Assemble the console-login image and check its accounts, units and 4755 `passwd` | 6 |
| `make login-ubsan-initramfs` / `login-survivor-initramfs` | Assemble the console-login image with the UBSan trap builds, for `run-test-login-ubsan`, and with the helper `login-tty-survivor`, for `run-test-login-termios` | 6 |
| `make vga-initramfs` | Assemble the VGA shell image: logger plus slopsh on an explicit `tty1` (no network) | display (D-123, D-124) |
| `make vga-login-initramfs` / `vga-login-initramfs-test` | Assemble the dual-console image (getty on `ttyS0` and `tty1`) and check its archive contents (part of `make check`) | display (D-123, D-124) |
| `make run-vga` / `run-vga-login` | Boot the VGA shell or login image with the VGA text console in a QEMU GTK/SDL window | display (D-123) |
| `make run-test-vga` | Drive the dual-console image headlessly: serial and VGA login, `/dev/vcs1`, QMP keys and screenshot, poweroff | display (D-123, D-124) |
| `make run-test-vga-shell` | Drive the `run-vga` image headlessly: commands on `tty1`, its terminal, a restart on `tty1` after a VT switch, poweroff | display (D-124) |
| `make gfx-initramfs` / `make run-gfx` | Assemble/boot the framebuffer image: the booting kernel's `bochs` module, a serial shell and `slopgfx` | display (D-125, D-126) |
| `make slopgfx` / `slopgfx-ubsan` / `slopgfx-test-run` / `slopgfx-program-test` | Build/audit the framebuffer tool and its UBSan build; run the host colour/fill/clip/font/text tests; run the program itself without a display | display |
| `make run-test-gfx` | Boot the framebuffer image headlessly: `/dev/fb0` + `/dev/dri/card0`, `slopgfx info`, red screenshot, the centered PPM fixture's pixels, a centered text screenshot and clean poweroff | display (D-126–D-128) |
| `make run-login` / `run-test-login` | Boot the login image interactively / drive the serial login, logout, failure, lock, journal and `passwd` checks | 6 |
| `make slopnet` / `slopnet-test` / `slopnet-parser-test` / `slopnet-unit` / `slopnet-fuzz` / `slopnet-initramfs-test` | Build/audit slopnet; run its host suite; build the UBSan trap netlink/DHCP parser test and run its hand-made cases or 12,000 generated inputs per parser; check what the builder of its two network images packs and refuses (all run by `make check`) | 9 |
| `make resolv-test` / `resolv-unit` / `resolv-fuzz` / `resolv-host-test` | Build/audit the UBSan trap test of sloplibc's resolver (`slopresolv.h`); run its DNS and API cases, 12,000 generated DNS replies, and the lookup/TCP connect suite against a scripted DNS server on loopback (all run by `make check`, D-074) | 9 |
| `make logfwd-test-run` / `mkcpio-test` / `run-qemu-test` / `console-image-test` | Host tests for the journal forwarder, the newc writer, the QEMU runner and the image each console suite boots (part of `make check`) | 3 |
| `make slopsh-initramfs` | Assemble the interactive image: journal plus a `console = interactive` slopsh unit | 5 |
| `make run` / `make run-slopsh` | Boot slopinit with a configured virtio network card on QEMU NAT and an interactive slopsh prompt (quit with `slopctl poweroff` or Ctrl-A X) | 5 |
| `make run-slophello` | Boot the Stage 1 image interactively | 1 |
| `make run-test` | Boot the slophello image and check the serial result | 1 |
| `make run-test-libc` | Boot the sloplibc test suite as `/init` in QEMU | 2 |
| `make run-test-libc-ubsan` | Boot the UBSan trap build of the test suite as `/init` in QEMU | 2 |
| `make run-test-slopinit` / `-reboot` / `-sigterm` / `-sigint` / `-nolog` | Boot slopinit and check service, notify readiness, reload, required-unit failure, `enable --now`, journal, poweroff/reboot, signal and no-journal paths | 3, 6 |
| `make run-test-slopsh` | Drive the `run-slopsh` image over the serial console: prompt, commands, Ctrl-C, trap, job control, `slopctl poweroff` | 5 |
| `make slopnet-initramfs` / `slopnet-dhcp-initramfs` | Assemble the network test images: the SDK's test image plus slopnet and its units (slopnet-001), the virtio network modules of the booting kernel (D-071) and a static or `method = dhcp` configuration | 9 |
| `make run-test-slopnet` / `run-test-slopnet-dhcp` | Boot a network image with a virtio card on QEMU user networking; check addresses, routes, ping, TCP to a host server, DNS and `/etc/hosts` (static), or the DHCP lease and the same checks | 9 |
| `make run-tests` | Run every QEMU suite; fails if any suite fails | 2 |
| `make stage6-disk-test` / `stage6-disk-image` / `run-test-stage6-disk` | Build/audit the ext4 persistence probe, build its image and boot it twice | 6 |
| `make test-journal-record` | Build/audit the test-only managed-record writer used by the two-boot suite | 6 |
| `make test-crash-writer` | Build/audit the test-only fsync writer/verifier used by the unclean power-off suite | 6 |
| `make test-journal-record-test` / `test-crash-writer-test` | Compare the record that the first sends / kill the second while it writes, and check what its `verify` finds in good and damaged files (D-265, run by `make check`) | 6 |
| `make stage6-root-image` | Build the real 256 MiB ext4 root tree and image (with the ext4 journal) with fixed UUID/hash seed and mtimes | 6 |
| `make stage6-root-image-ubsan` | Build the same image with the UBSan trap builds, for `run-test-stage6-system-ubsan` | 6 |
| `make stage6-packages-test` | Build that image from installed packages and require the same bytes (D-237) | 6 |
| `make packages` | Write `slopbase`, the package that is made here, to `build/packages/`, ready to be signed (D-245) | — |
| `make locked-image-test` | Build that image from a lock file and require the same bytes; refuse every input that differs from the lock, for all images (D-250, run by `make check`) | — |
| `make image-report-test` | Compare the report of the Stage 6 image with what the image holds, and with changed images (D-251, run by `make check`) | — |
| `make base-commands-test` | Compare the packages and the list of base commands, which no other package may have in `bin/`, with the images (D-243, D-245, run by `make check`) | — |
| `make sdk` / `make sdk-archive` | Write the SDK to `build/sdk/` / and pack it as `build/slopinux-sdk-N.tar.gz` (D-238, D-240) | — |
| `make sdk-test` | Build components and their test programs from the unpacked archive and require the same bytes (run by `make check`) | — |
| `make run-recipe-test` | Run small recipes with the SDK's `run-recipe.py`, and refuse those that make something else (D-280, run by `make check`) | — |
| `make repository-tests` / `make repository-test-NAME` | Try every component's repository / one at its pinned commit with the SDK made here, and release it there (D-249, D-287, run by `make check`) | — |
| `make run-test-sdk` | Boot the components in their own repositories and `slophello` from the archive, and boots that must fail (D-240, D-246) | — |
| `make run-test-sdk-kernel` | Which kernel `run-test-sdk` boots: the pinned one, `KERNEL=FILE`, or none with a broken pin (D-288) | — |
| `make release-test` | Make `slophello`'s release inputs with `scripts/release.py` and try the release (D-241, run by `make check`) | — |
| `make component-ci-test` | Compare the shared workflows with `ci.yml` (D-242, run by `make check`) | — |
| `make run-test-stage6-system` | Boot the root image twice: create bob and a journal record, then log in as bob/alice, check the per-user service and read the record with `sloplog` | 6 |
| `make run-test-stage6-packages` | Install, update and roll back the `slopuser` package on the root image; `passwd` must stay the set-user-ID `/bin/passwd` and work (D-243) | 6 |
| `make run-test-stage6-crash` | Kill the VM with SIGKILL during fsynced writes three times; every next boot must replay the journal, mount `/` read-write, log in and keep every acknowledged record | 6 |
| `make run-test-userdb-recovery` | Boot a copy of the root image five times: unsafe account files refused by login and a `user =` unit, a damaged `/etc/passwd` reported as `FILE:LINE`, repaired from a `slop.rescue` shell, then normal logins | 6 |
| `make slopsetup` | Build/audit the program of the first boot | 10 |
| `make slopsetup-test` | Run its source without its effects: the input checks and the order of the steps (D-264, run by `make check`) | 10 |
| `make image` | Bootable disk image | 10 |
| `make iso` | The installer, with the released programs in packages with throwaway keys: only for a virtual machine (D-284) | 10 |
| `make live-iso` | Bootable ISO that runs in RAM | 10 |
| `make image-locks` / `make locked-images` | For a release: write `packages/IMAGE.lock` for the disk, the installer and Live from a SPAM repository / build them from these locks into `build/locked/`. Either all three are replaced or none (D-250) | 10 |
| `make run-test-locked-media` | The same two targets with a repository and keys of the test: the same bytes as `make image live-iso`, and one boot of the disk (D-250) | 10 |
| `make run-tests-media` | Boot the disk (`run-test-stage10`), the installer (`run-test-medium`, D-284) and Live (`run-test-live`) through UEFI and SlopBoot (D-244), and `run-test-locked-media` | 10 |
| `make clean` | Remove `build/` | 0 |

Implemented from Stage 1: `sloplibc/` is archived as `build/lib/libsloplibc.a` and linked
with an original `_start`; `build/lib/libsloplibc-debug.a` is the same library with the
allocator built in debug mode (`-DSLOP_MALLOC_DEBUG=1`, D-013), used only by test
binaries; `build/lib/libsloplibc-ubsan.a` and `build/lib/libsloplibc-ubsan-debug.a` are
the two allocator variants built with UBSan traps (D-017), also used only by test
binaries; `build/bin/slophello` is the first runtime binary; `make initramfs` writes an
uncompressed newc cpio (`build/slopinux-initramfs.cpio`) whose only file is `/init`.
Stage 3 adds `slopinit`, `slopctl`, `sloplogd` and `sloplog`; Stage 4 adds the
multi-call `slopbox` (filesystem, text/data, system, process, disk and kernel-log
commands)
and command symlinks in `/bin`; Stage 5 adds `slopsh` and the interactive
`slopsh-initramfs.cpio` image; the default interactive boot uses
`run-initramfs.cpio` with slopnet, virtio modules and static QEMU NAT configuration
(D-098); Stage 9 adds `slopnet` and the two network test images. `scripts/make-slopinit-initramfs.sh`
assembles the test root filesystem; the device node `/dev/console` is written directly by
`scripts/mkcpio.py`, so the build does not need root. `scripts/run-qemu.sh` boots an archive and writes
`build/reports/qemu-test-*.txt`. Every QEMU start, there and in the suites that start QEMU
themselves, passes `-accel kvm` or `-accel tcg` as `scripts/qemu-accel.sh` chooses, and
every suite prints `qemu-timing:` lines with the accelerator, each boot's duration and
its deadline (D-081). `make check` runs the host suites (each writes a report),
builds twice through `scripts/tests/repro-test.sh` with different `BUILD=` directories and
compares every runtime/test binary, both Stage 6 disk images and all ten initramfs
archives byte for byte (the console-login archive included). Stage 6 #5b adds `getty`,
`login`, the setuid `passwd`, `passwd-test`, `slopuser-auth-test` and
`login-initramfs.cpio` to those comparisons; #9 adds `test-journal-record`,
`stage6-root.img` and the #1 probe image; #64 adds `test-crash-writer` (the root
image now carries the ext4 journal and stays byte-identical). The network images are
not compared: they contain the booting kernel's modules and are built by
`make run-tests` or the interactive `make run` path (D-071, D-098). A host-only
selection stamp binds their driver staging to the selected kernel path/release and
module directory, selected module contents and dependency metadata (with content
fingerprints so preserved mtimes do not hide replacements); built-in drivers are
skipped and both virtio PCI transport and
network drivers are requested (D-100).

- `prepare_tree` in `scripts/stage10.py` writes the root tree of the Stage 6 image, the disk
  and Live (D-247). The installer's root has only the installer and the disk image. What an
  image has that another has not (`/init`, programs, units, accounts, extra files, modes) is
  in `STAGE6`, `DISK` and `LIVE` at the top of that part of the file; the slopbox links,
  directories and common modes are there once. `INSTALLED` and `MEDIUM` are for the installer from
  packages ([stage10](stage10/README.md), D-284): there the programs of the disk are links into the SPAM profile. A new program or unit has to be added there.
- `scripts/locked_image.py` builds the same images for a release, from the packages, kernel,
  loader and tools that a lock file names, and stops at any difference (D-250).
  `scripts/locked_set.py` runs it for all media and replaces the old files as one set. All other
  targets build images for development, from the released programs in `build/bin/`.
- `scripts/image_report.py` writes `IMAGE.report` beside each of these images: every file,
  link, directory, FIFO and device with its mode, SHA-256, package, version and source
  (D-251). The installer also gets `slopinux.iso.disk.report`, about the disk that it installs.
  That disk has other files than `slopinux.img`, because its programs are packages (D-284). For a program it runs the four checks of the ELF
  audit (§4.1) that need no linker map, because a package has none, and a finding stops the
  build. That does not replace the full audit, which `make` runs before a program is used.
- All outputs under `build/` (`build/obj`, `build/bin`, `build/rootfs`, `build/reports`,
  `build/logs`). Nothing is written elsewhere.
- Every compile/link step goes through `scripts/build-step.sh`, which captures the step's
  output in `build/logs/` and, on failure, prints the command, the log path and the log
  before stopping the build (`V=1` shows logs of successful steps).
- `make check-env` is `scripts/check-env.sh`: it names every missing required tool and exits
  non-zero, and fails the same way for a non-root user with no supplementary group
  (`passwd-test`'s ownership check needs one, D-083); optional tools are reported without failing. It honours `CC` and `PYTHON` from
  make (including command arguments) and also verifies the static host C runtime files
  (`crt1.o`, `libgcc.a`, `libc.a`) that `make check` needs to build its known-bad audit
  fixture.
- Stage 0 `make` builds the toolchain probe under `build/bin/`; Stage 1 adds slophello, the
  initramfs and the QEMU runners. `BUILD=` may point at `build/` or a subdirectory of it
  (used by the reproducibility test); anything else is rejected. So is a `BUILD=` or a checkout
  whose path has white space or a character that the shell or make reads as something else.
  The recipes always use the shortened absolute path that was checked, and make knows a file there
  as a target only by that path (#538). Tests delete fixed
  directories in `test/` there, so make also refuses to run if `test/`, or something directly in it,
  is a symbolic link (#539), or if it cannot find that out. All of `build/` may be one, for example
  to another disk, and the other directories in it may have any name.
- Reproducibility is implemented: `-ffile-prefix-map`, no `__DATE__`/`__TIME__`, sorted
  inputs, and `scripts/mkcpio.py` writing sorted newc entries with fixed inode order,
  mtimes from `SOURCE_DATE_EPOCH` (0) and uid/gid 0 unless `--owner` sets an entry's
  owner explicitly. The disk images use a fixed UUID and
  directory hash seed, `E2FSPROGS_FAKE_TIME`, and fixed source mtimes. `make check` builds
  twice into different `BUILD=` directories and requires every compared binary, both
  Stage 6 disk images and all ten initramfs archives to be byte-identical.

## 9. Security model

*Draft — refined as components appear.*

- **Threats considered:** malformed or hostile input to any tool (files, archives, network,
  environment, argv); tampered packages and repositories; local unprivileged users trying to
  gain root; bugs in AI-written code (treated as likely, not hypothetical).
- **Out of scope for now:** physical attacks, kernel vulnerabilities, side channels,
  a malicious build host.
- **Privilege boundaries:** the kernel enforces them; Slopinux must not weaken them.
  PID 1 runs as root and stays minimal. Units without `user` run as root; a unit with
  `user`/`group` (Stage 6 #4, D-050) resolves the names and supplementary group
  snapshot at load and drops `setgroups`, `setgid`, `setuid` before `exec`; a failed
  drop fails the unit, never falls back to root. `/etc/shadow` is 0600 root; `login` reads it
  before dropping privileges. `slopuser` is root-only. `passwd` is the only setuid-root
  binary (D-045, D-048): it checks the real uid, re-authenticates non-root users, refuses
  symlinked/hard-linked or group/world-writable shadow files, writes a temporary file in
  `/etc` with mode 0600, `fsync`s and renames it, drops privileges after a successful
  write and runs no external command. It reads every password before taking
  `/etc/.slopuser.lock` and re-checks the account and the stored hash under it, and it
  waits two seconds after a wrong old password, as `login` does; that fixed delay is
  friction, not the limit on guessing. Root and console `login` are exempt. Non-root
  `passwd` charges before verification and removes the charge on success under the
  per-account failure policy of D-194 in `/etc/.slopuser.attempts` (root:root 0600,
  regular, single-linked, bounded at 64 KiB, versioned sorted records, atomic
  `fsync`+rename writes): five failures impose cooldowns of 30 s, 60 s, 2 min, 4 min
  and then 5 min (capped), reset by successful authentication or password change or
  after 15 minutes without failures. During a cooldown the same dummy PBKDF2, two-
  second delay and failure message run without counting another failure. State
  updates take a short exclusive `flock` on `/etc/.slopuser.attempts.lock`, and one
  per-account `fcntl` byte-range lock is held during PBKDF2 so parallel verifications
  for an account serialize without holding the state lock across PBKDF2. Unsafe or
  malformed attempt state refuses password changes but never blocks console
  login. Before taking attempt locks and again before locking the database,
  `passwd` switches all uids to root and ignores terminal job-control and
  interrupt signals (D-196). It restores the real uid and signal dispositions
  between these sections, before prompting for a new password. Authorization
  and the final privilege drop use the saved caller identity. The
  console `getty` unit (`console = interactive`) hands its controlling
  terminal to `/bin/getty`; the dual-console image runs the same getty on `ttyS0` and
  on the VGA `tty1`, each with an explicit `tty` key (D-124). `login` constructs the
  user environment from scratch and never execs the shell while still root. Neither
  getty nor login is setuid. The VGA text console has no extra privilege path: it is an
  ordinary tty, the device is root-only in the image, and login drops privileges as on
  serial. Login and
  `slopuser` never become setuid, nor does `login-verify` (D-239). Passwords are read with `read(2)`, never through
  stdio; `login`, `passwd` and `slopuser` wipe every plaintext copy, derived key and its
  hex encoding with `slop_wipe` on every path, before a failure delay, a journal record
  or the shell (D-082). The buffers are not `mlock`ed (images have no swap).
- **Persistent root:** the Stage 6 #9 image keeps `/etc` and `/var` on ext4. The console
  runs `getty`/`login`; a command typed at the login prompt is treated as a user name and
  cannot reach a shell. Boot 1 is driven through a root login with the fixed test
  password, so creating a user still needs credentials. The image's fixture passwords and
  salts are public test data and not a deployment recipe (D-054). The test-only
  `/bin/test-journal-record` uses the root-only ingest socket and is not installed by a
  normal image target.
- **Account databases (D-047, D-075, D-076, D-077, D-083):** a malformed line anywhere
  in `/etc/passwd`, `/etc/group` or `/etc/shadow` fails every lookup in that file
  (`EINVAL`); it is never skipped. A lookup that finds nothing returns NULL and leaves
  `errno` alone (POSIX). A process whose effective uid is 0 (PID 1, `login`, the setuid
  `passwd`, `slopuser`) reads the databases only if the opened file is root-owned, not
  group/world-writable and has one hard link, and `/etc/shadow` must grant group and
  others no access at all (0600 or stricter); a refused file fails with `EPERM`, never
  as "no such user". The check is on the descriptor (`fstat`), so it cannot race with
  the open; the containing directory and symlinks are not checked by the library
  (`login` and `passwd` refuse them with their own path checks). Unprivileged callers
  (`id`, `whoami`) read without it. `slopuser` and `passwd` are the only supported
  writers: every new file is checked with the readers' parser before it is published
  (temporary file in `/etc`, `fsync`, `rename`, `fsync` of `/etc`), so they never publish
  a file the readers reject; shadow is always written 0600, and `make-disk-image.sh`
  refuses an image whose `/etc/shadow` is not root:root without group or other access.
  An edit waits at most 10 s for the lock and defers SIGINT/SIGTERM and job-control
  signals while it holds it; it first finishes an interrupted multi-file change (the
  intent record `/etc/.slopuser.intent`, renamed into place after all new files are
  staged and their names fsynced, before the first file is replaced) and removes stale
  `NAME.tmp.PID.RANDOM` files; `slopuser repair` does only that (D-083).
  `slopuser check` reports every problem as `FILE:LINE: REASON` (exit status 1),
  including a pending intent record or a leftover temporary file, slopinit names the
  line when a unit's `user`/`group` cannot be resolved, and `login` journals it while
  the console only says `Login incorrect`. `/etc/.slopuser.attempts` is the shared
  account-attempt state (D-194); it has its own lock file and atomic writer, stale
  `.slopuser.attempts.tmp.PID.RANDOM` files are removed under that lock, and a
  malformed or unsafe attempts file fails closed until root removes it (for example
  from the `slop.rescue` shell); `slopuser check` does not validate it. `/etc/.slopuser.ids` has the
  highest IDs of deleted users and groups, so that no new one gets them (slopuser-001); `slopuser check`
  validates it. The test builds' fault hooks
  (`SLOPUSER_TEST_*`) and `passwd-test`'s identity options never reach an image: the
  audit of the installed tools fails if their names are in the binary.
- **Recovering a broken account database:** add the word `slop.rescue` to the kernel
  command line (QEMU: `-append "... slop.rescue"`; a boot loader: edit the entry for one
  boot). slopinit mounts `/dev`, `/proc`, `/sys`, `/run` and `/tmp` and starts a root
  slopsh on the console, without a login and before any unit or account file is read.
  Find the problem with `slopuser check`, repair the file with the tools in the image,
  for example
  `grep -v '^broken:' /etc/passwd > /etc/passwd.new; chmod 644 /etc/passwd.new;
  mv /etc/passwd.new /etc/passwd` (`chmod 600` for `/etc/shadow`; `chown 0` and `chmod`
  for an ownership or permission problem; `rm` for a stray hard link;
  `mount -o remount,rw /` if the root is read-only), and run `slopuser check` again
  until it reports no problems. `exit` continues the normal boot to the login prompt,
  after slopinit has ended everything the shell left running (SIGTERM, then SIGKILL
  after 3 s; at most 8 s), so no root process from the rescue shell outlives it;
  `kill -TERM 1` (power off) or `kill -INT 1` (reboot) before `exit` stops instead,
  without starting any unit. The option grants nothing new: whoever can change the kernel
  command line can already boot `init=/bin/slopsh` as root. Protecting the boot loader
  and the console is physical security, out of scope for now (see above).
- **Init sockets:** `/run/slop/control.sock`, `/run/slop/log.sock` and
  `/run/slop/logq.sock` are created mode 0600 under `/run/slop` (0755).
  `/run/slop/notify/` is root-owned 0711 (traversable, not listable); each readiness
  socket is 0600 owned by the unit's uid/gid, and PID 1 accepts a `READY=1` message only
  from a process in that unit's session with matching uid/gid (D-052). `/dev/log` is the
  service-facing datagram socket (Stage 6 #7), owned root:root mode 0666: `sloplogd`
  reads `SCM_CREDENTIALS` with `SO_PASSCRED`, records the kernel-supplied uid/gid and a
  sanitized self-declared ident, rejects records over 4 KiB and rate-limits per uid
  (default 100/s, burst 200). The 64-slot rate table never refuses a uid because it
  is full: a new uid takes a free slot, else a slot whose bucket has refilled, else
  the least recently used one (D-078). The ident is not a managed service name: only a
  root-only writer on `/run/slop/log.sock` (PID 1 forwarding and the fixed `login`
  writer) can assign one, so a local sender cannot make a record appear to come from
  `sloplogd` or another unit. Managed records from a unit with a non-root resolved
  identity carry its `uid=`/`gid=` and share the per-uid token bucket, so PID 1's
  forwarding does not bypass `/dev/log`'s limiter; root units and the fixed `login`
  writer omit the fields and stay unlimited (D-171). `sloplogd` accepts up to four concurrent ingest
  connections and never drops PID 1's connection to make room for another writer
  (D-053). The enabled-unit
  symlink is
  validated to point at `../available/<name>.conf`; a wrong target is reported and does
  not enable the unit. Unit files are trusted root-owned input for now; the package
  manager will own them in Stage 8.
- **Packages:** SPAM (`spam`, D-064, [docs/spam/README.md](https://github.com/Slopinux/spam/blob/main/docs/spam/README.md)) refuses unsigned or badly
  signed packages by default; signature is checked before any file is extracted; paths in archives are validated (no `..`, absolute
  paths or symlink escapes). `spam` is never setuid and never gains privileges: an
  ordinary user works only in their user scope (private state owned by them, D-097);
  `--system` needs root (D-093). System state under `/var/lib/spam` is root-owned,
  readable and searchable by everyone and writable only by root; system packages must
  be readable by everyone and contain nothing group- or other-writable, since their
  programs are on every login `PATH`. SPAM changes only symlinks it created in
  `~/.local/bin`, and refuses an install whose program name is taken there.
- **Build scripts (D-112):** run only through `spam::sandbox::run`, never as root
  (uid/gid 0 is refused before anything is created), as the fixed build ID 7000 (uid
  and gid, mapped to the caller's own; the same on every machine) in new
  user, PID, mount, network, UTS and IPC namespaces, inside a fresh read-only tmpfs
  root after `pivot_root` with the host's mount tree detached: only the declared
  inputs (read-only), one writable build area, a minimal `/dev` and a private
  `/proc`. No capabilities (empty bounding set, locked securebits), `no_new_privs`,
  `nosuid` everywhere, no nested user namespace, no network, a new session, all
  other descriptors closed, the exact environment given. Every process of the
  sandbox ends with the call (the sandbox's PID 1 exits or is killed at the time
  limit). Any failed setup step stops the build; there is no unsandboxed mode.
  The caller's descriptors never reach the script (its stdout/stderr are a pipe the
  sandbox copies into the caller's regular file or pipe, and a write error there
  stops the build with `Output(errno)`; stdin is the sandbox's `/dev/null`); the
  specification's resource limits bind the script, not the copying init; the base
  system's `/bin` is refused unless it and every entry are root's and not writable by
  group or others; every host path must follow SPAM's state-path ownership rule and the
  build area must be the caller's mode-0700 directory, whose contents are untrusted
  after a run (D-112).
- **Network:** no listening services by default. Any listener needs a security review entry
  in DECISIONS.md. Name lookup and outgoing TCP (sloplibc `slopresolv.h`, D-074) work for
  ordinary users: the resolver reads its hosts file and resolv.conf only if they are
  regular files of at most 64 KiB and not group- or world-writable; a file the caller
  names must also be owned by root or the caller, while the system's `/etc/hosts` and
  `/etc/resolv.conf` may have any owner, because only root can put them or a symlink
  there (D-084). That trusts wherever root's symlinks lead: root must never point
  them into a directory ordinary users can write, such as `/tmp`, or any user can
  supply the file once its target is gone (D-086; the directories are not checked).
  It never blocks opening them, reads no environment variables and keeps no global
  state; DNS replies need the random ID, the connected source address and port and
  the repeated question. Changing interfaces, addresses and routes needs root.
- **Display:** the VGA text console is an ordinary tty with the same getty/login as
  serial; a unit can select it only through the trusted unit file (`tty`, D-124), and
  the device nodes are root-only in the images. `gfx-initramfs` exposes `/dev/fb0` and
  `/dev/dri/card0` root-only and ships `slopgfx`; the default images do not load the
  graphics module. Nothing exposes `/dev/mem` or writes `0xB8000`. `slopgfx` changes
  `KDSETMODE`/`KD_TEXT` on `/dev/tty0`, so it is root-only; P6 images go through the
  bounded parser and fuzz tests (G2), and text uses an original in-tree bitmap font
  with no font-file parser (G3). A future viewer of untrusted image files still needs
  a security review and more format fuzzing. G4b uses tty1 directly and drops
  renderer credentials after device setup (D-174); only the supervisor retains root
  during the desktop session. The optional `slopgfx login` path first runs
  a short-lived root prompt and then drops to the verified account instead
  of the demo UID (D-216, D-217). The prompt gives the name and password to
  `/bin/login-verify` on a pipe; that program is not setuid, works only for root
  and answers with the IDs or a refusal (D-239). No SlopUI connection exists
  during login.
- **Crypto:** standard algorithms only, verified against official test vectors, randomness
  from the kernel (sloplibc's `getrandom` wrapper, the only one, D-074). The first increment (Stage 6 #5a) is SHA-256, HMAC and
  PBKDF2-HMAC-SHA256 for login; package signatures arrive in Stage 8. Stage 8 #13 adds
  the TLS 1.3 primitives (SHA-384, HKDF-SHA256, ChaCha20-Poly1305, AES-128-GCM,
  X25519), written so that their timing does not depend on secrets: no secret-indexed
  tables (a computed AES S-box, a bit-serial GHASH), masked selects, the AEAD tag
  checked in constant time before any decryption (D-094). This is by construction
  only, with the limits of D-094's "Not guaranteed" list: timing is not measured, the
  compiled code is checked for branches and calls only in the functions that list
  names, memory indexing is not checked, and data-independent multiply timing is
  assumed. Not independently reviewed — documented as such.
- **Testing:** all development and system testing happens inside QEMU, isolated from the host.

## 10. Repository layout

Directories are created when first needed (git does not keep empty directories).

```
AGENTS.md  README.md  LICENSE  Makefile
docs/        project documentation; docs/<component>/DECISIONS.md is history (D-122, D-258)
packages/    the packages of the images, their published archives and the image locks (D-245, D-250)
releases/    the pinned releases of the components: programs.lock, sources.lock and the rules for
             both, `build/bin` and the tree with the sources (D-286, D-287)
sources/     rules for what needs sources of several components; used only in build/source (D-287)
scripts/     build helpers: environment check, ELF audit, initramfs, QEMU runner, the parts of the SDK;
             component-repository/ has the files that every component's repository shares (D-249)
<directory>/vars.mk, rules.mk   the directory's part of the build (§8)
slopcc-build/  rules for the components as compiled by the pinned slopcc (D-253, D-278)
rust-port/   the optional Rust package (D-167)
slophello/   the test program of the Stage 1 image
slopinit-selftest/  the image that tests slopinit with the programs of many components (D-274)
login-images/  the images that test the console login with the programs of many components (D-282)
stage10/     rules of the bootable media
slopboot/    the bootloader, a Git submodule
tests/       cross-component and system (QEMU) tests
config/      files installed into the image's /etc: unit sets under config/slop/ (services/
             for the self-test images, services-nolog/ without sloplogd,
             services-shell/ for make run)
assets/      project artwork (logo SVGs and the avatar PNG); never part of an image
build/       all build output (ignored); build/source is the tree with the components' sources (D-287)
```

The components are in repositories of their own ([list](DECENTRALIZATION.md#the-repository-of-each-program)).
