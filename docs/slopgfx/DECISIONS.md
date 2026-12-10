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

## D-127 — slopgfx G2: bounded P6 PPM images and line/blit primitives

- **Date:** 2026-12-10 · **Status:** implemented (display workstream, phase G2a).
- **Problem:** after the fill/rectangle foundation (D-126), the owner asked for bitmaps
  and drawings. The project has no image library and treats every file as untrusted.
- **Options:** implement a PNG/JPEG decoder first; define a new Slopinux image format;
  start with the smallest standard format, P6 PPM, and a bounded parser.
- **Choice:**
  - `gfx_image_parse_ppm` accepts a complete in-memory P6 file, with whitespace and
    `#` comments in the header, `maxval` 1..255 (scaled to 8-bit), and at most
    16,777,216 pixels / 64 MiB. It requires complete RGB data and rejects trailing
    non-whitespace, truncated data, malformed numbers, `P3`, dimensions above the
    bound and samples above `maxval`.
  - `gfx_image_load_ppm` reads only a bounded regular file; the parser itself takes a
    buffer so the host suite can fuzz it without files.
  - `gfx_blit_rgb` centers the image in `slopgfx image`, clips at the screen edges and
    leaves the rest black. `gfx_line` clips the segment to the surface with integer
    Cohen–Sutherland before Bresenham, so extreme coordinates do not overflow or loop.
  - The host suite feeds 10,000 mutated valid seed images (flips, truncations, insertions
    and changed header bytes) to the parser in normal and UBSan builds. The magic must
    start at byte 0; a single whitespace character, including `\r` before a `0x0a` pixel,
    separates the header from the pixels.
- **Why:** PPM is a tiny published format with no compression or external library;
  it proves decoding, allocation limits, blitting and colour conversion. PNG needs
  its own DEFLATE and CRC (likely Rust, a separate decision); BMP is a later small
  addition. An in-memory parser is the only way to fuzz the same code without files.
- **Evidence (2026-12-10):** `make slopgfx-test-run` PASS 33 checks in normal and UBSan builds (PPM valid,
  comments, maxval scaling, CRLF/one-byte separator, truncation, trailing bytes,
  pixel limit, missing whitespace, leading whitespace, non-P6, blit clipping, extreme
  line clipping and 10,000 mutated seeds).
  `make run-test-gfx` PASS 24 checks under KVM (9.94 s) and TCG (13.95 s, 120 s
  deadline): after the red framebuffer check it loads `/etc/slop/test.ppm`, holds the
  VT in `KD_GRAPHICS`, captures a second QMP screenshot, checks red, green and
  yellow pixels at the centered fixture's positions and requires `slopgfx mode` to say
  `text` after each hold.
- **Consequences:** no scaling, alpha, BMP/PNG or image-from-stdin yet; a large image
  is clipped rather than scaled. The PPM parser allocates up to 48 MiB of RGB data
  (plus the file), which is acceptable for the root-only dedicated image but should
  be revisited for a user-facing viewer. Unknown extensions are not guessed: the
  command expects P6 data.
