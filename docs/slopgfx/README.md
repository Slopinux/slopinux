# slopgfx — framebuffer tooling

`slopgfx` is the display workstream's first graphics component (D-123, D-126). It
does not link a graphics library: it opens the kernel's framebuffer, packs a colour
into the driver's bitfields and writes pixels. The kernel's `bochs-drm` driver in
QEMU sets the mode and scans the memory out; `fbcon` is put into `KD_GRAPHICS` while
`slopgfx` owns the active VT.

## Commands

```text
slopgfx info
slopgfx mode
slopgfx clear RRGGBB [--hold SECONDS]
slopgfx image FILE.ppm [--hold SECONDS]
slopgfx demo [--hold SECONDS]
```

- `info` reports the visible resolution, bits per pixel and stride of `/dev/fb0`.
- `mode` prints whether the active VT is in `KD_TEXT` or `KD_GRAPHICS`.
- `clear` fills the visible screen with a packed 24-bit RGB colour. `--hold` keeps
  the VT in graphics mode for the given seconds (bounded to 3600) before restoring
  `KD_TEXT`; without it the text console may repaint immediately after the command.
- `image` reads a binary P6 PPM (comments and `maxval` 1..255 are accepted), centers
  it on a black screen, clips at the edges and holds it for `--hold` seconds. There is
  no scaling in this version. The parser is bounded to 16,777,216 pixels / 64 MiB and
  rejects truncated, trailing or malformed data (D-127).
- `demo` draws eight vertical colour bars, a white diagonal line and prints the
  resolution.

The first version supports 32 bpp truecolour only (QEMU's normal bochs-drm mode).
Any other format is refused with `EOPNOTSUPP`. `slopgfx` must be root because the
image's `/dev/fb0` is root-only; permissions and a `video` group are a later decision.
No image includes `slopgfx` except the dedicated framebuffer test image.

## Image

`make gfx-initramfs` builds an initramfs with the journal, a oneshot that loads the
booting kernel's `bochs.ko` (D-071), a serial root shell and `slopgfx`.
`make run-gfx` boots it; `make run-test-gfx` boots it headlessly with QMP, checks
`/dev/fb0` and `/dev/dri/card0`, runs `slopgfx info`, paints the screen red for
three seconds, captures a PPM screenshot and verifies the pixels before powering off.

## Limits and next work

- One full-screen framebuffer, no double buffering, no vsync, no DRM dumb buffers.
- Fills, rectangles, lines, P6 PPM images and RGB blits; no scaling, alpha, BMP, PNG,
  fonts, mouse or window manager yet.
- A process killed by SIGKILL while `KD_GRAPHICS` is active can leave the VT in
  graphics mode until a VT switch or `KD_TEXT`; SIGINT/SIGTERM restore `KD_TEXT` first.
- BMP/PNG, font/text and a viewer that waits for keys are later.

## Tests

- `make slopgfx-test-run` — host tests for colour parsing/packing, fills, rectangles,
  lines, PPM decoding, blit clipping and 10,000 mutated seed inputs in normal and UBSan
  builds (33 checks).
- `make run-test-gfx` — QEMU integration: bochs-drm, `/dev/fb0`, `slopgfx info`, a red
  1280x800 screenshot, the centered PPM fixture's red/green/yellow pixels, `mode text`
  after both holds, a SIGINTed background hold that restores text, and a clean poweroff
  (24 checks).
- `make libc-test-run` / `make run-test-libc` — `mmap`/`munmap` and `ioctl_int`
  wrappers, including the QEMU run.
