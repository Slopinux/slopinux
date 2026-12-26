# slopgfx status

Only verified facts, current state only: replace outdated text, do not add a log
(AGENTS.md §2). Older evidence: [STATUS-ARCHIVE.md](../STATUS-ARCHIVE.md).

## In progress

| Agent / model | Since | Task |
|---|---|---|

## State

### slopgfx (display workstream)

- **State:** INTEGRATION-TESTED
- **Implemented:** `info`, `mode`, `clear`, `image`, `text`, `demo` (D-123–D-128), PPM/BMP/PNG fit, zoom, image alpha and interactive `view` (D-204–D-207); `desktop` on tty1 with evdev, supervised VT, Counter, Palette, Bars, slopsh terminal, paired buffers, focus, damage, bounded close, resize, maximise, `slopui`, `bench`, optional KMS flips, dynamic launch, taskbar and minimisation (D-173–D-186, D-199); terminal reflow, Polish UTF-8, Latin-1, arrows, boxes, blocks and accent composition (D-201–D-203); shared buttons, scriptable Counter and text fields, keyboard traversal, cross-window clipboard, read-only SlopFiles, SlopPad notes, icons, alpine wallpaper and optional graphical login (D-208–D-213, D-215–D-218; the password check is `slopuser`'s `login-verify`, D-239)
- **Missing:** public application protocol
- **Builds:** normal and UBSan ELF audits: #349 and #360 (2026-12-22), #350, #351 and #359 (2026-12-19)
- **Tests:** 2026-12-23, #478: 330 host checks and 1239 login checks per build (normal, UBSan and both slopcc builds). 2026-12-24, #477: 391 QEMU graphics checks on KVM. #368 before merging #360 at `f5f9fcac`: 300 checks plus 10 directory checks per host build. #360 after merging #359 at `b17c8fe5`: 299 checks plus 10 directory checks per host build. #359 at `e2374d89`: 280 normal host checks; earlier 267 checks per build and 208 QEMU graphics checks. #357 before merging #356 at `08d3ccc9`: 272 normal host checks. #356 before merging #355: 255 checks per host build and 201 graphics checks on KVM and TCG. #354 after merging #352 at `ab5218ec`: 257 checks, 84 decoder fixtures, 500 zlib comparisons and 500 short-buffer rejections per host build, QEMU pending. #352 after merging #351 at `516e4945`: 251 checks per host build. Before merging #350 at `33f834e1` into #351: #351 passed 230 host checks per build and 176 graphics QEMU checks. Before merging #349 into #350: #349 passed 220 host checks per build (165 graphics QEMU checks before #348 integration); #350 passed 221 host checks per build and 172 graphics QEMU checks; Linux-only Wayland, XCB and local companion experiments (D-185)
- **Known problems:** six concurrent clients, single active CRTC matching fbdev, XRGB8888 desktop, single-cell glyphs, trusted scripts, killing supervisor may leave graphics mode

## Known issues

- Display (D-123, D-124, D-126, D-128): the default images have only the kernel's 80x25
  VGA text console. `gfx-initramfs` additionally loads `bochs.ko`, exposes root-only
  `/dev/fb0` + `/dev/dri/card0` and ships `slopgfx`; the default boot does not. The
  desktop is 32 bpp XRGB with optional KMS flips. P6 PPM and 24/32-bit BMP
   and non-interlaced 8-bit PNG support fit and integer zoom (D-204–D-207). Outside the terminal (D-201),
  the 5x7 font covers printable ASCII only and has no kerning, wrapping or
  anti-aliasing; a SIGKILLed `slopgfx` can leave the VT in `KD_GRAPHICS`, while
  SIGINT/SIGTERM restore `KD_TEXT` first. `make run-vga`/`run-vga-login` need a QEMU
  GTK or SDL backend; the tests are headless.
  `run-test-vga-shell` exercises one Ctrl-Alt-F2/F1 VT switch.
  Text on an inactive VT blocks in `read()` until that
  VT becomes active.

## Next tasks

1. Move to its own repository ([the steps](../DECENTRALIZATION.md#moving-a-component), D-249).
   The files are ready; the first release there is 0.1.1, because 0.1.0 was made here.
2. Settings (owner sequence; D-123 to D-128 and D-173 to D-218 cover what exists).
   A killed `slopgfx` process can leave the VT in graphics mode.
