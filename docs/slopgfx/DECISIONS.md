# slopgfx decisions

Decisions that apply only to slopgfx. Numbers are shared with every other decision
file; the rules and the index of all decisions are in
[docs/DECISIONS.md](../DECISIONS.md).

---

## D-126 — slopgfx starts on fbdev, 32 bpp, with KD_GRAPHICS

- **Date:** 2026-12-10 · **Status:** implemented (display workstream, phase G1a).
- **Problem:** after the VGA text console (D-123), the owner asked for colours,
  drawing and bitmaps. The kernel exposes QEMU's bochs-drm through both fbdev
  (`/dev/fb0`) and DRM (`/dev/dri/card0`). A graphics tool needs a pixel format, a
  way to stop `fbcon` repainting over it, and a first drawing API.
- **Options:** (a) fbdev with `mmap`; (b) DRM dumb buffers and page flips from the
  start; (c) a framebuffer console/text renderer built directly on vgacon.
- **Choice:** (a), with these rules:
  - the booting kernel's `bochs` module is staged with the D-071 machinery;
  - only 32 bpp truecolour is accepted, with the colour bitfields read from
    `FBIOGET_VSCREENINFO`;
  - before drawing, `/dev/tty0` is put into `KDSETMODE KD_GRAPHICS`; `slopgfx`
    restores `KD_TEXT` on its normal exit;
  - the drawing API is an in-memory `struct gfx_surface` with packing, full-screen
    fill and clipped rectangles. The host test drives the same functions without a
    kernel.
- **Why:** fbdev is a few ioctls and one `mmap`, enough for colours, bitmap blits and
  static images. DRM would add dumb-buffer ioctls, framebuffer handles and CRTC setup
  before the first pixel. `KD_GRAPHICS` is necessary: `fbcon` owns the active VT and
  otherwise repaints its text buffer over a direct framebuffer write. QEMU's normal
  bochs mode is 32 bpp, so a format subset keeps the first increment small.
- **Evidence (2026-12-10):** `make slopgfx-test-run` PASS 16 host checks;
  `make run-test-gfx` PASS 17 checks under KVM (QEMU 11.1.4, kernel 7.3.7):
  `/dev/fb0` and `/dev/dri/card0` exist, `slopgfx info` reports 1280x800/32 bpp/5120
  stride, `slopgfx clear ff0000 --hold 3` is visible in a QMP screenshot at three
  sampled pixels, `slopgfx mode` reports text after the hold, a background `clear --hold 30` interrupted
  by SIGINT restores text and reports exit 130, and the VM powers off with no panic. The TCG timing is recorded in STATUS.md.
- **Consequences:** no vsync, double buffering or tear-free animation; a SIGKILLed
  process can leave the VT in graphics mode (SIGINT/SIGTERM restore it first); 16/24 bpp, image files, fonts, mouse and
  DRM are later. `/dev/fb0` is root-only, so the tool is root-only for now. The
  dedicated `gfx-initramfs` is not part of the default boot.
