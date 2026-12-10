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
slopgfx demo [--hold SECONDS]
```

- `info` reports the visible resolution, bits per pixel and stride of `/dev/fb0`.
- `mode` prints whether the active VT is in `KD_TEXT` or `KD_GRAPHICS`.
- `clear` fills the visible screen with a packed 24-bit RGB colour. `--hold` keeps
  the VT in graphics mode for the given seconds (bounded to 3600) before restoring
  `KD_TEXT`; without it the text console may repaint immediately after the command.
- `demo` draws eight vertical colour bars and prints the resolution.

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
- Only fills and rectangles; no image files, fonts, mouse or window manager yet.
- A process killed by SIGKILL while `KD_GRAPHICS` is active can leave the VT in
  graphics mode until a VT switch or `KD_TEXT`; SIGINT/SIGTERM restore `KD_TEXT` first.
- PPM/BMP images, clipping/alpha, an original font and text are phase G2/G3.

## Tests

- `make slopgfx-test-run` — host tests for colour parsing/packing and rectangle
  clipping (16 checks).
- `make run-test-gfx` — QEMU integration: bochs-drm, `/dev/fb0`, `slopgfx info`,
  a red 1280x800 framebuffer screenshot through QMP, KD_TEXT mode check and clean poweroff (17 checks).
- `make libc-test-run` / `make run-test-libc` — `mmap`/`munmap` and `ioctl_int`
  wrappers, including the QEMU run.
