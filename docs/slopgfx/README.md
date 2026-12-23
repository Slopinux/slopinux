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
slopgfx image FILE [--fit | --scale 1..16] [--background RRGGBB] [--hold SECONDS]
slopgfx view FILE [--background RRGGBB]
slopgfx text [--] TEXT [--color RRGGBB] [--scale N] [--hold SECONDS]
slopgfx demo [--hold SECONDS]
slopgfx desktop [--kms] [--observe|--control N SCRIPT] [APP [APP]]
slopgfx bench [--kms]
```

- `info` reports the visible resolution, bits per pixel and stride of `/dev/fb0`.
- `mode` prints whether the active VT is in `KD_TEXT` or `KD_GRAPHICS`.
- `clear` fills the visible screen with a packed 24-bit RGB colour. `--hold` keeps
  the VT in graphics mode for the given seconds (bounded to 3600) before restoring
  `KD_TEXT`; without it the text console may repaint immediately after the command.
  A SIGINT or SIGTERM ends the hold early. If the monotonic clock cannot be read when
  the hold starts, it sleeps for the given seconds instead; if the clock fails during
  the hold, the hold ends (#151).
- `image` detects PNG, binary P6 PPM (comments and `maxval` 1..255) and Windows
  BMP by signature. BMP supports top-down and bottom-up 24/32-bit BI_RGB
  and standard BGR-ordered 32-bit BI_BITFIELDS (INFO, V4 or V5 headers).
  No palettes, compression, embedded profiles or trailing data.
  By default one image pixel occupies one screen pixel. Use `--fit` to shrink
  or enlarge the whole image to fit the screen while keeping its proportions,
  or `--scale N` for integer zoom. Both use nearest-neighbour sampling.
  The image is centred along each axis that fits; larger dimensions
  clip on the right or bottom. Try `slopgfx image /etc/slop/test.ppm --fit --hold 5`.
  All formats are bounded to 16,777,216 pixels / 64 MiB.
- PNG accepts non-interlaced 8-bit grayscale, RGB, indexed, grayscale-alpha
  and RGBA files, including `tRNS` transparency. For grayscale and RGB keys
  only the low byte of each sample matters. Chunk names with a lowercase
  third letter follow the PNG 3 unknown-chunk rules: skip ancillary chunks
  and reject critical chunks. Try
  `slopgfx view /etc/slop/alpha.png --background 0000ff`.
- `--background RRGGBB` sets the margins and the colour visible through
  transparent pixels (default black). For BMP only V4/V5 BI_BITFIELDS with the
  explicit high-byte alpha mask use opacity. BI_RGB ignores its reserved
  fourth byte. Try `slopgfx image /etc/slop/alpha.bmp --background 0000ff --fit --hold 5`
  for opaque red, half-transparent green and transparent white on blue.
- `text` clears the screen to black, centers a printable-ASCII string and holds it for
  `--hold` seconds. `--color` sets the 24-bit colour (white by default), `--scale`
  multiplies the 5x7 glyphs by 1..16, and literal newlines start a new line. Bytes
  outside printable ASCII draw the `?` glyph. TEXT comes before the options; text that
  starts with `--` needs `--` before it. The reported `WxH` is the inked box (no gap
  after the last glyph, no blank row under the last line). There is no wrapping: text
  wider than the screen is clipped. The font is original Slopinux code, not a font file (D-128).
- `demo` draws eight vertical colour bars, a white diagonal line and prints the
  resolution.

## Keyboard image viewer

Run `slopgfx view /etc/slop/alpha.bmp --background 0000ff` at the graphics
guest's serial prompt. Click the QEMU display to send keys. The viewer opens
one PNG, BMP or P6 PPM fitted to the screen. It needs a free active tty1, keyboard
and XRGB fb0 (640×480 through 4096×2160), like the desktop but without a mouse.

| Key | Action |
|---|---|
| `F` or `0` | Fit the whole image and reset zoom |
| `1` | Centre the image at one screen pixel per source pixel |
| `+` / `=` and `-` | Double or halve zoom from 1× to 16× relative to fit or actual size |
| Arrows | Move the viewport by one eighth of the screen; hold to repeat |
| Home | Centre without changing zoom |
| `H` | Hide or show dimensions, zoom and controls |
| Esc or `Q` | Exit to text mode |
| F2 | Exit and switch to tty2 |

Use `image` instead for a timed display. `view` accepts no `--hold`, `--fit`
or `--scale` options.

## Desktop

At the serial prompt after `make run-gfx`:

```sh
slopgfx desktop                  # two independent counters
slopgfx desktop counter palette  # colour picker in front, counter behind
slopgfx desktop palette          # one centred colour picker
slopgfx desktop bars             # windowed slopgfx demo
slopgfx desktop terminal         # slopsh in a centred PTY window
slopgfx desktop fields           # two editable text fields
slopgfx desktop files            # browse directories in SlopFiles
slopgfx desktop pad              # write a new note
slopgfx desktop --kms counter terminal
```

Choose one or two names from `counter`, `palette`, `bars`, `terminal`, `fields`, `files` and `pad`. Repeating a name
starts independent instances. Paths, unknown names and extra arguments
exit 2 before taking the VT. Use Esc between sessions.

### Managing windows

Click **Apps** at the top or press **F1**. Choose **Counter**, **Palette**,
**Color Bars**, **slopsh**, **Text Fields**, **SlopFiles** or **SlopPad** with the mouse or Up/Down and Enter. Esc or an
outside click dismisses the menu. **Switch to tty2** and **Exit desktop**
end the session like F2 and Esc. Closing the last client leaves Apps available.

| Action | Mouse | Keyboard (left Alt) |
|---|---|---|
| Open another terminal | Apps → slopsh | Alt+T |
| Focus or restore | Click its numbered task | Alt+1 through Alt+6 |
| Cycle visible windows | Click an exposed window | Alt+Tab |
| Minimise | Click the title minus or the active task | Alt+F9 |
| Maximise or restore size | Click the square | Alt+F10 |
| Close | Click X | Alt+F4 |

The active task has a mint underline. A short grey line means minimised.
Selecting the active number minimises it too. Hidden clients continue running.
Six live windows fit in a session, including hidden ones. Close one to free
its number. Reusing the number starts a new process without the old script
permission. At narrow widths the taskbar shows only the window numbers.

`desktop` needs root, an active, free tty1 in text mode, an evdev keyboard
and mouse, and XRGB8888 fb0 from 640x480 to 4096x2160. Drag with the left
button on the title bar to move. Drag the white lower-right corner to
resize between 360×220 and the space available down and right. The old
frame stays visible until the client redraws. Click the square beside X
or use left Alt-F10 to maximise the focused window below the panel. Repeat
to restore its previous position and size. Each window remembers its own
geometry. If you manually stretch a window to fill the whole work area,
the toggle returns it to minimum size. Esc returns to text; F2
restores tty1 and switches to tty2. Both
exit 0. Setup or restoration failure exits 1. A terminating signal returns
128 plus its number (including Ctrl-Z, 148) after the supervisor restores
text mode. Killing the supervisor with SIGKILL prevents that cleanup.
Left Alt-Tab changes windows. In Counter, **Tab** and **Shift+Tab** move
the outline between enabled buttons. It uses the button's text colour:
dark on **+ Increment**, white on the other buttons. **Space** or **Enter** presses
the outlined button, defaulting to **+ Increment** when no outline is
visible. Clicking in the client clears the outline. **Pause** disables
increment until **Resume**. If **+ Increment** was selected, pausing
clears its selection and resuming leaves it unselected. **Polski**
and **English** switch the labels without changing the count or pause
state. The count wraps to zero after 1,073,741,823. In Palette, click a swatch or press Enter to cycle
through six colours; the preview shows the selected RGB hex code.
SIGTERM closes a client
without closing its sibling. Click X or press left Alt-F4 to close the
focused window. A client that fails to exit within one second is terminated.
While a window is busy drawing, the desktop keeps up to 16 pending inputs
for it. Further clicks or keystrokes may be lost until space opens up.
Filling the queue leaves the window open.

The first version supports 32 bpp truecolour only (QEMU's normal bochs-drm mode).
Any other format is refused with `EOPNOTSUPP`. `slopgfx` must be root because the
image's `/dev/fb0` is root-only; permissions and a `video` group are a later decision.
The dedicated framebuffer image and Stage 10 Live ISO include `slopgfx`.
On Live, press G at SlopBoot for a graphical terminal. Esc returns to
the unauthenticated tty1 root console. The installer and installed disk
do not include the desktop.

## Terminal

At the serial prompt run `slopgfx desktop terminal`. Click the graphical
display to send keys to the focused window. Try `id -u`, `pwd`, `ls /bin`
or `cat` followed by Ctrl-C. The new shell runs as uid 65534 with
`PATH=/bin`, `HOME=/` and `TERM=slopterm`. It is independent of the
root serial shell. `exit` or Ctrl-D at an empty prompt closes the window;
Esc exits the desktop. `slopgfx desktop terminal terminal` opens two
separate PTYs. Use left Alt-Tab to switch between them.

- A single window starts at 80×24 cells if space permits. With a sibling
  each starts at 29×10. Drag a corner or use left Alt-F10 to resize.
  The terminal updates the PTY size, keeping the cursor line on shrink.
  Automatic wraps reflow across the screen and scrollback. Explicit newlines
  stay separate. Rows below the cursor can be lost when shrinking.
- US keyboard, Shift, Ctrl, arrows, Home/End, Insert/Delete, Tab and
  Backspace. Shift-Page Up and Shift-Page Down browse up to 256 lines.
  Typing returns to live output. Desktop shortcuts remain reserved.
- UTF-8 output with printable ASCII, Latin-1 Supplement (U+00A0–00FF),
  Polish letters and `← ↑ → ↓ ↔ ↕`. A non-breaking space
  occupies a blank cell; a soft hyphen is visible.
- An ASCII letter immediately followed by one supported combining accent
  occupies one cell, just like its precomposed form. For example, `a` +
  U+0328 displays `ą`, `z` + U+0307 displays `ż`, and `e` + U+0301 displays
  `é`. Supported accents are grave, acute, circumflex, tilde, dot above,
  diaeresis, ring above, cedilla and ogonek where the resulting letter
  exists in the font. A control or escape ends the pair.
- Single-weight light, heavy and double box lines, corners and junctions
  (`┌─┐`, `┏━┓`, `╔═╗`) join across cell edges. All 32 Block Elements
  (U+2580–259F) are available, including `▁▂▃▄▅▆▇█` and `░▒▓`.
  Unsupported characters, including extra or unattached combining marks,
  use one `?` cell each. No double-width layout.
- Hold right Alt (AltGr) with
  `a c e l n o s x z` for `ą ć ę ł ń ó ś ź ż`. Add Shift for capitals.
  For example, type `echo Łódź` and press Enter. Left Alt remains reserved
  for desktop shortcuts. Backspace removes a complete Polish letter in
  canonical input mode (for example, when typing into `cat`).
- Wrapping, tab stops, line and screen erase, cursor
  movement, visibility and 16 colours. This is a subset of ANSI terminal
  behaviour for slopsh, not a full xterm. No clipboard or mouse reporting.

## Application compatibility

| Client | Pixels and lifecycle | Input | Semantic actions |
|---|---|---|---|
| Counter | Native, resize and close | Click, Tab, Shift+Tab, Enter, Space | Inspect, get, wait, click all three buttons |
| Text Fields | Native, resize and close | Click, type, select, copy, cut and paste | Inspect, get, set either line |
| SlopFiles | Native, resize and close | Browse folders and select items | Inspect, get/set path and selection, Up, Refresh |
| SlopPad | Native, resize and close | Multiline editing, clipboard, save copy | Read and replace active line, read line number |
| Palette | Native, resize and close | Swatch, Enter | None |
| Bars | `slopgfx demo` source port; 320×180 aspect-fit, resize and close | Click a column to set its original colour first, Enter rotates | None |
| Terminal | Native slopsh PTY, asynchronous output, resize and close | Focused keyboard and local scrollback | None |
| Linux libwayland-client fixture (host lab only) | One 356×182 xdg toplevel, XRGB8888 shm, release, frame, destroy | Pointer enter and left button pair | None |
| Linux XCB fixture (host lab only) | One 356×182 TrueColor window, map, expose, partial PutImage, WM_DELETE_WINDOW, destroy | Button 1 press and release | None |
| Linux companion (host lab only) | Local full snapshot then bounded changes, unchanged frames suppressed | Window-local test click | None |
| Other external Linux apps | No guest bridge | None | None |

`slopgfx/surface.h` is a source interface. Supply two disjoint, aligned
XRGB8888 arrays of at least `stride * height` bytes each, with byte pitches
divisible by four. Keep the canvas alive between frames. `surface_frame`
calls the update function with draw, activate or canvas-local press and
nearest-neighbour scales the result into the current slot. A press in a
gutter copies the retained image without calling the application. See
`slopgfx/demo.c` for the translation from private desktop events. The
client receives no framebuffer fd.

### Linux compatibility lab

`make slopgfx-test-run` exercises a private Wayland wire peer and the
native compositor in RAM. `make gfx-wayland-test` additionally runs a
separate Linux client using the host library and generated xdg bindings.
The experimental adapter in `scripts/tests/gfx_lab` advertises version 1
of `wl_compositor`, `wl_shm`, `xdg_wm_base` and `wl_seat` only. It accepts
the fixture's request subset: one fixed surface, configure/ack, one memfd
pool (4 MiB maximum), one reusable padded buffer, full damage, one pending
callback and pointer only. Unsupported requests end that peer. No toolkit
support, keyboard, clipboard, guest Wayland socket or remote transport.

`make gfx-x11-test` runs a separate Linux XCB client. Each peer starts
with its own IDs, one root, 24-bit TrueColor, one GC and one window.
Supported requests are little-endian setup without authentication on an
inherited stream, CreateWindow with the fixture's event mask, CreateGC,
InternAtom for WM_PROTOCOLS and WM_DELETE_WINDOW, ChangeProperty for the
delete protocol, MapWindow, ZPixmap PutImage (32 bits/pixel), DestroyWindow.
The lab sends Expose on map, the native test click after upload and a
scripted close request if registered. No extensions, fonts or X server
socket. The normal host suite kills a bridge, then uses a new one on the
same native desktop and checks the partial update against a blank window.

The same Linux Wayland client exercises the local companion without
knowing its transport. A first full frame carries 259,168 pixel bytes.
The client paints a 3×3 square around the click; only 36 pixel bytes plus
a 16-byte header cross the local channel. A third, identical commit still
receives a release and frame callback but sends no rectangle or extra
click. This tests a Linux application in a separate process, not running
Linux toolkit binaries inside the guest.

## Graphical login

Run `slopgfx login` at the root serial prompt of the dedicated QEMU
graphics image. In the graphics window type `alice`, Enter, `secret`,
Enter. The terminal starts as UID/GID 1000 in `/home/alice` with no
supplementary groups. Try `id`, `pwd` and `echo "$PATH"`. The login
PATH searches `~/.local/bin` for an owned home, the system SPAM profile
and `/bin`. Clients inherit `no_new_privs`, so setuid `passwd` cannot
change passwords here. Accounts requiring a password change receive
the same generic rejection as other failed logins. Change the password
at a console login before starting a graphical session.

Enter moves from user to password, then submits. Tab switches fields
and clears the password. Backspace removes one character. Use the US
keyboard layout (printable ASCII, 27 username and 128 password bytes).
The password is checked by [another program](#the-password-check); without a
valid answer from it, login fails.
An invalid login shows a generic error, delays and exits. Run the command
again to retry. Esc cancels with status 0. Queued mouse and keyboard
input is discarded before the desktop opens. The greeter accepts no
automation or clipboard input. Killing the supervisor with SIGKILL can
leave tty1 in graphics mode even though the prompt and renderer exit.

This image includes public login test fixtures and a root serial shell.
The prompt tests account handoff; it does not lock the development VM.
`slopgfx desktop` continues to run the demo as UID 65534.

## Desktop appearance

The desktop draws a sunset over three mountain ridges at the current
display resolution. Minimise the windows to see the full landscape.

The **Apps** menu and taskbar use the same coloured symbols. Look for
the yellow folder for SlopFiles or the lined blue page for SlopPad.
Narrow task buttons keep the window number and omit the title first,
then the icon if necessary.

## SlopPad

Open **Apps → SlopPad** or run `slopgfx desktop pad`. Each window starts
with a blank note. Click to position the caret. Enter splits a line;
Backspace at the start or Delete at the end joins adjacent lines. Use
Up/Down to move between lines. Selection and Ctrl+A apply within the
current line. Ctrl+C/X/V work between SlopPad and Text Fields.

**Ctrl+S** or **Save copy** writes a new `/tmp/pad-PID-N.txt` in the
guest. The footer shows the filename. Holding Ctrl+S saves once. Saving
the same text again reports **No changes**. If all 100 names for the PID
are taken, the footer says **No free save names**. A failed write or close
triggers cleanup; **Partial copy left** means cleanup also failed.
Files are UTF-8 with a newline after every line. The note holds 128 lines
of 64 cells using the Text Fields alphabet. **Line too long** means the
entire insertion, paste or join was rejected.
There is no reopen operation or save prompt. Closing discards unsaved
edits; `/tmp` is temporary and copies do not survive a fresh boot.

```sh
slopgfx desktop --control 1 'slopsh /etc/slop/pad.sl' pad
```

The script sets `pad/main/line` to `Łódź` and prints `note=1:Łódź` using
`slopui get pad/main/number` and `slopui get pad/main/line`. The number is
read-only. Saving requires keyboard or pointer input.

## SlopFiles

Choose **Apps → SlopFiles** or run `slopgfx desktop files`. Each window
starts at `/`. Click a row to select it; click an already selected folder
to enter it. The bottom line shows the selection number, listing count
and size in bytes for a regular file.

| Key | Action |
|---|---|
| Up / Down | Select the previous or next row |
| Page Up / Page Down | Move by a screenful |
| Home / End | Select the first or last item |
| Enter | Open the selected folder |
| Backspace | Go up to the nearest ancestor that can still be listed |
| F5 | Read the folder again and select the first item |

This version browses metadata only. It never follows symbolic links.
Intermediate folders require search permission. If the current folder
and its parent disappear, Up and Backspace keep trying ancestors through `/`.
Paths must be absolute, with no `.` or `..` components or extra slashes.
Names and paths use the Text Fields repertoire and limit of 64 cells.
`partial` means the folder exceeded 512 entries, a name was unsupported
or metadata could not be read. Resize the window to see more of a long name.

Run the included script from the serial prompt:

```sh
slopgfx desktop --control 1 'slopsh /etc/slop/files.sl' files
```

Within the script, these commands select a file and return to `/etc`:

```sh
slopui set files/main/path /etc/slop
slopui click files/main/refresh
slopui set files/main/selection alpha.png
slopui get files/main/selection
slopui click files/main/up
slopui get files/main/path
```

`--observe` permits `inspect` and `get` only. `set` changes the view, not
the filesystem. A failed directory lookup preserves the previous listing.

## Text Fields

Open **Apps → Text Fields**, or run `slopgfx desktop fields`. Click to
place the caret. Tab or Enter switches lines. Use Left/Right or Home/End
with Shift to select. Ctrl+A selects the active line; Ctrl+C, Ctrl+X and
Ctrl+V copy, cut and paste between Text Fields windows. Backspace and Delete
remove the selection or an adjacent character. Run `slopgfx desktop fields fields`,
type in the front window, press Ctrl+A, Ctrl+C, Alt+Tab, then Ctrl+V.
Copied text survives closing the source window. A queued Ctrl+C waits for
earlier edits in that window, even after Alt+Tab or Alt+F4. Alt+F4 also
preserves a queued Ctrl+X if the window keeps focus. Windows process
input independently: pasting before the source finishes can still insert
the previous clipboard. When closing the source, wait for it to disappear
before pasting. If it stalls past the one-second close deadline, the pending
copy or cut can be lost. Leaving the desktop clears the clipboard. The terminal
and `slopui` have no direct clipboard commands.

Each line holds up to 64 cells: printable ASCII, Latin-1 U+00A0–00FF and
Polish letters (Right Alt on the US layout). Long lines scroll horizontally.
Pasting too much preserves the original selection. Script input outside this
range or over the limit returns status 2. Use `""` to empty a line.

Run the included script from the serial prompt:

```sh
slopgfx desktop --control 1 'slopsh /etc/slop/fields.sl' fields
```

It prints `second=Miasto: Łódź`. Inside the grant, use:

```sh
slopui inspect
slopui set fields/main/first "Łódź"
city=$(slopui get fields/main/first)
slopui set fields/main/second "Miasto: $city"
slopui get fields/main/second
```

`set` supports the same optional generation and timeout as `press`.
It places the caret at the end of the replaced line without changing the
active field. `--observe` permits reads of both lines and denies writes.
Using `get` with a Counter ID on Text Fields or a field ID on Counter
prints `slopui: denied` on stderr and exits with status 1.

## Script a Counter

Run the included slopsh file at the graphics guest's serial prompt:

```sh
slopgfx desktop --control 1 'slopsh /etc/slop/counter.sl' counter
```

It pauses the counter, waits for Increment to become disabled, switches
language, reads `translated=+ Dodaj`, resumes and clicks three times.
The final line is `result=3`. The same IDs work after resizing or translating.
`click` and `press` are equivalent. `get` prints just the button label or
numeric value, so a script can use `$(slopui get counter/main/value)`.

Run these examples separately at the serial prompt. The quoted argument is
a slopsh command. The first example increments the rear window without
changing focus; the second prints the front window's controls.

```sh
slopgfx desktop --control 1 'slopui wait counter/main/increment --enabled && slopui press counter/main/increment && slopui wait counter/main/value --equals 1'
slopgfx desktop --observe 2 'slopui inspect'
```

Choose **1** or **2** by launch order. Counter, Text Fields, SlopFiles and SlopPad are eligible. The
amber panel shows the window number and **Read** or **Act**. **F8**
revokes access. It also ends after 30 seconds, when the script or target
exits or on desktop teardown. The desktop stays open after the script.
Use trusted scripts: the shell runs as the unprivileged display user;
`--observe` limits `slopui`, not other shell commands.

Within that script use one command at a time:

```sh
slopui inspect
slopui click counter/main/language
slopui get counter/main/increment
slopui click counter/main/pause
slopui wait counter/main/increment --disabled
slopui click counter/main/pause
slopui wait counter/main/increment --enabled
slopui press counter/main/increment
slopui press counter/main/increment --generation 3
slopui wait counter/main/value --equals 1 --timeout-ms 2000
```

`inspect` lists roles, current label, enabled state, permitted action,
generation and value. IDs do not change with language. A press without
`--generation` obtains a fresh generation before sending. Any replacement
frame can make an earlier generation stale. The timeout defaults to 2000 ms;
use `--timeout-ms 1` through `--timeout-ms 10000` as the last option.
Exit codes: 0 success, 1 denied, disabled, stale, timeout or unknown outcome,
2 invalid syntax or unsupported selector. **Outcome unknown** means an
action may already have run; check the value rather than repeating blindly.
Standalone invocations from the serial shell have no grant.

After interrupting a call, wait for its timeout before issuing another command.
A second request while one is pending revokes the grant. Late replies with a
different ID are discarded within the original time limit, without retries.
Malformed packets, failure to queue a reply and requesting target closure also
revoke access. Desktop teardown kills the script shell only; its descendants
can keep running as uid 65534 with the serial console open. Avoid background jobs.

## DRM/KMS presentation

`slopgfx desktop --kms counter palette` requests event-driven page flips
on the active output. The console prints `KMS flip event received` on
the first confirmed flip. Setup or first-submit failure explicitly falls
back to unsynchronised fbdev. A lost event during operation ends the session
instead of reusing a potentially busy buffer. Esc restores the original
framebuffer and text console. Tested on QEMU bochs-drm, one active CRTC
matching the fbdev mode. No mode or output selection.

## Frame benchmark

Run `slopgfx bench` at the graphics image's serial prompt. It uses the
supervised desktop and drives 600 synthetic mouse reports at 60 Hz over ten
seconds. The drag uses eight retained images after two counters supply their
initial frames. It does not measure the interactive event loop. Esc or F2
cancels the run with nonzero status and restores text on tty1.

`cpu_us` is renderer process CPU time during the drag. `copied_pixels`
counts region copies including cursor restoration, excluding cursor drawing.
`late` counts copies ending past their next software deadline, not hardware
refresh misses. Nearest-rank percentiles measure composition alone and
synthetic input through completed fbdev copy. There is no flip timestamp here.

2026-12-17, QEMU/KVM bochs-drm 1280×800, Linux 7.3.7-zen1-1-zen,
Intel i7-1185G7. One run each; timings vary with host load. Neither run
had late frames.

| Damage | Copied pixels | CPU µs | Compose p50/95/99 µs | Input to copy p50/95/99 µs |
|---|---:|---:|---|---|
| Old and new rectangles | 95,121,200 | 604,872 | 675 / 1063 / 1115 | 906 / 1433 / 1659 |
| Exposed strips + new rectangle | 48,503,426 | 180,099 | 115 / 154 / 187 | 236 / 482 / 543 |

`slopgfx bench --kms` additionally reports `input_to_event_us`, from the
synthetic mouse report to receipt of the driver's completion event. `late`
then uses event receipt instead of copy completion. A paired run on the
same setup (600 samples each, zero late frames):

| Backend | Copied pixels | CPU µs | Compose p50/95/99 µs | Input to copy µs | Input to event µs |
|---|---:|---:|---|---|---|
| fbdev | 48,503,426 | 150,917 | 95 / 119 / 137 | 197 / 423 / 446 | unavailable |
| KMS | 97,710,678 | 187,883 | 106 / 133 / 147 | 280 / 322 / 352 | 7337 / 13807 / 13926 |

KMS copies more because each alternating page also needs the previous
frame's damage. Event latency includes scheduling; it is not a physical
monitor measurement. The measured p95 is under two 60 Hz refresh periods.

## Image

`make gfx-initramfs` builds an initramfs with the journal, a oneshot that loads the
booting kernel's `bochs`, `i8042`, `atkbd`, `evdev` and `psmouse` drivers (D-071), a serial root shell and `slopgfx`.
`make run-gfx` boots it; `make run-test-gfx` boots it headlessly with QMP, checks
`/dev/fb0` and `/dev/dri/card0`, runs `slopgfx info`, paints the screen red for
three seconds, captures a PPM screenshot and verifies the pixels, loads the centered
`/etc/slop/test.ppm` fixture, draws a centered, scaled green text line and verifies
its glyph pixels, then powers off.

## Text and font

The font is a 5x7 bitmap design drawn for Slopinux (D-128). Capitals occupy six rows,
every lowercase letter (`g p q y` included) uses a five-row x-height with a baseline
on row 5 and one-row descenders on row 6, and the zero is slashed. Each glyph is
stored as seven bytes in a 6x8 cell (one blank column and one blank row); there is no
font file, no third-party glyph table and no Unicode support.

The host tests check the table (95 printable glyphs, only five columns per row, ink in
every non-space glyph, `?` fallback), the metrics for empty, multi-line and scaled
text, exact pixels for `I`, clipping at both edges, `?` fallback rendering and
saturation with huge scales. Text dimensions saturate at the largest unsigned int
instead of overflowing; drawing clips every glyph pixel through `gfx_fill_rect`.

## Limits and next work

- Each client alternates two shared drawing buffers. Default fbdev has no
  vsync. `--kms` uses a separate pair of scanout buffers.
- Fills, rectangles, lines, scaled P6 PPM, PNG and BMP images, RGB blits and 5x7 text.
  The standalone `text` command supports only
  printable ASCII, is centered and does not wrap.
- A process killed by SIGKILL while `KD_GRAPHICS` is active can leave the VT in
  graphics mode until a VT switch or `KD_TEXT`; SIGINT/SIGTERM restore `KD_TEXT` first.
- PNG ignores colour profiles and rejects streams with more than 65,536 DEFLATE blocks.

### The password check

slopgfx never reads `/etc/shadow` and does not decide who may log in. As root it starts
`/bin/login-verify`, a program of the package `slopuser`, and uses its answer (D-239).
[slopuser's reference](../slopuser/README.md#login-verify) defines this interface. What slopgfx
(`login.c`) relies on:

- **Start:** exactly this path, no arguments, an empty environment. Descriptor 0 is the
  request, 1 the answer, 2 slopgfx's own; all others are closed.
- **Request:** the name, a zero byte, the password, a zero byte, end of file. The greeter
  accepts at most 27 and 128 bytes.
- **Answer:** exactly eight bytes, user ID and group ID as 32-bit little-endian numbers, then
  end of file. Both are zero for a refusal.
- **Exit status:** 0 with an accepted login, 1 with a refusal, after the program's own delay.
- **Time:** 120 seconds for all of it.

Anything else ends in "login failed": a missing program, another status, a byte too few or too
many. `tests/slopgfx/login.py` checks this with stand-in programs, and `make run-test-gfx` in
`Slopinux/slopinux` with the real one.

Do not change this side alone: an older or newer `login-verify` would then refuse every
login. The interface belongs to `Slopinux/slopinux`, and
[its rules for a change](../slopuser/README.md#changing-the-interface) apply here too.

## Tests

- `make slopgfx-test-run slopgfx-test-ubsan-run` — host tests for colour parsing/packing, fills, rectangles,
  lines, PPM, BMP and PNG decoding, blit clipping, the font table and text metrics/rendering, the
  `--hold` wait with a failing clock and 10,000 mutated seed inputs in normal and UBSan
  builds (including wallpaper restoration, all seven launcher icon colours,
  SlopPad, the SlopFiles
  temporary-directory fixture, field editing, clipboard,
  queued cross-window copy, button focus, image alpha, fitting,
  zoom, panning, margins and viewer input,
  benchmark layers, pre-HELLO input, the taskbar and menu, terminal, Bars,
  alternating scanouts, script grants, counter controls, app selection,
  128 deterministic display lifetimes,
  damage, resize tokens and per-window restore).
- `make slopgfx-test-run` and `make slopgfx-test-ubsan-run` also run
  `scripts/tests/gfx-png.py` against the corresponding audited binary.
  Python zlib supplies test streams and checksums on the host only.
- `make slopgfx-program-test` — the program itself without a display: refused arguments, missing
  devices and five applications, whose pixels must equal those of the UBSan build.
- `make run-test-gfx` — QEMU integration: bochs-drm, `/dev/fb0`, `slopgfx info`, a red
  1280x800 screenshot, the centred and fitted PPM fixture's colour boundaries,
  the BMP fixture's three opacity levels over blue, a centred
  scaled green text screenshot with checked glyph pixels, `mode text` after each hold,
  a SIGINTed background hold that restores text, desktop input, client and
  renderer death, resize, maximise/restore, Alt-F4, timeout recovery, Ctrl-Z,
  pause, language changes, single and mixed sessions, slopsh actions,
  revocation across slot reuse, Bars, PTY interaction, dynamic launch, minimise and restore,
  both benchmarks, KMS flips, fallback, VT restoration and a clean poweroff.
- `make libc-test-run` / `make run-test-libc` — `mmap`/`munmap` and `ioctl_int`
  wrappers, including the QEMU run.
