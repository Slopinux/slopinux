# slopgfx decisions

Decisions that apply only to slopgfx. Numbers are shared with every other decision
file; the rules and the index of all decisions are in
[docs/DECISIONS.md](../DECISIONS.md).

---

## D-215 — Retained alpine desktop background

- **Date:** 2026-12-19 · **Status:** implemented.
- Paint the sky, sun and three interpolated ridgelines at desktop creation
  into the existing wallpaper plane. Integer coordinates scale with the
  scanout within the desktop's 640×480 to 4096×2160 bounds. No extra
  image, allocation or per-frame rasterisation is needed.

## D-218 — Shared launcher and taskbar icons

- **Date:** 2026-12-19 · **Status:** implemented.
- The panel draws original 8×8 masks at double size for the seven
  built-in titles. This keeps icon data server-owned and independent
  of filesystem access or client-supplied pixels. Keep the task number
  at every width, adding the icon and then the largest title that fits.
  Hit areas, shortcuts and grant indicators retain their geometry.

## D-213 — SlopPad multiline notes and exclusive UTF-8 copies

- **Date:** 2026-12-19 · **Status:** implemented, extends D-210 and D-211.
- **Choice:** one document per pad process, 128 lines of 64 cells. The
  shared field editor manages the active line. Split and join at cell
  boundaries; reject capacity overflow before moving text. Reuse desktop
  clipboard dispatch with selection restricted to the active line.
- **Automation:** `pad/main/line` reads and replaces the current line;
  `pad/main/number` reads its one-based index. Reuse FIELD_COMMIT but
  distinguish the pad's script operations from ordinary field selectors.
- **Saving:** a physical Ctrl+S or Save copy click creates a new 0600
  UTF-8 file under the guest's `/tmp` with `O_EXCL | O_NOFOLLOW`. No
  overwrite, arbitrary destination or script save operation. The client
  writes a newline per line and reports success only after closing the
  descriptor. On write or close failure, unlink the newly created file
  and warn if cleanup fails. These notes are temporary; all clients
  share the unprivileged display UID.
- **Review (2026-12-21):** filter Ctrl+S repeats at the seat. Compare
  the note with the last successful save (up to 16,640 bytes) so even
  reverted edits preserve the 100 available names. Report exhaustion
  separately from I/O failures. Show the same capacity warning for
  typing, pasting and joining lines.

## D-212 — SlopFiles read-only navigation and scoped selectors

- **Date:** 2026-12-19 · **Status:** implemented, extends D-210.
- **Choice:** run the browser in the existing unprivileged client, with
  independent listings per process. Walk absolute paths one component at
  a time using `openat` with `O_DIRECTORY | O_NOFOLLOW`. Use `O_PATH`
  on intermediate directories so traversal needs only search permission,
  and request read access for the directory being listed. Reject dot
  components and repeated or trailing separators except the root itself.
  Classify entries with `fstatat` without following links. Never open
  non-directories, execute names or write to the filesystem.
- **Bounds:** scan at most 512 entries plus one lookahead. Skip names
  outside the 64-cell Text Fields alphabet and failed metadata reads.
  Mark partial listings. Sort directories first, then by name bytes.
  Build into a second listing so failed navigation preserves the view.
- **Automation:** `files/main/path` and `files/main/selection` address
  committed values. Setting either navigates or selects, never renames.
  Use the same Up and Refresh handlers for toolbar, keyboard and script.
  Bind replies to the selected client, generation, grant and deadline.
  `--observe` cannot change either value. Setting a path is a fresh lookup,
  not a guarantee of stable filesystem identity across renames.

## D-211 — Desktop text clipboard on physical shortcuts

- **Date:** 2026-12-19 · **Status:** implemented, extends D-210.
- **Choice:** share one 64-cell line across Text Fields instances for
  the life of a desktop. The renderer extracts the selected range from the
  last accepted text frame when dispatching physical Ctrl+C or Ctrl+X.
  Ctrl+V delivers one bounded FIELD_PASTE packet to the selected client.
- **Why:** the source can exit without losing copied text. The renderer
  rechecks keyboard focus when queued cuts and pastes reach dispatch. A background
  client gets neither clipboard contents nor an unintended cut. Validate
  ranges before committing frames. Empty selections preserve the clipboard.
  No new script operations, listener, files or host clipboard bridge.
- **Review #359 (2026-12-22):** The seat routes Ctrl+C to the focused
  window. Copy reads its selection without sending clipboard data, so it
  can finish after focus moves. On close, retain input through the last
  copy or cut under the existing deadline. Cut still requires focus at
  dispatch. Keep queues independent so a stalled
  source cannot block paste in another window.

## D-210 — Single-line text fields and atomic script snapshots

- **Date:** 2026-12-19 · **Status:** implemented, extends D-181 and D-208.
- **Choice:** the `fields` client owns two 64-cell lines, independent
  cursor, selection and scroll offsets, and one local clipboard. Reuse
  terminal glyphs and AltGr input. Reject unsupported UTF-8 rather than
  truncate; a paste that cannot fit leaves the selection unchanged.
- **Why:** one cell per supported character keeps pointer and selection
  positions independent of byte length. The clipboard stays private to
  this process. A system clipboard needs separate cross-client policy.
- **Script contract:** append both zero-padded lines to each FIELD_COMMIT
  in the same seqpacket as the slot and generation. Validate both lines
  before publication. Only the chosen window's grant can inspect it.
  SET targets one stable field ID; the renderer preserves the other line,
  checks the generation and verifies the entire next snapshot. The client
  checks the pipe and deadline before applying the replacement. No script
  access to clipboard content, raw input injection or password fields.

## D-209 — Client-local button focus

- **Date:** 2026-12-19 · **Status:** implemented, extends D-208.
- **Choice:** send Tab direction to the focused Counter via its ordered
  input queue. Keep the selection in that client, outside the count and
  toggle snapshot. Walk enabled buttons in visual order and paint an inset
  outline after rendering. Enter and Space activate the selected action;
  without a selection they increment. A pointer press clears the outline.
- **Why:** window switching and button traversal are separate operations.
  Scripts still address an exact ID even if the user selected another
  button. A newly disabled selection is cleared, never silently redirected
  to another enabled button.

## D-208 — Shared buttons and scriptable Counter toggles

- **Date:** 2026-12-19 · **Status:** implemented, extends D-180 and D-181.
- **Choice:** share button drawing and hit testing between Counter and Palette.
  Counter exports stable IDs for increment, pause/resume and language. Derive
  their labels and enabled state from the committed snapshot. Use slopsh for
  scripts, `slopui get` for plain output and `click` as a synonym for `press`.
- **Why:** scripts can loop, wait and read results without parsing screen
  pixels or moving focus. The renderer and client reuse the same state
  transition as physical clicks. Distinct private opcodes retain the generation
  and deadline fields; only a matching committed transition counts as success.
  Grants remain single-window and revocable. Palette has no script grant.

## D-207 — PNG with fixed-workspace DEFLATE

- **Date:** 2026-12-19 · **Status:** implemented, extends D-205.
- **Choice:** decode non-interlaced 8-bit PNG into the existing top-down
  RGB buffer. Validate chunk CRCs, critical chunk order, palette references,
  zlib header, window, exact DEFLATE consumption, output length and Adler-32.
  Ignore unknown ancillary metadata. Resolve alpha against the selected
  background with the same byte rounding as BMP.
- **Why C:** the existing SPAM Rust decoder returns a growing Vec and uses
  package-specific errors. The C graphics binaries can instead decode RFC
  1950/1951 directly into an exact-size buffer with fixed Huffman arrays,
  no new runtime, allocator bridge or package dependency. Compact consecutive
  IDAT into already consumed file space. Bound the file at 64 MiB, the image
  at 2²⁴ pixels, filtered bytes at 80 MiB and DEFLATE blocks at 65,536.
  Reject interlacing and other bit depths; colour profiles are not applied.

## D-206 — Supervised keyboard image viewer

- **Date:** 2026-12-19 · **Status:** implemented, extends D-174, D-204 and D-205.
- **Problem:** a timed image display cannot inspect detail interactively.
  An indefinite keyboard grab needs VT recovery on signal and renderer exit.
- **Choice:** `view` decodes one local image before taking tty1. Reuse the
  desktop supervisor, passing the decoded bitmap to the forked child. The
  child grabs only the keyboard, maps fb0 and drops groups, gid and uid
  before drawing. It starts no applications. Poll the keyboard and supervisor
  pipe, coalescing redraws per batch and allowing repeat only for arrows.
  Ignore events after SYN_DROPPED through the following SYN_REPORT.
- **Why:** the existing parent handles VT release and reaps a failed renderer.
  Fit and native size are independent zoom bases. Doubling up to 16× keeps
  dimensions within 32 bits for the D-127 pixel bound. Pan in scaled pixels,
  checking the viewport before sampling. The existing nearest-neighbour
  blitter reads only visible pixels. No zoom buffer or idle refresh.
  On redraw, paint the top and bottom margins across the screen and the
  sides only alongside visible image rows. This avoids flashing the
  background under the image during pan and zoom. A full-screen crop
  needs no background writes. Direct framebuffer updates can still tear.

## D-205 — Bounded BMP decoding and image alpha

- **Date:** 2026-12-19 · **Status:** implemented, extends D-127 and D-204.
- **Problem:** P6 has no alpha. A fourth byte in a Windows bitmap can be
  either padding or opacity. Treating every zero byte as transparent would
  hide many opaque images.
- **Choice:** detect `BM` and `P6` by signature. Accept 40/108/124-byte BMP
  DIBs with 24/32-bit BI_RGB or 32-bit BI_BITFIELDS in standard BGR byte
  order. Use straight alpha only for V4/V5 bitfields with an explicit
  `0xff000000` mask. Reject other nonzero alpha masks. Check header sizes,
  offsets, dimensions, row padding and the complete raster extent before
  allocating. Keep the existing 64 MiB input and 16,777,216-pixel limits.
- **Why:** flatten once while converting to top-down RGB. Each channel is
  `(source * alpha + background * (255 - alpha) + 127) / 255` on the encoded
  byte values. The same background fills the margins. No second scaled
  buffer, framebuffer reads or changes to desktop window composition.
  Ignore colour-space metadata; reject embedded or linked profile data.

## D-204 — PPM image fitting and integer zoom

- **Date:** 2026-12-19 · **Status:** implemented, extends D-127.
- **Problem:** a large image was clipped and a small one could be too small
  to inspect. Scaling the decoded image into another allocation would make
  memory use depend on the zoom factor.
- **Choice:** keep 1:1 as the default. `--fit` compares the two aspect ratios
  by 64-bit cross products, fills the limiting axis, rounds the other down
  and clamps it to one pixel. `--scale 1..16` replicates pixels at integer
  zoom. Centre each axis that fits; clip from the right and bottom otherwise.
  Clear unused space to black. Sample the source at destination pixel centres
  relative to the unclipped rectangle, with ties going right/down.
- **Why:** nearest-neighbour keeps pixel art sharp. Sampling directly into
  the framebuffer needs no scaled buffer and visits only visible pixels.
  The D-127 cap bounds each dimension at 2²⁴; even 16× fits a 32-bit extent.

## D-203 — Compose supported Latin accents in terminal output

- **Date:** 2026-12-19 · **Status:** implemented, extends D-202.
- **Problem:** a letter followed by a combining mark took two cells even
  when the terminal had the equivalent accented glyph. At the margin this
  also triggered a spurious wrap.
- **Choice:** recognise the 67 canonical ASCII-letter/mark pairs covered by
  the Latin-1 and Polish font. Replace the base glyph before deciding to
  wrap. Keep its colours and position. Track eligibility across PTY reads
  and resize, cancelling it on a control byte or escape. Locate the base
  relative to the cursor after reflow, including a wrapped predecessor
  in history. Do not retain pointers into movable screen storage.
- **Why:** the existing cell format still suffices. No global normalisation,
  combining stack or edits to the byte stream delivered to slopsh. An
  unsupported or unattached mark renders as one `?`, as before.

## D-202 — Terminal bitmaps and full-cell graphics

- **Date:** 2026-12-19 · **Status:** implemented, extends D-201.
- **Problem:** a scaled 5×7 glyph leaves two blank pixels on the right and
  bottom of its 12×16 terminal cell. These gaps break lines and progress bars.
- **Choice:** use original 5×7 bitmaps for Latin-1, Polish letters and arrows.
  Draw box strokes and Block Elements directly across the full cell, in
  foreground colour over the existing background. Eighth-width blocks round
  to the nearest pixel; shades use a repeating 2×2 pattern. Keep one code
  point per cell and `?` for unsupported glyphs, including mixed-weight lines.
- **Why:** characters remain editable, scrollable and reflowable using the
  same grid. No separate graphics layer, font file or wire format change.

## D-201 — Terminal UTF-8 output and bounded line reflow

- **Date:** 2026-12-19 · **Status:** implemented, extends D-186.
- **Problem:** a PTY can split a character between reads, and resizing a
  terminal used to discard the right side of a line.
- **Choice:** decode UTF-8 incrementally in text mode. Keep a 16-bit character
  and two colour bytes per cell. Add original bitmaps for the 18 precomposed
  Polish letters. Unsupported characters occupy one `?` cell. Right Alt
  selects Polish letters, Shift selects capitals and Ctrl retains priority.
  Pack the two UTF-8 bytes in the existing TERM_KEY message. Left Alt still
  controls the desktop. The standalone `text` command retains its ASCII font.
- **Reflow:** record the used length and automatic wrap flag on each row,
  including scrollback. Map logical lines and the cursor to new positions
  before copying cells into a fixed scratch grid per terminal process.
  Keep the cursor visible, retaining up to 256 rows above the live grid.
  A shrink can discard rows below the cursor when they no longer fit.
- **Why:** at one column the old grid could expand to over 100,000 rows.
  The scratch grid stays bounded at `(256+130) × 341 × 4` bytes. No external
  font, dynamic allocation, Unicode width tables or shaping engine.

## D-199 — Dynamic desktop windows, taskbar and application menu

- **Date:** 2026-12-19 · **Status:** implemented (WM1–WM3, extends D-179).
- **Problem:** launch-time clients alone leave no way to start another program
  after a window closes. A reusable window number must not reuse a grant.
- **Choice:** keep placement, focus and the panel in the existing unprivileged
  event loop. Keep the one/two initial app syntax and the benchmark. Allocate
  up to six independent client slots on demand. A slot number is a taskbar
  shortcut, not an authority. Before reuse, revoke any script targeting that
  slot. Always start a dynamic client on a fresh socket and sealed pool without
  a grant. Only the built-in catalogue is launchable. No public socket, command
  parsing, filesystem discovery or additional privileges.
- **Why:** six numbered slots fit even at 640 pixels beside the grant indicator.
  Bound memory and poll work rather than allowing unlimited child creation.
  Each open window reserves a display-sized private image plus its two fixed
  client slots. Minimise removes only the visible surface; continue dispatching
  commits, PTY output and close deadlines. The retained image and restore
  geometry are discarded on disconnect. An empty desktop remains interactive.
  The menu draws after scene composition and consumes clicks and keyboard
  input before applications; it cannot obscure the grant indicator.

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

## D-128 — slopgfx G3: an original 5x7 bitmap font and text rendering

- **Date:** 2026-12-10 · **Status:** implemented (display workstream, phase G3).
- **Problem:** after fills, images and lines (D-126, D-127), the owner asked for
  text and fonts. The project forbids third-party runtime libraries and copied
  fonts, and no system font or font renderer exists. Text also needs to be testable
  without a kernel.
- **Options:** (a) vendor or copy a public-domain bitmap font table; (b) render text
  through the kernel's `vgacon` console; (c) draw an original bitmap font on the
  same in-memory `gfx_surface` as the existing primitives.
- **Choice:** (c), with these rules:
  - the font is a 5x7 cell with a 6x8 advance and 95 printable ASCII glyphs; no
    font file or third-party table is used;
  - the table was drawn for Slopinux: capitals are six rows tall, every lowercase
    letter (`g p q y` included) has a five-row x-height ending on baseline row 5,
    row 6 holds one-row descenders, and the zero is slashed. At 5x7 many letters
    necessarily share their basic shapes with other small bitmap fonts; nothing
    was copied from one;
  - bytes outside 32..126 draw the `?` glyph; a literal newline restarts at the
    original x and advances one line;
  - `gfx_text_width`/`gfx_text_height` measure the inked box: the blank column
    after a line's last glyph and the blank row under the last line are not
    counted, so centred text is exactly centred; they and all coordinate
    arithmetic saturate at the largest unsigned int instead of overflowing, and
    every drawn pixel goes through the clipped `gfx_fill_rect`;
  - `slopgfx text [--] TEXT [--color RRGGBB] [--scale N] [--hold SECONDS]` takes
    TEXT before the options; a TEXT starting with `--` is refused unless `--`
    precedes it, so a misplaced option is not drawn as text. It clears to
    black, centers the text box, defaults to white and scale 1, and accepts scales
    1..16. There is no wrapping, so oversized text is clipped.
- **Why:** a bitmap font is a few hundred bytes of original data and reuses the
  existing surface and clipping path; it needs no kernel text console, no library
  and no file parser. The metric split gives lowercase letters a common baseline
  and short descenders inside the 7-row cell. Centering gives a useful first text command
  without inventing a terminal or layout engine. A 5x7 cell is the smallest size
  that stays readable for the QMP screenshot checks.
- **Evidence (2026-12-10):** `make slopgfx-test-run` PASS 71 checks in normal and
  UBSan builds (font table invariants, descender bowls closing on the baseline,
  `?` fallback, inked width/height for empty, multi-line and scaled text, exact
  `I` pixels, advance/newline, right/bottom clipping, unknown-byte equality,
  huge-scale saturation and no x/y wrap past the unsigned int maximum); `make
  run-test-gfx` PASS 38 checks under KVM (12.12 s) and TCG (14.31 s against
  120 s): `slopgfx text --hold 2` is refused, `slopgfx text -- --x` draws a 17x7
  box, `slopgfx text "SLOP GFX" --scale 2 --color 00ff00 --hold 2` reports a 94x14
  box centered at 593,393 and a QMP screenshot shows the S's blank first column
  black, the S, G and X pixels green and the X's right edge on the box's last
  column; `slopgfx mode` reports `text` after the hold and the VM powers off
  cleanly. The PR #154 review fixes (descender baseline, inked metrics, argument
  order, wrap tests) each have a test that failed before the fix.
- **Consequences:** printable ASCII only, no Unicode, kerning, wrapping, justification,
  anti-aliasing or alpha blending; `text` is centered on a black screen and its
  scale is limited to 1..16 at the command line. A framebuffer terminal, a font
  atlas/viewer and key input are later (G4).

## D-186 — Windowed slopsh over a private PTY

- **Date:** 2026-12-17 · **Status:** implemented in the graphics image.
- **Problem:** a shell needs a controlling terminal, foreground process
  groups and output independent of keyboard events. The display has no
  unsolicited commit path and the renderer must not block on a shell.
- **Choice:** mount devpts in the graphics boot service (nosuid, noexec,
  slave mode 0600). A `terminal` client starts its own session leader on
  a PTY after dropping privileges. Only slave stdin/stdout/stderr reach
  `/bin/slopsh`. Set the initial window size before exec and update it
  on CONFIGURE. Keep the existing desktop shortcuts and route keyboard
  bytes only to a focused terminal. No automation selector for shell input.
- **Scheduling:** poll the master, display channel and shell exit. One
  numbered readiness notice requests a read. Only a matching display
  request authorises up to 8192 bytes and a normal two-slot COMMIT.
  Keep the original close deadline, bounded input queue and no idle timer.
- **Scope:** trusted same-uid desktop (65534), not a login boundary.
  Close the master on teardown, reap the direct shell on normal close,
  and set a parent-death signal. Detached jobs are not supervised by the
  terminal. Bounded ASCII cells and history, no terminal control strings
  affecting host state, no executable extensions or new runtime libraries.

## D-185 — Local application compatibility lab

- **Date:** 2026-12-17 · **Status:** host prototype, not installed.
- **Choice:** exercise wire formats in original Python host test processes
  over inherited socketpairs. Each adapter has one peer and one window.
  A relay validates and buffers a whole damage record before forwarding
  it to an audited `slopgfx-test --window` process. That fixture runs the
  native desktop in RAM, returns its hit-test and, for comparison only,
  the composed window interior. No global input or display devices.
- **Limits:** no public socket, network, guest launcher or binary ABI.
  The Linux Wayland client library and scanner are optional independent
  test inputs only. The adapter copies bounded shared pixels with `pread`
  and releases a buffer after composition. No shared handle crosses the
  window channel. A real guest adapter would need separate runtime design.

## D-184 — Fixed software canvas and Bars port

- **Date:** 2026-12-17 · **Status:** G8a.
- **Choice:** expose a caller-owned XRGB8888 canvas and draw, press and
  activate events. Scale the retained canvas to each writable client slot,
  using the same integer mapping for pixels and clicks. Ignore presses in
  the gutters. This keeps framebuffer-style source independent of the
  display protocol and slot lifetime. No device access or new ABI.
- **Evidence:** the fullscreen and windowed colour bars share `demo_draw`.
  Compare the scaled result including pitch padding in both host suites.

## D-183 — Opt-in KMS scanout with completion fencing

- **Date:** 2026-12-17 · **Status:** implemented G7b on QEMU bochs-drm.
- **Problem:** a framebuffer copy is not display completion. Alternating
  outputs may lack last frame's changes and retain different old cursors.
- **Choice:** `--kms` reuses one active CRTC matching fbdev. No modeset.
  The renderer opens card0 and creates two bounded dumb buffers before
  dropping credentials. Its private fd is close-on-exec and not passed
  to clients. Only a matching flip-complete event retires the previous
  page. Allow one pending flip; continue handling input and accumulating
  scene damage while waiting. Repair the last update from retained RAM
  and restore each page's own cursor. Unknown history starts with a full copy.
- **Failure policy:** if setup or the first submission fails, report the
  unsynchronised fbdev fallback. If completion becomes uncertain, do not
  reuse the page. Bound waits to one second and exit via VT recovery.
  Normal exit flips back to the original framebuffer before releasing the
  mappings and DRM fd. Keep fbdev as default pending wider driver testing.
  Receipt time is not a measurement of a physical monitor's light output.

## D-182 — Frame measurements and exposed-strip damage

- **Date:** 2026-12-17 · **Status:** implemented G7a.
- **Problem:** a short diagonal drag repainted most of a window twice.
  At 1280×800 a 600-sample fbdev run copied 95,121,200 pixels.
- **Choice:** subtract the new rectangle from the old before invalidation.
  At most four exposed strips plus the new footprint; retain the bounded
  queue's full-screen fallback. No tile map or framebuffer reads. A dedicated
  supervised benchmark uses eight retained images after initial client
  setup. Interactive idle and stalled-client measurements remain open in G7. It measures the compositor
  and fbdev copy, not monitor latency. No timer on the interactive path.

## D-181 — Scoped slopsh control of one display client

- **Date:** 2026-12-17 · **Status:** implemented G6b for Counter.
- **Problem:** a script should act on one possibly obscured window without
  sending global input, guessing coordinates or accidentally invoking a
  replacement control. Avoid a public server and secrets on command lines.
- **Choice:** a trusted operator selects a launch slot and read or read/invoke
  access when starting the desktop. The renderer starts one slopsh script
  after dropping privileges. A connected sequenced-packet fd inherited by
  the script and its commands binds that choice to one lifetime. Only the
  selected invoke-capable Counter inherits the read end of a grant pipe.
  The renderer closes the writer on revocation. No new listening service.
  Serial commands only; concurrent use of the same handle is unsupported.
- **Checks:** one pending request, random correlation ID, bounded waits,
  exact control IDs and a fresh frame revision for press. Dispatch only
  on an idle target; recheck the grant pipe, generation, enabled bit and
  deadline in the client before using the same action as Enter. No automatic
  retry. Distinguish timeout before dispatch from unknown outcome after it.
  Monotonic deadlines are absolute; the client compares the low 32 bits
  modulo 2³² over a maximum 10 s action within a 30 s grant.
- **Scope:** F8 revokes, as do expiry, script or target exit and teardown.
  A grant covers only Counter state and optionally increment. No focus,
  window management, keyboard, mouse or Palette authority is exported.
  As in D-175 these are trusted same-uid demos. The command is real shell
  code with the renderer user's normal OS permissions, not sandboxed input.
  Revocation closes control access, not all other script activity.

After interrupting a call, wait for its timeout before issuing another command.
A second request while one is pending revokes the grant. Late replies with a
different ID are discarded within the original time limit, without retries.
Malformed packets, failure to queue a reply and requesting target closure also
revoke access. Desktop teardown kills the script shell only; its descendants
can keep running as uid 65534 with the serial console open. Avoid background jobs.

## D-180 — Counter controls and atomic snapshots

- **Date:** 2026-12-17 · **Status:** implemented G6a. Extends D-178's
  private protocol; both ends require version 3.
- **Problem:** automation must observe the same state as the displayed
  counter without interpreting pixels or translated text.
- **Choice:** publish the value in bits 0–29, pause in bit 30 and language
  in bit 31 of COMMIT's second argument for Counter only. The unsigned
  count wraps modulo 2³⁰. Palette still requires zero. The server latches
  these bits with the corresponding accepted frame; its non-reused serial
  identifies this revision within the connection. A discarded configure
  changes neither. Mouse and Enter use one enabled-state check and action.
  Pause and language selection remain local controls.

## D-179 — Private desktop application launch contract

- **Date:** 2026-12-17 · **Status:** implemented G5b. Extends D-175's fixed
  pair of counters to one or two independently selected in-tree clients.
- **Problem:** prove application selection and independent state without
  executing arbitrary binaries in the renderer's shared-uid trust domain.
- **Choice:** resolve exact names from a compiled catalogue before acquiring
  the VT. Default to two counters, allow duplicates and preserve order. Only
  constant catalogue names reach exec; the executable path is fixed. Each
  instance gets a fresh process, empty environment, private channel and sealed
  pool under the existing privilege drop. No listener or runtime registration.
  The renderer owns titles. The common client loop validates messages and
  buffer releases; app code receives a validated event, writable surface and
  private unsigned state. Counter and Palette exercise the same interface.
- **Limit:** launch at session start only. This is a private contract for
  trusted demos, not a sandbox or stable external application ABI.

## D-178 — Paired display slots and replacement releases

- **Date:** 2026-12-17 · **Status:** implemented G5b, supersedes the
  single-slot parts of D-175 and D-177 for the private profile.
- **Problem:** a shared slot released immediately after snapshot cannot model
  ownership of the visible frame while the client draws its replacement.
- **Choice:** one sealed sparse memfd contains two disjoint fixed slots.
  Protocol version 2 starts with slot zero. Keep the current slot reserved
  until replacement or teardown; release a superseded resize instead of the
  visible slot. Match releases to both slot and serial. Still retain a private
  copy for damage comparison and isolation from mutable client pixels.
- **Budget:** two maximal 4092×2086 surfaces need just over the provisional
  64 MiB per client, so reserve under 66 MiB per private client, two clients
  maximum. Only touched pages need backing. The framebuffer itself still
  uses unsynchronised copies; RELEASE does not imply a hardware page flip.

## D-177 — Serial-bound window resizing

- **Date:** 2026-12-17 · **Status:** implemented G5b, supersedes the
  356×182-only slot in D-175. The initial size remains the minimum.
- **Problem:** resizing a mapped memfd risks invalidating a reader. Waiting
  for the counter on each mouse report would stall the whole session.
- **Choice:** one sparse, sealed slot per counter, sized for the largest
  supported interior (4092×2086 XRGB pixels, under 33 MiB). Each retained
  window has one display-sized RAM reservation. Only the server chooses
  dimensions; packed row stride follows CONFIGURE. Its serial is the token.
  Keep the old image until a matching COMMIT. Coalesce pending targets and
  release superseded frames without showing them. Suspend new counter input
  during negotiation so presses cannot be replayed against changed geometry.
  Keep WM shortcuts and the sibling responsive. Two-slot pacing is separate.

## D-176 — Bounded close for private display clients

- **Date:** 2026-12-17 · **Status:** implemented, G5b. Supersedes D-175's
  immediate termination on a window close.
- **Problem:** a client needs a chance to clean up, but a stopped client
  cannot hold the display loop or prevent closing its window.
- **Choice:** X and left Alt-F4 discard pending input and request one terminal
  CLOSE after any in-flight frame. Start a one-second monotonic deadline at
  the initial gesture, including handshake and frame time. Watch SIGCHLD with
  signalfd and reap without blocking. Socket hangup alone cannot prove exit.
  At expiry kill and reap only that child. Session teardown stays immediate.
  This policy is for disposable counters, not a save/discard contract for editors.

## D-174 — G4b local desktop on a supervised virtual terminal

- **Date:** 2026-12-16 · **Status:** implemented in the dedicated graphics image.
- **Problem:** exercise D-173 with real input and recover the text console even
  when the renderer is killed. A signal handler in a single process cannot
  recover from SIGKILL. Polling the current VT would permit reading input after
  a switch. QEMU's VMware port also routes pointer events to a separate absolute
  device on some kernels; the relative device opens but receives no motion.
- **Choice:** `run-gfx` alone selects `-machine vmport=off` for the relative
  PS/2 pointer. Stage i8042, atkbd, evdev and psmouse alongside bochs (skip
  builtins). Discover keyboard and mouse by capability in event0..31, grab them
  exclusively, process motion on SYN_REPORT and cancel capture on SYN_DROPPED.
  Poll devices and a parent-lifetime pipe; no idle redraw timer.
- **Privilege and lifecycle:** a root command in the serial-only graphics
  image, no setuid installation. The parent takes active text tty1 in VT_PROCESS
  mode. The forked renderer must start a new session with `setsid()` before
  opening devices (#456, 2026-12-22). Closing client descriptors alone would
  leave the shell's controlling terminal attached. Failure exits through
  the usual renderer error path; the parent still owns VT recovery.
  The child opens the devices, maps fb0, clears supplementary groups and
  becomes gid/uid 65534 before processing events. It handles no client traffic.
  Parent handles release, termination and child notifications via signalfd,
  reaps the renderer before restoring text and handing off the VT. F2 exits and
  activates tty2; external VT release requests also end the session. A killed
  supervisor closes the pipe but cannot itself restore the VT; serial rescue
  remains necessary in that case. No login or multi-seat support in this image.
- **Rendering:** keep a wallpaper, two opaque local windows and a retained
  composition in RAM. Copy dirty spans to the XRGB8888 framebuffer, restore
  the old software cursor from RAM, then paint the new cursor. Bound output to
  640x480 through 4096x2160; no vsync or frame-rate claim. No new protocol ABI.

## slopgfx-001 — The program itself has a host test, and the boot test draws nothing

- **Date:** 2026-12-23 · **Status:** the owner approved the step
  ([DECENTRALIZATION.md](../DECENTRALIZATION.md), phase 4); the details are proposed for review.
- **Problem:** in its own repository slopgfx has no screen. The suites that show it on one boot
  images of other components and stay in `Slopinux/slopinux`, and the SDK's test image has no
  graphics driver. The host suites link slopgfx's functions into test programs, so nothing there
  would run the program that is released, or the one that `slopcc` builds from the recipe.
- **Choice:**
  1. `tests/slopgfx/program.py` runs the program on the host. Its windows are clients with two
     inherited descriptors, so the test can be their desktop without a display. The pixels must
     be those of the UBSan build: another build, so a fault of one compiler or flag shows.
  2. A limit of three open files makes every device fail to open. So the test can run the
     drawing commands and cannot draw on the screen of the machine it runs on. Only the cases
     with an unreadable picture may open one file more, and they end before the display.
  3. `tests/slopgfx/boot.sl` checks only the refusals. If the image has `/dev/fb0`, `slopgfx info`
     must also find the screen, and then the test removes the device files. Drawing stays with
     `run-test-gfx`.
- **Alternatives:** a graphics driver in the SDK's test image: modules belong to one kernel, and
  the SDK does not contain one (D-240). Stored pictures to compare with: every change of the
  design would need new ones. Copying `gfx-test.py` and its image: they need five other
  components.
- **Limits:** the pixels are compared with another build of the same source, not with a
  picture, so a wrong drawing that both make is not noticed; `gfx-test.c` and `run-test-gfx`
  check positions and colours. SlopFiles shows the host's `/` and the terminal needs
  `/bin/slopsh`, so neither is in this test. Errors with real devices are found only by
  `run-test-gfx`, after a release or with a package made for the test.
