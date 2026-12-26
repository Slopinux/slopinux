# slopgfx tests

Shared rules, deadlines and quality gates: [TESTING.md](../TESTING.md). Statements that cite
STATUS.md for a result from before 2026-12-22 mean [STATUS-ARCHIVE.md](../STATUS-ARCHIVE.md).

- `make slopgfx-test-run` (part of `make check`) — host tests for `slopgfx`'s colour
  parser and packing (XRGB and 16-bit channels), full-surface fill, clipped
  rectangles, Bresenham lines, P6 PPM decoding (comments, `maxval` scaling, truncation,
  trailing bytes, pixel/file limits, non-P6), BMP decoding (orientation, padding,
  alpha, masks, invalid headers and every truncated V4 fixture prefix),
  PNG filters, split IDAT, transparency, truncations, CRC damage,
  stored/fixed/dynamic DEFLATE and limits. Both graphics host targets run
  `scripts/tests/gfx-png.py`: it constructs checksummed chunks, compares
  decoded RGB bytes over blue, tests chunk ordering and DEFLATE rejection
  rules, and compares 500 deterministic Python zlib streams byte for byte.
  A guard page follows each decoder input. Fixtures include a complete
  over-limit image, Paeth's upper-left choice, a repeat after the end-of-block
  code length and a stored block missing its entire payload.
  Each stream must also fail with a destination one byte short, leaving
  the byte beyond the supplied size intact. Other tests cover RGB blit clipping, fit and integer
  zoom (sample centres, one-pixel axes, clipping and padding), the original 5x7 font
  (table invariants, descender baseline, `?` fallback, inked metrics, exact pixels,
  scale, newlines, clipping and no wrap past the unsigned int maximum), the `--hold`
  wait (deadline, a held signal, and a clock that fails at the start or during the
  hold, #151) and 10,000 mutated seed buffers in normal and UBSan builds. The same run
  also covers `sloplibc`'s `mmap`/`munmap` (anonymous and file mappings, `EINVAL` and
  `EBADF` paths) and `ioctl_int` (`EBADF`, `ENOTTY` for a regular file) in all four
  libc builds.
- `make slopgfx-program-test` (part of `make check`) — `tests/slopgfx/program.py` runs the
  `slopgfx` program itself, without a display (slopgfx-001): what it refuses, and Counter,
  Palette, Bars, Text Fields and SlopPad as clients of a small stand-in for the desktop. Every
  frame must have the pixels of the UBSan build's, the events must change it, and Counter and
  Text Fields must report the right value and text. A limit of three open files keeps it away
  from a display that the host has. The recipe's program, built by `slopcc`, runs the same
  suite in `make split-test-slopgfx`.
- `make slopgfx-test-quick` — `slopgfx-test-run` without `login.py`, which takes 20 s.
- `tests/slopgfx/lifecycle.c` runs 128 deterministic display sessions over
  socket pairs in both host builds. Each seed varies focus, resizes and input,
  ending with close, EOF, a stale serial or invalid commit arguments. It checks
  alternating slot ownership, replacement and discard serials, retained
  first/last pixels after slot mutation, incremental versus full
  composition and the surviving window's focus. Failures print the seed.
- `tests/slopgfx/login.py` runs in both host suites and on both slopcc builds
  (D-239). It fails if `slopgfx`'s sources, tests, build rules, dependency files or
  linker maps name anything but its own files and `sloplibc`. It checks with `objdump`
  that every function holding the password wipes it, and the login PATH for owned,
  foreign, missing, linked and malformed homes. It then runs the greeter's check
  against stand-in programs: what they are given (request, empty environment, no
  arguments, no other descriptors), an answer in parts, a refusal with its delay, and
  programs that are missing, crash, answer too little, too much or the wrong status,
  hang at each step, or run when the supervisor ends. Each must be refused, with the
  password wiped and the program gone.
- The normal and UBSan `slopgfx` host suites also link G4a's `scene.c`:
  compare 72 incremental moves with a full pixel reference, including stride
  padding; check raise, idle, close, short buffers and damage-list overflow.
  G5a adds real Unix socket pairs, short/long and corrupt packets, state ordering,
  release, stale serials and mutation after release. Stall the first frame for
  32 presses, verify that the first 16 drain in order, then check fresh input
  and detection of a closed socket on the same connection. The
  libc filesystem suite checks that sealed buffers resist both changes of size.
  WM1–WM3 exercise hidden resize commits, restoration, taskbar clicks at
  640 pixels with a script grant, window limits, menu input and slot reuse.
  Text Fields checks cover ordered keys and discarded clicks during resize,
  End/Home caret pixels and mouse placement on a scrolled 64-cell line at
  356 pixels, stale SET rejection before dispatch and stderr from `slopui get`
  for controls belonging to the other app.
  Terminal cases cover split and malformed UTF-8, Polish glyph pixels, styled
  soft wraps spanning history, hard breaks, cursor mapping and a one-cell resize.
  Resize after a coloured `CSI 1 K` or `CSI 1 J` and after replacing an
  automatic wrap with an explicit newline.
  Font checks distinguish each visible Latin-1 cell from the fallback and
  measure box joins, stroke widths, shading density and clipped blocks.
  Feed decomposed accents across PTY reads and resizes, including when
  the previous letter has moved into scrollback. Verify colour, delayed
  wrap, unsupported combinations and interrupted pairs.
  Check that pre-HELLO presses are discarded and the six benchmark layers
  preserve both clients and the full-size wallpaper.
  These tests do not exercise a display device or measure frame times.
- `make run-test-gfx` (part of `run-tests`, 360 s limit) — boots `gfx-initramfs` through its real
  target `make run-gfx` with `QEMU_DISPLAY=none` and QMP
  (`scripts/tests/gfx-test.py`). The image loads the booting kernel's `bochs.ko` from
  the D-071 module set; the test checks `/dev/fb0` and `/dev/dri/card0`, runs
  `slopgfx info` (1280x800, 32 bpp, stride 5120), paints the screen red with
  `slopgfx clear ff0000 --hold 3` while the VT is in `KD_GRAPHICS`, captures a QMP
  screendump and requires three sampled pixels to be red; then it loads the centered
  `/etc/slop/test.ppm` with `slopgfx image --hold 2`, captures a second screenshot and
  checks its red, green and yellow pixels, runs `slopgfx mode` and requires `mode text`.
  Reject conflicting or invalid scale options, check 3× zoom geometry, then inspect
  the fitted image's black bars and colour boundaries in a QMP screenshot.
  Require the third capture in a stale, partial and complete sequence, and
  reject a permanently partial display. For the centered PPM, fit and text
  checks, wait up to the two-second hold for all samples in one frame.
  For the three-pixel V4 BMP at 16× wait up to the two-second hold for
  all six samples in one QMP frame. Check the margins, opaque red,
  half-alpha green blended to `(0,128,127)`, transparent white and VT release.
  Drive `view` with QMP keys and inspect the controls, zoom, pan, recentre,
  actual size and fit. Check split-IDAT PNG alpha against blue. Verify VT
  restoration after Esc, Q and SIGTERM;
  it requires `slopgfx text --hold 2` to be refused and `slopgfx text -- --x` to draw a
  17x7 box; then it draws `SLOP GFX` at scale 2 in green with `slopgfx text --hold 2`,
  captures a third screenshot and checks the centered 94x14 box, its S/G/X glyph
  pixels and the X's right edge on the box's last column; a
  background `clear --hold 30` interrupted by SIGINT must restore text and report
  exit 130. G4b starts `slopgfx desktop` from the serial shell and reads
  `/proc/PID/stat` for the shell and both clients. Each client must have a
  different session ID from the shell and `tty_nr` zero. The test checks title
  bars and cursor in a QMP screenshot, drives PS/2 press/drag/release on both windows, checks stacking
  and exposed pixels. QEMU queues only four mouse packets for the guest. When the queue
  is full, a click can be lost and a move is delivered with a later event (#477). So
  after each move the test waits until the pointer is drawn at its new place, and in the
  greeter, which has no pointer, until the serial shell answers. When a screen never shows
  the expected pixels, that check's last screenshot is kept as `logs/gfx-failed-*.ppm`, which CI
  uploads. G5a checks both client buffers, Alt-Tab focus and Enter,
  stops one counter, clicks the other, kills the stopped client, checks the
  surviving counter and closes it with X. G5b also closes a running and a
  stopped client with Alt-F4, checking focus and Enter on the survivor.
  A corner drag grows a client and tests a click beyond its old bounds.
  Maximise via the title control and restore via Alt-F10 check panel bounds,
  the resized geometry and counter state. Shrink to minimum verifies exposure.
  Reject an app path before leaving text mode, then run Counter beside Palette.
  Check keyboard and swatch selection, close Palette and activate the surviving
  counter. A single-app session must report just one client and centre its window.
  WM1–WM3 open a third counter and check focus on close, relaunch after
  the last exit, minimise and restore by number, fill the remaining four
  slots with PTYs and verify shell output survives a refused seventh launch.
  Read a UTF-8 file in a 29-column PTY and check that `e` + U+0301 fits
  in column 29, `Ł2` wraps, and maximising rejoins `éŁ2`. Send Shift+right Alt+L and
  check the shell echoes `Ł` in its output. Check that the top stroke of
  `┌─┐` is continuous across both character boundaries in the framebuffer.
  In canonical mode, type `ł`, Backspace, `7`, Enter and Ctrl-D into `cat`
  and verify via the serial console that the file contains exactly `7\n`.
  Close a script's target, relaunch in the same slot, then verify the old
  script cannot inspect or press the new counter.
  Pause a single counter, try Enter, change language, resume and verify
  both the unchanged value and the next enabled activation.
  In the graphics image, check Esc, both field limits, wrong password,
  root, locked and expired accounts, mandatory password renewal with the
  correct password (`renew`), prompt death, repeated SIGTERM and VT
  restoration. Check diagnostics, masked cells and `/dev/vcs1`. Log in as
  Alice after clicking Apps during login; check the pointer and closed menu,
  `id -u` glyphs, `id`, supplementary groups and the login environment.
  The journal must have the reason for each refusal. With `login-verify`
  missing, answering a forbidden ID or one byte too many, Alice's correct
  password must end in "login failed" without a client; ending the session
  must end a hanging `login-verify`.
  Kill the supervisor last and verify both descendants exit without input.
  Exercise SlopPad split/join, rejected typing and paste, unchanged saves,
  name exhaustion and cleanup after a one-byte RLIMIT_FSIZE on the host.
  In QEMU set a Polish line by script, type another, hold Ctrl+S for
  1.4 seconds, save again, edit and save. Read both UTF-8 copies back
  from the guest shell and check that the edit used the second name.
  Drive `/etc/slop/files.sl` to select `alpha.png`, refresh and go up.
  Check keyboard navigation, disabled Up at root and read-only rejection.
  Host checks cover invalid paths, wrong target and mismatched commits.
  Both graphics host suites also run `tests/slopgfx/files.py` in a private
  scratch directory. Check ordering, symlinks, failed navigation, deleted
  ancestors and the 64-cell and 512-entry boundaries. Run as a non-root
  user to exercise traversal through a search-only parent.
  Run `/etc/slop/fields.sl`, verify both Polish text values, caret and
  selection pixels, cut/paste, replacement and read-only rejection. Host
  tests cover editing at capacity, malformed UTF-8 and field packets.
  Verify the next desktop has no clipboard, cut Polish text, close the
  source and paste into the remaining window. Host checks include invalid
  selection ranges and a paste that loses focus before dispatch.
  Check Counter focus borders and disabled-button skipping using Tab,
  Space, Shift+Tab and Enter. Check that clicking Pause clears the Language
  outline and a scripted pause/resume clears the dark Increment outline.
  Host tests check all four edges on both Increment backgrounds.
  G6 runs `/etc/slop/counter.sl` to pause, translate, resume, loop over
  clicks and read the committed label and value. Verify read-only denial
  for pause and increment. Run `slopui` against the partially covered counter and
  checks the focused sibling's marker and value before closing it. Test
  stale generation, read-only denial, wait timeout, translation while paused,
  disabled press, wake on resume and F8 revocation including the panel marker.
  Stop the script at a barrier and then the client to force an unknown
  outcome after dispatch. Resume the client and verify only one physical
  Enter is counted. Socket-pair host tests use an explicit clock to check
  expiry, no retries and timeout before versus after dispatch.
  G7a runs `slopgfx bench` in the same VM and checks Esc interruption, frame count,
  metric fields, successful exit and text restoration. Timings are not
  pass/fail thresholds. Host tests check the exact area and visible pixels
  after a diagonal drag and a shrink.
  G7b checks 32 alternating, padded scanouts against full redraws and
  rejects stale or wrong-CRTC completion records. On bochs-drm, QMP checks
  a KMS client update, cursor-only flip, drag, normal restoration, reacquiring
  DRM, renderer death and a subsequent fbdev session. Holding card0 in the
  serial shell forces fallback. After releasing it the benchmark must report
  `input_to_event_us`, not just the fbdev metrics.
  G8a compares every scaled Bars pixel, gutters and row padding against
  the full-screen drawing routine. QMP checks Enter, click and maximise.
  G8b `slopgfx-test-run` also sends malformed records and a complete
  Wayland lifecycle over private streams to a separate host adapter.
  The raw client uses padded rows and checks deliberate rejection (66 for
  headers, 65 for requests), including pool and buffer limits, extra fds and
  unaligned sizes. An adapter crash, transport failure or timeout fails the test.
  Optional `make gfx-wayland-test` uses an external libwayland-client
  process and compares both complete composed frames against the expected
  patterns, checking pointer coordinates, releases and callback counts.
  G8c checks malformed X11 lengths and IDs, bridge death, a fresh resource
  namespace and partial image upload on the same desktop. `make gfx-x11-test`
  exercises expose, button events and WM_DELETE_WINDOW via Linux XCB.
  G8d compares complete images and exact transmitted bounds for one-pixel
  corner updates, disjoint changes and identical snapshots. The external
  Wayland test expects a 3×3 response to the click, then no third upload.
  The terminal tests cover grid bounds, split escapes, scrollback,
  keyboard bytes and asynchronous readiness during a pending frame.
  QMP reads rendered glyphs for edited commands, uid 65534, delayed
  output and recovery from Ctrl-C. Also check maximise, focus changes,
  shell exit and closing a terminal beside a working counter.
  Other sessions test Esc, renderer death (status 137), Ctrl-Z and F2
  followed by a switch back from tty2. Each must return to text
  before poweroff. No window is needed.
- `make run-test-vga` (part of `run-tests`) — the display workstream's dual-console
  image (`config/slop/services-vga-login`: a getty on `ttyS0` and one on `tty1`),
  started through its real target `make run-vga-login` with `QEMU_DISPLAY=none`, a QMP
  socket and `console=tty0` in addition to the serial console
  (`scripts/tests/vga-console-test.py`). It checks the requested and booted image, logs
  in as root over serial, reads `/dev/vcs1` and finds the `tty1` login prompt, takes a
  QMP `screendump` PPM and requires non-black pixels, logs in as alice on tty1 with QMP
  `send-key`, runs `id` (uid 1000) and `slopbox echo vgaok` there, reads the output back
  through `/dev/vcs1`, powers off on serial and requires QEMU exit 0 with no kernel
  panic. It needs no window. The first KVM run on 2026-12-10 took 13.37 s and the TCG
  run 21.81 s against the 240 s deadline, both passing 11 checks (D-123, D-124).
- `make run-test-vga-shell` (part of `run-tests`) — the `make run-vga` image
  (`config/slop/services-vga`: slopsh pinned to `tty1`, no serial shell), started
  through `make run-vga` with `QEMU_DISPLAY=none` and a QMP socket by the same script
  (`RUN_TARGET=run-vga`). Commands are typed on `tty1` with QMP `send-key` and redirect
  their output to `/dev/ttyS0`: a marker typed as `vga\ok`, `readlink /proc/self/fd/0`
  (must be `/dev/tty1`), then `tty2` is allocated, the foreground VT is switched to it
  with Ctrl-Alt-F2 (the shell reports `/sys/class/tty/tty0/active` = `tty2`), the
  shell exits, and after Ctrl-Alt-F1 a second marker must answer from the restarted
  shell; it powers off from `tty1`. Without `tty = tty1` in the unit (the old
  `/dev/tty0` behaviour) three of its checks fail. 8 checks, 44.18 s under KVM against
  the 180 s deadline on 2026-12-10 (D-124).
- `tests/slopgfx/boot.sl`, as root in a booted Slopinux in QEMU (D-240) — the SDK's test image has
  no graphics driver, so **nothing is drawn there**. If the kernel has one built in, `slopgfx
  info` must find the screen, and then the test removes the device files. It checks that every
  command, the desktop and the login say what is missing and fail, that the text console keeps its
  mode, and that `slopui` is refused outside a desktop. `make run-tests` runs it in slopgfx's own
  repository, and `make run-test-sdk` in `Slopinux/slopinux` does the same.

## In slopgfx's own repository

`make check` runs `slopgfx-test-run`, `slopgfx-test-ubsan-run`, `slopgfx-program-test`, GCC's
analyzer for every C source, a second build of `slopgfx` and `slopgfx-ubsan`, and the check that
`slopgfx-ubsan` has traps and links the UBSan library. `make run-tests` boots `boot.sl`. The
optional `gfx-wayland-test` and `gfx-x11-test` are there too. No test there shows slopgfx on a
screen: that is `run-test-gfx`.

## Suites that stay in Slopinux/slopinux

They boot whole images with other components. After the move they run with the pinned `slopgfx`
package.

| Suite | Needs |
|---|---|
| `run-test-gfx` | the graphics image: `slopinit`, `sloplog`, `slopbox`, `slopsh`, `slopuser`, the kernel's graphics and input modules |
| `run-test-live`, `run-test-locked-media` | Slopinux Live |
| `run-test-vga`, `run-test-vga-shell`, `vga-login-initramfs-test`, `console-image-test` | the images with a text console on `tty1`, which do not contain `slopgfx` |
| `slopgfx-test-slopcc`, `slopgfx-test-ubsan-slopcc`, the `slopcc` builds and comparisons | `slopcc`; phase 3C of [DECENTRALIZATION.md](../DECENTRALIZATION.md) decides where they run. They also read `tests/slopgfx/login.py` |

`scripts/tests/gfx-test.py` reads no file of `slopgfx`. It has its own copy of what it expects:
window positions and sizes, colours, glyphs and messages. The pictures and scripts that it uses
are in `config/slop/gfx/`, which stays there too. So a release that changes how something looks or
what it says needs a change of `gfx-test.py` in the pull request that raises the pinned version,
and `run-test-gfx` first tests a new slopgfx on a screen there.
