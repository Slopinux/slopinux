# Status

Last updated: 2026-12-12. Only verified facts go here (see AGENTS.md §5).

**`/run` mode (STATUS audit, 2026-12-10).** slopinit mounted `/run` as tmpfs without
`mode=`, so it was the tmpfs default 1777 (world-writable); it now passes `mode=0755`.
The slopinit self-test checks `/run` is root:root 0755 and `/tmp` is 1777: the `/run`
check failed in `make run-test-slopinit` before the fix and passes after it.

**Test builds require `--root` (STATUS audit, 2026-12-10).** `passwd-test` and
`slopuser-test` fell back to the real `/etc` when `--root` was missing; they now exit 2
with "the test build requires --root DIR". The new checks in `slopuser-test-run` and
`passwd-test-run` failed before the fix (both read the host's `/etc/passwd`) and pass
after it, in the normal and UBSan builds.

**slopgfx hold on a failing clock (issue #151, 2026-12-10).** The `--hold` wait moved
to `slopgfx/hold.c` (`gfx_hold_wait`, clock passed in). If `CLOCK_MONOTONIC` cannot
be read at the start, the hold sleeps for the given seconds with the signals still
blocked; if it fails during the hold, the hold ends instead of polling forever.
Evidence: `make slopgfx-test-run` PASS 80 checks in normal and UBSan builds (the two
failing-clock cases failed before the fix), `make run-test-gfx` PASS 38 checks under
KVM, `make analyze` PASS.

**Bitmap font and text rendering (owner request, 2026-12-10; D-128).** Display phase G3
is implemented: `slopgfx/font.c` is an original 5x7 bitmap font (95 printable ASCII
glyphs, 6x8 advance, six-row capitals, five-row lowercase x-height on baseline
row 5 for every lowercase letter, one-row descenders on row 6, slashed zero) with
clipped glyph rendering and inked-box metrics. `slopgfx text [--] TEXT
[--color RRGGBB] [--scale N] [--hold SECONDS]` clears to black, centers the text,
defaults to white and scale 1, accepts scales 1..16, honors literal newlines, draws
`?` for bytes outside printable ASCII and saturates oversized dimensions instead of
overflowing. Evidence: `make slopgfx-test-run` PASS 71 checks in normal and UBSan
builds; `make run-test-gfx` PASS 38 checks under KVM (12.12 s) and TCG (14.31 s
against 120 s): the existing bochs-drm/info/red-fill/PPM path, the refused
`slopgfx text --hold 2` and `slopgfx text -- --x`, plus `slopgfx text
"SLOP GFX" --scale 2 --color 00ff00 --hold 2`, a third QMP screenshot whose 94x14
box is centered at 593,393 and whose S/G/X glyph pixels are green (the S's blank
first column is black, the X ends on the box's last column), `slopgfx mode text` after the hold and a clean poweroff.
Limits: printable ASCII only, no Unicode, kerning, wrapping or anti-aliasing, and no
framebuffer terminal; image scaling/alpha, BMP/PNG, a key-driven viewer and G4/GUI
remain later.

**PPM images and line/blit drawing (owner request, 2026-12-10; D-127).** Display phase
G2a is implemented on `display-g2-images`: `slopgfx image FILE.ppm [--hold N]` decodes
a bounded binary P6 PPM (header comments, `maxval` 1..255 scaled to 8-bit), centers it,
clips at the screen edges and holds it in `KD_GRAPHICS`; `gfx_blit_rgb` copies RGB into
the 32 bpp surface and `gfx_line` clips with Cohen-Sutherland before Bresenham. The parser rejects
truncated/trailing/malformed data and dimensions above 16,777,216 pixels / 64 MiB; the
host suite feeds it 10,000 mutated seed buffers in normal and UBSan builds. Evidence: `make slopgfx-test-run` PASS 33
checks (normal and UBSan); `make run-test-gfx` PASS 24 checks under KVM (9.94 s) and
TCG (13.95 s against 120 s): the existing bochs-drm/info/red-fill path plus `/etc/slop/test.ppm`, a second
QMP screenshot whose centered red, green and yellow pixels are checked, `slopgfx mode
text` after each hold, and a clean poweroff. Limits: no scaling, alpha, BMP, PNG, fonts, key-driven
viewer or GUI; a large image is clipped. The next phase is G3 (own font/text); BMP and
PNG are separate later decisions.

**Framebuffer graphics start (owner request, 2026-12-10; D-125, D-126).** The display
workstream's G0/G1a increment is implemented. `make gfx-initramfs` stages the booting
kernel's `bochs.ko` (D-071), loads it from a oneshot and gives a serial root shell;
QEMU then exposes `/dev/fb0` and `/dev/dri/card0` (both 0600 root in the image).
`sloplibc` has `mmap`/`munmap` and `ioctl_int` (D-125); `slopgfx` reads the fbdev mode,
packs 32 bpp XRGB from the driver's bitfields, fills clipped rectangles and puts the
active VT into `KD_GRAPHICS` while it owns the screen (D-126). `slopgfx clear ff0000
--hold 3` paints the 1280x800 bochs framebuffer red, visible in a QMP screendump.
Evidence: `make slopgfx-test-run` PASS 16 host checks; `make run-test-gfx` PASS 17
checks under KVM (7.30 s) and TCG (11.33 s, 120 s deadline): `/dev/fb0` and
`/dev/dri/card0` exist, `slopgfx info` reports 1280x800/32 bpp/5120 stride, three
sampled screenshot pixels are red, the VT returns to text and the VM powers off with
no panic; `make libc-test-run` PASS in all four host builds, `make run-test-libc`
PASS in QEMU; `make analyze` PASS (222 C sources, 13 Rust crates);
`make repro-check` PASS; `make run-qemu-test` PASS (29 cases) and
`make console-image-test` PASS (5 cases). `make check` still stops at `check-env`
because of the host's `clippy-driver` mismatch (see the VGA entry below); the targeted
suites above passed. Limits: 32 bpp only, root-only `/dev/fb0`, no image files, fonts,
DRM buffers, vsync or GUI; a killed `slopgfx` can leave the VT in `KD_GRAPHICS`.
The G2a increment above adds PPM images, lines and blits; G3 (own font/text) is next.

**VGA text console (owner request, 2026-12-10; D-123, D-124).** The display workstream
phase T is implemented: `slopinit` accepts `tty = ttyN|ttySN` on
`console = interactive` units (D-124); `make run-vga` boots `vga-initramfs` (logger
plus Slopsh on an explicit `tty1`, no network) with `console=tty0` for the kernel log
and requires a QEMU GTK/SDL window; `make run-vga-login` runs one getty on
`ttyS0` and one on the VGA `tty1`; `make run-test-vga` drives it headlessly with QMP,
and `make run-test-vga-shell` drives the `run-vga` image the same way.
The kernel's `vgacon` draws the text; nothing writes `0xB8000`. Evidence:
`make slopinit-test-run` PASS, 162 host checks (18 new tty cases);
`make vga-login-initramfs-test` PASS, 57 archive checks; `make run-test-vga` PASS,
11 checks on 2026-12-10 under KVM, QEMU 11.1.4 with kernel 7.3.7-zen1-1-zen (13.37 s
against the 240 s deadline; the TCG run took 21.81 s): serial root login, `tty1` login prompt in `/dev/vcs1`,
alice login and `id`/`slopbox echo vga\ok` (the backslash makes the output differ from
the echoed command line) typed on VGA through QMP `send-key`, a non-empty PPM
screendump, clean poweroff, no kernel panic. `make run-vga` started QEMU with GTK;
`make run-qemu-test` PASS, 29 cases (its default-kernel case skipped because `/boot`
is unreadable in this container); `make console-image-test` PASS, 6 cases (including
the VGA image). Also PASS: `make analyze` (215 C sources, 13 Rust crates),
`make repro-check` (two clean builds byte-identical), `make run-test-login` 47 checks,
`run-test-slopsh` 52 checks and `run-test-slopinit`. `make check` itself could not
reach the suites: `check-env` fails on this host because `clippy-driver` is
missing/wrong for rustc 1.100.1 (the project pins Rust 1.96.0, D-065/D-099); that is
unrelated to this change. The serial default and `run-test-login` are unchanged.
Framebuffer graphics are the separate G0/G1a entry above; they are not part of this
VGA text change.
PR #147 review follow-up (2026-12-10, `b99ee6c`): `make run-test-vga-shell`
PASS, 8 checks under KVM (44.18 s against 180 s): a command typed on `tty1`,
its terminal `/dev/tty1`, a switch to `tty2` confirmed by the shell, and the
restarted shell answering on `tty1`; three checks fail without the unit's
`tty = tty1`.

**Docs layout (D-122, 2026-12-08).** Decisions are split: project-wide ones and the
index of every number stay in `docs/DECISIONS.md` (33 entries + D-122); component-only ones
moved unchanged to `docs/<component>/DECISIONS.md` (sloplibc 12, slopsh 20, slopinit 6,
sloplog 3, slopbox 2, slopuser 8, slopcrypto 4, slopnet 5, spam 7). Component references
moved to `docs/slopsh/README.md`, `docs/slopnet/README.md`, `docs/spam/README.md` and
`docs/spam/HANDOFF.md`. New `make decisions-check` and `make decisions-check-test` (in
`make check`) PASS; all relative Markdown links resolve. The open PRs #108–#130 are being
updated to the new layout by merging `main`. Not split yet: this file's session log and
`TESTING.md`'s per-component sections.

**PR #111 after the merge of #110 (2026-12-08).** Merged `main` at
`7e1e8c3` into the HTTP client branch. The combined SPAM fuzz runner passed
12,000 inputs per family across all eighteen families, including profile names,
link plans, link records, alias trees, URLs and HTTP responses.

**Slopsh prompt configuration (owner request, D-101):** `~/.slopsh.conf` now
configures the left and right prompt (`{user}`, `{cwd}`, `{mark}`, `{status}`,
`{duration}`, style tokens), with `prompt_status`, `prompt_duration_min_ms` and
`prompt_colors`. The built-in default stays `slopsh$ `; `config/slop/slopsh-root.conf`
is a ready example for `/root/.slopsh.conf`. 2026-12-06: `make slopsh-test` PASS
169 tests and `make slopsh-test-ubsan` PASS 169 tests (reports
`build/reports/slopsh-20261206T011840Z-151832.txt` and
`slopsh-ubsan-20261206T011900Z-155364.txt`); `make analyze` PASS (187 C sources,
6 Rust crates); `make slopsh-fuzz` PASS (12,288 inputs); `run-test-slopsh` PASS
49 checks (report `slopsh-console-20261206T012047Z-161841.txt`), `run-test-login`
PASS 35 checks and `run-test-slopinit` PASS after the change. `build/bin/slopsh` is byte-identical across two clean builds. The full
`make check` could not run on this host because its `rustc` is 1.100.1 and the
project pins 1.96.0 (D-065); CI run
https://github.com/Slopinux/slopinux/actions/runs/47592728603 (2026-12-06)
PASS both jobs: `make check` in 7 min 42 s and `make run-tests` in 6 min 26 s.

**PR #99 review fixes (2026-12-07, D-101):** merged current `main`
(`209832c`) and retained both sets of documentation. The prompt decision is now
D-101; main's resolver D-086 is unchanged. Prompt rendering uses the real
terminal width, capped at 240, minus 11 editing cells and one unused column.
The editor no longer increases its logical width to fit a prompt. Long paths
keep their tail; UTF-8 glyphs and SGR sequences remain whole. Expected privilege
marks now use the effective UID. The new PTY regression failed four cases before
the fix, then passed all six combinations of long directory/literal UTF-8 prompts
and 20/80/240 columns, including cursor positions, insertion, scrolling and executed
arguments. Tiny 1/11/12-column terminals are covered too.
`make -j4 check` PASS: 171 normal and 171 UBSan shell tests, 12,288 shell fuzz
inputs, analysis of 192 C sources/12 Rust crates, 51 ELF audit self-tests, all
other host suites and two-clean-build reproducibility. Logs:
`build/pr99-geometry-before.log`, `build/pr99-geometry-after.log`,
`build/pr99-check.log`. Full `make run-tests BUILD="$PWD/build/pr99-qemu"`
PASS (exit 0): all 22 QEMU suites under KVM, including 52 shell-console checks,
normal/UBSan login, both network suites, SPAM and the persistent-root/recovery
suites, no kernel panic. Kernel: 7.3.7-zen1-1-zen. Full log:
`build/pr99-qemu.log`. Updated-branch root/ordinary-user CI is tracked on
[PR #99 checks](https://github.com/Slopinux/slopinux/pull/99/checks); this entry
records local evidence only.
The initial sandboxed host/QEMU attempts hit denied socket operations; the
successful host check ran outside the sandbox, with all outputs under `build/`.
Root checks run only in CI's isolated container, never as root on the host.

**Stage 8 (SPAM, D-064):** work item #1 (Rust in the build, D-065) is done:
`make check` PASS 2026-12-05 (with Clippy on 3 crates, `rust-test-run` 8 cases, the
ELF audit self-test now 51 runs with the Rust cases and check 7, and `repro-check`
including `rust-test` and its initramfs) and `make run-tests
KERNEL=/usr/lib/modules/7.3.6-zen1-2-zen/vmlinuz TIMEOUT=180` PASS 2026-12-05 — all
sixteen QEMU suites, including `run-test-rust` (`rust-test: PASS (8 checks)` as PID 1,
then poweroff), no kernel panic. Work item #2 (SHA-512 and Ed25519 in slopcrypto,
D-066) is done: `make check` PASS 2026-12-05 (`slopcrypto-test-run` with the RFC 8032
and OpenSSL vectors in both builds, `make analyze` over 156 C sources, `repro-check`)
and `make run-tests` PASS 2026-12-05 (all sixteen QEMU suites, no kernel panic). Work
item #3 (TOML subset, JSON, versions and constraints, D-067) is done: `make check` PASS
2026-12-05 (`spam-unit-run` 543 checks, `spam-fuzz-run` 12,000 inputs per parser,
Clippy on 6 crates, `make analyze`, `repro-check` with `spam-unit`, `spam-fuzz` and the
`spam-unit` initramfs, `libc-test` with the new `bcmp`) and `make run-tests` PASS
2026-12-05 (all seventeen QEMU suites, including `run-test-spam-unit`; no kernel panic).
**Stage 8 #14 part 1 (slopcc, D-095, [docs/slopcc/README.md](slopcc/README.md)):** the owner's decisions
for the compiler and the answers to the follow-up questions (all of 2026-12-06:
optimisation list plus measured gain, every C component in scope, the GCC constructs
supported, the `.S` files assembled as they are, slopcc's own UBSan instrumentation,
`slopas`/`slopld`/archiver commands, strictness, fixed `__DATE__`, no default include
directories, C-only sloplibc) are recorded in D-095 as owner-approved; ROADMAP
criterion 12 and sub-items 14a–14n follow them, and the wording the agents added to
make them testable was approved by the owner on 2026-12-07 (D-095 items 24-29). Sub-item 14a is
implemented on branch `stage8-14a-slopcc-preprocessor`: `slopcc -E`, a C17
preprocessor (phases 1-4). Local evidence, 2026-12-06, emulated setup of D-070 (built
in the x86_64 container, run in the TCG test VM): `make -j8 all` builds and audits
`slopcc`, `slopcc-ubsan` and `slopcc-pp-fuzz`; `-fanalyzer` with the `analyze.sh`
flags is clean on the 10 new C files; `slopcc-test` PASS (172 checks: 54 case files
and the generated cases, on `slopcc` and `slopcc-ubsan`; 24 s); `slopcc-diff` PASS
(168 preprocessing runs of every C source of sloplibc, slopbox, slopsh, slopcc and the
other C components, 648,051 tokens identical to `gcc -E`, no exceptions; 42 s);
`slopcc-fuzz` PASS (12,000 generated inputs: 2,404 accepted, 9,596 rejected with a
diagnostic, 124 repeated runs equal, peak arena 8,359,936 of 8,388,608 bytes; 83 s).
Two deliberate mutants built from isolated copies outside the repository made
`slopcc-test` fail: no hide-set check (10 of 172 checks fail) and a `##` that keeps
only the left operand (16 of 172); `slopcc-diff` passed with both, because Slopinux's
sources neither self-reference macros nor paste in code they preprocess. The full
`make check` (including `make analyze` and `repro-check` with slopcc) and `make
run-tests` were not run locally (owner decision); they run in the pull request's CI.
CI run 47678500747 (head `8564a6d`) failed `make check` in `make analyze`: the case
inputs `tests/slopcc/cases/*.c` were discovered as program sources. They are now
`NAME.c.in` (naming rule in docs/slopcc/README.md §6); `slopcc-test` fails on a `*.c` case. After
the rename (test VM, 2026-12-06) the three suites pass again with 172 checks, 168 runs
and 12,000 inputs, and `analyze.sh` over `slopcc` and `tests/slopcc` passes (10 C files).
PR #108 was approved at `c86bb53`. Review fixes on top (2026-12-06, docs/slopcc/README.md §4-§5,
D-095): universal character names and `$` next to identifier characters are located
errors instead of being split silently; each `-D`/`-U` option is its own line without
phases 1-2 (`-DA='x\' -DB=1` defined `A` as `x#define B 1`); the `-E` output reads back
as the same tokens (line-final `\`, `#line` file names with escapes, trigraphs across
tokens, `#` from macro replacement at a line start); a file ending in `\` without a
new-line and a form feed or vertical tab in a directive are errors; the silent paths of
`#include` and the push functions have diagnostics. New cases cover the include-guard
shortcut, `#elif` in a skipped group, search order, `x ## __VA_ARGS__`, `defined` from a
macro, `_Pragma` destringizing, the hide-set intersection, `__LINE__` across lines and
macro calls at include boundaries (both as GCC 16.2.1), and the `#include`-count and
parameter limits; docs/slopcc/README.md §6 maps every C17 6.10 paragraph to its cases. The fuzz
driver checks every diagnostic's location, reads the output back, runs a sample
through the binary and reaches the expansion limit; the differential test takes its
runs from the real build's compile commands. Local evidence on the head with `main`
merged in (test VM, 2026-12-06): `slopcc-test` PASS (306 checks: 71 case files and the
generated cases, on both builds; 22 s; the `c86bb53` binaries fail the 11 new
regression checks per build); `slopcc-diff` PASS (224 runs of 194 sources, 2,794,839
tokens identical to `gcc -E`; 144 s); `slopcc-fuzz` PASS (interface checks, 108
unmodified files, 12,000 inputs: 2,328 accepted, 9,672 rejected with located
diagnostics, 1,027 outputs read back, 2 counted as a `#` first on a line, 285 inputs
equal through the binary, 15 skipped; 141 s against 83 s before, mostly from the
read-back); `analyze.sh` over `slopcc` and `tests/slopcc` PASS (12 sources);
`make -j4 all` and `check-env` in the container. Full `make check`, `make run-tests`
and `repro-check` were not run locally; CI runs them.
**slopcc work resumed (2026-12-12, D-095).** The compiler work, paused on 2026-12-07,
resumed with PR #108: `main` merged in (`f76fc61`), then the maintainer's two review
findings fixed, each with a regression test that failed before the fix. (1) A line
splice can leave `??` before a trigraph character inside a literal after phase 1; the
`-E` writer now writes `\?` there (and `\077` in file names), so the output keeps every
literal's value when slopcc or GCC (build `CFLAGS`) preprocesses it again (case
`trigraph-splice` with a two-pass value check; before the fix 8 of 316 checks failed;
the fuzzer now generates such splices: 50 failures without the fix). For these inputs
the spelling differs from `gcc -E`, whose own output is not re-readable: the agent's
choice, awaiting the owners (D-095). (2) `__VA_ARGS__` outside the replacement list of
a variadic macro is now an error wherever it occurs in processed text (before: only as
a parameter name and in a non-variadic replacement list); not in skipped groups or
`#error` text (cases `va-args-*`; before the fix 4 of 326 checks failed; table in
docs/slopcc/README.md §6). Local evidence, 2026-12-12, run directly in the x86-64
`slopinux-dev:latest` container on the arm64 Mac: `slopcc-test` PASS (328 checks: 77
case files and the generated cases, on `slopcc` and `slopcc-ubsan`; 338 checks and 78
case files after the review's follow-up below); `slopcc-diff` PASS
(260 runs from the build's compile commands, 228 sources, 2,946,805 tokens identical to
`gcc -E` 16.2.1, no exceptions); `slopcc-fuzz` PASS (interface checks, 111 unmodified
files, 12,000 inputs: 2,306 accepted, 9,694 rejected with located diagnostics, 1,030
outputs read back, 3 counted as a `#` first on a line, 285 equal through the binary,
15 skipped; 20 s); `analyze.sh` with `ANALYZE_ROOTS="slopcc tests/slopcc"` PASS (12
sources); `make decisions-check` PASS. Full `make check`, `make run-tests` and
`repro-check` were not run locally; CI runs them on the pull request.
An independent review of this round (2026-12-12) found no P1 or P2 on PR #108. Its two
P3 points: a mutant that escaped only `??=` in file names survived, so the new case
`trigraph-file-name` covers every trigraph a splice can leave in a `#line` file name and
`__FILE__` (with the two-pass check); five file-name mutants of `slopcc/diag.c` now fail
`slopcc-test` (2 to 14 of 338 checks). And `__VA_ARGS__` in `#error` text, not diagnosed
(GCC diagnoses it), is now recorded in D-095 as the agent's choice, awaiting the owners.
After it: `slopcc-test` PASS (338 checks), `slopcc-diff` PASS (260 runs, 2,946,805
tokens), `slopcc-fuzz` PASS (12,000 inputs), `make decisions-check` PASS.
**Stage 8 #14 part 2 (slopcc 14b, D-111, [docs/slopcc/README.md](slopcc/README.md) §5):** the parser
and syntax tree, on branch `stage8-14b-slopcc-parser` (stacked on PR #108):
`slopcc --dump-tree` preprocesses, parses C17 (declarations with every declarator form,
typedef names and their scopes, struct/union/enum and tag scopes, bit-fields,
initializers with designators, function definitions, every statement and expression,
constants and string literals with their types) and the GCC syntax the sources use
(`__attribute__`, the `__builtin_*` table with `__builtin_va_list`, `__int128`,
`__asm__` statements; owner decision of 2026-12-06), and writes the tree as text.
Expression typing, conversions, constant values and layout are 14c. Local evidence,
2026-12-06, emulated setup of D-070 (built in the x86_64 container, run in the TCG test
VM), on the head that merges `origin/stage8-14a-slopcc-preprocessor` at `e57ce51`:
`make -j4 slopcc` builds and audits `slopcc`, `slopcc-ubsan`, `slopcc-pp-fuzz` and the new
`slopcc-parse-fuzz` with no warning; `analyze.sh` over `slopcc` and `tests/slopcc` PASS
(22 C files); `slopcc-parse-test` PASS (216 checks: 14 tree cases, 69 malformed inputs
and the generated limit and command-line cases, on both builds; 25 s); `slopcc-parse`
PASS (240 runs of 210 sources — every C source of every component and test program
with its build's options — 0 "not supported yet" diagnostics; 3,757 declared types
equal to GCC's by `__builtin_types_compatible_p`, 332 not expressible; 95 s);
`slopcc-parse-fuzz` PASS (119 unmodified files, 12,000 generated inputs: 1,370
accepted, 10,630 rejected with located diagnostics, 124 repeats equal, peak arena
2.2 MiB of 64 MiB; 74 s); the 14a suites still pass (`slopcc-test` 306 checks,
`slopcc-diff` 236 runs of 206 sources identical to `gcc -E` (`MIN_RUNS` raised from 224
to 236 for the new sources), `slopcc-fuzz` 12,000 inputs). Three deliberate mutants in
isolated copies outside the repository made `slopcc-parse-test` fail (a hidden typedef
still taken as a type: 4 of 216; `else` bound to the outer `if`: 2 of 216; declarator
suffixes applied left to right: 4 of 216, and `slopcc-parse` failed on 5 sources by the
GCC oracle). Full `make check`, `make analyze`, `repro-check` and `make run-tests` were
not run locally; CI runs them.
*Review fix round (2026-12-07):* recursion bounded by construction (every call-graph
cycle passes a counted nesting level, checked on the source; 38 constructs 200,000
levels deep refused with one located error on both builds — `sizeof sizeof ...` and
nested `_Alignas(` crashed before), exact tree depth with boundary tests, linear
`_Alignas` and attribute lists, flat `else if` chains and label runs, statement and
parameter scopes for tags, nested tag redefinition refused, attributes kept in source
order and refused where GCC ignores or refuses them, `inline`/`_Noreturn`/
`_Thread_local` on parameters refused, `__func__` declared, `asm inline` refused, a
complete GCC-construct table; owner answers relayed by the manager: `f()` and old-style
definitions accepted (three function forms in the tree, every C17 constraint an error),
every pragma but `GCC diagnostic` push, pop and ignored an error in `-E` and the parser.
The decision is renumbered D-099 → D-111 (`main` took D-099). Evidence, 2026-12-07, TCG
test VM: `slopcc-parse-test` PASS (388 checks: 18 tree cases, 90 malformed inputs, the
generated cases, both builds; 65 s); `slopcc-test` PASS (306 checks); `slopcc-parse`
PASS (240 runs of 210 sources, 0 not-supported diagnostics, 43,589 declaration types
equal to GCC's through pointer types; unchecked classes printed); `slopcc-diff` PASS
(236 runs, 206 sources, 2,890,729 tokens identical to `gcc -E`); `slopcc-fuzz` PASS
(12,000 inputs, 2,334 accepted); `slopcc-parse-fuzz`
PASS (12,000 inputs: 4,103 accepted, 7,897 rejected with located diagnostics; 3,000
standard C programs all accepted, GCC accepts all 750 saved ones); `analyze.sh` over
`slopcc` and `tests/slopcc` PASS (24 C files). The same new tests on the code before
the fix round (6401e6b) failed. Full `make check`, `make run-tests` and `repro-check`
were not run locally; CI runs them.
*Review round (2026-12-12):* the maintainer found that the parser refused a static
assertion as the declaration of a `for` statement (`for (_Static_assert(1, ""); 0; )
{}`), which C17 allows (6.7.10 declares no identifier, so 6.8.5p3 does not restrict it)
and GCC 16.2.1 with `-std=c17 -pedantic-errors` accepts. Fixed: the clause goes through
the declaration parser and keeps its `N_STATIC_ASSERT` node (D-111 note). New tree case
`for-static-assert`; the malformed case that expected the old refusal is replaced by
five malformed static assertions in that position; the parser fuzz generator produces
the construct. Evidence, 2026-12-12, run directly in the `slopinux-dev:latest`
container: the new tests failed before the fix (14 of 390 checks, including one
`oldstyle-typedef-in-list` failure that did not recur in any later run) and pass after
it: `slopcc-parse-test` PASS (398 checks: 19 tree cases, 94 malformed inputs, the
generated cases, both builds); `slopcc-parse` PASS (266 runs of 235 sources, 0
not-supported diagnostics, 47,262 declaration types equal to GCC's); `slopcc-diff`
PASS (262 runs, 231 sources, 3,011,360 tokens identical to `gcc -E`);
`slopcc-parse-fuzz` PASS (12,000 inputs: 4,066 accepted, 7,934 rejected with located
diagnostics; 3,000 standard C programs accepted, GCC accepts all 750 saved ones);
`decisions-check` PASS. Not run locally: `slopcc-test`, `slopcc-fuzz` (the
preprocessor is unchanged), `make check`, `make analyze`, `repro-check`, `make
run-tests`; CI runs them. A false static assertion in that position is a case for
14c's semantic checks (docs/slopcc/README.md §7).
*Merge of the updated 14a branch (2026-12-12, `ca50338`):* conflicts only in docs and
in `test_slopcc.py` (both sides kept). Two of 14a's new cases used pragmas that this
branch refuses (every pragma but the three `GCC diagnostic` forms, §1 item 19):
`trigraph-splice` now carries its spliced literals in `#pragma GCC diagnostic ignored
"..."` and `_Pragma` of the same form (the `-E` spacing of `?` tokens outside a literal
in a pragma body cannot be reached here), and the `#pragma`/`_Pragma` lines of
`va-args-reserved` moved to the new case `va-args-pragma` (their extra refusal would
have pushed `va-args-reserved` past the 20-error limit). Evidence after the merge,
2026-12-12, directly in the `slopinux-dev:latest` container: before that adaptation
`slopcc-test` failed 10 of 326 checks (those two cases and the two-pass check, both
builds); after it `slopcc-test` PASS (330 checks: 79 case files and the generated cases,
both builds); `slopcc-diff` PASS (272 runs, 240 sources, 3,042,843 tokens identical to
`gcc -E`, no exceptions); `slopcc-fuzz` PASS (122 unmodified files, 12,000 inputs: 2,302
accepted, 9,698 rejected, 1,024 outputs read back, 285 equal through the binary, 15
skipped); `slopcc-parse-test` PASS (398 checks); `slopcc-parse` PASS (276 runs of 244
sources, 0 not-supported diagnostics, 48,620 declaration types equal to GCC's);
`slopcc-parse-fuzz` PASS (12,000 inputs: 4,064 accepted, 7,936 rejected; GCC accepts
all 750 saved programs); `decisions-check` PASS. Not run locally: `make check`, `make
analyze`, `repro-check`, `make run-tests`; CI runs them.
*Second merge of the 14a branch (2026-12-12, `7c6ee9e`)* after the independent review
of the round (no P1 or P2 on the parser; its tag and enumerator gap in a `for`
static assertion is for 14c): 14a's new case `trigraph-file-name` passes here
unchanged. The review's P3 for this branch: D-095 now points at README §6 for the
tests, and README §4 says that the `-E` spacing of `?` tokens outside a literal in a
`#pragma` body cannot be reached from 14b on (no accepted pragma has such a body, no
other token or directive body is written that way; a trap in that code was not reached
by `slopcc-test`, `slopcc-fuzz` or `slopcc-diff` and fired once the pragma check was
switched off); the code stays for 14a. Evidence, directly in the container, after the
merge and again on the final head: `slopcc-test` PASS (340 checks: 80 case files),
`slopcc-diff` PASS (272 runs, 240 sources, 3,042,843 tokens), `slopcc-fuzz` PASS
(12,000 inputs: 2,302 accepted), `slopcc-parse-test` PASS (398 checks), `slopcc-parse`
PASS (276 runs, 48,620 types equal to GCC's), `slopcc-parse-fuzz` PASS (12,000
inputs; GCC accepts all 750 saved programs), `decisions-check` PASS; no intermittent
failure in either run.
**Stage 8 #14 part 3 (slopcc 14c, D-113, [docs/slopcc/README.md](slopcc/README.md) §9):** semantic
analysis on branch `stage8-14c-slopcc-sema` (stacked on the 14b branch, whose fix round
at `e6bc228` is merged): `slopcc -fsyntax-only` and `--dump-types` type every
expression with explicit conversion nodes, evaluate integer constant expressions
exactly in 128 bits, lay out structs, unions and enums as the SysV ABI and GCC, connect
redeclarations (linkage, composite types, tentative definitions), flatten initializers
and check the constraints of C17 6.5-6.9; functions without a prototype and old-style
definitions (owner, 2026-12-06) and qualified array types (6.7.3p10) included. The
earlier open question about `slopinit/service.c` was a slopcc bug (a member of array
type of a const struct must have const elements) and is withdrawn. **The compiler work
was paused after 14c at the user's request (2026-12-07) and resumed on 2026-12-12 with
the second review round of PR #122 (below); 14d is next (handoff: docs/slopcc/README.md
§7).** Evidence, 2026-12-07, TCG test VM, code at `2d77258`:
`slopcc-sema-test` PASS (408 checks: 9 analysed-tree cases, 76 constraint cases, the
generated cases with 200,000-item sequences, both builds; 155 s); `slopcc-sema` PASS
(253 runs of 223 sources analysed without diagnostics, no exception; 5,430 items of the
sources and 301 of the cases equal to GCC's: layouts, bit-field positions, enumerators,
declaration types, `sizeof`/`_Alignof`/`offsetof` values; 143 wrong programs rejected
by GCC and slopcc; 145 s); `slopcc-sema-diff` PASS (5,796 expression types and 3,260
constant values equal to GCC's, 40 undefined evaluations also rejected by GCC, 3,653
layout items of 600 generated structs, 1,500 function-form cases: 620 accepted and 880
rejected by both; 16 s); `slopcc-sema-fuzz` PASS (12,000 inputs, 93 s); the 14a/14b
suites still pass: `slopcc-test` 306 checks, `slopcc-parse-test` 388, `slopcc-diff` 249
runs (3,022,973 tokens identical to `gcc -E`), `slopcc-parse` 253 runs (52,021
declaration types equal to GCC's), `slopcc-fuzz` 12,000 inputs, `slopcc-parse-fuzz`
12,000 inputs (its 3,000 standard C programs now also accepted by semantic analysis).
`analyze.sh` over `slopcc` and `tests/slopcc` PASS (37 C files, in the container).
Six deliberate mutants in isolated copies (never committed) were each caught:
`char` not promoted (`slopcc-sema-test` 6 of 408 checks failed, `slopcc-sema-diff` 9
problems), alignment taken from the first member only (6; 43 problems in `slopcc-sema`;
1), bit-fields allowed to straddle their unit (4; 2; 8), unchecked addition overflow in
constants (4; 1; 4), calls without a prototype checked like prototype calls (6;
`slopcc-sema-diff` 18), array qualifiers not moved to the element type (8; 3; the last
one in the container, the VM's tmpfs ran out after five copies). After merging the
14b branch at `544ada0` (it brings in `main` at `00927f7`), the slopcc suites rerun in
the container pass: `slopcc-sema` 268 runs of 238 sources (5,691 items equal to GCC's),
`slopcc-sema-test` 408, `slopcc-parse-test` 388, `slopcc-test` 306 checks,
`slopcc-sema-diff`, `slopcc-sema-fuzz`, `slopcc-parse-fuzz`, `slopcc-diff` (264 runs, 3,080,620 tokens identical to `gcc -E`) and `slopcc-parse` (268 runs, 53,986 declaration types equal to GCC's). Full `make check`, `make run-tests` and `repro-check` were not run
locally; CI runs them (PR #122: all three jobs passed at `a5b3b91`).
*Review fix round (2026-12-07, PR #122):* a hidden declaration's type no longer leaks
into a later declaration (6.2.7p4: the entity keeps the composite of all declarations,
`etype`, a declaration only what was visible), `va_start` checks the parameters the
body sees, the initializer frame stack doubles instead of reallocating, `_Generic` has
at most 1024 associations, designators use the member index and enumerators resume where
evaluation stopped (100,000 designators 6.0 s → 0.25 s, 16,384 struct-sized enumerators
3.9 s → 0.09 s), the missed constraints of 6.7.1p3, 6.7p3, 6.8.5p3, 6.7.4p4 and
6.7.2.3p3 are diagnosed, 6.7.4p3 is checked at the end of the translation unit (an
inline definition made external later is no error), and four false rejections are fixed
(a static assertion after a flexible array member, `_Bool b = &x;`, a comma in an
unevaluated `?:` arm, `extern void v;`); `sexpr.c` is split in three. New tests: 13 valid
programs GCC and slopcc must accept (`sema/valid.cases`), 22 more wrong programs, 8
constraint cases, the frame, designator, enumerator and `_Generic` sizes, and a GCC
comparison of 2,000 saved `slopcc-sema-fuzz` programs (it found the enum constraint).
Before the fixes 10 of the 13 valid programs were rejected and 16 of the new wrong ones
were not rejected on their line; after, none. Three owner questions were open (D-113,
docs/slopcc/README.md §8); work is paused after 14c at the user's request, 14d next. Evidence,
2026-12-07, in the dev container (x86-64 emulation; the review showed slopcc runs there):
`slopcc-sema-test` PASS (502 checks; 32 s), `slopcc-sema` PASS (270 runs of 240 sources,
5,717 items equal to GCC's, 165 wrong programs rejected and 13 valid ones accepted by
both; 92 s), `slopcc-sema-diff` PASS (5,796 types and 3,260 values equal to GCC's, all
278 undefined evaluations also rejected by GCC, 1,500 function-form cases; 42 s),
`slopcc-sema-fuzz` PASS (12,000 inputs; GCC check of 2,000 programs: 35 accepted by
slopcc, 34 also by GCC and 1 refused by GCC only for `(char)1e3` in an operand not
evaluated; 1,965 rejected, 1,962 also by GCC and 3 only by slopcc's strict rules;
262 s), `slopcc-parse-fuzz` PASS (94 s), `slopcc-test` 306, `slopcc-parse-test` 388,
`slopcc-diff` 266 runs (3,098,479 tokens), `slopcc-parse` 270 runs (55,600 types),
`slopcc-fuzz` 12,000 inputs, all PASS; `analyze.sh` over `slopcc` and `tests/slopcc` PASS
(39 C files). Seven deliberate mutants in isolated copies were each caught (the six
above and the reviewer's `has_const` one: `slopcc-sema-test` 4 of 502, `slopcc-sema` 2).
*The owner's answers (2026-12-07, D-095 items 20-29):* functions defined without a
prototype follow C17 6.7.6.3p15 as the text reads: a prototype must fit the definition's
parameters (as many, each compatible with the promoted one) in redeclarations,
conversions, comparisons and arguments, so an old-style or `()` definition no longer
converts to a pointer to a prototype it does not fit (GCC accepts that), and a `...`
prototype with the same named parameters is compatible in both orders (GCC refuses it
after the definition); what GCC `-pedantic-errors` refuses but C17 does not forbid is
accepted (function pointer and `void *` casts, a qualified function type through a
typedef, `void main(void)`, a `_Noreturn` function that returns). Every such case is a
named, counted difference from GCC: 12 cases in `sema/gcc-differences.cases` (GCC must
give the opposite verdict), two classes in `slopcc-sema-diff` (its own run: 20 and 1 of
1,500; the generator alone over 12 seeds: 263 and 20 of 18,000 cases changed side, no
other difference) and three in the `slopcc-sema-fuzz` GCC check. The archiver is
`sloparc`; §8 has no open question. `fuzz_gcc_check.py` no longer passes `-w` (it hid
`-pedantic-errors`): GCC accepts all 750 saved programs before and after. Evidence,
2026-12-07, in the dev container, code at `f5cf47a`: `slopcc-sema-test` PASS (546
checks: 84 constraint cases, 18 valid programs, 12 owner-decided differences; 33 s),
`slopcc-sema` PASS (270 runs of 240 sources, 5,718 items equal to GCC's, 167 wrong and
18 valid programs, 12 differences confirmed; 99 s), `slopcc-sema-diff` PASS (40 s),
`slopcc-sema-fuzz` PASS (274 s), `slopcc-parse-fuzz` PASS (96 s), `slopcc-test` 306,
`slopcc-parse-test` 388, `slopcc-diff` 266 runs (3,098,650 tokens), `slopcc-parse` 270
runs (55,628 types), `slopcc-fuzz` 12,000 inputs, all PASS; `analyze.sh` over `slopcc`
and `tests/slopcc` PASS (39 C files). The seven mutants are still caught (`slopcc-sema-test`
4 to 8 of 546), and an eighth, the definition's parameters ignored, fails 28 of 546
checks and 10 `slopcc-sema` problems.
*Second review round (2026-12-12, PR #122; the work resumed):* two maintainer findings
are fixed, each with a regression test committed first and seen to fail. (1) The error
of a constant evaluation (`cerr`: overflow, division by zero, bad shift, a comma
operator) is passed on through every conversion and operator whatever the constant
class, and checked for arithmetic constant expressions: `static double x = 1 / 0;` and
`static double y = 1.0 + 1 / 0;` were accepted and are now errors, as in GCC; a comma
with arithmetic constant operands now has its right operand's class, so `static double
d = 1 ? 2.0 : (0, 3.0);` (valid, GCC accepts) is no longer refused. An erroneous operand
skipped or not by a floating condition (`static int u = 0.0 && 1 / 0;`) is refused as
not supported yet until 14e computes floating values (the agent's choice, awaiting the
owners, D-113). (2) Only one cast of a zero integer constant expression to `void *` is a
null pointer constant: `f == (void *)(void *)0` for a function `f` and the same in
initialization, assignment, arguments, `return` and `?:` were accepted and are now
refused, as by GCC; `c ? ip : (void *)(void *)0` has type `void *`. Before the fixes the
new tests failed 14 of 566, 12 of 574 and 10 of 590 `slopcc-sema-test` checks. Evidence,
2026-12-12, in the dev container (`slopinux-dev:latest`), code at `ec509a51`: `slopcc-sema-test`
PASS (590 checks: 11 analysed-tree cases, 89 constraint cases, 22 valid programs, 12
owner-decided differences; 36 s), `slopcc-sema` PASS (281 runs of 250 sources, 5,964
items of the sources and 319 of the cases equal to GCC's, 178 wrong programs rejected
and 22 valid ones accepted by both, 12 differences confirmed; 109 s),
`slopcc-sema-diff` PASS (5,796 types and 3,260 values equal to GCC's, 278 undefined
evaluations also rejected by GCC; function forms 600 and 879 by both, 20 and 1 by the
owner's decision, unchanged; 42 s), `slopcc-sema-fuzz` PASS (12,000 inputs; GCC check of
2,000: 29 accepted by both, 1,967 rejected by both, 4 only by slopcc's strict rules;
286 s), `slopcc-parse-fuzz` PASS (12,000 inputs, 3,000 standard programs accepted by the
analysis, GCC accepts all 750 saved; 115 s). Not run in this round: `slopcc-test`,
`slopcc-parse-test`, `slopcc-diff`, `slopcc-parse`, `slopcc-fuzz` (no preprocessor or
parser code changed), `analyze.sh`, `make check`, `make run-tests`; CI runs them.
*After the merge of the final 14b branch (2026-12-12, PR #122; base at `7e007da9`,
merge `2431be30` only resolves conflicts in docs and the `N_FOR` comment of `cc.h`;
no input needed adapting):* (1) a static assertion as a `for` statement's declaration,
new in 14b, was accepted unchecked (`for (_Static_assert(0, "false"); 0; ) {}`, `1 /
0`, a variable, `1.0` there); it is now checked like every other one, and 6.8.5p3's
other cases were already diagnosed as GCC does. (2) A floating constant converted
implicitly to an integer type in a required constant expression was not range-checked
(`static int i = 1e300;` accepted, GCC rejects); it now is, also under unary `+` and
`-` and in casts (`static unsigned u = -1.0;`, `(int)-1e300`), with exact boundaries;
`_Bool` has no range. Other floating expressions converted to an integer type
(`1e300 + 0`, `(double)1e300`, `1 ? 1e300 : 0`) stay unchecked until 14e (the agent's
choice, awaiting the owners, D-113). Before the fixes the new tests failed 4 of 602
and 8 of 618 `slopcc-sema-test` checks. Evidence, 2026-12-12, dev container, code at
`d86f7bcd`, one suite at a time: `decisions-check` PASS; `slopcc-test` PASS (330
checks, 79 case files); `slopcc-diff` PASS (287 runs of 255 sources, 3,193,805 tokens
identical to `gcc -E`); `slopcc-fuzz` PASS (12,000 inputs); `slopcc-parse-test` PASS
(398 checks); `slopcc-parse` PASS (291 runs of 259 sources, 58,728 declaration types
equal to GCC's); `slopcc-parse-fuzz` PASS (GCC accepts all 750 saved programs);
`slopcc-sema-test` PASS (618 checks: 12 analysed-tree cases, 92 constraint cases, 25
valid programs, 12 owner-decided differences); `slopcc-sema` PASS (291 runs of 259
sources, 6,138 items of the sources and 321 of the cases equal to GCC's, 183 wrong
programs rejected and 25 valid ones accepted by both, 12 differences confirmed);
`slopcc-sema-diff` PASS (5,796 types and 3,260 values, 278 undefined evaluations also
rejected by GCC, function forms 600 and 879 by both, 20 and 1 by the owner's decision);
`slopcc-sema-fuzz` PASS (12,000 inputs; GCC check of 2,000: 35 accepted by both, 2
refused by GCC only for `(char)1e3` not evaluated, 1,957 rejected by both, 6 only by
slopcc's strict rules). Not run: `analyze.sh`, `make check`, `make run-tests`; CI runs
them.
*Third review round (2026-12-12, PR #122, after an independent review of the second;
final 14b branch `738e4bd0` merged as `b2036deb`, which only resolves conflicts in
STATUS and D-095):* each fix with a regression test committed first and seen to fail.
(1) A tag or enumeration constant declared inside a `for` declaration's expressions or
inside a static assertion there (`for (int i = sizeof(struct U { int a; }); ;)`,
`for (_Static_assert(sizeof(enum { E1 }) == 4, ""); ;)`) was accepted and is now
refused under 6.8.5p3, as by GCC; the other clauses and a first clause that is an
expression may still declare tags (before: 4 of 626 checks failed; a duplicate error
for an enum without a tag around a nested struct was found by a mutant and fixed). (2)
A floating constant initializing a bit-field is checked against the bit-field's width
(`{ 7.0 }` for an `int b : 3`; before: 4 of 634). (3) `(_Bool)1e300` and other `_Bool`
casts of floating constants of 10^40 or more give 1 instead of a range error (before:
4 of 638). A conditional in an address constant (`static int *p = 1 ? a : 0;`) stays
refused, now pinned by a case and recorded as the agent's choice, awaiting the owners
(D-113). Mutation pass over the changed lines: 22 mutants, 20 killed, 1 did not
compile, 1 survives (not restoring the `for` scope's binding list after the check:
nothing reads it after analysis). Evidence, 2026-12-12, dev container, code at
`b2036deb`, one suite at a time: `decisions-check` PASS; `slopcc-test` PASS (340
checks, 80 case files); `slopcc-diff` PASS (287 runs of 255 sources, 3,194,227 tokens
identical to `gcc -E`); `slopcc-fuzz` PASS (12,000 inputs); `slopcc-parse-test` PASS
(398 checks); `slopcc-parse` PASS (291 runs of 259 sources, 58,769 declaration types
equal to GCC's); `slopcc-parse-fuzz` PASS (GCC accepts all 750 saved programs);
`slopcc-sema-test` PASS (658 checks: 12 analysed-tree cases, 98 constraint cases, 29
valid programs, 12 owner-decided differences); `slopcc-sema` PASS (291 runs, 6,139
items of the sources and 321 of the cases equal to GCC's, 190 wrong programs rejected
and 29 valid ones accepted by both, 12 differences confirmed); `slopcc-sema-diff` PASS
(5,796 types, 3,260 values, 278 undefined evaluations, function forms unchanged: 20
and 1 by the owner's decision); `slopcc-sema-fuzz` PASS (12,000 inputs; GCC check of
2,000: 35 accepted by both, 1,957 rejected by both, 6 only by slopcc's strict rules, 2
refused by GCC only for `(char)1e3` not evaluated). Not run: `analyze.sh`, `make
check`, `make run-tests`; CI runs them.
*Fourth review round (2026-12-12, PR #122; finding P1-1 of the independent review of
14d, PR #185):* the flattened initializer did not let a braced list override what
earlier designators had put inside its subobject (`{ .in.y = 2, .in = { 7 } }` kept
`y` 2; `int a[2][2] = { [0][1] = 4, [0] = { 1 } };` kept 4). Choosing another union
member did not drop what the old member had initialized either (`{ .s.a = 1, .t.y = 2 }`
kept `s.a`). Fixed in `slopcc/sinit.c`: every initializer of a subobject drops the
earlier elements inside it, and selecting another union member drops what the old
member initialized. Overridden initializers are therefore not evaluated, as in GCC.
The elements are indexed by bit range in an AVL tree. Tests came first: the new
`init-override` tree case failed on the old code, and in the new `slopcc-sema-diff`
comparison 307 of 1,200 generated static objects differed from GCC's bytes. **New in
the interface to 14d:** an element with `expr == NULL` zeroes its subobject. It occurs
only in automatic objects, for a braced list or string inside an earlier struct or
union value. 14d's `lower_auto_init` must handle it (D-113, README §7). An earlier
value under a later designator keeps its other bytes (GCC drops them): the agent's
choice, awaiting the owners (D-113, README §9). Mutation pass over the changed lines:
24 mutants. 3 did not compile (an unused parameter or variable under `-Werror`). 11
were killed by the first tests and 9 by cases added after the pass. 1 survives: no
double rotation in the AVL balance, which changes only the tree's height, never the
elements. Evidence, 2026-12-12, dev container, code at `679f7071`, one suite at a
time: `slopcc-test` PASS (340 checks); `slopcc-parse-test` PASS (398 checks);
`slopcc-parse` PASS (291 runs, 58,809 declaration types equal to GCC's);
`slopcc-sema-test` PASS (664 checks: 13 analysed-tree cases, 98 constraint cases, 29
valid programs, 12 owner-decided differences); `slopcc-sema` PASS (6,183 items of the
sources and 438 of the cases equal to GCC's, 190 wrong and 29 valid programs, 12
differences confirmed); `slopcc-sema-diff` PASS (5,796 types, 3,260 values, 278
undefined evaluations, function forms 20 and 1 by the owner's decision, 1,200
initialized objects byte-for-byte equal to GCC's from 3,961 elements);
`slopcc-sema-fuzz` PASS (12,000 inputs; GCC check of 2,000: 35 accepted by both, 1,957
rejected by both, 6 only by slopcc's strict rules, 2 refused by GCC only for
`(char)1e3` not evaluated); `decisions-check` PASS. The preprocessor's diff and fuzz
suites were not run (nothing they cover changed). Not run: `analyze.sh`, `make check`,
`make run-tests`; CI runs them. An older bug found in this round is fixed in the
fifth.
*Fifth review round (2026-12-12, PR #122):* an array designator whose expression held a
compound literal nested deeply enough to grow the initializer frame stack wrote its index
into the old copy of the stack (a pointer kept across the expression's analysis), so the
next positional item went to the wrong element (`int a[10] = { [sizeof((char[1]…[1]){…})
+ 3] = 1, 2 };` with 20 levels put the `2` at index 1, GCC at 5). Wrong results only:
the arena never frees, so the old copy was valid memory. No tool of the project could
have caught it (UBSan does not check heap lifetimes); only the differential tests can.
Fixed in `slopcc/sinit.c` (the frame is fetched again). The audit of every pointer into
a growable buffer kept across a call that can grow it found no other case (D-113). Tests
came first: `tests/slopcc/sema/init-frames` (3 objects, the stack grown to 32, 64 and
128 frames) failed on the old code. The `slopcc-sema-diff` generator now also writes
array designators whose index expressions analyse compound literals; on the old code it
failed (`init03.c` `g612`: GCC's bytes differ). D-113 now says plainly that the struct
value choice of the fourth round rests only on the agent's unverified memory of DR 413.
The element interface is unchanged.
Evidence, 2026-12-12, dev container, code and tests at `5505993f`, one suite at a time:
`slopcc-test` PASS (340 checks); `slopcc-parse-test` PASS (398 checks); `slopcc-parse`
PASS (58,809 declaration types equal to GCC's); `slopcc-sema-test` PASS (668 checks: 14
analysed-tree cases, 98 constraint cases, 29 valid programs, 12 owner-decided
differences); `slopcc-sema` PASS (6,183 items of the sources and 446 of the cases equal
to GCC's); `slopcc-sema-diff` PASS (5,796 types, 3,260 values, 278 undefined
evaluations, function forms 20 and 1 by the owner's decision, 1,200 initialized objects
byte-for-byte equal to GCC's from 4,321 elements); `slopcc-sema-fuzz` PASS (12,000
inputs); `decisions-check` PASS (again after this paragraph). Not run: the
preprocessor's diff and fuzz suites (nothing they cover changed), `analyze.sh`, `make
check`, `make run-tests`; CI runs them.

**Stage 8 #14 part 4 (slopcc 14d, D-140, [docs/slopcc/README.md](slopcc/README.md) §10):** code
generation for integer and pointer code on branch `stage8-14d-slopcc-codegen` (stacked
on 14c; started from the final 14c head `ca5c8dc7` before any commit): `slopcc -S`
lowers the analysed tree to a three-address IR (`--dump-ir` prints it) and writes x86-64
AT&T assembly for GNU `as`, static non-PIE, with the System V calling convention for
scalars, every integer type up to `long long`, pointers, bit-fields, structures and
unions in memory (copied with `rep movsb`, no `memcpy`), every statement and every
static initializer; `.note.GNU-stack` in every output. What belongs to 14e/14f
(floating point, variadic functions, structures passed or returned by value,
`__int128` objects and arithmetic, builtins other than the constant ones, `__asm__`) is
refused with `FILE:LINE: error: not supported yet: ...` (the border, README §10).
`-c` is refused until `slopas` exists (14g). Twenty-two choices of the agent await the
owners (D-140, README §8; items 13-22 were found by the independent review). Bugs found and fixed in 14d's own code, each with a
regression test that failed first: unused `__func__` objects emitted for every
function; an output path naming the input by another name overwrote it; automatic
arrays of 16 bytes or more not aligned to 16 (an ABI requirement GCC's code relies on).
Test bugs found: `slopcc-codegen-test` skipped its IR dump cases (its `check` returned
nothing), and the fuzzer read a narrow unsigned bit-field as `unsigned` (it promotes to
`int`), so 6 of 500 units of a 50,000-program run had signed overflow, which GCC
`-O2` used and slopcc and GCC `-O0` did not; both fixed. One bug of 14c was found by
the independent review of 14d: a brace-enclosed subobject initializer did not override
earlier initializers of its members (C17 6.7.9p19); fixed on the 14c branch and merged
here (`2d3998bf`), with the new zero-fill element handled test-first (`b81fae6c`) and
the `overrides` run tests.
Evidence, 2026-12-12, dev container (`slopinux-dev:latest`), one suite at a time:
`slopcc-run-test` PASS (13 programs, 202 checks, both compilers, calls both ways with 1
to 12 arguments; 30 s); `slopcc-codegen-test` PASS (228 checks: 4 IR dump cases, 26
refusals, the driver, both builds); `slopcc-codegen-fuzz` PASS (10,000 programs, seed
14, 3,148,821 lines; 211 s) and a longer run of 50,000 programs (seed 15, 15,739,413
lines; 1,035 s) PASS after the generator fix; `slopcc-codegen-sources` PASS (300 runs:
83 compiled and assembled, 110,094 lines of assembly; 217 refused, by reason in README
§10, 186 of them for calls of variadic functions; 0 failed; 44 s); `slopcc-test` 330,
`slopcc-parse-test` 398 and `slopcc-sema-test` 618 checks PASS (shared files changed);
`analyze.sh` over `slopcc` and `tests/slopcc` PASS (48 C files); `decisions-check` PASS.
Times were measured while other agents' containers shared the CPUs. After merging the 14c branch at
`dbf424a8` (its later review round; no conflict, `f4d86e8a`): `slopcc-sema-test` 650,
`slopcc-codegen-test` 228, `slopcc-run-test` 202, `slopcc-parse-test` 398 and
`slopcc-test` 330 checks, `slopcc-codegen-sources` (the same 83/217/0) and
`slopcc-codegen-fuzz` (10,000 programs, 165 s) PASS. After merging the final 14c branch at `037f1b1d`
(`5edce0eb`; conflicts only in STATUS and README, both sides kept), the code generator
was checked against 14c's corrected handoff statements (README §7): it folds only nodes
with a constant class and no `cerr` and never lowers below them, and takes every form
of a `for`'s first clause; but a static `_Bool` initialized by an address constant
(`static _Bool b = &v;`, which the corrected text describes) stopped with an internal
error, and one initialized by an integer cast to a pointer (`(int *)4`) stored 4
instead of 1. Fixed test-first (`run/initializers.c.in`, and a `slopcc-codegen-test`
case for `&w[2]`, which GCC cannot fold; before the fix 1 run-test and 4 of 232
codegen-test checks failed). Evidence on that head, one suite at a time: `slopcc-test`
340, `slopcc-parse-test` 398, `slopcc-sema-test` 658, `slopcc-run-test` 202 and
`slopcc-codegen-test` 232 checks, `slopcc-codegen-sources` (83 compiled, 217 refused, 0
failed; 47 s), `slopcc-codegen-fuzz` (10,000 programs, 231 s), `decisions-check`, all
PASS.
Fix round after the independent review of `18b1a2c1` (every finding reproduced first;
each code fix a failing test, then the fix): names of any length written whole (a name
over 153 characters was cut, a line over 512 bytes failed silently); automatic compound
literals aligned to more than 16 refused like declared objects; the frame limit and the
writing pass's memory checked by the first pass, so nothing is written before an error
(a 1 MiB prefix reached a pipe); the output opened only at its first byte, and removed
only when this run created it and it still is that regular file (a refusal destroyed
an existing output); automatic objects holding a floating or `__int128` value refused,
as the border says (they compiled); README's relocation rules corrected against GNU
`as`; run tests that kill the review's two surviving mutants (odd element sizes with
run-time indexes, `main` reaching its end); ten choices found in the code added to
D-140 (items 13-22) and pinned by tests; 11 of 14 mutants of the round's own changes
caught (README §6). P1-1: the final 14c branch `edd17e5d` merged (`2d3998bf`, a
STATUS conflict only, both sides kept); its zero-fill element made slopcc crash
(SIGSEGV) until `lower_auto_init` zeroed the subobject (`0b58b70b` test, `b81fae6c`
fix); `overrides.c.in` (`8f1572ec`) checks the whole family against GCC, and the
pre-merge slopcc printed 15 of its lines wrong. The merge also made the refusal case
`union-overwrites-address` compile (another union member now drops the address, as GCC
does): moved to the run test (`3f436aa5`), the refusal kept as an unreachable guard
(D-140 item 12). Evidence on the final code `3f436aa5`, one suite at a time:
`slopcc-test` 340, `slopcc-parse-test` 398, `slopcc-sema-test` 668, `slopcc-run-test`
16 programs (247 checks), `slopcc-codegen-test` 388 checks, `slopcc-codegen-sources`
(83 / 217 / 0; 40 s), `slopcc-codegen-fuzz` (10,000 programs, 167 s),
`decisions-check`, `analyze.sh` over `slopcc` and `tests/slopcc` (48 C files), all PASS. Evidence on `34d8216d`, x86-64 container, one suite at a time: `slopcc-test`
340, `slopcc-parse-test` 398, `slopcc-sema-test` 658, `slopcc-run-test` 15 programs
(232 checks), `slopcc-codegen-test` 396 checks, `slopcc-codegen-sources` (83 / 217 / 0;
38 s), `slopcc-codegen-fuzz` (10,000 programs, 180 s), `decisions-check` and
`analyze.sh` over `slopcc` and `tests/slopcc` (48 C files), all PASS.
Rosetta 2 does not fault on a misaligned `movaps`, so the alignment check reads `%rsp`
directly. Eight mutants in isolated copies (never committed) are each caught (README §6).
Not run locally: `make check`, `make run-tests`, `repro-check`, full `make analyze`; CI
runs them.

**Stage 8 #14 part 5 (slopcc 14e, D-143, [docs/slopcc/README.md](slopcc/README.md) §13):**
floating point on branch `stage8-14e-slopcc-float` (stacked on 14d): `float` and
`double` in SSE2, `long double` on the x87, everywhere the integer types work —
arithmetic, quiet comparisons with unordered NaNs, every conversion to and from every
integer type and `_Bool`, unary operators, compound assignment, `++`/`--`, structure
members, static initializers, parameters and results with the System V convention
(`%xmm0-7`, `long double` on the stack, results in `%xmm0`/`%st(0)`, `%al` for calls
without a prototype, old-style `float` parameters received as `double`), and the
builtins `isnan`, `isinf`, `isfinite`, `isnormal`, `signbit`, `fpclassify`, `huge_val*`,
`inf*`, `nan*`. Floating constant expressions are computed exactly with integer
arithmetic (`slopcc/sbig.c`, `slopcc/sfval.c`) and rounded once, so their bytes equal
GCC's; this also closes three limits 14c left to 14e (`static int u = 0.0 && 1 / 0;`
valid, `static int i = 1e300 + 0;` an error, `(_Bool)1e-400` = 0). `__STDC_NO_COMPLEX__`
is defined. Refused: a NaN with a payload (`__builtin_nan("1")`; no source uses one);
`_Complex` as before. The assembler contract gains SSE and x87 instructions only, no
directive (README §13). Twelve choices of the agent await the owners (D-143, README §8),
among them the owners' open point that `1e400` and `1e39f` are accepted as infinities as
GCC accepts them. The second acceptance test of 14e (libc-test's float, math and
printf-float parts with sloplibc's maths compiled by slopcc) waits for 14f: every
`sloplibc/src/math*.c` is refused for `__asm__` or structures returned by value.
Bugs found and fixed in 14e's own code, each with a regression test that failed first:
an old-style definition with a `float` parameter read a `float` where callers pass a
`double` (`run/floatabi`); a hexadecimal `long double` constant at the top of the range
with a short first digit (`0x1.fffffffffffffffep16383L`, `0x1p16383L`) became infinite
(`run/float` class boundaries, `slopcc-float-consts` extremes). A gap of 14c closed:
`static int i = (_Bool)-1e40;` had no value and stopped 14d with an internal error (now
1, `run/float`). Test bugs fixed: the sema fuzzer's GCC check matched the renamed range
message by its old text (the CI failure of `74ad399c`; the local run had skipped
`slopcc-sema-fuzz` after the analysis changed). GCC faults found (README §13): GCC
16.2.1 turns `0.0 - x` into `-x` even at `-O0` (`-0.0` against C17 F.9.2), and its
`-O2` computes three generated floating programs unlike its own `-O0`/`-O1` and the
sanitized builds; the fuzzer checks such a disagreement with GCC `-O0` and the
undefined-behaviour sanitizer and reports it instead of failing (D-143 choice 12).
**Stage 8 #14 part 6 (slopcc 14f, D-144, [docs/slopcc/README.md](slopcc/README.md) §14):**
on branch `stage8-14f-slopcc-abi` (stacked on 14e): variadic function definitions (a
176-byte register save area, `va_start`, `va_arg` of every class from the registers
and the overflow area, `va_copy`, `va_end`) and calls (`%al`); structures and unions
passed and returned by value with the full System V classification on both sides of a
call (INTEGER/SSE eightbytes in registers, MEMORY and X87 on the stack, results in
`%rax`/`%rdx`, `%xmm0`/`%xmm1` or `%st(0)`, the hidden result pointer); `__int128` and
`unsigned __int128` everywhere (every operator, division and remainder, every
conversion to and from integer and floating types, arguments, results and static
initializers), lowered to 64-bit IR with no helper calls; the builtins `clz`, `ctz`,
`bswap16/32/64`, `add/sub/mul_overflow`, `memcpy` (inline `rep movsb`), `unreachable`
and `va_*` (the `__builtin_memcpy`/ctz parsing and analysis of the 14b and 14c branches
were taken over unchanged for `main`'s new allocator); the four `__asm__` statements of
the sources and the subset around them. The assembler contract gains `leaq N(%rsp),
%rdi`, `mulq %rcx`, `bsr`/`bsf`, `bswap`, and `__asm__` template lines (README §14).
Fourteen choices of the agent await the owners (D-144). Real sources
(`slopcc-codegen-sources`): 86 compiled / 216 refused / 0 failed of 302 before, 306
compiled / 0 refused / 0 failed after (slopcc's four new sources added). New suites:
`slopcc-abi-matrix` (763 signatures over 78 types, 1,526 calls in both directions, four
builds) and `slopcc-libc-math` (14e's second acceptance test: libc-test with sloplibc's
maths and printf compiled by slopcc); the run tests gain `int128`, `gnubuiltins`,
`variadic`, `structval` and `asm`; the fuzzer gains structures by value, variadic calls
and `__int128`. Known issue (local only): libc-test, also the plain GCC build, crashes
under the Mac's Rosetta emulation, so `slopcc-libc-math` fails locally; under
`qemu-x86_64` both slopcc builds give exactly the GCC build's output; CI decides.
Mutation check: 18 deliberate bugs, every one that builds caught (README §13; the one
survivor, `isnormal` at the smallest normal, led to the boundary checks).
Evidence, 2026-12-12, dev container, one suite at a time unless noted:
`slopcc-float-consts` PASS (100 units, about 112,000 values bit-identical to GCC's;
7 s); `slopcc-run-test` PASS (15 programs, 233 checks); `slopcc-codegen-test` PASS (198
checks; 15 s); `slopcc-codegen-fuzz` PASS (10,000 programs, seed 14, 4,268,040 lines,
2 GCC `-O2` disagreements reported; 352 s) and 2,000 programs with seed 7 (1 reported;
78 s); `slopcc-codegen-sources` PASS (302 runs: 86 compiled, 117,233 lines of assembly,
216 refused, none for floating point, 0 failed; 86 s alongside other runs);
`slopcc-test` PASS (340 checks); `slopcc-sema-test` PASS (670 checks);
`slopcc-sema-diff` PASS (95 s); `slopcc-sema-fuzz` PASS (12,000 inputs, GCC check of
2,000; 356 s); `decisions-check` PASS. Not run: `make check`, `make run-tests`,
`analyze.sh`; CI runs them.

**Stage 8 #4 (D-096, 2026-12-06):** the owner chose a native indexed container.
`spam/` now implements the documented `.slpkg` v1 reader/writer, original bounded
Rust gzip/DEFLATE, whole-archive Ed25519 verification, per-file SHA-256 checksums,
and extraction into a fresh private directory through no-follow directory fds.
The library foundation now supports the #5 CLI described below. `make check` PASS this session:
`spam-unit` 2,848 checks; `spam-fuzz` 12,000 inputs each for JSON, TOML, versions,
constraints, gzip/DEFLATE and signed/unsigned packages; Python codec cross-checks
1,113; full extraction/layout tests 1,071 (single-bit mutation of every archive
byte changes no destination files). All test binaries pass the ELF audit, Clippy
covers 8 crates, C analysis covers 186 sources. A final `make repro-check` PASS
(two clean builds, including all four SPAM test binaries and the unit image).
`run-test-spam-unit` PASS in QEMU (2,848 checks, no panic, about 82 s under TCG);
its separate `SPAM_UNIT_TIMEOUT` defaults to 180 s. `make run-tests BUILD="$PWD/build/spam-qemu"
KERNEL=/usr/lib/modules/7.3.6-zen1-2-zen/vmlinuz TIMEOUT=180` PASS: all nineteen
QEMU suites, including regular/UBSan libc, all readiness/shutdown variants, both
network suites, login, both persistent-root suites and the SPAM unit image; no
kernel panic. Full logs: `build/spam-check.log`, `build/spam-qemu.log` and
`build/spam-repro-final.log`. Deliberately disabling gzip data CRC
or signature rejection in an isolated source copy made `spam-unit` fail as intended
(`build/reports/spam-mutants.txt`). Reusable SPAM handoff guidance is now in docs/spam/README.md;
the outdated handoff was retired after #4. At the owner's request a current
[docs/spam/HANDOFF.md](spam/HANDOFF.md) is restored in #100 for the next session.
#81 remains open in *Known issues*; #79, #80 and #82 were fixed on `main` and came in
when `main` was merged into this branch.
**Stage 8 #5 (D-097, 2026-12-06):** the `spam` command is implemented on
`codex/spam-core`, based on PR #98 (now merged). The owner selected store objects
and atomic generation switching, and initially rejecting unreadable entries.
Commands: signed local install/update/remove, list/info, owns/files, verify/check,
mark-explicit/mark-dependency, protect/unprotect, JSON and dry-run. Database and
active files share a generation; the only commit point is renaming its pointer.
Mutations refuse dirty/unmanaged data and never delete old objects/generations.
`make check BUILD="$PWD/build/core-final-host"` PASS: `spam-unit` 2,875 checks,
`spam-fuzz` 12,000 inputs each for eight parsers (including database/arguments),
`spam-core` 535 fixture/CLI commands, 14 fresh-install and 9 remove/reason
checkpoints with errors and self-SIGKILL at each, actual EFBIG error, trusted-key
parent and merged-link regressions, plus every prior host suite. ELF audit
self-test 51 runs PASS; C analysis 186 sources and Clippy 12 crates PASS. Two clean
builds reproduce the CLI, fault/fixture/selftest binaries and core initramfs.
`make run-tests BUILD="$PWD/build/core-regression-qemu"
KERNEL=/usr/lib/modules/7.3.6-zen1-2-zen/vmlinuz TIMEOUT=180` PASS: all 20 QEMU
suites, no kernel panic. The new real-CLI integration has 24 checks as uid/gid
1000, including execution of an installed original ELF and absence of system
package state. An isolated premature-publication mutant was detected by the
install fault matrix (`build/core-atomic-mutant-result.txt`); working sources were
unchanged. Final logs:
`build/spam-core-check-final.log`, `build/spam-core-run-tests-final.log`;
reports under `build/core-final-host/reports/` and
`build/core-regression-qemu/reports/`. Dependency resolution/autoremove is implemented below (#6); version
selection (#7), system/named scopes and executable integration (#8), repositories
(#9–#10), build system and history/rollback/cleanup (#11–#12) remain unimplemented.
**PR #100 CI fix (2026-12-06, D-088):** diagnostic run
[47612710533](https://github.com/Slopinux/slopinux/actions/runs/47612710533)
confirmed that `/__w` and `/__w/slopinux` belong to uid/gid 1001, mode 0755,
while the test caller `slop` is uid/gid 1000. Chowning just the checkout cannot
satisfy SPAM's ancestor ownership checks. CI now copies the repository beneath
`/home/slop`, builds/tests there, and uploads reports from that checkout. A quick
real-CLI probe checks state-path trust before the long suites. Production trust
rules are unchanged. Host regressions cover writable ancestors above private
leaves; the QEMU selftest recreates the foreign-owned 0755 ancestor for both state
and keys, confirms refusal without creating state, then exercises normal installs.
Local `make check BUILD="$PWD/build/core-final-host"` PASS this session (539 core
commands, 2,875 unit checks, all prior suites); the targeted core QEMU image PASS
with 27 checks. Full `make run-tests BUILD="$PWD/build/core-regression-qemu"
KERNEL=/usr/lib/modules/7.3.6-zen1-2-zen/vmlinuz TIMEOUT=180` PASS: all 20 suites,
including the expanded core image, no panic. A final `make repro-check` PASS
(two clean builds, including the expanded core image); Clippy/ELF audit PASS.
Logs: `build/pr100-check.log`, `build/pr100-core-regression.log`,
`build/pr100-core-qemu-regression.log`, `build/pr100-qemu.log`,
`build/pr100-repro.log`. Local host/QEMU/repro checks need execution outside this
session's filesystem sandbox: it maps `/home` to foreign uid 65534, prevents
fakeroot fixture ownership, and blocks the network tests' localhost binds.
The fixed-head CI run [47613751542](https://github.com/Slopinux/slopinux/actions/runs/47613751542)
on `4855fbf` passed both jobs; #100 is ready for review. The diagnostic run above
is historical failure evidence. Check again if the PR head/base changes.
When `main` was merged in (2026-12-06), its third CI job (`make check` as root,
D-087) was given the same treatment: it copies the checkout to `/root/slopinux`
(owned by root, below root-owned `/`) and builds and tests there; the ordinary-user
jobs use `/home/slop/slopinux` as before. CI on the merged head is the first run of
SPAM's host suites as root.
**Stage 8 #6 (D-089, 2026-12-06):** implemented on `codex/spam-dependencies`,
[PR #102](https://github.com/Slopinux/slopinux/pull/102), based on #100 (`4855fbf`).
The PR is now merged into `main`. The owner approved explicit
`--with FILE.slpkg` candidates and `name@CONSTRAINT` metadata, versioned
capabilities/conflicts, opt-in optional dependencies, and separate build requirements.
The bounded resolver prefers installed candidates and backtracks over supplied
versions/providers; it detects missing/incompatible dependencies, conflicts and
cycles. Signed retained archives reconstruct the complete per-state graph.
`deps`, `rdeps`, `graph`, safe explicit removal and reachability-based `autoremove`
are implemented. Explicit/protected roots retain their full dependency closure;
installs stage all chosen objects before one generation switch. Database v2 adds
only `with_optional`; v1 reads remain supported and do not rewrite old generations.
`make check` PASS this session: 2,952 unit checks (before `main` was merged in;
with the 35 that `main` added for #80/#82, 2,987 expected, to be confirmed by CI); 12,000 generated inputs in each
of nine fuzz families, including an independent small resolver oracle; 1,046 core
fixture/CLI commands; prior codec/extraction suites; 186 C sources and 12 Rust
crates analysed; ELF audit self-tests (51); two clean builds byte-identical.
Fault tests include error and self-SIGKILL at all 24 three-package-install and
9 autoremove checkpoints, plus the original install/remove/reason matrices.
An isolated resolver with identity version checks deliberately disabled failed
19 unit checks, including the independent constraint oracle. Disabling alternate
provider expansion reproduced its specific cyclic-self-provider regression
(one unit failure). Both mutations were isolated; working sources were unchanged. Targeted ordinary-user core QEMU PASS, 39 checks, no panic. Full
`make run-tests BUILD="$PWD/build/item6-qemu"
KERNEL=/usr/lib/modules/7.3.6-zen1-2-zen/vmlinuz TIMEOUT=180` PASS: all 20 suites,
including the 2,952-check unit image, 39-check core image and final UBSan two-boot
persistent root; no kernel panic. Final current-build `make spam-core-run` also
PASS (1,046 commands); its CLI is byte-identical to the clean reproducibility build. Logs: `build/item6-check.log`,
`build/item6-core-current.log`, `build/item6-core-qemu.log`,
`build/item6-run-tests.log`, `build/item6-mutant.log`,
`build/item6-provider-mutant.log`. Current limits: one active
version per name/default user profile; no repository discovery or network fetch;
build arrays are validated but build-environment resolution remains #11. Next #7.
**Stage 8 #7 (D-090, 2026-12-06):** implemented on branch `stage8-7-versions`,
[PR #106](https://github.com/Slopinux/slopinux/pull/106), merged into `main` (`bbc1175`). The owner answered the version questions on 2026-12-06
(D-090). Several versions of one package are installed side by side; only each
name's default is merged into `current/tree/`, and a per-generation
`current/aliases/` directory of symlinks reaches every version (`xyz`, `xyz@1`,
`xyz@1.2`, `xyz@1.2.3`), published with the same single pointer rename and audited
like the tree. New commands `versions`, `current`, `use`, `pin`, `unpin`,
`list NAME`, `install NAME[@SERIES]` (installed and `--with` archives only);
every NAME argument accepts `NAME@SPEC`. Install adds instead of replacing;
dependencies may use any matching version, and installing a dependency never
moves an existing default, but `autoremove` can remove a default whose reason is
`dependency` (an unreachable dependency, or a newer installed version serves the
requirement) and then promotes the newest remaining version, as its plan says
(owner answer A in D-090: kept); database
format 3 is the only format read (formats 1/2 give an explicit error, superseding
D-089's v1 readability); deps/rdeps/graph print `name@version`.
**Local evidence only (this Mac, test VM under TCG; full `make check`/`make
run-tests` are left to CI on the PR):** `make -j6 all` and Clippy for the `spam`
library, `spam`, `spam-unit`, `spam-fuzz` and `spam-core-selftest` PASS;
`spam-unit` PASS 3,040 checks; `spam-fuzz` PASS, 12,000 inputs in each of twelve
families (new: `NAME@SPEC`, alias selection against a brute-force oracle,
multi-version resolver against a subset-enumeration oracle); `spam-core` PASS,
2,485 commands, including error and self-SIGKILL at all 15 checkpoints of
installing a second version and all 10 of `use`, `pin` and removing one of two
versions, plus the earlier matrices with the new `aliases-written` checkpoint
(install 15, dependency install 25, remove/reason/autoremove 10);
`run-test-spam-core` PASS, 60 checks as uid/gid 1000 (two versions run through
alias paths, `use` changes `current/tree/bin/hello`, pin, removal of both), no
panic. Isolated mutants outside the repository: dropping the release preference
in series selection failed 5 unit checks and the alias fuzz oracle; letting a
dependency install steal the default failed 2 unit checks and `spam-core`.
Not run locally: `make check`, `make run-tests`, `make repro-check`, `make
analyze` (owner's rule for this machine); no new binaries were added, so the
audit/repro lists are unchanged.
**PR #106 review fixes (2026-12-06, D-090 "Review fixes"):** a pinned version is
refused for removal also when it is its name's only version (before, `remove`
dropped it and its pin); refused mutations of installed records (`remove`, `use`,
`pin`, `unpin`, marks, protection) no longer create a missing state directory;
`versions`/`current`/`files`/transaction paths use the normalised state path.
Fail-before in the test VM: `spam-unit` FAIL 1 of 3,041 (pinned only version),
`spam-core` FAIL on the `--root DIR//state/` path case, and a direct reproduction
showed `pin xyz` + `remove xyz` exit 0 and a refused `use xyz@1` creating
`.lock`, `generations/`, `store/`. **Local results after the fixes** (this Mac,
test VM under TCG): `make -j4 all` and Clippy for the `spam` library, `spam`,
`spam-unit` and `spam-core-selftest` PASS; `spam-unit` PASS 3,041 checks;
`spam-core` PASS 2,548 commands (remove and reason matrices now asserted at
exactly 10 checkpoints each, install 15); `run-test-spam-core` PASS, 64 checks,
no panic. `spam-fuzz` was not rerun. D, F, G and H were confirmed as implemented
on 2026-12-06 (D-090).
**Owner answers A, B, C, E (2026-12-06, D-090):** A, C and E keep the behaviour;
B changes `remove`: a series matching more than one installed version
(`remove xyz@1` with 1.1.0 and 1.2.3) is refused `ambiguous` with the matching
versions listed and no change, also under `--dry-run`; a series matching one
version, an exact version, or an exact version equal to the series key (generic
`1`) still removes it. No open questions remain for #7. Fail-before in the test
VM (new tests, old code): `spam-unit` FAIL 1 of 3,045 (series remove not
ambiguous), `spam-core` FAIL (`remove xyz@1` exit 0, removed 1.2.3). **Local
results after the change** (this Mac, test VM under TCG): `make -j4 all` and
Clippy for the `spam` library, `spam` and `spam-unit` PASS; `spam-unit` PASS
3,045 checks; `spam-core` PASS 2,569 commands. Not rerun: `spam-fuzz` (no fuzz
family covers the remove rule; `select` is unchanged), `run-test-spam-core`,
`make check`, `make run-tests`. Next #8.
**Base merged (2026-12-06):** `codex/spam-dependencies` at `46a9eb7`, which
contains `main` `e903b51`, was merged into this branch. Only documentation
conflicted; the #80 `BadSemver(SemverFault)` and #82 changes in `version.rs` and
`spam-unit.rs` merged cleanly beside item #7's code. The SPAM decisions renumbered
there (`.slpkg` container D-086 → D-096, store/generations D-087 → D-097) are
renumbered in item #7's text as well. All #7 results above predate the merge; the
merged head runs three CI jobs (`make check`, `make check (root)`, `make
run-tests` with 22 suites), and CI on that head is the verification.
**PR #106 review: alias trees (2026-12-06, D-090 owner-approved amendment):** the
review found that an exact alias (one symlink to its store root) broke valid
relative links into dependencies (`launch`'s `bin/launch -> ../lib/engine` ran in
`current/tree/` but failed with ENOENT through `current/aliases/launch/` and
`launch@1.0.0/`, while `check` passed). The owner decided that each alias is its
own small tree of links: the version's files plus its dependency closure, no
package file copied. Implemented in `aliases.rs` (closure from the dependency
graph, `layout` validated with the active tree's `database::merge` plus links
resolving inside each tree, bounds 4,096 entries per tree and 65,536 per
generation), built in the new generation before the single `current` rename
(checkpoint `alias-tree-written` per exact alias) and audited by `check`, `verify`
and every pre-mutation audit. Three points await the owner (D-090): refusing a
path conflict inside one closure, refusing a link that does not resolve inside
its alias tree, and the disk use of retained generations. **Local evidence only
(this Mac, test VM under TCG; full `make check`/`make run-tests` are CI's):**
fail-before on `4cf2e8e`: the new `spam-alias-test.py` stops with
`FileNotFoundError: [Errno 2]` on `current/aliases/launch/bin/launch`, and the
QEMU selftest fails 7 of its 75 checks. After the change: `make -j6 all` and
Clippy for the `spam` library, `spam`, `spam-unit`, `spam-fuzz`, `spam-fault` and
`spam-core-selftest` PASS; `spam-unit` PASS 3,113 checks (68.9 s under TCG, base
52.7 s; the runner's 60 s timeout is a native-host budget); `spam-fuzz` PASS,
12,000 inputs in each of thirteen families (new: alias trees against a
brute-force oracle; 117 s run directly, base 119.6 s, both near the runner's
120 s); `spam-core` PASS 4,056 commands as uid 1000 and 4,055 as root, with an
error and a self-SIGKILL at every checkpoint of the matrices (install 17, remove
10, reason 11, dependency install 28, autoremove 11, second version 17, `use`
12, `pin` 12, remove one of two 11; alias suite: install with a dependency 22,
second version 18, `use` 13, remove one of two 12); `run-test-spam-core` PASS,
75 checks as uid/gid 1000, no panic. Isolated mutants outside the repository:
leaving the closure out (the original bug) failed `spam-unit` (panic in the
reviewer-shape case), `spam-fuzz` and `spam-core`; skipping alias-tree link
validation failed 6 of 3,113 unit checks, `spam-fuzz` and `spam-core`.
Install cost measured against the `4cf2e8e` binary (D-090 amendment, TCG):
realistic 40-package set with 3,756 alias entries, last install 64.1 s vs 58.1 s;
heavy set with 16,126 entries, last install 115.8 s vs 75.7 s. Not run locally: `make check`, `make run-tests`, `make
repro-check`, `make analyze`.
**PR #106 CI (read 2026-12-06 with `gh pr checks 106`):** the original head `95ddef3` passed
both jobs (run 47669804966). The current head `41fe185` (run 47671844813) was still
running when read: `make check` and `make run-tests` both pending; not waited for.
**Stage 8 #8 (D-093, 2026-12-06):** implemented on branch `stage8-8-profiles`, based
on PR #106 (merged up to `1e3c1be`; `main` was not yet merged into #106 at that
point). The owner answered the scope/profile questions (D-093 decisions 1–13).
User scope `~/.local/share/spam` with `~/.local/bin` links SPAM records and never
uses for foreign entries; system scope `/var/lib/spam` (root, 0755/0644), root's
default without a flag; `--system` as a user is `permission`; named profiles
(`profile list/create/remove`, `--profile`) with their own database, defaults,
pins, reasons and aliases over one shared store per scope and one scope-wide lock;
the layout of #5–#7 is refused (`unsupported-layout`); decision 10 refuses system
packages not readable by all (and anything group/other-writable); `login`'s `PATH`
is `~/.local/bin:/var/lib/spam/profiles/default/current/tree/bin:/bin`, slopinit's
is unchanged. **Local evidence only** (this Mac, test VM under TCG; full `make
check`/`make run-tests` are left to CI): `make -j4 all` and Clippy for the `spam`
library, `spam`, `spam-unit`, `spam-fuzz`, `spam-fault`, `spam-core-fixture` and
`spam-core-selftest` PASS; after merging #106's head: `spam-unit` PASS 3,131
checks as `slop` and as root; `spam-core` PASS 3,506 commands as `slop` (new
matrices with an error and a self-SIGKILL at every checkpoint: install into a named
profile 15, install adding a link 19, remove deleting a link 14, `profile create`
6, `profile remove` 4) and 3,084 as root (HOME/`~/.local/bin` cases reported as
SKIP, `/var/lib/spam` unchanged); `run-test-spam-core` PASS 112 checks, no panic;
`slopuser-auth-test` PASS 45 checks (before the merge; unchanged by it).
`spam-fuzz` PASS, fifteen families × 12,000 inputs, before the merge (runner,
115 s) and after it (binary run directly, 126 s under TCG): under emulation the
runner's 120 s limit is too short and it timed out twice after the merge; CI runs
natively. New families: profile names 2,765 accepted, link plans 2,597, link
records 3,064. Isolated mutants outside the repository: link
creation overwriting a foreign entry failed `spam-unit` (3 checks), the link-plan
fuzz oracle and `spam-core`; every profile collapsing into `default` failed
`spam-core` (criterion 6). Not run locally: `make check`, `make run-tests`,
`make repro-check`, `make analyze`, `run-test-login`. Afterwards #106's head
`4cf2e8e` (which contains `main`) was merged into this branch (`ed9cb30`). **Rerun
on the merged tree** (test VM under TCG): `make -j4 all` and the Clippy targets
above PASS; `spam-unit` PASS 3,166 checks as `slop` and as root; `spam-core` PASS
3,506 commands as `slop` and 3,084 as root (two explicit SKIPs; `/var/lib/spam`
absent before and after); `spam-fuzz` binary PASS, fifteen families × 12,000, 108 s;
`slopuser-auth-test` PASS 53 checks; `run-test-spam-core` PASS 112 checks in 13 s
of guest time, no panic. CI (three jobs) verifies the complete merged tree.

**Stage 8 #8 PR #110 second re-review fix (2026-12-07, local):** the links of
`~/.local/bin/NAME` are counted in one budget (D-093 "second re-review fix": the
generated link, `current`, at most 37 links of the merged tree on `bin/NAME`, the
file's link into the store; Linux allows 40). Fail-before (test committed first, `086772e`): `spam-unit` failed 1 of 3,247 (the 38-link chain), and the integration test found `tool` linked for a 20 + 18 chain. Pass-after (test VM under TCG): `spam-unit` binary PASS 3,247 as `slop` and root; `executable_link_budget` PASS (37 links in the tree, 40 in all: linked and executes; 38, 41 in all: not linked, a link with SPAM's text fails with ELOOP); `spam-core` PASS 7,563 commands as `slop` and as root (checkpoint counts unchanged: 17, 24, 18, 6, 5, 144 cases; `/var/lib/spam` absent before and after). Not run locally: `make check`, `make run-tests`, `make repro-check`, `make analyze`, Clippy newer than 1.96.0.

**Stage 8 #8 PR #110 re-review fixes (2026-12-07, local):** `~/.local/bin` names
are now what a lookup of `current/tree/bin/NAME` resolves to in the merged tree
(`database::resolve` over the validated link graph), so a `bin -> sbin` layout is
linked (D-093 "PR #110 re-review fix"); a redundant borrow in a `format!`
argument (`profile.rs`) was removed for newer Clippy (only Clippy 1.96.0 was run
here). Fail-before (old code, new tests): the reviewer's shape planned no `link`
for `mytool`; `spam-unit` failed 6 of 3,245 (`bin -> sbin`, `bin -> usr/bin`, a
chain, `bin -> .`, a link to a directory inside `bin`, a dangling link).
Pass-after (test VM under TCG): `spam-unit` binary PASS 3,245 checks as `slop`
and root; `linked_bin_shapes` PASS; `spam-core` PASS 7,479 commands as `slop` and
as root (checkpoint counts unchanged: 17, 24, 18, 6, 5, 144 cases;
`/var/lib/spam` absent before and after); `spam-fuzz` binary PASS sixteen
families × 12,000 (125 s, runner limit 120 s under emulation);
`run-test-spam-core` PASS 198 checks. Not run locally: `make check`, `make
run-tests`, `make repro-check`, `make analyze`, Clippy newer than 1.96.0.

**Stage 8 #8 merged with #7's alias trees (2026-12-07, local):** `stage8-7-versions`
(D-090 amendment: each exact alias is a link tree of its dependency closure, then a
merge of `main` at `2ca3c15`) is merged into `stage8-8-profiles`. Alias trees live in
each profile's generation, link into the scope's shared store, and take the scope's
owner and directory mode (0755 root in the system scope); every audit, including an
ordinary user's read-only system query, compares them with those rules. Local
evidence (test VM under TCG): `make check-env`, `make -j4 all` and Clippy for the
SPAM crates PASS; `spam-core` PASS 7,440 commands as `slop` and as root
(`/var/lib/spam` absent before and after), with the alias suite in `default` and in
a named profile (22, 18, 13, 12 checkpoints each) and the #8 matrices re-derived:
install into a named profile 17 (2 `alias-tree-written`), install adding a link 24
(5), remove deleting a link 18 (4), `profile create` 6, `profile remove` 5, 144
pending/unrelated-file cases; the `spam-unit` binary PASS 3,230 checks as `slop`
(68 s) and root (104 s) and the `spam-fuzz` binary PASS sixteen families × 12,000
(126 s), but both runners exceed their emulated limits (unit 60 s, exit 124; fuzz
120 s), as on the base; `run-test-spam-core` PASS 198 checks (the reviewer's shape
in the system scope, run and validated read-only by uid 1000). Not run locally:
`make check`, `make run-tests`, `make repro-check`, `make analyze`.

**Stage 8 #8 PR #110 review fixes (2026-12-06, same branch):** `profile remove`
decides under the scope lock; `links.json` separates created (`links`) from
intended (`pending`) names under one rule with releases and adoption (D-093 a, b);
record limits enforced at planning; an unusable `~/.local/bin` refuses only
link-changing operations with a clear message (c); a first install refused at
planning creates no state; `spam` refuses to run setuid/setgid; ordinary users may
query the system scope read-only (I); `--user` as root is root's user scope (J);
`login` omits `~/.local/bin` for a home of `/` or one the account does not own
(d). D-093 records the relayed answers and their provenance. **Local evidence**
(test VM under TCG; `make check`/`make run-tests` left to CI): fail-before on the
code before each fix with the new tests: the held `profile remove` retired a
profile another process had just installed into (install exit 0, remover exit 0
without `--yes`); 5 of 5 new link/first-install host test functions failed
(state created by a refused first install, the false "link created by spam was
changed" refusal after an interrupted install and a user file at the pending
name, raw `Io(20)` for a symlinked `~/.local/bin`); the old `/var/lib/spam`
snapshot raised `PermissionError` beside a root-owned 0600 file; the core QEMU
selftest failed its new checks (a setuid copy let uid 1000 install into the
system scope); `slopuser-auth-test` failed 7 of 60 with the new login PATH cases.
After: `spam-unit` PASS 3,197 checks as `slop` and as root; `spam-core` PASS
4,456 commands as `slop` and as root (no SKIPs any more; new matrix: 132
pending/unrelated-file cases; `profile remove` 5 checkpoints; `/var/lib/spam`
absent before and after); `spam-fuzz` binary PASS fifteen families × 12,000
(link plans 8,842 and link records 5,103 accepted) in 120–140 s under TCG, the
pre-change binary 113–137 s in the same VM, so the runner's 120 s limit is
exceeded under emulation either way (CI runs natively); `spam-unit` 51.9 s
against its 60 s limit (pre-change binary 48.9 s); `run-test-spam-core` PASS 171
checks, no panic; `slopuser-auth-test` PASS 60 checks (runner PASS). The pure move
of `LinkSync` into `links.rs` kept `spam-unit` 3,166 and `spam-core` 3,506
identical. Not run locally: `make check`, `make run-tests`, `make repro-check`,
`make analyze`, `run-test-login` (its PATH expectation changed with answer d).

**Stage 8 #10 part 1 (D-092, 2026-12-06):** the HTTP/1.1 client and download
library is implemented on `stage8-10a-http-client` (library only; no `spam`
command uses it yet). Owner decisions: at most 5 redirects, mirrors in configured
order, parallel downloads in one process on non-blocking sockets (concurrency
1–16 as a parameter; the owner's product default of 5 is applied by the
integration PR). New modules `spam/src/{url,http_response,net,http,download}.rs`
and the FFI module `sloplibc/rust/net.rs` (no sloplibc C change). **Local results
only, on the merged tree `b4489ee` plus docs, in the test VM (TCG on the arm64
Mac):** `spam-unit` PASS 3,355 checks (368 of them new for HTTP), as uid 1000;
`spam-fuzz` PASS, 12,000 inputs in each of eleven families including the new URL
(3,782 accepted) and HTTP response (8,482 accepted) families, as uid 1000, 103 s
under TCG (the runner's limit is 120 s; native CI is far faster); `spam-http`
(`make spam-http-run`'s runner) PASS 137 checks as uid 1000 and again PASS 137 as
root, 15 s each. `make -j4 all` (ELF audit of every binary, including
`spam-http-test`) and Clippy on `spam`, `sloplibc`, `spam-unit`, `spam-fuzz` and
`spam-http-test` PASS. Two isolated mutants outside the repository were caught:
ignoring the size bound failed 6 `spam-http` checks; accepting `Content-Length`
with `chunked` failed 2 `spam-unit` checks and 1 `spam-http` check. Not run
locally (owner's rule; CI proves them): `make check`, `make check (root)`, `make
run-tests`, `make analyze`, `repro-check`.
**PR #111 review round (2026-12-06):** the owner's answers are in D-092 (no open
question). Jobs now carry `Content::Known { size, sha256 }` (or
`Content::Bounded`); a wrong file fails that mirror, empties the sink and the next
mirror starts from zero. Review fixes: the total limit is checked on every event
(A); a `socket()` family error fails only that address (B); lookups get at most
the total time left and the clock is read per transfer (C); resolver-file errors
are final (D); a progress event reports the cut-back length (E); precise rollback
rules, a close-delimited 206 cut short keeps its bytes (F); empty list elements,
zero-padded numbers and an empty port are accepted, other strict choices are listed
in docs/spam/README.md (G); the loopback suite has 256 checks (H); runner limits 180 s / 300 s
(I). **Local results (test VM under TCG):** an isolated copy with exactly these
fixes reverted failed 9 `spam-unit` and 16 loopback checks (the flood case ran 30 s,
the slow lookup 5.0 s); the final tree: `spam-unit` PASS 3,380 checks (51 s), uid
1000; `spam-fuzz` PASS 11 × 12,000 inputs (103 s), uid 1000; loopback suite PASS 256
checks as uid 1000 (27 s) and PASS 256 as root (26 s), no SKIP; `make -j4 all` with
every ELF audit and Clippy on `sloplibc`, `spam`, the `spam` program, `spam-unit`,
`spam-fuzz` and `spam-http-test` PASS; every intermediate commit of the round
builds. Not run locally: `make check`, `make check (root)`, `make run-tests`, `make
analyze`, `repro-check` (CI).
**PR #111 maintainer review (2026-12-07):** (P1) `Content-Range: bytes
N-18446744073709551615/*` made `Transfer` compute `last + 1` and abort with an
overflow panic; the parser now refuses an unrepresentable range end and the range
end and length are derived with checked arithmetic; the other network-derived
arithmetic was audited (D-092). (P2) two jobs whose sinks are the same file (one path
opened twice, a hard link, a `dup`) now refuse the run before any sink is touched.
**Local results (test VM under TCG):** before the fixes, `spam-unit` failed 4
checks, `spam-fuzz` stopped on `bytes 2-18446744073709551615/*` (the extended
generator finds it), and the loopback suite failed 6 checks (two aborts with
`attempt to add with overflow` at `http.rs:630`) and then 8 for P2; after the fixes
`spam-unit` PASS 3,520 checks (67 s), `spam-fuzz` PASS 15 families × 12,000 inputs
(125 s), the loopback suite PASS 299 checks as uid 1000 and as root (26 s each), and
Clippy 1.96.0 on `sloplibc`, `spam`, the `spam` program, `spam-unit`, `spam-fuzz`
and `spam-http-test` PASS. Clippy 1.99.1 is not installed here and was not run.

**Stage 8 #13 part 1 (D-094, 2026-12-06):** the owners fixed the TLS scope (suites
TLS_AES_128_GCM_SHA256 and TLS_CHACHA20_POLY1305_SHA256, X25519 and P-256, RSA/ECDSA/
Ed25519 certificates, no shipped CAs, no revocation, TLS 1.3 only). slopcrypto now has
SHA-384, HKDF-SHA256, ChaCha20-Poly1305, AES-128-GCM and X25519 (branch
`stage8-13a-tls-primitives`, based on `codex/spam-dependencies`). Timing is
secret-independent by construction (computed AES S-box, bit-serial GHASH, masked
selects; not measured; limits in D-094); AES-128-GCM is slow (about 6 MB/s natively on
the arm64 host with clang; `slopcrypto-test` now prints each AEAD's throughput as an
information line, so CI's log gives the x86_64 figure).
Local evidence only (owner's rule: CI runs `make check` and `make run-tests`):
`make slopcrypto-test` builds and ELF-audits both binaries; `make slopcrypto-test-run`
PASS in the emulated test VM on the tree merged with `46a9eb7` (normal and UBSan-trap
builds, 3.5 s and 4.7 s under TCG) with the five disassembly branch checks; the suite
uses no files or user state, so CI's root job runs it unchanged. GCC `-fanalyzer`
over slopcrypto's 22 sources PASS. Vectors: FIPS 180-4, RFC 5869 A.1–A.3, RFC 8439
2.1.1–2.8.2 and A.1–A.5, FIPS 197 A.1/B/C.1, GCM spec cases 1–4, RFC 7748 5.2 (1 and
1,000 iterations) and 6.1; 144 AEAD, 16 X25519, 8 HKDF and 11 SHA-384 OpenSSL/hashlib
cross-checks; every single-bit change of tag, ciphertext, AAD, nonce and key (1,488
for the RFC 8439 2.8.2 case, 992 for GCM case 4) is rejected with a zeroed output.
The 1,000,000-iteration X25519 vector matched once on the host (36 s; not in the
suite). Isolated mutants in a scratch copy (not committed), run in the VM, made both
builds fail: no AES-GCM tag comparison (996 failures), one Poly1305 carry dropped (14),
X25519 zero check disabled (7); the looped S-box multiply had 11 conditional branches,
which the new branch check rejects. Review of PR #107 (2026-12-06) addressed: `slop_hkdf_sha256_extract` and
`slop_x25519_public_key` check their arguments and return `int`; a small-order X25519
peer value gives EBADMSG (bad arguments EINVAL); the header states every function's
aliasing rules; the Poly1305 final select is written without loops; the branch check
now covers 25 functions including every out-of-line helper and their callees (mutants
in a branch-carrying `xtime64` forced out of line, the Poly1305 select and `cswap`
passed the old check and fail the new one); the HKDF cross-checks come from OpenSSL's
own HKDF (`openssl kdf`), plus 6 Expand cases with 33- to 200-byte PRKs; new tests for
HKDF-Extract over its inputs, long PRKs, SHA-384 over its input and untouched buffers
after every AEAD EINVAL; the tests are split into `slopcrypto-test-tls*.c` (the same
294,348 test conditions evaluated before and after the split, counted by an
instrumented build in the VM); `tests/slopcrypto/gen/extract-rfc8439.py` lists RFC
8439's hex dumps. Evidence: `scripts/tests/slopcrypto-test.sh` PASS in the emulated
test VM (both builds, 25 branch checks); GCC `-fanalyzer` over slopcrypto's and its
tests' 25 sources PASS; CI runs `make check` and `make run-tests`.
Open owner questions (D-094): AES-GCM speed; whether the raw internals stay
callable; HKDF-Expand with L = 0.
**Stage 8 #13 part 2 (D-110, 2026-12-07):** slopcrypto now has P-256 key pairs and
ECDH (`slop_p256_public_key`, `slop_p256_ecdh`; bad peer keys give EBADMSG), ECDSA
verification over P-256/SHA-256 and P-384/SHA-384, and RSA PKCS#1 v1.5 and PSS
verification (2,048–4,096-bit moduli, e = 65537, SHA-256/384/512; full-block v1.5
comparison), on an original bounded Montgomery bignum (branch `stage8-13b-pubkey`,
PR on `stage8-13a-tls-primitives`). Only the ECDH path is secret-dependent: it is
constant time by construction and in the branch table (27 new entries, from the two
public functions down to every bignum function they reach); ECDSA/RSA verification
work on public data and are not. Local evidence only (owner's rule): `make
slopcrypto-test` builds and ELF-audits both binaries; `scripts/tests/slopcrypto-test.sh`
PASS in the emulated test VM on the final tree (normal 18.3 s, UBSan-trap 56.1 s under
TCG; the branch table checked 43 functions); GCC `-fanalyzer` over slopcrypto's and its
tests' 37 sources PASS. Vectors: RFC 5903 8.1/8.2, RFC 6979 A.2.5/A.2.6 (SHA-256/384/512,
truncation through the digest-level function), extracted by
`gen/extract-rfc-pubkey.py`; no official RSA vector fits the accepted sizes, so RSA rests
on OpenSSL and an exact-integer Python model (`gen/gen-pubkey-cases.py`,
`pubkey-cases.h`: bignum for 1–64 limbs, 12 ECDH pairs, 16 ECDSA signatures, 58 ECDSA
edge cases, RSA keys of 2,048/2,049/2,050/3,072/4,096 bits and the 1,024/2,047/4,097-bit
bounds, malformed v1.5 and PSS encodings), each failure checked for its reason. Every
single-bit change of the RFC 5903 peer key, and of the signature, message and modulus of
one 2,048-bit case per RSA padding is refused, and for the RFC 6979 "sample" cases (both
curves) every bit of the first, middle and last byte of r, s and the key and every bit
of the message (review of #114: the full sweep cost half the suite's time). Isolated mutants in a scratch copy (not committed), run
in the VM, each failed the suite: Montgomery final subtraction dropped (341 failures),
doubling select dropped in the point addition (24), on-curve check skipped (13), ECDSA r
range check skipped (10), x mod n reduction skipped (2), PSS trailer check skipped (10),
v1.5 comparing only the digest (24); a scalar-bit branch in `ec_scalarmult` and a
short-circuit private-key range check each failed the branch table. CI ran `make check`
and `make run-tests` green on `97361d0` and on the merge with `main` (`92b9643`).
**Review of #114 (2026-12-07):** no vulnerability, bug, secret-dependent branch or UB was
found; the fix round hardened and documented. The owners answered D-110's questions
(RSA 2,048–4,096 bits, e = 65537 only, only the P-256/SHA-256 and P-384/SHA-384 pairs,
no DigestInfo without NULL, PSS only with salt = hash length and MGF1 of the message
hash, uncompressed points only); each is pinned by tests on both sides ("D-110 answer
N"), no conflict with RFC 8446 found. Added: a test-only RSA entry with a 1,024-bit
minimum for RFC 8448's key (`rsa.c` compiled again into the test binaries only; the
check fails if either archive contains it); root-based reachability in the branch table
(20 functions reachable from the ECDH entry points, all in the table) and
`ec_point_is_infinity` as a helper row; wiping of the point-arithmetic temporaries;
OpenSSL `pkeyutl -verify` as oracle for all 131 RSA rows (128 agree, 3 counted
exceptions: the out-of-bound key sizes); rows for a BER long-form DigestInfo length,
every PSS top-mask class (2,050–2,055 bits) and Q = −G in the double multiplication.
Local evidence: the test binaries now run in the x86_64 container; `slopcrypto-test.sh`
PASS there (normal 1.7 s, UBSan-trap 3.5 s, branch table and archive checks PASS).
Mutants in a scratch copy, each failing as intended: production minimum 1,024 bits (4
failures), any exponent (15), no PSS top-bit check (8), no q-at-infinity select in the
point addition (23 incl. the Q = −G rows), the test entry added to the archive (archive
check, both archives), a deleted branch-table row (2 problems).
Next: part 3, `sloptls/` (X.509 and the TLS 1.3 state machine, RFC 8448 traces).
**Latest completed stage:** 6 — System management. Items #1–#9 are implemented and tested,
including the real ext4 root image and the two-boot integration suite, and acceptance
criteria 1–9 are met with the evidence below. Criterion 8's UBSan trap builds now exist for
`libc-test`, `slopcrypto`, `slopinit`, `slopctl`, `slopbox`, `slopuser`, `passwd`, `login`,
Slopsh and `sloplogd`; they pass the ELF audit, the host suites and the UBSan QEMU images
(D-056). The owner declared Stages 2, 3, 4 and 6 complete on 2026-12-05 (D-063).
`passwd` has an attributed partial independent review (D-059); D-048 still requires a
full independent review before `passwd` is called production-ready, which is not a
Stage 6 criterion. Stages 1–5 remain complete (see the Stage 3–5 checklists and
[docs/slopsh/README.md](slopsh/README.md)).
**Stage 9 (networking)** was started early at the owner's request (D-068) and meets its
criteria on branch `claude/stage-9-implementation-2b5f80`. `slopnet` provides interfaces,
addresses, routes, the boot configuration, a resolver, ping, connect, check and a DHCPv4
client ([docs/slopnet/README.md](slopnet/README.md)), and two new QEMU suites boot it with a virtio card.
After the PR #67 review (D-074), name resolution and a TCP connect with a time limit are
a re-entrant sloplibc API (`slopresolv.h`) that `slopnet` and Stage 8's `spam` share, and
they are tested as an ordinary user. The owners declare a stage complete (D-063); these
results come from the emulated setup of D-070; see the Stage 9 checklist.
**Issues #84–#88** (follow-ups to the PR #67 re-review, D-084) are fixed on branch
`claude/issues-84-88-resolution-c977ce`: host cases that expect `EPERM` are skipped when
the user is root or holds the capability; the system's `/etc/resolv.conf` and
`/etc/hosts` may belong to a service account; `slopnet` writes `resolv.conf` with an
explicit mode and `fsync`; `slopresolv.h` documents the missing I/O time limit. Evidence
is in the Stage 9 checklist.
**Issues #58–#60, #63, #68, #69, #79, #80, #82** (the small fixes split out of PR #90
after its review; D-075, D-078, D-079) are fixed on branch `claude/pr90-small-fixes`:
user-database lookups that find nothing leave `errno` alone, as POSIX says, and
slopinit, `login` and `passwd` tell a missing account from an unreadable database
(D-075); `sloplogd` no longer silences the 65th `/dev/log` uid and credits a steady
sender's partial tokens (D-078); the host suite tests a query client that hangs up
mid-answer (#58) and polls for records instead of sleeping; slopinit counts the
required-unit start depth, and the units that limit fails take their active
dependents down like any other failure, through a cascade that now crosses a
`requires` loop (D-079, amended after the review); `slopctl` and `sloplog` send their
requests with `slop_write_all` (D-079); the regular and UBSan host suites no longer
share scratch paths and `passwd-test-run` has its prerequisites (#68);
`slop_ed25519_sign` wipes its local signature (#79); SPAM names the cause of a
`BadSemver` error (#80) and documents cross-style pre-release constraints (#82).
Verified on this branch on 2026-12-06 in the emulated setup of D-070 (x86_64 container
for builds, host suites in the TCG test VM): `make all` builds and passes the ELF
audit; `-fanalyzer` is clean on the 14 C files the branch changes; in the
test VM `slopinit-test` 137 checks PASS (2 of 137 failed before the depth-limit
cascade fix), `sloplog-test` and `sloplog-test-ubsan` 56 checks each PASS (each runs
its `ratelimit-test` build), `spam-unit` 578 checks PASS, `passwd-test` PASS in the
regular and UBSan builds, and `libc-test-run` PASS for the default and UBSan builds in
all four runs each, while the two debug-allocator builds exceeded the script's 60 s
per-run limit under emulation (exit 124), as #90 recorded for this setup.
The full `make check` and `make run-tests` were not run locally; they ran on x86_64 in
CI for PR #103: run https://github.com/Slopinux/slopinux/actions/runs/47646766846,
2026-12-06, head `5eeda85` (CI tested the merge commit `49f5d0b` of `5eeda85` into
`main`'s `e8c8dc4`). Both jobs PASS. `make check` (job log 12:00:06Z to 12:09:15Z)
printed `check: PASS`; for these issues: `slopinit-test` PASS (the script prints no
count), `sloplog-test` and its UBSan run 56 checks each, each with its `ratelimit-test`
build ("rate limiter unit suite passes"), `spam-unit` 578 checks, `passwd-test` PASS in
both builds (no count printed), `libc-test` PASS in all four builds including both
debug-allocator builds that timed out under emulation here, `analyze` PASS over 187 C
sources and 6 Rust crates, and `repro-test` PASS (two clean builds byte-identical).
`make run-tests` (job log 12:00:06Z to 12:06:50Z) ran with CI's `TIMEOUT=120` override:
all nineteen QEMU suites PASS. That branch's QEMU scripts requested no accelerator (it
predates #65 below), so the
`/dev/kvm` the runner reported ("KVM available") was not used.
#61, #62, #70, #71 (account database) and #64, #65 (build and QEMU) are in separate
pull requests; #81 stays open by the owner's decision.
**Issues #93, #95 and #96** (D-086, D-087) are resolved on branch
`claude/issues-93-95-96-ba18a7`: CI has a third job that runs `make check` as root;
the limit of the system-file owner rule is documented (root must never point
`/etc/resolv.conf` or `/etc/hosts` into a directory ordinary users can write) and the
QEMU stub moved from `/tmp` to a systemd-resolved layout under `/run/stub`; `slopnet`
`fsync`s the directory after renaming `resolv.conf` into place and reports a failure
as a failed write. Only cheap checks were run locally (owner decision, 2026-12-06);
the full results come from the pull request's CI run. Evidence is in the Stage 9
checklist.
**PR #104 review and integration (2026-12-06):** the reviewed head `d5c0302`
passed CI run https://github.com/Slopinux/slopinux/actions/runs/47649888442:
`make check` as the ordinary user and as root both printed `check: PASS`, and
`make run-tests` passed. Main's PR #103 merge (`fe74013`) is incorporated here
without rewriting history. The only conflict was this status summary; both issue
summaries are retained, and the automatically combined account-test scripts retain
#103's separate scratch paths and #104's root checks. On the combined tree,
`make -j4 slopnet-unit passwd-test-run passwd-test-ubsan-run slopuser-test-run
slopuser-test-ubsan-run` passed locally (parser: 94 checks; both account suites in
regular and UBSan builds). The full ordinary-user/root checks and QEMU suites for
this integration run in PR CI; the earlier CI result above applies to `d5c0302`.
**CI (D-085):** `.github/workflows/ci.yml` runs `make check` and `make run-tests` on
every PR and push to `main` in an Arch container pinned to the Arch Linux Archive
snapshot 2026/12/05. First GitHub runner result, 2026-12-05, commit `587c721`, run
https://github.com/diffiii/slopinux/actions/runs/47577471456 (on the PR author's fork;
PR #92 itself got no run on `Slopinux/slopinux`, cause not established; pull requests
from forks pushed after the workflow reached `main` do get runs here, e.g. #91's runs
47580298124 and 47581240349, both PASS): `make check` PASS in 9 min 39 s (the job
11 min 7 s, with 45 s of uncached package install), including `slopsh-fuzz`
with all 12,288 inputs, `analyze` over 184 C sources and 6 crates, and the 51-run ELF
audit self-test; `make run-tests TIMEOUT=300` PASS in 6 min 3 s (job 7 min 30 s), all
nineteen QEMU suites on kernel 7.3.6-zen1-2-zen, TCG (the runner offers `/dev/kvm`,
which `main`'s QEMU scripts do not use yet), no kernel panic. The only SKIPs are the
ones an ordinary user gets locally: the `resolv-host-test` foreign-owner case (needs
root) and the PID 1 pseudo-terminal checks inside `libc-test` in QEMU. Second run,
commit `f69f714` (`TIMEOUT=120`, cached packages), run
https://github.com/diffiii/slopinux/actions/runs/47578626963: both jobs PASS, `make
check` 7 min 14 s (job 8 min 2 s), `make run-tests` 5 min 28 s (job 6 min 25 s), the
slowest suite (the "UBSan" console login, which booted the normal login image, see
the 2026-12-06 correction under D-056) about 45 s from its start including the image
build, so every boot stays well inside 120 s. **First run on `Slopinux/slopinux`:**
the push of the #92 merge (commit `b35cab0`), run
https://github.com/Slopinux/slopinux/actions/runs/47579883604, 2026-12-05: both jobs
PASS, `make check` printed `check: PASS` (job 8 min 17 s, only SKIP the
`resolv-host-test` root-only case), `make run-tests` with `TIMEOUT=120` under TCG
(job 9 min 3 s).
**Issues #64 and #65** (D-080, D-081), the build/QEMU part of PR #90 re-delivered on
its own branch `claude/pr90-build-qemu` after that PR's review: the Stage 6 root image
has the ext4 journal and `errors=remount-ro`, and `run-test-stage6-crash` kills the VM
mid-write three times; every QEMU start takes `-accel kvm` or `-accel tcg` from
`scripts/qemu-accel.sh`, which now also starts KVM in a probe QEMU before choosing it;
each suite has a deadline derived from measurements and prints `qemu-timing:` lines
(accelerator, duration, deadline) to the console and its report; CI's `run-tests` job
requires KVM (`QEMU_ACCEL=kvm`) and no longer passes `TIMEOUT=120`. Verified locally
on 2026-12-06 in the dev container of D-070 (arm64 Mac, TCG, no KVM): `make -j6 all`
PASS; `make run-qemu-test` PASS (28 cases, the new probe cases fail against the
previous `qemu-accel.sh`; also as root, the user of D-087's CI job, with the no-access
case reported as a root SKIP; in CI's root job of run 47656035045 it printed
`run-qemu-test: SKIP: accel kvm-no-access: root can read and write every device
(running as root)`); the journaled root image built twice, byte-identical;
`make run-test-stage6-crash TIMEOUT=300` PASS (93 checks, about 70 s with make; that run's per-boot
`qemu-timing:` lines for the killed boots were wrong, a variable name clash fixed
afterwards). `make check` and the other QEMU suites were not run locally. **CI on
x86_64 with KVM, 2026-12-06** (PR #101): runs 47644461746 (head `6391f76`, merge
`f50dc6f`) and 47646208347 (head `e7b6584`, merge `00ee8db`), both jobs PASS in both
runs with the deadlines as committed and no `TIMEOUT` override: `make check` printed
`check: PASS` (8 min 27 s, 8 min 18 s) and its `check-env` printed `kvm (/dev/kvm is
usable and QEMU starts KVM)`, the first real KVM probe; `make run-tests` passed all
twenty suites (4 min 30 s, 4 min 23 s), all 51 `qemu-timing:` lines `accel=kvm`, no
boot or console run above 11 % of its deadline (13.4 of 120 s), the UBSan PBKDF2 steps
0.4-1.2 s against 40 s, the corrected per-boot lines of the crash suite 2.7-5.5 s
against 360 s. **x86_64 TCG, 2026-12-06:** manual CI run 47648592442 on the fork
(`qemu_accel=tcg`, head `8360c0e`), both jobs PASS with the deadlines as committed
(`make check` 10 min 58 s, `make run-tests` 7 min 14 s), all 51 `qemu-timing:` lines
`accel=tcg`, no boot or run above 15 % of its deadline (22.2 of 150 s), the UBSan
PBKDF2 steps 1.6-5.2 s against 40 s and the normal ones 1.6-3.2 s against 25 s. The
step and whole-run deadlines hold by the rule on both hosts (the Mac's numbers
govern). The per-boot times show the later boots take more than an even share of a
multi-boot suite, so the per-boot deadlines derived from even splits of older totals
were too short by the rule and are now 180 s (two-boot), 270 s (its UBSan build) and
480 s (crash suite) instead of 150, 210 and 360 s (tables in TESTING.md, D-081).
**Found by the PR #101 review (2026-12-06):** `run-test-login-ubsan` had always booted
the normal login image (its harness started `make run-login`, whose recipe sets the
image itself), so every "UBSan console login" result and timing so far, here and since
D-056, is the normal image. Fixed: the UBSan image has its own target
`run-login-ubsan`, both console harnesses check and record the image QEMU really got,
and `make console-image-test` (in `make check`, fake QEMU) checks each console suite's
`-initrd`; it failed against the old wiring and passes now (4 cases, dev container).
First real run of the UBSan console-login image, Mac TCG, 2026-12-06: PASS, 40 checks,
no UBSan trap, whole run 75.8 s, PBKDF2 steps 5.25-5.68 s. On x86_64 at head
`4e8e9e2`, both reruns green with the deadlines as committed then: KVM (CI run
47652671170) UBSan steps 0.8-1.0 s, whole run 23.2 s, and the per-boot deadlines of
180/270/480 s held (largest share 11 %); TCG (manual run 47652664524 on the fork, a
runner 1.58x slower overall than the earlier TCG run) UBSan steps 13.8-17.2 s against
40 s and the whole run 160.6 s against 540 s. By the rule (4x the slowest recorded TCG
time) that needs 70 s per UBSan PBKDF2 step and 660 s for the UBSan console-login run,
so both were too short (the PR #90 review's concern about the 40 s steps, confirmed)
and are now 70 s and 660 s; every other deadline holds with that run included
(per-deadline list in TESTING.md). CI run 47656035045 (2026-12-06, head `7c4cbfe`, tested as the merge `699af73` into `main` `04db648`): all three jobs PASS (`make check`
13:37:16Z-13:45:10Z, `make run-tests` 13:37:15Z-13:41:34Z, `make check (root)`
13:37:16Z-13:46:53Z), with every deadline as committed: all 51 `qemu-timing:` lines
`accel=kvm`, the UBSan PBKDF2 steps 0.8-1.0 s against `deadline=70s`, the UBSan
console-login run 23.2 s against `deadline=660s`, the per-boot lines against 180, 270
and 480 s (at most 10.2 s), the largest share of any deadline 11 % (13.4 of 120 s);
`console-image-test: PASS (4 cases)` in both check jobs.
**Issues #61, #62, #70 and #71** (D-076, D-077, D-082, D-083), the account-database
part of PR #90 re-delivered on its own branch `claude/pr90-account-db` after that PR's
review, stacked on the small-fixes and build/QEMU branches: privileged processes read
passwd, group and shadow only from root-owned, safe files and refuse a group- or
world-accessible shadow (D-076); the writers validate what they publish, damage is
reported as `FILE:LINE`, `slopuser check` exists, and a `slop.rescue` boot gives a root
shell for repairs and ends whatever it left running before the boot continues (D-077);
login, `passwd` and `slopuser` wipe passwords, keys and hashes (D-082); `passwd` reads
every password before it locks, waits two seconds after a wrong old password (friction,
not a guessing limit), lock waiters give up after 10 s, stale temporary files are
removed, and multi-file changes are committed through an intent record that the next
edit or `slopuser repair` finishes (D-083). The review's findings are resolved: PR
#90's `passwd` "shield" (real uid 0 while checking and writing) is gone, and the
residual that the caller can stop its own `passwd` while it holds the lock is recorded
and tested (D-083); a failed fsync after the intent record's rename no longer discards
the committed change or makes the next edit report a change that never happened; the
installed account tools are checked for test-only hooks at build time; disk images are
checked for a root-only shadow; `slopuser`'s usage text explains exit status 143.
Verified on this branch on 2026-12-06 in the emulated setup of D-070 (x86_64 container
for builds, host suites in the TCG test VM, QEMU suites under TCG in the container):
`make -j6 all` PASS (ELF audit, and the new test-hook check on `slopuser`, `passwd`,
`login` and their UBSan builds); `-fanalyzer` clean on the 15 changed C files, and on
`slopuser/db.c`, `main.c` and `passwd.c` also with `-DSLOPUSER_TEST`/`-DSLOPPASSWD_TEST`;
in the test VM `slopuser-test` and `slopuser-test-ubsan` PASS (the new commit-point
cases failed with 6 problems before the fix), `passwd-test` and `passwd-test-ubsan`
PASS (including the stopped-lock-holder cases), `slopuser-auth-test` PASS (39 unit
checks, `objdump` wipe check, test-hook check), `libc-test-run` PASS for the default and
UBSan builds in all four runs each while the two debug-allocator builds exceeded the
script's 60 s per-run limit under emulation (exit 124), as before;
`make run-test-userdb-recovery TIMEOUT=300` PASS, 86 checks (with the slopinit
clean-up reverted, its three new log checks failed); the login and UBSan login
initramfs and both Stage 6 root images were read back with shadow 0600 root:root.
`run-test-login`, `run-test-stage6-system` and their UBSan builds were not run locally.
**First CI run (PR #105, run 47651445415, 2026-12-06, head `7faab8c`, x86_64 with
KVM):** `make run-tests` PASS, every suite, 65 `qemu-timing:` lines all `accel=kvm`;
`run-test-login` 45 checks, `run-test-stage6-system` 46, `run-test-userdb-recovery` 86
(boots 24.1, 8.6, 9.3, 5.1 and 1.0 s against 210 s). The suite labelled UBSan console
login also printed 45 checks, but it booted the normal login image (a harness bug fixed
in #101). After merging that fix (`f01c12e`), the first run of the real UBSan image with
this branch's `login` and setuid `passwd` (Mac TCG, 2026-12-06): `make console-image-test`
PASS (4 cases), then `make run-test-login-ubsan TIMEOUT=300` PASS, 46 checks, booted
`login-ubsan-initramfs.cpio`, no UBSan trap, whole run 78.3 s, PBKDF2 steps 5.24-7.29 s
(the 7.29 s includes `passwd`'s 2 s wrong-password delay); against #101's raised
deadlines of 660 s and 70 s these give 330 s and 30 s by D-081's rule. The x86_64 TCG
run of this branch (manual run 47654474178 on the fork, head `b9dc8db`, TESTING.md set
I): UBSan console login PASS, 46 checks, wrong-old-password step 15.82 s (→ 65 s ≤ 70 s),
whole run 158.58 s (→ 660 s); `run-test-userdb-recovery` PASS, 86 checks, boots
43.74/15.02/15.51/16.11/4.86 s, steps 2.80-5.01 s; every deadline holds. Not covered by that image:
`slopuser`'s intent-record writer (UBSan-tested on the host by `slopuser-test-ubsan`, and
in QEMU only through the UBSan two-boot image's `slopuser add`/`passwd`).
`make check` FAILED at `passwd-test-run`: CI's test user had no supplementary group, so
the now unconditional ownership check failed as designed ("the ownership check needs
the test user in a supplementary group (id -G: 1000)"; D-083). Everything before it
passed, including `libc-test` in all four builds, `analyze`, `slopuser-test`,
`slopuser-test-ubsan` and `slopuser-auth-test`; the targets after it
(`passwd-test-ubsan-run` through `elf-audit-test`) did not run on x86_64. The fix
gives CI's test user a supplementary group and makes `make check-env` fail early for a
user without one (D-083); the pull-request CI of `b9dc8db` (run 47654188018) passed both
jobs, so the whole of `make check`, including `passwd-test-ubsan-run` through
`elf-audit-test`, has run on x86_64 for this branch.
As root (CI's `make check (root)` job of D-087; test VM, merged tree `eaea4a7`,
2026-12-06): `check-env` reports "test user groups root (passwd-test may use any gid)";
`slopuser-test` and `slopuser-test-ubsan` PASS (SKIP: the read-only database and the
production non-root check), `passwd-test` and `passwd-test-ubsan` PASS (SKIP: the
production setuid refusal and the unreadable shadow file; the ownership check runs,
with gid 1), `slopuser-auth-test` PASS, `libc-test.sh` default and UBSan builds PASS in
all four runs (only the two debug-allocator builds hit the 60 s limit, 24 problems, as
before). As a non-root user created like CI's (`useradd -m -U -G slopextra`):
`passwd-test` and `slopuser-test` PASS. No check needed a change for root.
**Builds:** `make check` PASS 2026-12-05 (environment, slophello, the libc test suite with
the default and debug allocator, each with and without UBSan traps, including 16,962
generated maths cases, UBSan trap probes now scanning every `*-ubsan` binary,
maths constants regenerated and compared, initramfs and its newc/symlink/device
checks, reproducibility of every test binary, both Stage 6 disk images, the UBSan
component binaries and all ten initramfs archives, allocator debug mode, `-fanalyzer`
over 150 sources, ELF audit and its 19 self-tests, the 117-check slopinit
parser/reconciliation suite, the shared configuration parser and its 10,000-input fuzz
suite, `journal-test`, the journal-record fuzz corpus (10,000 inputs, three builds),
`sloplog-test` (47 checks in the regular and UBSan builds), the logfwd partial-record
test, the Slopbox (208 checks in the regular and UBSan builds) and
Slopsh host suites (160 tests each on the regular and UBSan builds), the slopuser/account,
hash/lock and scratch-root `passwd` suites (regular and UBSan builds), the 55-check
login initramfs check, and the Slopsh lexer/parser corpus (12,288 inputs, 12,122
distinct, no crash, trap or timeout)). Reports are under `build/reports/`.
**Boots:** `make run-tests KERNEL=/usr/lib/modules/7.3.6-zen1-2-zen/vmlinuz TIMEOUT=180`
PASS 2026-12-05 — all fifteen QEMU suites: slophello, libc-test, libc-test-ubsan, the
five slopinit images (normal poweroff, `slopctl reboot`, SIGTERM poweroff, SIGINT
reboot, no journal daemon), the interactive Slopsh image (49 checks), the console-login
image (35 checks), the Stage 6 #1 ext4 disk probe, the Stage 6 #9 two-boot root
integration (33 checks), and the three UBSan images: `run-test-slopinit-ubsan` (144
selftest checks), `run-test-login-ubsan` (35 checks; booted the normal login image,
see the 2026-12-06 correction under D-056) and `run-test-stage6-system-ubsan`
(33 checks, two boots). Every suite prints on `ttyS0`, ends the VM through `reboot(2)`
or the requested reboot, and has no `Kernel panic`. The slopinit suite exercises mounts,
console, environment, service ordering, restart, stop timeout, `slopctl`, enable/disable,
notify readiness and timeout, reload, required-unit failure, `enable --now`, per-service
identity and environment, the journal, orphan reaping, Slopbox smoke, Slopsh `-c`, kernel
shebang execution and text pipes and redirections (also in the `nolog` image), and
shutdown.
**Stage 6 #1:** `make run-test-stage6-disk KERNEL=/usr/lib/modules/7.3.6-zen1-2-zen/vmlinuz`
PASS 2026-12-04 — two boots of a 64 MiB ext4 image on virtio; the first wrote
`/persist/marker`, the second verified it, both powered down with no kernel panic; report
`build/reports/stage6-disk-20261204T212955Z-1124686.txt` (D-046). The image and probe
binary are part of `repro-check`; the real slopinit root image is #9.
**Stage 6 #2a:** `make libc-test-run` PASS 2026-12-04 (default and debug allocator,
each with and without UBSan traps), and `run-test-libc` plus `run-test-libc-ubsan`
PASS 2026-12-04 — the user, group and shadow parser tests pass on the host and as
`/init` in QEMU.
**Stage 6 #2b:** `make libc-test-run` PASS 2026-12-04 (all four builds), `run-test-libc`
and `run-test-libc-ubsan` PASS 2026-12-04; `make analyze` PASS 2026-12-04 (127 sources).
The identity, group-list, `initgroups`, `ioctl` and `isatty` tests pass, including the
forked privilege-drop cases.
**Stage 6 #2c:** `make userdb-fuzz` PASS 2026-12-04 — 10,000 generated database files,
seed `0x6A10`, fed to the passwd, group and shadow parsers in the debug, UBSan and
default builds (90 s limit per build); 30,000 parser calls in total, no crash, trap or
timeout. Report in `build/reports/userdb-fuzz-*.txt`.
**Stage 6 #3:** `make slopuser-test-run` PASS 2026-12-05 — add/delete users and
groups, lock/unlock, PBKDF2 password set, duplicate names/UIDs/GIDs (including a
second uid/gid 0), root and primary-group deletion refusal, a held `flock` (a second
writer blocked until release), modes 0644/0644/0600, the 0600 lock file, a read-only
database failure with no partial entry, exact 4 KiB line acceptance and over-4 KiB
rejection, and best-effort rollback after an injected `ENOSPC` on each of the three
writes for both add and delete. The production binary's non-root refusal checks the
exact diagnostic. `make libc-test-run` PASS 2026-12-05 also covers the exact 4 KiB
parser boundary and the 256/257-group list limit. `make check` PASS 2026-12-05
(host suites; the QEMU runner skipped its cases because
`/boot/vmlinuz-linux-zen` is absent on this host), and `make analyze` PASS
2026-12-05 (136 sources). Rollback cannot repair a process kill or power loss between the
three renames, or a rollback write that itself fails; the home directory is not
removed (D-051).
**Stage 6 #4:** `make slopinit-test-run` PASS 2026-12-05 (117 checks include `user`/
`group` parsing, `getpwnam`/`getgrnam` resolution, the passwd home/shell fields, missing
and duplicate accounts, invalid names and the group-without-user rule); `make
slopinit-initramfs-test` PASS 2026-12-05 (104 checks include mode 0644 `/etc/passwd` and
`/etc/group`, the fixed test accounts and the mode 0600 root-only fixture); `make
run-tests KERNEL=/usr/lib/modules/7.3.6-zen1-2-zen/vmlinuz` PASS 2026-12-05 — all fifteen
suites, including `run-test-slopinit`, whose service runs as uid 1000 with gid 1002 and
supplementary group 1001, gets `HOME`/`USER`/`LOGNAME`/`SHELL` from the passwd entry,
cannot read the root-only file or regain root, and whose missing-user, missing-group and
256-group `initgroups` failure units fail without ending PID 1. The Stage 6 #9 service
runs as alice (uid 1000) on the ext4 root. Reports in `build/reports/`.
**Stage 6 #5a:** `make slopcrypto-test-run` PASS 2026-12-04 — SHA-256 (empty, `abc`,
two-block and one-million-`a` vectors), HMAC-SHA256 (RFC 4231 cases 1–4 and 6),
PBKDF2-HMAC-SHA256 (RFC 6070-derived SHA-256 vectors, c=1/2/4096, 40-byte output, embedded NUL and error paths),
`getrandom` and the constant-time comparison, in the normal and UBSan-trap builds
(`slopcrypto-test` and `slopcrypto-test-ubsan` pass the ELF audit). `make analyze`
PASS 2026-12-04 (133 sources).
**Stage 6 #5b:** `getty`, `login`, the setuid-root `passwd` and the passwd-backed
`id`/`whoami` are implemented (D-048). `make check` PASS 2026-12-05: 150 analysed
sources, `slopuser-auth-test` 31 hash/lock checks, the scratch-root `passwd` suite in its
regular and UBSan-trap builds, Slopbox 208 checks (regular and UBSan), Slopsh 160 tests,
`sloplog-test` 49 checks (regular and UBSan, including a second ingest writer, `/dev/log`
credentials, rate limiting and persistence), the 55-check login archive, and `repro-check`
comparing ten initramfs archives, the UBSan binaries and both Stage 6 disk images.
`passwd` has an attributed partial independent review (D-059); a full one is still
required before calling it production-ready (D-048). `make run-tests KERNEL=/usr/lib/modules/7.3.6-zen1-2-zen/vmlinuz` PASS
2026-12-05: all fifteen QEMU suites, including the 35-check console-login suite (also in
the UBSan image; unknown/wrong/locked logins, 2-second delay, no password echo, environment,
passwd-backed `id`/`whoami`, `pwd`, terminal, setuid `passwd` cross-user and
old-password refusals, password change, logout, root login, failure journal and clean
poweroff), with no `Kernel panic`.
**Stage 6 #6:** `make libc-test-run` PASS 2026-12-04 (all four host builds, including the
parser syntax, limit, diagnostic and callback-stop tests), `make slopinit-test-run`
PASS 2026-12-04 (including `file:line` unit diagnostics and CRLF units) and
`make config-fuzz` PASS 2026-12-04 — 10,000 generated configuration inputs (seed
`0x6C0F`), parsed in the debug, UBSan-trap and default builds under 90 s each (30,000
parses, no crash, trap or timeout; report in `build/reports/config-fuzz-*.txt`). The
unit parser now uses sloplibc's shared `key = value` parser (D-049). `sloplogd` also
uses it for `/etc/slop/sloplog.conf`; the host suite still checks both a value error and
a syntax error with `file:line`.
**Stage 6 #7:** `make sloplog-test` PASS 2026-12-05 (47 checks: filters, tail, follow,
a malformed managed record, two ingest writers, a daemon restart, truncated-tail
recovery, rotation, `/dev/log` uid/gid and ident sanitization, spoofing, oversized
datagrams, per-uid rate limiting, injected write/fsync failures and config diagnostics);
`journal-test` PASS in the same suite (record format, CRC32C, recovery, rotation,
injected `ENOSPC`/`EIO`). `make journal-fuzz` PASS 2026-12-05: 10,000 generated record
files (seed `0x6A11`, 1,424 valid records decoded) in the debug, UBSan-trap and default
builds, with no crash, trap or timeout (D-058). `run-test-slopinit` PASS 2026-12-05 checks `/dev/log` mode
0666 root:root, the 0600 journal file, a `/dev/log` record's uid/gid, and records that
survive a `sloplogd` restart. `run-test-stage6-system` PASS 2026-12-05 returns a boot-1
record from `sloplog` in boot 2, proving the on-disk journal survives a reboot (D-053).
**Stage 6 #8:** `make slopinit-test-run` PASS 2026-12-05 (117 checks include `type =
notify`, `ready_timeout`, definition equality and the reconciliation plan) and
`make run-test-slopinit KERNEL=/usr/lib/modules/7.3.6-zen1-2-zen/vmlinuz`
PASS 2026-12-05 — readiness and its timeout, the 0600 socket owned by the service,
cross-session readiness rejection, full/named reload, the required-unit failure cascade,
`enable --now`, and the rest of the suite with no kernel panic. The journal query in the
cascade check now reads the last 20 `slopinit` records so the 4 KiB capture cannot hide
the message (D-052).
**Stage 6 #8 (UBSan builds):** implemented 2026-12-05 (D-056). `slopinit-ubsan`,
`slopctl-ubsan`, `sloplogd-ubsan`, `slopbox-ubsan`, `slopuser-ubsan`, `login-ubsan`,
`passwd-ubsan`, `slopuser-test-ubsan` and `passwd-test-ubsan` compile every component
object with `-fsanitize=undefined,float-cast-overflow -fsanitize-trap=all`, link the
UBSan sloplibc and the original `_start` and pass the ELF audit; `ubsan-trap-run` now
scans every `build/bin/*-ubsan` for traps, sanitizer-runtime symbols and a UBSan
sloplibc (and no plain sloplibc/slopcrypto). `make check` PASS 2026-12-05 ran the
Slopbox (208 checks), slopuser, scratch-root passwd and sloplogd (47 checks) suites
against the UBSan builds; reports `build/reports/slopbox-20261205T022730Z-2444538.txt`,
`slopuser-20261205T022812Z-2470576.txt`, `passwd-20261205T022834Z-2474295.txt` and
`sloplog-20261205T022730Z-2443802.txt`. `make repro-check` PASS
`build/reports/repro-20261205T022856Z-2478131.txt` compares every UBSan and journal-fuzz binary between
two clean builds. The UBSan QEMU runs are `run-test-slopinit-ubsan` (144 selftest checks,
log `build/logs/qemu-test-20261205T014405Z-2317214.log`), `run-test-login-ubsan` (35
checks, report `build/reports/login-console-20261205T014426Z-2317487.txt`; it booted the
normal login image, not the UBSan one, see the 2026-12-06 correction under D-056) and
`run-test-stage6-system-ubsan` (33 checks on the ext4 root, report
`build/reports/stage6-system-20261205T014533Z-2318360.txt`); none trapped and none had a
kernel panic. The UBSan build is slower because the dummy PBKDF2 work on a failed login is
instrumented; the UBSan stage6 suite uses 60 s for the failure and 90 s for a login
prompt, while the normal suite keeps 15 s/30 s. (Since D-081 every console suite
bounds one PBKDF2 step by 25 s, 70 s in the UBSan images, from measurements.)
**Stage 6 #9:** `make run-test-stage6-system KERNEL=/usr/lib/modules/7.3.6-zen1-2-zen/vmlinuz
TIMEOUT=180` PASS 2026-12-05 (33 checks; report
`build/reports/stage6-system-20261205T005641Z-2215287.txt`). The image is the real
256 MiB ext4 root on virtio (`build/stage6-root.img`, SHA-256
`e6f1189b11078721d55c020edb27bac0823e247289042ea7c18563c49cc8d4de`), built with a fixed
UUID and hash seed and `SOURCE_DATE_EPOCH=0`; two clean builds are byte-identical.
Since D-080 the image has the ext4 journal and `errors=remount-ro` and carries the
test-only `stage6-crash-writer`; built in the dev container of D-070 on 2026-12-06 its
SHA-256 is `43c60d7e1de83cc069f0bbface320ec5be1bc0e6ad9624bec3cddf38023d9ed4`, and a
second image build from the same binaries was byte-identical (`cmp`). The suite now has
36 checks (the 600,000-iteration hash checks of D-081).
Boot 1 logs in as root, creates bob (uid 1001, gid 1001), sets his password through a
pipe and writes a managed `stage6boot` record. Boot 2 proves the console is a login
prompt (a typed command is a user name and fails), logs in as bob and then as alice,
checks passwd-backed `id`/`whoami`, reads the per-user service's alice identity file,
then logs in as root and returns the boot-1 record with `sloplog -u stage6boot` and the
service record with `sloplog -u userdemo`. Both boots power off cleanly with no kernel
panic. The test-only `stage6-journal-record` writer is audited and in `repro-check`.

**Default development networking (2026-12-06, D-098):** `make run` and
`make run-slopsh` now boot `run-initramfs.cpio` with slopnet, the selected kernel's
virtio modules, and a static IPv4 address, gateway and DNS proxy on QEMU user NAT.
The network is applied before the interactive shell. No host configuration or
inbound port forwarding is added. The plain shell archive remains available for
kernel-independent host checks. On native x86_64 with kernel
`7.3.7-zen1-1-zen`, the live console suite
`make run-test-slopsh RUN_INTERNET_TEST=1` passed all 55 checks under KVM:
`www.kernel.org` resolved to `146.75.117.55`, ICMP received 3/3 replies, and TCP
port 443 connected (no TLS test). Report:
`build/reports/slopsh-console-20261206T211232Z-170183.txt`.
The standard console suite passed all 52 checks under TCG (16.58 s), including
boot network configuration and gateway echo. The fake-QEMU `run-network-test`
passed for both aliases (it failed before the wiring change), and
`console-image-test` passed all 4 cases. External DNS was blocked in the tool
sandbox; the live test above was run outside it.

Validation on this tree outside the tool sandbox: `make run-tests` exited 0,
all 21 QEMU suites PASS under KVM, including the default network console,
static/DHCP networking and all UBSan images
(`build/make-run-tests-network-unrestricted.log`). `make check` was attempted
and `make -k -j4 check` completed all its prerequisites: every test target PASS,
including the ELF audits (51 self-test cases), 189 C sources and 6 Rust crates
in static analysis, and byte-identical reproducibility builds. The aggregate
check remains FAIL solely because `check-env` requires Rust 1.96.0 and this
host has Rust 1.99.1; no version check was weakened and no toolchain installed
(`build/make-check-network-unrestricted.log`). Initial sandboxed runs also
failed local socket/netlink/group-permission tests; those passed in the
unrestricted run. Results built with 1.99.1 do not certify the pinned toolchain.

**Rust minimum version (2026-12-06, D-099):** at the owner's request,
`RUST_VERSION=1.96.0` is now the minimum stable compiler release rather than an
exact pin. `check-env` compares versions numerically, checks Clippy against the
selected compiler's release series, and retains the target rlib checks. CI still
installs 1.96.0 to exercise the lower bound. `make rust-version-test` passes all
11 cases, including 1.96.0, 1.96.1, 1.99.1, 1.100.0 and rejection of older,
malformed/prerelease versions and mismatched Clippy; the suite failed before the
change on 1.96.1. `make -j4 check` PASS with Rust 1.99.1 outside the tool sandbox
(`build/make-check-rust-minimum.log`): all host suites, dependency audit self-tests,
189 C sources and 6 Rust crates in static analysis, and byte-identical
reproducibility builds. This resolves the version-only aggregate failure recorded
in the development networking entry above. No runtime or QEMU path changed in this
follow-up, so QEMU suites were not rerun here.

**Networking PR presentation (2026-12-06):** a fresh `make run` recording
resolved `www.kernel.org`, received 5/5 ICMP echo replies from `146.75.117.55`,
and powered off cleanly with `slopctl poweroff`. Its real-time presentation
is a GIF (1440×900, 8 fps), as requested by the owner; it is now presented in a
PR comment rather than tracked in the proposed source tree. The presentation was visually inspected and its duration/frame count checked.
No runtime code changed for this recording. Before publication the two unpublished
decisions were renumbered D-098/D-099 because remote main has allocated D-088/D-089.

**Networking PR integration (2026-12-06):** the presentation branch
`codex/make-run-internet-demo` incorporates current main `942972b`, preserving
the new SPAM test targets, handoff and decision records. Rust 1.99's new
constant-chunk Clippy lint initially rejected the SPAM hex decoder and gzip
fixture decoder; both use fixed-size array chunks now, with no warning suppression.
`make clippy` PASS (12 crates). On the combined final code tree,
`make -j4 check` PASS (`build/pr-make-check-ready.log`), including 2,987 SPAM unit
checks, 1,113 codec checks, 1,071 package checks, ELF audits, analysis of 190 C
sources and 12 Rust crates, and reproducibility. `make run-tests` exited 0 with
all 22 QEMU suites PASS under KVM (`build/pr-run-tests-final.log`), including
52 default network-console checks and the new SPAM core suite. Both commands ran
outside the tool sandbox with Rust 1.99.1 and kernel 7.3.7-zen1-1-zen. The GIF
has 177 frames, 22.13 s duration and 711,714 bytes; it was decoded and visually
inspected.
[PR #113](https://github.com/Slopinux/slopinux/pull/113) is open against `main`
with its GIF presentation moved to a PR comment at the owner's request. The GIF
was checked in a browser before moving it: it loads at 1440×900. Local validation is complete; CI results
are separate from the local evidence above. GIF replacement files were staged before the final host check because
its tracked-tree copy otherwise tries to copy deleted tracked media files.

**PR presentation cleanup (2026-12-06):** removed the raw terminal recording
at the owner's request, along with its documentation references and PR-description
link. The animated GIF is retained unchanged. This affects presentation files only;
checked the diff and remaining references, without rerunning runtime tests.

**PR #113 review fixes (2026-12-06, D-100):** all three findings in
[the requested review](https://github.com/Slopinux/slopinux/pull/113#pullrequestreview-6213448103)
are implemented: a content-based host selection stamp invalidates driver staging
and images when the kernel path/release or selected module directory changes;
`modules.builtin` permits fully built-in drivers and an empty load order; requested
`virtio_pci` and `virtio_net` bring in their modular dependencies. Missing drivers
and dependency cycles still fail. All three original regression cases failed on
the previous code; the old packager's rejection of built-in virtio_net was also
reproduced directly. The new `kernel-module-test` passes 7 cases that build and
extract real run archives, including older-kernel and symlink switches, mixed
built-ins, modular PCI dependencies, empty load orders and stale-module removal.
The synthetic modules are never loaded or booted.
`make -j4 check` PASS (`build/pr113-review-check.log`), including all 7 new cases,
ELF audits, 190 C sources/12 Rust crates analysed and reproducibility.
`make run-tests` exited 0: all 22 suites PASS under KVM, including 52 default
network-console checks and both network suites (`build/pr113-review-qemu.log`),
with the actual 7.3.7-zen1-1-zen kernel and Rust 1.99.1. That kernel has built-in
virtio PCI transport and modular virtio_net; alternative configurations are tested
by the archive fixtures rather than claimed as additional guest boots.

**GIF location (owner request, 2026-12-06):** the GIF is displayed only in
[this PR comment](https://github.com/Slopinux/slopinux/pull/113#issuecomment-7465874224),
with the description linking to it. No presentation media remain in the proposed
source tree or PR file diff. The comment serves the already-pushed copy from
commit `5edc0bd`; shared history was not rewritten. This final presentation-only
cleanup was checked with the diff and source references; runtime tests above cover
the final code, and were not repeated solely for deleting the GIF.

**PR #113 re-review follow-up (2026-12-06, D-100 addendum):** the reviewer
[approved the three earlier fixes](https://github.com/Slopinux/slopinux/pull/113#pullrequestreview-6213536998)
at `9451135` and reported stale archives after an in-place module replacement
within the same kernel release. Selection tracking now fingerprints every chosen
module source, including transitive dependencies, plus modules.dep and
modules.builtin. Preserved timestamps no longer hide input changes; identical
content leaves the stamp and archive unchanged. Fingerprinting uses the existing
host-only Python hashlib and no data from the stamp enters a runtime image.
Three new test methods failed four assertions before the fix (direct module,
transitive module and both metadata updates), then all 10 archive tests passed
(`build/pr113-incremental-before.log`, `build/pr113-incremental-after.log`).
`make -j4 check` PASS (`build/pr113-incremental-check.log`), including all 10 cases,
ELF audits, static analysis of 190 C sources/12 Rust crates and reproducibility.
`make run-tests` exited 0 with all 22 QEMU suites PASS under KVM
(`build/pr113-incremental-qemu.log`), kernel 7.3.7-zen1-1-zen, Rust 1.99.1.
The alternative input updates are tested only on private build fixtures; no host
kernel module or dependency metadata was modified or loaded.

## In progress

| Agent / model | Since | Task |
|---|---|---|

## Components

States: PLANNED → IMPLEMENTED → COMPILED → UNIT-TESTED → INTEGRATION-TESTED → SYSTEM-TESTED → STABLE

| Component | State | Implemented | Missing | Builds | Tests | Known problems | Next task |
|---|---|---|---|---|---|---|---|
| build system | UNIT-TESTED | `Makefile` (`all`, `check`, `check-env`, `slophello-test`, `libc-test-run`, `libc-test-debug`, `malloc-debug`, `malloc-debug-run`, `libc-test-ubsan`, `libc-test-ubsan-debug`, `malloc-debug-ubsan`, `ubsan-trap`, `ubsan-trap-run`, `ubsan-components`, `slopinit-ubsan`, `slopctl-ubsan`, `sloplogd-ubsan`, `slopbox-ubsan`, `slopuser-ubsan`, `slopuser-test-ubsan`, `login-ubsan`, `passwd-ubsan`, `passwd-test-ubsan`, `libc-test-ubsan-initramfs`, `run-test-libc-ubsan`, `run-qemu-test`, `math-consts-check`, `analyze`, `analyze-test`, `mkcpio-test`, `initramfs-deps-test`, `hostcaps-test`, `slopinit`, `slopctl`, `sloplogd`, `sloplog`, `journal-test`, `ratelimit-test`, `journal-fuzz`, `journal-fuzz-run`, `slopinit-test`, `slopinit-selftest`, `slopinit-test-service`, `logfwd-test`, `logfwd-test-run`, `slopbox`, `slopbox-test`, `slopbox-guard-test`, `slopbox-ps-race-test`, `slopgfx`, `slopgfx-ubsan`, `slopgfx-test-run`, `slopgfx-test-ubsan-run`, `slopsh`, `slopsh-test`, `slopsh-bench`, `userdb-fuzz`, `config-fuzz`, `slopcrypto-test`, `slopcrypto-test-ubsan`, `slopcrypto-test-run`, `slopuser`, `slopuser-test`, `slopuser-test-run`, `getty`, `login`, `passwd`, `passwd-test`, `slopuser-auth-test`, `slopuser-auth-test-run`, `passwd-test-run`, `login-initramfs[-test]`, `vga-initramfs`, `vga-login-initramfs[-test]`, `gfx-initramfs`, `slopinit-initramfs[-test]`, `slopinit-reboot/sigterm/sigint-initramfs`, `slopinit-nolog-initramfs`, `slopsh-initramfs`, `slopinit-test-run`, `sloplog-test`, `sloplog-test-ubsan`, `slopbox-test-ubsan`, `slopuser-test-ubsan-run`, `passwd-test-ubsan-run`, `stage6-disk-test`, `stage6-disk-image`, `run-test-stage6-disk`, `stage6-journal-record`, `stage6-crash-writer`, `run-test-stage6-crash`, `stage6-root-image`, `stage6-root-image-ubsan`, `slopcc`, `slopcc-test`, `slopcc-diff`, `slopcc-fuzz`, `slopcc-parse-test`, `slopcc-parse`, `slopcc-parse-fuzz`, `slopinit-ubsan-initramfs`, `login-ubsan-initramfs`, `run-test-stage6-system`, `run-test-slopinit-ubsan`, `run-test-login-ubsan`, `run-test-stage6-system-ubsan`, `initramfs`, `libc-test-initramfs`, `run`, `run-vga`, `run-vga-login`, `run-gfx`, `run-login`, `run-login-ubsan`, `console-image-test`, `run-slophello`, `run-slopsh`, `run-test`, `run-test-libc`, `run-test-slopinit[-reboot\|-sigterm\|-sigint\|-nolog]`, `run-test-slopsh`, `run-test-vga`, `run-test-vga-shell`, `run-test-gfx`, `run-test-login`, `run-tests`, `repro-check`, `clean`; Stage 9: `slopnet`, `slopnet-test`, `slopnet-parser-test`, `slopnet-unit`, `slopnet-fuzz`, `slopnet-initramfs`, `slopnet-dhcp-initramfs`, `run-test-slopnet`, `run-test-slopnet-dhcp`), `scripts/kernel-module.py` (D-071), `scripts/qemu-accel.sh` (KVM or TCG per boot, D-081), `scripts/check-env.sh`, `scripts/build-step.sh` logging, per-suite reports | image/ISO targets (Stage 10) | n/a | ok 2026-12-05 (`make check`; both Stage 6 disk images, ten initramfs archives, every UBSan component binary and every test binary compared and reproduced; the journal fuzz corpus passes in three builds; three UBSan QEMU suites PASS; missing-tool paths exit 1); 2026-12-10: `slopinit-test-run` 162 checks, `slopgfx-test-run` 71 checks (normal and UBSan), `run-qemu-test` 29 cases, `console-image-test` 6 cases, `vga-login-initramfs-test` 57 checks, `run-test-vga` 11 checks, `run-test-vga-shell` 8 checks and `run-test-gfx` 38 checks PASS | kernel default is Arch `linux-zen` specific (`KERNEL=` elsewhere, D-010) | keep audit coverage |
| Stage 6 root image | SYSTEM-TESTED | `scripts/make-stage6-root-image.sh`, `scripts/make-disk-image.sh --tree`, `config/slop/services-stage6`, `config/slop/stage6-overlay`, `tests/stage6/journal-record.c`, `tests/stage6/crash-writer.c`; 256 MiB ext4 with the ext4 journal and `errors=remount-ro` (D-080) on virtio with slopinit, slopuser, getty/login, sloplogd, Slopbox/Slopsh, alice/root fixtures and a per-user service | larger root, independent review, a Slopinux `fsck` (none: the kernel's journal replay is the only repair, D-080) | ok 2026-12-05 (ELF audits; fixed UUID/hash seed and `SOURCE_DATE_EPOCH=0`; reproducible); journaled image and `stage6-crash-writer` ok 2026-12-06 in the dev container (ELF audit 7/7, two image builds identical) | `run-test-stage6-system` 33 checks PASS 2026-12-05 across two boots, and the same suite PASS with the UBSan image; `repro-check` compares the normal image byte for byte; `run-test-stage6-crash` (D-080) 93 checks PASS 2026-12-06 in the dev container under TCG: three SIGKILLs mid-write, every next boot replayed the journal and kept every acknowledged record (96, 1,792 and 5,680); on x86_64 with KVM (CI runs 47644461746 and 47646208347, 2026-12-06) the crash suite (93), the 36-check two-boot suite and its UBSan build PASS | fixture passwords/salts are public test data; the image is a test system, not a deployment recipe | Stage 7; an independent review of the setuid tools |
| ELF audit | UNIT-TESTED | `scripts/elf-audit.py` (seven checks of ARCHITECTURE.md §4.1; check 7 and `--rust-sysroot` added by Stage 8 #1, D-065), wired into `make`; audits slophello, libc-test, libc-test-debug, libc-test-ubsan, libc-test-ubsan-debug, malloc-debug, malloc-debug-ubsan, ubsan-trap, slopinit, slopctl, sloplogd, sloplog, journal-test, slopbox, slopbox-guard-test, slopbox-ps-race-test, slopgfx, slopgfx-ubsan, slopgfx-test, slopgfx-test-ubsan, slopsh, slopsh-fault-test, slopuser, slopuser-test, getty, login, passwd, passwd-test, slopuser-auth-test, slopcrypto-test, slopcrypto-test-ubsan, logfwd-test, slopinit-test, slopinit-selftest, slopinit-test-service, slopnet, slopnet-parser-test, resolv-test, stage6-disk-test, stage6-journal-record, stage6-crash-writer, journal-fuzz, journal-fuzz-debug, journal-fuzz-ubsan, slopinit-ubsan, slopctl-ubsan, sloplogd-ubsan, slopbox-ubsan, slopuser-ubsan, slopuser-test-ubsan, login-ubsan, passwd-ubsan, passwd-test-ubsan, rust-test, spam, spam-unit, spam-fuzz, spam-codec, spam-package, spam-core-fixture, spam-fault, spam-core-selftest, the C probe and the Rust probe; self-tests in `scripts/tests/` | — | n/a | ok 2026-12-05 (51 audit runs plus parser unit tests, including the Rust cases (std linked dynamically and statically, runtime rlib placement, look-alike/symlink/fake-sysroot paths) and check 7 (foreign, unlisted and file-local helpers, two-line map entries, a probe without `memcpy` must not link); including the two Stage 6 test binaries; dynamic, static-CRT/libgcc, missing/unreadable/no-LOAD map, dotted/double-slash, unrecognised/malformed LOAD, relocation and hex-size cases rejected) | linker scripts are outside the map check | audit every new binary |
| sloplibc | UNIT-TESTED | x86_64 `_start` (argc/argv/envp), C startup (environ, auxv, `main(argc, argv, envp)`), raw syscall entry and range check, `write`, `getpid` (`pid_t`), `_exit`, `slop_reboot`, `brk`; `access`; process control (`fork` `execve` `waitpid` `wait4` `dup2` `pipe` `pipe2` `setsid` `setpgid` `getpgrp`), signals (`sigemptyset` `sigfillset` `sigaddset` `sigdelset` `sigismember` `sigprocmask` `signalfd` `kill`, `sigaction` for SIG_DFL/SIG_IGN only, D-030), terminals (`tcgetattr` `tcsetattr` `tcgetpgrp` `tcsetpgrp`), `times`; filesystem (`chdir` `getcwd` `mkdir` `rmdir` `mknod` `chmod` `chown` `rename` `link` `symlink` `readlink` `utimensat` `umask` `sync` `mount` `umount2` `statfs` `fstatfs` `ftruncate`), `getuid`/`getgid`/`geteuid`/`getegid`, the `setuid`/`setgid`/`setreuid`/`setregid`/`setresuid`/`setresgid` family with `seteuid`/`setegid`, `getgroups`/`setgroups`/`initgroups`, `ioctl`/`isatty` (`sys/ioctl.h`, Stage 6 #2b), `uname`, `klogctl`, Unix sockets and `poll`, `setsockopt`/`getsockopt`/`recvmsg` with `SO_PASSCRED`, `SO_PEERCRED`, `SCM_CREDENTIALS` and `struct ucred` (Stage 6 #7/#8), `opendir`/`readdir`/`closedir`; user/group/shadow database (`getpwnam` `getpwuid` `getgrnam` `getgrgid` `getspnam`, bounded `/etc/passwd` `/etc/group` `/etc/shadow` parsers, headers `pwd.h` `grp.h` `shadow.h`, Stage 6 #2a, parser limits D-047); shared `key = value` configuration parser (`slopconfig.h`, bounded file/line, `file:line` diagnostics, Stage 6 #6, D-049); file wrappers (`open` `read` `close` `lseek` `unlink` `stat` `fstat` `lstat`); stdio streams and the printf family (integers, strings, pointers, exact floating point; D-015) with flush after `main`; environment (`getenv` `setenv` `unsetenv`), `exit`/`atexit`/`abort`, exact maths basics and integer arithmetic, transcendental maths in `float`/`double`/`long double` with error below 1 ulp (`exp exp2 expm1 log log2 log10 log1p pow sin cos tan asin acos atan atan2 sinh cosh tanh hypot cbrt` and the exact helpers `frexp ldexp scalbn modf`; D-018), `<time.h>` with time zones (POSIX TZ strings and TZif files; D-016); `memcpy`/`memmove`/`memset`/`memcmp`/`bcmp`/`memchr`; string functions (`strlen` `strcpy` `strncpy` `strcmp` `strncmp` `strcat` `strchr` `strrchr` `strstr` `strtok` `strtok_r` `strdup` `strerror`); `<ctype.h>` (C locale, D-014); `malloc`/`calloc`/`realloc`/`free` (brk, first-fit, coalescing) with an opt-in debug mode (canaries from the requested size, poison, double-free/realloc-freed detection); `errno` with the values these functions report; `stddef`/`stdarg`/`errno`/`stdlib`/`string`/`ctype`/`stdio`/`fcntl`/`unistd`/`math`/`time`/`signal`/`poll`/`dirent`/`sys/types`/`sys/stat`/`sys/reboot`/`sys/wait`/`sys/signalfd`/`sys/socket`/`sys/un`/`sys/mount`/`sys/utsname`/`sys/statfs`/`sys/klog`/`sys/ioctl` headers | other C17 maths functions (`erf`, `tgamma`, `asinh`, `fma`, …) and `float`/`long double` variants of the D-016 basics (outside the agreed scope, D-018); `mount`/`umount2` are exercised by slopinit and slopbox in QEMU | ok 2026-12-05 | `libc-test` checks startup/envp/auxv, syscalls, memory functions, string functions, ctype (every value from EOF to 255 against reference lists), file wrappers, user/group/shadow parsers (valid, missing, malformed, over-long, embedded NUL, members and shadow fields; all four host builds and the default/UBSan builds in QEMU), identity syscalls (every set*id family, getresuid/getresgid, forked setuid/setgroups/initgroups, fail-closed initgroups on a missing/untrusted group file, group-list bounds, PTY isatty/TIOCGWINSZ/TIOCSWINSZ/TIOCSCTTY and non-terminal ioctl errors), `ftruncate`, `getsockopt(SO_PEERCRED)`, the shared parser's syntax/limit/diagnostic/callback tests and a 10,000-input configuration fuzz corpus in the debug, UBSan and default builds, a 10,000-file identity-database fuzz corpus in the same three builds, printf formatting (10,561 generated floating-point cases), stdio streams, environment, maths (5,282 generated cases for the D-016 basics; 16,962 for the D-018 functions in all three types), time (gmtime, strftime, localtime and mktime against 24 zones, hostile and fuzzed TZif files) and the heap (split adjacency, odd-size alignment, forced realloc move and shrink, zeroing, ENOMEM including PTRDIFF_MAX and a low RLIMIT_AS, coalescing) on the host and in QEMU; `libc-test-debug` runs the same suite against the debug allocator; `libc-test-ubsan` and `libc-test-ubsan-debug` run it with sloplibc and the tests built with UBSan traps (D-017; default allocator on the host and in QEMU, debug allocator on the host), with no trap hit; `ubsan-trap` proves eight kinds of undefined behaviour trap with SIGILL, plus an overflow inside sloplibc's `abs` (nine probes); `malloc-debug` proves canary overflow (including alignment slack), double free, write-after-free and realloc-after-free detection; `make analyze` covers all C sources and both allocator builds | default build has no canaries (debug mode is opt-in); no thread safety (`strtok`, stdio, the environment, time zones and userdb keep static state); `EINTR` paths untested until signals exist; the error tests' deliberate fd misuse is exempt from three `-fanalyzer` fd checks (`DELIBERATE_FD_MISUSE_BEGIN/END` in `libc-test-file.c`); the D-018 maths functions take about 0.6–1.4 µs per call | add helpers as later components need them |
| sloplibc Rust interface (`sloplibc/rust/`) | SYSTEM-TESTED | crate `sloplibc` (D-065): hand-written C declarations (`ffi`), global allocator over `malloc`/`realloc`/`free` with over-aligned blocks, panic handler (one line, SIGABRT), aborting `rust_eh_personality`/`_Unwind_Resume`, `write_all`, `outln!`/`errln!` returning `Result<(), Errno>`, byte-string `args`, `entry!` | further socket/build declarations as later items need them; #4 added extraction/crypto, #5 stat/dirent, directory, process and identity FFI | ok 2026-12-05 (`rust-test` and the Rust probe pass the ELF audit with `--rust-sysroot`, 7/7 checks) | `rust-test-run` (8 cases: checks, raw-byte arguments, panic/overflow/out-of-memory abort lines at exact source positions, closed stdout exit 1, usage, no host paths), `run-test-rust` as PID 1 in QEMU, Clippy with `undocumented_unsafe_blocks`, `repro-check` | allocation failure in infallible APIs is a panic (abort), by design (D-065) | Stage 8 #2 onward |
| slophello | SYSTEM-TESTED | banner, `--fail` exit variant, PID 1 power-off | — | ok 2026-12-02 | host exact-output/exit test ok; `make run-test` PASS 2026-12-02 | Stage 1 fixture only | replaced by slopinit in Stage 3 |
| slopinit | SYSTEM-TESTED | PID 1 mounts `/proc` `/sys` `/dev` `/run` `/tmp`, opens `/dev/console` for fds 0–2, sets `PATH`/`HOME`/`USER`/`SHELL`/`TERM`/`PWD`, blocks signals and reads them through `signalfd`, reaps children and orphans, with the word `slop.rescue` on the kernel command line runs a root Slopsh on the console before any unit or account file is read and ends whatever it left running when it exits (D-077), names the `FILE:LINE` of a damaged account database when a unit's user or group cannot be resolved (D-077), loads units through sloplibc's shared parser from available/ and enabled/ symlinks (D-049), orders `after`/`requires`, starts `simple`/`oneshot`/`notify` units, restarts per policy with backoff, enforces `start_timeout` (oneshot default 30 s, 0 disables) and `ready_timeout` (notify default 30 s, 1–3600 s; a missed deadline is final, D-052, D-061), abandons a start wait when SIGTERM/SIGINT is pending (D-061), drains every service while waiting, stops process groups with SIGTERM then SIGKILL after `stop_timeout`, forwards stdout/stderr to sloplogd through a bounded non-blocking buffer, serves `/run/slop/control.sock` (`slopctl list/status/start/stop/restart/enable/disable/poweroff/reboot/reload/--now`), hands `console = interactive` units the selected tty as stdin/stdout/stderr and controlling terminal (the active console, or an explicit `tty = ttyN|ttySN`, D-025/D-124), resolves per-unit `user`/`group` names through `getpwnam`/`getgrnam` at load, sets the child's `HOME`/`USER`/`LOGNAME`/`SHELL` from the passwd entry and drops identity with `initgroups`/`setgroups`, `setgid`, `setuid` before `exec` (Stage 6 #4, D-050), stops a running dependent when its required unit fails after boot (D-052), and powers off/reboots on command or SIGTERM/SIGINT | socket activation, targets, cgroups | ok 2026-12-05 (ELF audit) | `slopinit-test` 162 host checks (console/user/group parsing, resolution, missing accounts, duplicate keys, invalid names, `type = notify`, `ready_timeout`, the `tty` key for `tty1`..`tty63`/`ttyS0`..`ttyS3` including invalid and duplicate values, definition equality, the reload plan, the required-unit depth limit and its dependent cascade, `slop_write_all` under short writes); `logfwd-test` 4 checks; QEMU `run-test-vga` PASS 11 checks 2026-12-10 (dual-console image: serial root login, `tty1` login prompt in `/dev/vcs1`, alice login/`id`/`slopbox echo` through QMP `send-key`, screenshot, clean poweroff; D-123/D-124); QEMU `run-test-slopinit` (poweroff), `-reboot`, `-sigterm`, `-sigint`, `-nolog` and `run-test-slopsh` PASS 2026-12-05, including start times out, busy-output drain, restart cancellation, Slopbox smoke, `sloplog -f`, notify readiness/timeout, cross-session rejection, reload, required-unit failure, `enable --now`, the 0600 readiness socket, and service identity/environment checks; `run-test-slopinit-ubsan` PASS 2026-12-05 (144 selftest checks); the Stage 6 #9 ext4 image runs logger, getty and a per-user service PASS 2026-12-05; reports in `build/reports/` | root-only control/journal sockets; no cgroups | Stage 7 |
| slopgfx (display workstream) | INTEGRATION-TESTED | `slopgfx info`/`mode`/`clear`/`image`/`text`/`demo` on `/dev/fb0`, 32 bpp XRGB packing from validated fbdev bitfields, full-screen fill, clipped rectangles, Bresenham lines, bounded P6 PPM decoding (comments, maxval scaling, 16M pixels/64 MiB), centered RGB blits and an original 5x7 bitmap font with clipped text rendering, `KDSETMODE KD_GRAPHICS`/`KD_TEXT` on `/dev/tty0` with SIGINT/SIGTERM restoration (D-123, D-126, D-127, D-128); `gfx-initramfs` loads the booting kernel's `bochs` module with D-071 and `/bin/load-gpu-modules`; `run-gfx`/`run-test-gfx`; sloplibc `mmap`/`munmap` and `ioctl_int` (D-125) | image scaling/alpha, BMP/PNG, DRM/vsync, mouse/GUI, framebuffer terminal | ok 2026-12-10 (ELF audit normal and UBSan) | `slopgfx-test-run` 80 host checks (PPM valid/comments/maxval/truncation/limits, blit/line clipping, font table/metrics/pixels/clipping, hold deadline/signal/failing clock, 10,000 mutated seeds, normal and UBSan); `run-test-gfx` 38 QEMU checks (KVM 12.12 s, TCG 14.31 s against 120 s): bochs module, `/dev/fb0` + `/dev/dri/card0`, info, red QMP screenshot, centered `/etc/slop/test.ppm` red/green/yellow pixels, a centered 94x14 green `SLOP GFX` text screenshot with S/G/X pixels, `mode text` after every hold, a SIGINTed background hold restoring text and exiting 130, clean poweroff; `libc-test` four host builds and `run-test-libc` cover mmap/ioctl_int; `analyze` and `repro-check` PASS | 32 bpp only; root-only fb0; no double buffering/vsync/image scaling/alpha/BMP/PNG; text is printable ASCII only (no Unicode/kerning/wrapping); a SIGKILLed process can leave `KD_GRAPHICS`; SIGINT/SIGTERM restore it | G4 input/GUI; BMP/PNG, image scaling/alpha later |
| sloplog | SYSTEM-TESTED | `sloplogd`: checksummed append-only journal in `/var/log/slop/` with `fsync`, truncated-tail recovery, rotation (`max_file_size` 1 MiB, `keep_files` 4), sequence continuation, up to four root-only ingest clients and the query socket (0600), `/dev/log` datagram socket root:root 0666 with `SO_PASSCRED`/`SCM_CREDENTIALS`, sanitized idents, 4 KiB datagram limit, per-uid token bucket (100/s, burst 200) whose 64-slot table reclaims or evicts slots instead of refusing a new uid (D-078), spoof/oversize/rate/credential counters, root-owned config through the shared parser (D-053); `sloplog`: `-u`, `-i`, `-n`, `-f`, cursor queries; `login` failure records use the fixed service name `login` (D-048) | kernel log capture, structured priorities, independent review | ok 2026-12-05 (ELF audit) | host `sloplog-test` 56 checks in the regular and UBSan builds, plus the rate-limiter unit test `ratelimit-test` in both builds (more than 64 uids, slot reclaim and LRU eviction, steady-sender refill; #69, D-078) (filters, tail, follow, malformed records, a second ingest writer not displacing PID 1, restart, truncated tail, rotation, `/dev/log` credentials/ident/spoofing/oversize/rate, write-failure accounting, config diagnostics, no daemon) plus `journal-test` (record format, CRC32C, recovery, rotation, injected `ENOSPC`/`EIO`); QEMU journal checks in `run-test-slopinit`; the Stage 6 #9 suite returns a boot-1 record after reboot | query responses block the daemon while being written; no kernel log capture | Stage 7 (kernel log capture, priorities) |
| slopbox | INTEGRATION-TESTED | multi-call `slopbox` dispatcher; `ls mkdir rmdir rm cp mv ln readlink stat touch chmod chown echo cat head tail wc printf uname env date id whoami find grep sort ps kill df mount umount dmesg insmod sleep` (`insmod` and `sleep` added in Stage 9, D-071/D-072); command symlinks in the image; libc `getcwd`/`rename`/`link`/`chown`/`getuid`/`getgid`/`uname`/`utimensat`/`strrchr`/`strerror`/`statfs`/`fstatfs`/`klogctl`; passwd/group-backed `id`/`whoami` (Stage 6 #5b) | recursive `cp`, symbolic `chmod`, regex `grep`, `kill` process groups, `mount` fstab/listing, richer `ps` options | ok 2026-12-05 (ELF audit) | host `slopbox-test` 208 checks in the regular and UBSan builds (2026-12-05) plus `slopbox-guard-test` (18 path cases) plus `slopbox-ps-race-test` (deterministic ps exit race, 7 checks), including the PR #16 regressions, the issue #26 regression (empty and all-hidden `ls` directories succeed silently; `ls -a` shows the hidden entry; a missing path still reports its real error) and success/error paths for every new command; QEMU slopinit selftest runs `find`, `grep`, `sort -n`, `ps`, `kill -0`, `df`, a real tmpfs `mount`/`umount` pair and `dmesg`, plus the earlier command smoke checks; the login suite resolves `uid=1000(alice)` and `whoami` -> `alice` | `grep` is fixed-string; a pattern with BRE metacharacters needs `-F`; `sort -n` compares a decimal numeric prefix (no exponent); `ps` prints the kernel `comm`; `df` uses the path as the filesystem name; `dmesg` needs CAP_SYSLOG; `mount`/`umount` host tests cover usage only (QEMU mounts tmpfs) | Stage 7 for the remaining subsets |
| Slopsh | SYSTEM-TESTED (implemented subset) | shared script/prompt parser, quoting and parameters, local/exported variables, command lists, PATH lookup, foreground execution, kernel shebang, language version marker, concurrent text pipes, ordered file and fd redirections, `&&`/`\|\|`, `$(...)` command substitution, pathname expansion (`*` `?` `[...]`, classes), commands spanning lines with a `> ` continuation prompt (Stage 5 #4, D-027), `if`/`while`/`until`/`for`/`case`, `!`, subshells, `{ ...; }`, functions with `return` and `local`, `break`/`continue`, `cd`, here-documents (Stage 5 #5, D-028), `true`, `false`, `test` and `[` (Stage 5 #12, D-029), background lists and `$!`, `wait`, `trap` (EXIT and signals), job control with `jobs`, `fg`, `bg`, Ctrl-C and Ctrl-Z (Stage 5 #6, D-030), `"$@"`/`$*` (Stage 5 #7, D-031); prefix assignments (`x=1 cmd`), `readonly`, `exec` and `command` with `-p`/`-v`/`-V` (Stage 5 #13 PR 1, D-034), `set --` and the variable listing, `shift`, `eval`, `.` and `times` (PR 2, D-035), the `set` options `-abCefhmnuvx`, `-o` names with `ignoreeof`, `nolog`, `pipefail`, `set -o`/`+o` listings, `$-`, `>|` and the same options at invocation (PR 3, D-036), the `${...}` operators `:-` `-` `:=` `=` `:?` `?` `:+` `+` `%` `%%` `#` `##` and `${#x}`, tilde expansion with `~NAME` from `/etc/passwd` (PR 4, D-037), arithmetic `$((...))` on signed 64-bit integers with overflow errors (PR 5, D-038), `read` (`-r`, `-d`), `umask` (octal, symbolic, `-S`), `getopts` and `OPTIND` (PR 6, D-039), and `logout [STATUS]` as an extension synonym for `exit` (Stage 6 #5b, D-048); the interactive prompt from `~/.slopsh.conf` (D-101): left and right templates, `{user}` `{cwd}` `{mark}` `{status}` `{duration}`, status/duration hiding and colours; POSIX table and deviations in docs/slopsh/README.md | rest of Phase 2 and Phase 5 (Stage 5), Phases 3, 4 and 6 (Stage 11); see [docs/slopsh/README.md](slopsh/README.md) and [ROADMAP.md](ROADMAP.md#stage-5--slopsh) | ok 2026-12-07 (ELF audit, reproducibility) | 171 host tests (with the regression tests for the findings of three rounds of 2026-12-04 reviews of #31–#36; third round: `command exec` keeping prefix assignments temporary, a backslash-newline inside a tilde-prefix, Ctrl-C in `read` after a backslash on a byte-at-a-time terminal; second round: comment-only `.` files, a loop condition's status when it unwinds (also `while return 3`), `set -x` lines written with one write (a stress test of 200 traced pipeline stages), tilde expansion across a backslash-newline, `$(($x))` with the lowest 64-bit value, `read` escapes of newline and NUL; first round: `exec` redirections all or nothing, `$?` at the start of a `.` file, `set -e` on a compound command's own redirection, a 100-level budget for nested `${...}`/`$((...))` that ended a stack overflow, tilde only after the first `=`, the lowest 64-bit value in arithmetic variables, `read`'s terminator, `getopts` resets) including `read` (splitting, escapes, continuation, end of file, byte-by-byte input, Ctrl-C at the prompt), `umask` (octal, symbolic, `-S`, a new file's mode), `getopts` (grouped options, arguments, silent mode, `OPTIND` reset) with their errors, the prompt-configuration PTY cases (the shipped root example, left/right status and duration, hiding zero, the 1 s threshold, `NO_COLOR`, invalid settings, a narrow terminal, a long UTF-8 directory and quoted `#`), and the criterion-10 script `posix.sl`, which the QEMU self-test also runs through its `#!` line in all five slopinit images; arithmetic (every operator and base, variables, assignment operators, short-circuiting, nested expansions, 26 error cases including overflow, division by zero, shifts and nesting, `set -u`, in loops, here-documents, `case` and operator words; also run once on a UBSan-trap build of Slopsh with no trap); also every `${...}` operator with and without `:` (only the needed word expanded, words with blanks, quotes, newlines and `}`), assignments and errors through them (readonly, positional, interactive recovery), lengths and pattern removal (bytes, quoted and expanded pattern parts), `set -u` with operators, operator syntax errors, operators in here-documents and `case`, tilde expansion (assignments, quoting, `HOME` unset, `~NAME`); also every `set` option (the `-e` exemptions, `-u` errors in each kind of word, `-x` trace format and `PS4`, `-C` with `>|` and devices, `-a`, `pipefail`, `-v` and `-n` scripts), the option listings read back, `$-`, invocation options and their errors, a shebang option, and on a pseudo-terminal `set +m`/`-m`, `set -b`, `ignoreeof`, `-n`, `-u` and `-e`; also `set` operands and the listing read back, `shift`, `eval` (joining, `break` and `exit` through it, syntax errors ending a script), `.` (PATH search, `return`, nesting, syntax errors with file positions, unreadable and missing files), `times` format, `eval`/`.` nesting under a 1 MiB stack and interactive recovery from their syntax errors, prefix assignments for programs, functions, regular and special builtins and with no command name, readonly variables (listing read back, every refusal, assignment errors ending a script, interactive recovery), `exec` with and without a command (126/127, kept descriptors, failed exec restoring descriptors and the signal mask on a pseudo-terminal), `command` and its `-v`/`-V`/`-p` errors, and malformed pipe/redirection input, injected close/restore failures, and success and error paths for globbing, substitution, `&&`/`\|\|`, multiline input, every compound command, functions, `local`, `cd`, here-documents and every `test`/`[` operator and usage error, background lists, `wait`, `jobs`, traps (EXIT, ignore, reset, listing, errors, `trap '' CHLD`, a CHLD action with a command, a job ending during a CHLD action), the 1,024-job limit and, on a pseudo-terminal, Ctrl-C, Ctrl-Z, `fg`, `bg`, job specs and terminal modes, plus nesting limits and deep recursion through nested bodies under a 1 MiB stack; all five slopinit QEMU suites run Slopsh and Slopbox together, including a two-line glob/substitution/`&&` command and a multi-line function with `local`, `cd`, `for`, `case`, a subshell and a here-document, and `test` device, directory and root permission checks; `run-test-slopsh` types into an interactive prompt on the QEMU console, including a two-line command, Ctrl-C at the prompt and on `cat`, an INT trap, `cat &`, `jobs`, `fg` and Ctrl-Z | 256 words and redirections per simple command; user fds 0–9; no backquotes (full list in docs/slopsh/README.md, "Deviations from POSIX"); `set -o vi` waits for the line editor, `-h` and `nolog` have no effect, `PS4` is not expanded, and `set -u` errors in a program's own redirections fail only that command (D-036); `export` of an unset readonly name is an error (D-034); `.` takes one operand (D-035); physical `cd` only; no `kill` builtin or job listing in subshells (D-030); no field splitting (by design, D-027) or structured pipes; `test` takes at most four arguments (no `-a`/`-o`) and checks `-r`/`-w`/`-x` with the real IDs (D-029) | Stage 7 (bugs and known issues, D-032) |
| Slopsh editor (Stage 5 #8/#9, prompt D-101) | SYSTEM-TESTED | inline and multiline editing, searchable session history and private bounded snapshots, `PATH` and file completion, `TERM=dumb` fallback (D-040); lexical highlighting, explicit history-suggestion acceptance and `$HOME/.slopsh.conf` (D-042); UTF-8 letters shown and edited whole, NUL keystrokes ignored, only the visible suggestion accepted, unusable config reported (D-044); the same config now sets the left/right prompt, status and duration rules and colours (D-101), with SGR sequences and UTF-8 names measured in cells | — | ok 2026-12-07 (`make slopsh-test` 171 tests and its UBSan build; ELF audit; `build/bin/slopsh` byte-identical across two clean builds) | PTY editor cases in both host suites; new cases cover the shipped root example, left/right status and duration, `nonzero`/`always`/`never`, the 1 s threshold, `NO_COLOR`, invalid and untrusted config, a narrow terminal, a long UTF-8 directory and a quoted `#`; serial history recall, multiline and job-control checks in QEMU (`run-test-slopsh` PASS 49 checks) | only narrow Latin/Greek/Cyrillic/currency UTF-8 is shown as text (others `\xNN`); prompt values are limited to the real width and 200/120 cells and 2,048/1,024 bytes; the right prompt is hidden on a narrow terminal; no `PS1`/`PS2` or startup scripts (D-101); literal-word completion and lexical colouring; see [editing reference](slopsh/README.md#interactive-editing-and-history) | Stage 5 #11 |
| Slopsh UBSan and lexer/parser suite (Stage 5 #10) | UNIT-TESTED | `slopsh-ubsan`, `slopsh-test-ubsan`, `slopsh-fuzz` (D-041) | — | ok 2026-12-04 (ELF audits) | 149 host tests including instrumented fault injection; 12,288 generated syntax-only inputs (12,122 distinct, seed `0x5a10`) in 5.08 s, plus line/word limits and NUL checks; scratch checks confirmed the runner rejects SIGILL, SIGSEGV and expiry of the per-input timeout | — | keep both test targets in `make check` |
| SPAM (`spam`) | SYSTEM-TESTED (local subset; #7 and #8 by targeted local suites, full CI pending) | library/CLI (D-064, D-067, D-096, D-097, D-089, D-090, D-092, D-093), signed packages, gzip, local dependency transactions, atomic generations, reasons/protection, deps/rdeps/graph, autoremove, ownership and verification, several versions per name with aliases, use/current/versions, pin/unpin, user and system scopes, named profiles (`profile list/create/remove`, `--profile`), `~/.local/bin` links, system profile on the login `PATH`; HTTP/1.1 download library (redirects, mirrors, resume, parallel transfers) | work items #9, #10 command integration, #11–#14 | ok 2026-12-06 (#6: audits, Clippy, clean-build reproducibility; #7: build and Clippy of the SPAM crates locally) | #8 merged with #7's alias trees (test VM, 2026-12-07): unit 3,230 and core 7,440 commands as `slop` and as root; sixteen fuzz families × 12,000 PASS (binaries; runners over their emulated limits); core QEMU 198 checks PASS. Before the merge, #8 with the PR #110 review fixes: unit 3,197 and core 4,456 commands as `slop` and as root (no SKIPs); fifteen fuzz families × 12,000 PASS; core QEMU 171 checks PASS. Earlier, #8 local on the tree merged with #106 `4cf2e8e` (contains `main`): unit 3,166 (as `slop` and as root); fifteen fuzz families × 12,000 PASS; core 3,506 commands as `slop`, 3,084 as root with two explicit SKIPs; core QEMU 112 checks PASS (system scope as root, uid 1000 through the login `PATH`). #7 local: unit 3,040; core 2,485 commands; core QEMU 60 checks PASS. #6: codec 1,113; extraction 1,071; all 20 QEMU suites PASS. HTTP library validation on the PR head is recorded above | bounded in-memory parsing/search; no repositories; old objects/generations, removed profiles and interrupted profile creations retained (cleanup #12); profile listing fails above 32,768 directory entries | #9 part 2: repository integration |
| slopcrypto | UNIT-TESTED | SHA-256, HMAC-SHA256, PBKDF2-HMAC-SHA256, `getrandom`, constant-time comparison (Stage 6 #5a), public streaming SHA-256 (D-096); SHA-512 and Ed25519 key derivation, signing and strict verification (Stage 8 #2, D-066: cofactorless, rejects S >= L, non-canonical encodings and small-order keys and R); TLS 1.3 primitives (Stage 8 #13 part 1, D-094): SHA-384, HKDF-SHA256, ChaCha20-Poly1305 and AES-128-GCM seal/open (tag checked before decryption, zeroed output on failure), X25519 refusing all-zero secrets (EBADMSG); public-key primitives (Stage 8 #13 part 2, D-110): P-256 key pairs and ECDH (EBADMSG for bad peer keys, zeroed output), ECDSA P-256/SHA-256 and P-384/SHA-384 verification, RSA PKCS#1 v1.5 and PSS verification (2,048–4,096 bits, e = 65537) on a bounded Montgomery bignum; `slopcrypto-test` and its UBSan-trap build pass the ELF audit | P-384 ECDH, signing, RSA outside the D-110 policy (by design) | ok 2026-12-06 (ELF audits) | `slopcrypto-test` vectors: FIPS 180-4 SHA-256 (empty, abc, two-block, one-million-a), RFC 4231 HMAC cases 1-4/6 with the official case 4 message, RFC 7914 §11 PBKDF2-HMAC-SHA256 (c=1 and c=80000, dkLen=64), hashlib-computed PBKDF2 c=1/2/4096 and empty-salt, 40-byte and embedded-NUL outputs, error paths, getrandom and constant-time compare; FIPS 180-4 SHA-512 examples and padding boundaries; RFC 8032 §7.1 Ed25519 vectors (TEST 1, 2, 3, 1024, SHA(abc)), 64 OpenSSL cross-check vectors and the rejection cases of D-066; streaming SHA-512 in 1-, 63-, 127-, 129- and 1000-byte chunks; the curve constants against their definitions; signing into an overlapping buffer; the abort on an over-long reduction input; a disassembly check that the field select is branch-free and the scalar multiplication branches only on its loop; normal and UBSan-trap builds (0.16 s / 0.28 s); `make analyze` clean; report in `build/reports/slopcrypto-*.txt`; TLS primitives (D-094): the published vectors of FIPS 180-4, RFC 5869, RFC 8439, FIPS 197, the GCM specification and RFC 7748 (5.2 to 1,000 iterations, 6.1), OpenSSL/hashlib cross-checks (`tls-cases.h`, HKDF from OpenSSL's own HKDF), AEAD single-bit rejections, small-order X25519 values, streaming/round-trip/limit/overlap checks, untouched buffers after EINVAL, branch and call checks of 25 functions (ladder, scalar multiplication, field functions, S-box and helpers, AES encryption, GHASH, Poly1305 final, D-094); informational AEAD throughput lines; public-key primitives (D-110): RFC 5903 8.1/8.2 and RFC 6979 A.2.5/A.2.6 vectors, OpenSSL and exact-integer-model cross-checks (`pubkey-cases.h`) with the failure reason of every negative case, single-bit changes of signatures, messages and keys, the group law, and the ECDH path in the branch table; local VM run only so far, `make check` in CI | not independently reviewed; PBKDF2 reuses the HMAC key state (D-060: 600,000 iterations 0.23 s on the host) and `slop_wipe` clears key material; Ed25519 and TLS-primitive timing independence is by construction (no secret-dependent branch or index) and branch-checked in the disassembly for the listed functions only, not measured (D-094 "Not guaranteed"); table-free AES-128-GCM is slow (about 6 MB/s, D-094); the P-256 ECDH path is constant time by construction only (D-110), ECDSA/RSA verification are not constant time (public data); the generic limb loops are slow (about 8 ms per P-384 verification under TCG) | `sloptls/` (Stage 8 #13 part 3) |
| slopnet | SYSTEM-TESTED | `slopnet link`/`addr`/`route` over rtnetlink (IPv4 and IPv6), `up` (boot configuration from `/etc/slop/slopnet/IFACE.conf`, D-072), `ping` (ICMP/ICMPv6, ping or raw socket), `connect` (TCP over every address, sloplibc `slop_tcp_connect`), `lookup` (sloplibc `slop_resolve`: `/etc/hosts`, then DNS A/AAAA over UDP with retries and TCP fallback, D-073, D-074), `check`, `dhcp` (DHCPv4 client: select, request, renew, rebind, expiry, NAK; D-073); bounds-checked cursor parsers for netlink and DHCP (the cursor and the DNS parser are in sloplibc, D-069, D-074); interface files parsed by the shared configuration parser (D-049); `network` and `dhcp` units in the test images; reference in [docs/slopnet/README.md](slopnet/README.md) | IPv6 autoconfiguration of our own, DHCPv6, search domains, EDNS, DNSSEC, DHCP INIT-REBOOT/DECLINE/relays, firewall, network-listening services (out of Stage 9 scope) | ok 2026-12-05 (ELF audit, reproducibility) | 2026-12-05 after merging `main` (Stage 8 #1), emulated setup of D-070: `slopnet-test` 136 host checks (every subcommand's success, usage-error and failure paths, the `lookup` command line against a scripted DNS server, the shared parser's limits); `slopnet-unit` 85 hand-made netlink/DHCP cases including the DHCP client on a simulated clock, with UBSan traps; `slopnet-fuzz` 12,000 inputs per parser (24,000 checks; 6,562 netlink and 3,862 DHCP inputs rejected, no trap or timeout); the resolver's own suites `resolv-unit` (115 checks), `resolv-fuzz` (12,000 DNS replies, 4,367 malformed) and `resolv-host-test` (72 checks, as an ordinary user); QEMU `run-test-slopnet` 59 guest checks and `run-test-slopnet-dhcp` 28, each including 9 run as `sloptest` (uid 1000): DNS and `/etc/hosts` lookups, two TCP connections, and a refused `addr add`; the host side saw 6 and 4 TCP connections and 13 DNS queries over UDP and TCP; both PASS; 2026-12-05 after the fixes for #84–#88 (D-084): `slopnet-test` 150 checks (with the `resolv.conf` writer cases and the capability guard), `hostcaps-test` 164, `run-test-slopnet` 84 and `run-test-slopnet-dhcp` 47 guest checks (with the `resolv.conf` owner and umask checks), all PASS; 2026-12-06 after #95/#96 (D-086): `slopnet-unit` 94 checks PASS (9 new: the directory the writer syncs) and `slopnet-test`'s writer cases alone 16 PASS (2 new: a name without a directory; a failed directory sync is reported with the new file in place), the QEMU stub moved to `/run/stub/resolve` (not run locally; CI) | built and tested only in the emulated setup of D-070; the network images need the booting kernel's modules (D-071) | Stage 10 |
| slopcc | UNIT-TESTED (preprocessor, parser, semantic analysis, integer, pointer and floating-point code generation) | `slopcc -E [-P] [-I] [-D] [-U] [-o]`: C17 translation phases 1-4 (trigraphs, splices, all pp-tokens, every directive, macros with `#`/`##`/variadics and hide sets, `#if` in intmax/uintmax with overflow checks, `#include` search and guard detection, `#line`, `_Pragma`), the predefined macros Slopinux's headers use, explicit limits and a 256 MiB arena, `-E` output that reads back as the same tokens (D-095); `slopcc --dump-tree`: the C17 parser (phases 5-7, declarations, declarators, typedef and tag scopes, statements, expressions, initializers, constants and string literals) and the GCC syntax the sources use, typed declarations, a syntax tree with resolved names, explicit limits (D-111, [docs/slopcc/README.md](slopcc/README.md) §5); `slopcc -fsyntax-only` and `--dump-types`: semantic analysis — expression types with explicit conversion nodes, exact 128-bit integer constant expressions, SysV/GCC struct, union, bit-field and enum layout, linkage, composite types, tentative definitions, flattened initializers, the constraints of C17 6.5-6.9, functions without a prototype as the C17 text reads and the owner-decided differences from GCC (D-113, docs/slopcc/README.md §9); `slopcc -S` and `--dump-ir`: code generation for integer and pointer code (14d, D-140, docs/slopcc/README.md §10) — a three-address IR and x86-64 AT&T assembly for GNU `as`, static non-PIE, the SysV calling convention for scalars, bit-fields, structures in memory (`rep movsb`, no `memcpy`), every statement and static initializer, `.note.GNU-stack`; floating point (14e, D-143, docs/slopcc/README.md §13) — `float`/`double` in SSE2, `long double` on the x87, every operator and conversion, the SysV floating calling convention, floating static initializers, the floating builtins, floating constant expressions computed exactly (bit-identical to GCC), `__STDC_NO_COMPLEX__`; the rest of the ABI (14f, D-144, docs/slopcc/README.md §14) — variadic definitions and calls, structures and unions passed and returned by value (System V classification, the hidden result pointer), `__int128` everywhere with inline division and floating conversions, the integer builtins (`clz`, `ctz`, `bswap`, the overflow builtins, `memcpy`, `unreachable`, `va_*`) and the `__asm__` subset of the sources; every real source compiles | structures aligned to more than 16 bytes by value, the overflow builtins with `__int128` operands, `__asm__` beyond the sources' subset (14f, D-144) — refused as not supported yet; `-c` until `slopas` (14g); 14g–14n; a NaN with a payload (`__builtin_nan("1")`, not supported yet, 14e); in 14c: format strings at call sites, `aligned` on typedefs/functions/parameters and `packed`/`aligned` on enums and bit-fields (not supported yet); refused by design (strictness, D-095, docs/slopcc/README.md §5, §9): every pragma but `GCC diagnostic` push, pop and ignored (and `#pragma once`), universal character names and `$` in identifiers, wide/multi-character constants in `#if`, implicit `int`, `_Atomic`, `_Complex`, VLAs, `[*]`, the GCC laxities of docs/slopcc/README.md §9; not supported yet (no source uses them): `asm goto`, asm labels, file-scope `__asm__`; `_Thread_local` objects and alignment above 16 (14d, D-140) | ok 2026-12-12 (`make -j12 slopcc` in the x86-64 container, ELF audits of `slopcc`, `slopcc-ubsan`, `slopcc-pp-fuzz`, `slopcc-parse-fuzz`, `slopcc-sema-fuzz`; the run-test programs built by slopcc pass the ELF audit) | local 2026-12-12 in the dev container on the 14d branch after the merge of the final 14c branch: `slopcc-run-test` 16 programs (247 checks), `slopcc-codegen-test` 388 checks, `slopcc-codegen-fuzz` 10,000 programs (and earlier 50,000 with seed 15), `slopcc-codegen-sources` 300 runs (83 compiled, 217 refused by reason, 0 failed), `slopcc-test` 340, `slopcc-parse-test` 398, `slopcc-sema-test` 668 checks, `analyze.sh` over slopcc, all PASS (at `3f436aa5`, after the review's fix round and the final 14c merge `edd17e5d`); local 2026-12-12 in the `slopinux-dev:latest` container on the 14b branch after its `for` static-assertion fix and the second merge of the updated 14a branch: `slopcc-test` 340 checks, `slopcc-diff` 272 runs, `slopcc-fuzz` 12,000 inputs, `slopcc-parse-test` 398 checks, `slopcc-parse` 276 runs (48,620 types checked by GCC), `slopcc-parse-fuzz` 12,000 inputs, all PASS; local 2026-12-12 in the dev container on the 14c branch after its third review round and the merge of the final 14b branch (`738e4bd0`): `slopcc-test` 340 checks, `slopcc-diff` 287 runs, `slopcc-fuzz` 12,000 inputs, `slopcc-parse-test` 398 checks, `slopcc-parse` 291 runs (58,769 types checked by GCC), `slopcc-parse-fuzz` 12,000 inputs, `slopcc-sema-test` 658 checks, `slopcc-sema` 291 runs (6,139 items checked by GCC, 190 wrong and 29 valid programs), `slopcc-sema-diff`, `slopcc-sema-fuzz` 12,000 inputs with a GCC check of 2,000, all PASS; local 2026-12-12 in the dev container on the 14c branch after the merge of the earlier 14b head and the `for` static-assertion and floating-range fixes: `slopcc-test` 330 checks, `slopcc-diff` 287 runs, `slopcc-fuzz` 12,000 inputs, `slopcc-parse-test` 398 checks, `slopcc-parse` 291 runs (58,728 types checked by GCC), `slopcc-parse-fuzz` 12,000 inputs, `slopcc-sema-test` 618 checks, `slopcc-sema` 291 runs (6,138 items checked by GCC, 183 wrong and 25 valid programs), `slopcc-sema-diff`, `slopcc-sema-fuzz` 12,000 inputs with a GCC check of 2,000, all PASS; local 2026-12-12 in the dev container after 14c's second review round: `slopcc-sema-test` 590 checks, `slopcc-sema` 281 runs (5,964 items checked by GCC, 178 wrong and 22 valid programs), `slopcc-sema-diff`, `slopcc-sema-fuzz` 12,000 inputs with a GCC check of 2,000, `slopcc-parse-fuzz` 12,000 inputs, all PASS; local 2026-12-07 in the dev container after the owner's answers: `slopcc-test` 306 checks, `slopcc-diff` 266 runs identical to `gcc -E`, `slopcc-fuzz` 12,000 inputs, `slopcc-parse-test` 388 checks, `slopcc-parse` 270 runs (55,628 types checked by GCC), `slopcc-parse-fuzz` 12,000 inputs, `slopcc-sema-test` 546 checks, `slopcc-sema` 270 runs (5,718 items checked by GCC), `slopcc-sema-diff`, `slopcc-sema-fuzz` 12,000 inputs with a GCC check of 2,000, all PASS; CI passed at `a5b3b91` | choices of the 2026-12-12 review rounds await the owners (docs/slopcc/README.md §8): `\?` in `-E` literals where a splice leaves a trigraph (spelled unlike `gcc -E`), a `##` result `__VA_ARGS__` refused and `__VA_ARGS__` in `#error` text not diagnosed (D-095), a `for` static assertion kept as `N_STATIC_ASSERT` (D-111), a conditional operator in an address constant refused (`static int *p = 1 ? a : 0;`, GCC accepts), and whether `_Generic(1, int: (void *)0)` is a null pointer constant (slopcc: no, GCC: yes) (D-113); the 22 choices of 14d (D-140); the choices of 14e (D-143), among them the owners' open point that floating constants out of range (`1e400`, `1e39f`) are accepted as infinities; the 14 choices of 14f (D-144) | 14g (the assembler `slopas`) |
| slopuser | SYSTEM-TESTED | `slopuser` add/del users and groups, lock/unlock, PBKDF2 password set (prompted and hashed before the lock), `check` (every problem as `FILE:LINE: REASON`, D-077) and `repair`; every new file validated with the readers' parser before it is published (D-077); atomic `fsync`+rename writes under `flock` with a 10 s waiter limit and deferred termination signals; multi-file edits committed through an intent record and finished by the next locked edit, stale temporary files removed (D-083); duplicate UID/GID and primary-group protections; passwords and hashes wiped (D-082); test binary with `--root` and fault hooks that the audit of the installed binary rejects (D-083) | a real disk-full run | ok 2026-12-05 (ELF audits) | `slopuser-test` host suite in the regular and UBSan-trap test builds: users, groups, password hash, lock/unlock, duplicate names/UIDs/GIDs and a second uid/gid 0, root/primary-gid/group-gid-0 deletion refusal, held-`flock` contention, modes, read-only `/etc`, exact 4 KiB line and rejection above it, injected-`ENOSPC` add and delete that change nothing, `add`/`del` killed at every staging and rename step, a failed directory fsync before and after the commit point, lock wait limit, missing-user `passwd`/lock/unlock, exact production non-root diagnostic and the usage text's exit status 143; `libc-test` also covers the 4 KiB parser boundary and 256/257-group lists; the Stage 6 #9 boot-1 root session creates bob (uid 1001) and sets his password on ext4; reports in `build/reports/` | a home directory created by an `add` killed before its commit stays; a committed change interrupted by a kill or a failed fsync stays pending (consistent, `check` exits 1) until the next locked edit (D-083); `ENOSPC` and fsync failures are injected, not a full or failing disk; test build only for `--root` | Stage 7 for the real disk-full case |
| getty/login | SYSTEM-TESTED (RAM initramfs and ext4 root) | `getty` prompt on `ttyS0` and, in the VGA image, on `tty1` (D-124), `login` strict PBKDF2 verification with constant-time compare, unknown/locked/malformed failures with dummy work and a two-second delay, root-only `login` journal records, fresh `HOME`/`SHELL`/`USER`/`LOGNAME`/`PATH`/`TERM`/`PWD` (`PATH` = `~/.local/bin`, the system SPAM profile's bin, `/bin`; D-093), `setgroups`/`setgid`/`setuid`, home chdir, controlling-terminal shell exec, getty restart after logout (D-048); the ext4 root image boots the same getty/login and requires credentials before any shell | successful-session journal records, login accounting/expiry, independent review | ok 2026-12-05 (ELF audits) | `slopuser-auth-test` 39 file/hash checks plus 14 login `PATH` checks (D-093); `run-test-login` 46 QEMU checks (unknown/wrong/locked, timing, no echo, environment, passwd-backed `id`/`whoami`, `pwd`, `/dev/ttyS0`, setuid `passwd`, password change, logout, root login, `sloplog -u login`, clean poweroff), and `run-test-login-ubsan` repeats all 46 with the UBSan login/passwd/shell (it booted the normal image until 2026-12-06, D-056 correction; first run of the UBSan image with this branch's tools: see the top of this file); `run-test-stage6-system` 46 checks on ext4: login prompt before any shell, a typed command is refused, bob (created in boot 1) and alice both log in, `id`/`whoami`, and root-only journal queries after reboot; `run-test-vga` 11 checks on the dual-console image (2026-12-10): serial root login, VGA tty1 prompt in `/dev/vcs1`, alice login and command on tty1 through QMP keys, screenshot, clean poweroff (D-123/D-124) | test accounts/salts are public test data; no `su`, PAM or session accounting | Stage 7; independent review |
| passwd | SYSTEM-TESTED (RAM initramfs and ext4 root) | only setuid-root binary, mode 4755; real-uid target selection, old-password re-authentication for non-root, root any-account changes, locked refusal, safe `/etc`/passwd/shadow metadata checks, whole-database validation, `flock`, random-suffix temp with checked `fchown`/`fchmod`, `fsync`+rename+directory `fsync`, privilege drop and ID verification after a successful write, no external commands (D-048, D-057); every password read before the lock, account and stored hash re-checked under it, 10 s waiter limit, two-second delay after a wrong old password, stale temporary files removed by the next edit, passwords and hashes wiped (D-082, D-083); installed 4755 in the Stage 6 #9 ext4 image | the caller can stop it while it holds the lock, blocking other account edits (not logins) until it is continued or killed (D-083 residual); no per-account failure counter; no password-quality/length policy | ok 2026-12-05 (ELF audit) | `passwd-test` scratch-root suite (regular and UBSan-trap test builds): setuid refusal, wrong/correct old password, cross-user refusal, root change, locked account, symlink/hard-link/writable/unreadable/corrupt shadow, mode 0600/no temp file, injected `setgroups`/`setgid`/`setuid` failures, no lock while prompting, lock wait limit, stored hash re-checked under the lock, the 2 s delay, a stopped lock holder; `run-test-login` and `run-test-login-ubsan` exercise the real 4755 path and password change and assert root:root 0600 shadow afterwards (`run-test-login-ubsan` booted the normal image until 2026-12-06, D-056 correction); `run-test-stage6-system` has bob change his own password on ext4 and asserts the same | test build relaxes the root-owner checks for its scratch files (D-051 integration note); production successful drop is checked by `auth_check_privileges`; closed fds 0–2 are filled with `/dev/null` first (D-059); attributed partial independent review D-059; a full review is required before calling it production-ready (D-048) | Stage 7 for the residuals |

"Builds" and "Tests" give the result of the last real run with its date, e.g.
`ok 2026-12-03` or `FAIL 2026-12-03 (see build/reports/…)`, never a guess.

### sloplibc functions

Stage 8 #5 also adds C `fdopendir` (adopt fd on success, retain caller ownership
on error), with success/EOF/close/bad-fd/non-directory cases in libc-test-fs, all
four host builds and both QEMU builds. Rust stat/dirent ABI offsets are checked at
compile time; variable getdents records are bounded in Rust before reading names.

Directory-relative filesystem calls added for Stage 8 #4 (D-096): `openat`,
`mkdirat`, `fstatat`, `unlinkat`, `renameat`, `symlinkat`, `readlinkat`. The
`libc-test-fs` cases cover relative descriptors, AT_FDCWD, no-follow links, rename,
removal and invalid descriptors in all four host builds and both QEMU builds.

One line per function: `implemented` / `partial (what is missing)` / `unsupported`.
Target list in `docs/ROADMAP.md` Stage 2.

| Function / interface | State | Evidence |
|---|---|---|
| `_start` (argc/argv/envp/auxv) | implemented | `libc-test` on the host (argc vs argv count, sentinel argv, auxv placement) and as `/init` via `make run-test-libc` |
| raw syscall entry (`slop_syscall6`) | implemented | `libc-test`, host and QEMU |
| `slop_syscall_failed` (-4095..-1) | implemented | `libc-test` boundary checks |
| `write` | implemented | slophello banner tests, `libc-test` EBADF path |
| `getpid` (`pid_t`) | implemented | slophello PID 1 power-off path, `libc-test` |
| `_exit` | implemented | host exit-code tests |
| `slop_reboot` | implemented | `make run-test`, `make run-test-libc`, the five slopinit QEMU suites and `run-test-slopsh` power off/reboot |
| `fork` `execve` `waitpid` `wait4` `dup2` `pipe` `pipe2` `setsid` `setpgid` `getpgrp` | implemented | `libc-test-process.c` (getpgrp of PID 1 and of a new group leader, exit status, WNOHANG, SIGTERM, ECHILD, exec ENOENT, setsid, dup2 and pipe) on the host and in QEMU; slopinit execs every service in QEMU |
| `sigemptyset` `sigfillset` `sigaddset` `sigdelset` `sigismember` `sigprocmask` `signalfd` `kill` | implemented | `libc-test-signal.c` (set membership, invalid signals, blocked SIGUSR1 through signalfd, poll, non-blocking read, EINVAL/ESRCH) on the host and in QEMU; SIGTERM/SIGINT tested by the slopinit QEMU suites |
| `tcgetattr` `tcsetattr` `tcgetpgrp` `tcsetpgrp` (`termios.h`, kernel `struct termios`) | implemented | `libc-test-process.c`: ENOTTY on a pipe and EBADF on the host and in QEMU; on a host pseudo-terminal as the controlling terminal of a new session (host-only: the QEMU test image has no devpts): attributes read, changed with TCSANOW, restored with TCSADRAIN/TCSAFLUSH, EINVAL for a bad action, foreground group handed to another group and taken back with SIGTTOU blocked, EPERM for a group in another session; layout checked by `_Static_assert` |
| `sigaction` | partial (D-030): only SIG_DFL and SIG_IGN can be installed; function handlers and `sa_flags` are refused with EINVAL (no asynchronous handlers, D-019) | `libc-test-signal.c`: read, install SIG_IGN (survives a real SIGUSR1, inherited by a child), restore SIG_DFL (kills a child), EINVAL for a handler, flags, SIGKILL, signals 0 and 65 |
| `chdir` `getcwd` `mkdir` `rmdir` `mknod` `chmod` `chown` `rename` `link` `symlink` `readlink` `utimensat` `umask` `sync` `access` | implemented | `libc-test-fs.c` (access modes for root and non-root, ENOENT/ENOTDIR/EINVAL, directory lifecycle, getcwd/ERANGE, rename, hard link, chown, utimensat, umask, symlink follow/no-follow, readlink truncation, QEMU-only mknod, mknod rejecting a device number wider than 32 bits with EINVAL, opendir/readdir) on the host and in QEMU |
| `getuid` `getgid` `uname` (`struct utsname`) | implemented | `libc-test-fs.c` (id values, Linux sysname, terminated fields) on the host and in QEMU; used by slopbox |
| `sendto` `recvfrom` `sendmsg` `recvmsg` `setsockopt` `getsockopt` `getsockname` `getpeername`; `AF_INET`/`AF_INET6`/`AF_NETLINK` address structs (`netinet/in.h`, `sys/uio.h`) | implemented (Stage 9 #1) | `libc-test-inet.c`: UDP over IPv4 and IPv6 loopback with sender addresses, `sendmsg`/`recvmsg` with scatter/gather and truncation, TCP connect/accept with `getsockname`/`getpeername`, socket options read back, error paths (EBADF, ENOTSOCK, EINVAL, EAFNOSUPPORT, ECONNREFUSED, ENOTCONN, ENOPROTOOPT), on the host and in QEMU; slopnet uses them over netlink, UDP, TCP and ICMP in the QEMU network suites |
| `htonl` `htons` `ntohl` `ntohs` `inet_pton` `inet_ntop` | implemented (Stage 9 #1) | `libc-test-inet.c`: byte order; every RFC 4291 §2.2 text form (full, `::` compression, embedded IPv4), dotted quads, and malformed inputs (leading zeros, out-of-range parts, extra colons, two `::`, trailing garbage); `inet_ntop` RFC 5952 output and ENOSPC for short buffers; host and QEMU |
| `if_nametoindex` `if_indextoname` (`net/if.h`, `ioctl`) | implemented (Stage 9 #1) | `libc-test-inet.c`: `lo` round trip, unknown name and index (ENXIO/ENODEV), over-long name; host and QEMU |
| `getrandom` (`sys/random.h`) | implemented (Stage 9 #4); the only getrandom wrapper: slopcrypto's `slop_getrandom` loops over it (D-074) | `libc-test-inet.c`: full-length reads, two reads differ, zero length, non-blocking read, EFAULT and EINVAL (bad flags); mutation-checked; host and QEMU; `slopcrypto-test` checks the fill loop (4,096 bytes, NULL) |
| `slop_resolve` `slop_resolve_text` `slop_resolv_conf_read` `slop_tcp_connect` `slop_tcp_connect_addrs` (`slopresolv.h`); `slop_cur_*` (`slopcursor.h`) | implemented (review of PR #67, D-074): re-entrant, caller buffers, overall time limit, eight distinct statuses with fixed texts; hosts/resolv.conf refused unless regular, ≤ 64 KiB and not group/world-writable; a file the caller names must also be owned by root or the caller, the system's `/etc/hosts` and `/etc/resolv.conf` may have any owner (D-084), which trusts wherever root's symlinks lead (documented limit, D-086); TCP over every address with an equal share of the time; blocking close-on-exec socket returned | `resolv-test unit` (DNS names, queries and replies, argument checks, status texts) and `fuzz` (12,000 replies) with UBSan traps; `resolv-host-test` (scripted DNS server and loopback TCP servers, as an ordinary user); `slopnet` uses them in its host and QEMU suites, where the `usercheck` unit repeats lookup and TCP as uid 1000 |
| `finit_module` (`sys/module.h`) | implemented (Stage 9, D-071) | `libc-test-fs.c`: `finit_module` EPERM unprivileged, EBADF, EINVAL for an unknown flag, ENOEXEC for a non-module as root; `slopbox insmod` loads the virtio network modules in the QEMU network suites |
| `strrchr` `strerror` | implemented | `libc-test-string.c` (last separator, NUL, absent; known and unknown errno text) on the host and in QEMU |
| `mount` `umount2` | implemented | slopinit mounts and unmounts `/proc` `/sys` `/dev` `/run` `/tmp` in every slopinit QEMU suite; no host test |
| `socket` `socketpair` `bind` `listen` `accept` `accept4` `connect` `shutdown` `send` `recv` `poll` | implemented | `libc-test-socket.c` (pair I/O, poll, shutdown/EOF, named socket, EADDRINUSE, missing path) on the host and in QEMU; slopinit's control and journal sockets in QEMU |
| `setsockopt` `recvmsg` (`msghdr`, `cmsghdr`, `ucred`, `CMSG_*`) | implemented | `libc-test-socket.c`: `SO_PASSCRED` on a datagram pair, `SCM_CREDENTIALS` pid/uid/gid, EBADF on both wrappers; used by `/dev/log` in QEMU |
| `fsync` `fdatasync` `ftruncate` | implemented | `libc-test-file.c`: shrink, grow with a zero-filled hole, EINVAL and EBADF; `fsync`/`fdatasync` are used by the journal and identity writers |
| `opendir` `readdir` `closedir` | implemented | `libc-test-fs.c` (listing, `.`/`..`, child type, ENOENT) on the host and in QEMU; used by slopinit to scan units |
| `memchr` `strtok_r` `strdup` | implemented | `libc-test-string.c` (count limits, NUL, independent state, independent copy) on the host and in QEMU |
| `environ` / auxv handoff | implemented | `libc-test` (controlled env on the host, kernel env as PID 1, AT_NULL/AT_PAGESZ) |
| `memcpy` `memmove` `memset` `memcmp` | implemented | `libc-test` (overlap both ways, zero count, memcmp count limit and embedded NUL), host and QEMU |
| `malloc` `calloc` `realloc` `free` | implemented | `libc-test` (split adjacency, odd-size alignment, forced move, shrink, zeroing, realloc preservation, coalescing, calloc overflow including a wrapping product, near-SIZE_MAX/PTRDIFF_MAX ENOMEM, limited-brk ENOMEM), host and QEMU; the low-RLIMIT_AS case is host-only |
| UBSan trap build (`libsloplibc-ubsan.a`, `libsloplibc-ubsan-debug.a`, D-017) | implemented | `libc-test-ubsan` passes every `libc-test` script mode on the host and `make run-test-libc-ubsan` in QEMU (761 trap sites, none hit); `libc-test-ubsan-debug` and `malloc-debug-ubsan` run the suite and the allocator corruption probes against the UBSan debug allocator (host); `ubsan-trap`: signed overflow, shift, integer division by zero, out-of-bounds index, misaligned load, null read, float-to-int overflow, `__builtin_unreachable` and an overflow inside sloplibc's `abs` each end with status 132; both libraries contain traps, every UBSan binary links a UBSan library, no sanitizer runtime symbols (mutation-checked) |
| allocator debug mode (`-DSLOP_MALLOC_DEBUG=1`) | implemented | `malloc-debug`: guard-canary overwrite (including alignment slack), double free, write-after-free and realloc-after-free each abort with status 134 and a diagnostic; normal allocation passes; `libc-test-debug` runs the full suite against this allocator |
| `strlen` `strcpy` `strncpy` `strcat` | implemented | `libc-test-string.c` (empty and 1000-byte strings, embedded NUL, guard bytes after each destination, `strncpy` NUL padding, no terminator at count, truncation, count 0, no read past the source NUL), host and QEMU |
| `strcmp` `strncmp` | implemented | `libc-test-string.c` (equal, ordering both ways, prefixes, unsigned-char comparison of high bytes, bytes after NUL ignored, `strncmp` count 0 and count limit), host and QEMU |
| `strchr` `strstr` | implemented | `libc-test-string.c` (first/middle/last match, absent, `strchr` finds the NUL, int-to-char conversion, high bytes; `strstr` empty needle and haystack, needle past the end, retry after a partial match), host and QEMU |
| `strtok` | implemented (not reentrant, D-014) | `libc-test-string.c` (initial NULL state, empty fields, leading/trailing and multi-byte delimiter sets, only delimiters, empty string, no delimiter, empty set, set changed between calls, NULL after the end), host and QEMU |
| string functions and `errno` | implemented (none can fail) | `libc-test-string.c` checks that `errno` is unchanged |
| `<ctype.h>`: `isalnum` `isalpha` `isblank` `iscntrl` `isdigit` `isgraph` `islower` `isprint` `ispunct` `isspace` `isupper` `isxdigit` `tolower` `toupper` | implemented (C locale only, D-014) | `libc-test-ctype.c`: every function for every value from EOF to 255 against reference lists from C17 7.4, seven out-of-range values unclassified/unmapped, `errno` unchanged; host and QEMU |
| `brk(2)` syscall use in the allocator | implemented | heap tests on the host and in QEMU |
| `open` `read` `close` `lseek` `unlink` | implemented | `libc-test-file.c`: create/O_EXCL/O_TRUNC/O_APPEND, holes, seeks from each origin, read back, EOF; errors ENOENT, ENOTDIR, EISDIR, EEXIST, ENAMETOOLONG, EFAULT, EBADF (bad fd, wrong direction, double close), EINVAL (whence, negative offset), host and QEMU |
| `fcntl` | implemented for `F_GETFD`, `F_SETFD`, `F_GETFL`, `F_SETFL`, `F_DUPFD`, `F_DUPFD_CLOEXEC` | `libc-test-file.c` covers descriptor and status flags, duplication with and without `FD_CLOEXEC`, and unknown commands |
| `stat` `fstat` `lstat` (`struct stat`) | implemented | `libc-test-file.c`: size, type, mode, nlink, inode agreement between the three; ENOENT, ENOTDIR, ENAMETOOLONG, EFAULT, EBADF; lstat/stat of a symlink host-only; layout checked by `_Static_assert` in `stat.c` |
| `fopen` `fclose` `fflush` | implemented | `libc-test-stdio.c`: all modes incl. `+`/`b`/`x`, invalid modes EINVAL, ENOENT, EISDIR, EEXIST, ENOMEM (limited run), `fflush(NULL)` after an `fclose`, ENOSPC from `/dev/full` and O_CLOEXEC (host) |
| `fread` `fwrite` | implemented | `libc-test-stdio.c`: buffered and direct (larger than the buffer) paths in order, partial items, zero sizes, size overflow EINVAL, wrong direction EBADF |
| `fgetc` `getc` `getchar` `fputc` `putc` `putchar` `fputs` `puts` `feof` `ferror` `clearerr` | implemented | `libc-test-stdio.c` (0xff vs EOF, sticky EOF, indicators) and the host script (stdin to EOF, stdout byte-for-byte) |
| standard streams and exit flush | implemented | host script: stdout line buffered, stdin read flushes the prompt, stdout flushed after `main`, stderr unbuffered |
| `printf` `fprintf` `sprintf` `snprintf` `vprintf` `vfprintf` `vsprintf` `vsnprintf` | implemented (`%n`, wide characters and `L` deliberately rejected with EINVAL, D-015) | `libc-test-printf.c`: >100 integer/string cases (all lengths, flags, width/precision incl. `*`, INT_MIN/LLONG_MIN, `#` rules, truncation, size 0, `%.Ns` against a guard page), EINVAL for unsupported/malformed formats with nothing written, EOVERFLOW for widths/precisions/results above INT_MAX; `libc-test-float.c`: 10,561 generated `f F e E g G a A` cases (edge values, ties, subnormals, DBL_MAX, precisions to 1100, every flag/width/precision) plus `*`, `l`, streams and EOVERFLOW before writing; streams via `libc-test-stdio.c` |
| `errno` (storage and the values the functions above report) | partial, accepted by the owner (D-062): defines the codes sloplibc functions report (37 on 2026-12-05); more are added with the first function that reports them | `libc-test` |
| `getenv` `setenv` `unsetenv` | implemented | `libc-test-env.c`: whole-name matching, overwrite flag, empty and `=` values, growth to 200 variables, 1000 replacements under the debug allocator, an assigned `environ` with duplicates, EINVAL cases, ENOMEM (limited run), host and QEMU |
| `exit` `atexit` (32 handlers) | implemented | host modes checked by the script: reverse order, a handler registered during exit, the 33rd `atexit` failing, stdio flushed after handlers, return from `main` |
| `abort` | implemented | host modes: status 134 with SIGABRT normal, blocked and inherited-ignored; stdio not flushed |
| `abs` `labs` `llabs` `div` `ldiv` `lldiv` | implemented | `libc-test-math.c` (signs of quotient and remainder, LONG_MAX range), host and QEMU |
| `fabs` `copysign` `floor` `ceil` `trunc` `round` `fmod` `sqrt` `fmin` `fmax` | implemented (double only, errno never set, D-016) | `libc-test-math.c`: 5,282 generated cases bit for bit (signed zeros, ties, 2^52 boundaries, subnormals, inf, quiet and signaling NaN); 3 million scratch differential cases against glibc |
| `isnan` `isinf` `isfinite` `isnormal` `signbit` `fpclassify`, `NAN` `INFINITY` `HUGE_VAL` | implemented (compiler builtins, inline) | `libc-test-math.c` |
| `frexp` `ldexp` `scalbn` `modf` and their `f`/`l` variants | implemented (exact; D-018) | `libc-test-mtrans.c`: 2,634 generated cases over all three types (signed zeros, inf, NaN, subnormals, the largest finite values, rounding into the subnormal range including ties and the double-rounding cases, overflow, `int` shift limits), bit for bit; mutation-checked (a narrowed clamp and a double-rounding pre-scale are both caught) |
| extended-pair arithmetic (internal, `xpair.h`) and the x87 control word | implemented (D-018) | `libc-test-mtrans.c`: TwoSum both orders, exact Dekker product, pair division, x87 precision 64-bit and round-to-nearest checked |
| `exp` `exp2` `expm1` and their `f`/`l` variants | implemented (error below 1 ulp; D-018) | `libc-test-mtrans.c`: 1,758 generated cases (all three types: Annex F special values, overflow and underflow thresholds ±3 ulp, tiny arguments, reduction boundaries, exact `exp2` of integers, `expm1` cancellation and its -1 limit), each result one of the two neighbours of the decimal oracle's value; oracle cross-checked against glibc; mutation-checked (too few series terms, a table without its low parts) |
| `log` `log2` `log10` `log1p` and their `f`/`l` variants | implemented (error below 1 ulp; D-018) | `libc-test-mtrans.c`: 3,426 generated cases (all three types: Annex F special values, the whole positive range including subnormals and the top binade, 1 ± k ulps, two points in every reduction-table interval, exact `log2` of powers of two and `log10` of representable powers of ten, `log1p` near -1 and for tiny arguments); oracle cross-checked against glibc; mutation-checked (3 series terms, a table without its low parts) |
| `pow` `powf` `powl` | implemented (error below 1 ulp; D-018) | `libc-test-mtrans.c`: 1,438 generated cases (all three types: the full Annex F F.10.4.4 grid of zeros, infinities, NaN, ±1 and odd/even/non-integer exponents; x = -1 with the largest finite y and, for `long double`, y = ±2^16001; random pairs aimed at results across the whole range; x near 1 with huge y; integer y with negative x; exact results for integer exponents and exact roots; powers of two at the overflow and subnormal edges); oracle cross-checked against glibc; mutation-checked (z from log's high part only, a wrong odd/even test) |
| `sin` `cos` `tan` and their `f`/`l` variants | implemented (error below 1 ulp for every argument, Payne–Hanek reduction; D-018) | `libc-test-mtrans.c`: 2,699 generated cases (all three types: Annex F special values, every magnitude up to the largest finite value, tiny arguments, near multiples of π/2 with small and huge quotients, continued-fraction convergents of π/2, and per-exponent worst-case reductions built from the continued fraction of 2^E·2/π); oracle π independent (Gauss–Legendre vs Machin for the runtime) and cross-checked against glibc; mutation-checked (a 2- or 3-limb window of 2/π, a wrong quadrant sign). Not detectable by a within-1-ulp table: dropping π/2's low part (about 0.3 ulp) |
| `asin` `acos` `atan` `atan2` and their `f`/`l` variants | implemented (error below 1 ulp; D-018) | `libc-test-mtrans.c`: 2,433 generated cases (all three types: Annex F special values including every `atan2` zero/infinity combination, ±1 and ±1 ∓ k ulps, two points in every atan-table interval, tiny arguments, all magnitudes up to the largest finite value, subnormal and extreme-ratio `atan2` pairs, equal magnitudes); atan oracle by Newton's method (independent of the runtime's angle-halving table), cross-checked against glibc; mutation-checked (naive 1 − x², a missing π − a for negative x). Not detectable by a within-1-ulp table: dropping the atan table's low parts (under half an ulp in the same binade) |
| `sinh` `cosh` `tanh` and their `f`/`l` variants | implemented (error below 1 ulp; D-018) | `libc-test-mtrans.c`: 1,449 generated cases (all three types: Annex F special values, the overflow threshold ±3 ulps, tiny and small arguments, the 0.005/25/40 switch points, `tanh` saturation); mutation-checked (a cancelling `sinh` near 0, `tanh` saturating at 15) |
| `cbrt` `cbrtf` `cbrtl` | implemented (error below 1 ulp; exact cubes exact; D-018) | `libc-test-mtrans.c`: 465 generated cases (all magnitudes, subnormals, exact cubes across the exponent range, negative arguments) |
| `hypot` `hypotf` `hypotl` | implemented (error below 1 ulp; D-018) | `libc-test-mtrans.c`: 660 generated cases (the Annex F infinity-beats-NaN rule, signed zeros, Pythagorean triples scaled across the range, exponent gaps up to ±80, both operands subnormal, the largest finite values); mutation-checked (no scaling: overflowing squares) |
| maths constant tables (`math-consts.c`) | implemented (generated, D-018) | `make math-consts-check` regenerates them from their definitions and compares |
| `time` `clock` `clock_gettime` `nanosleep` `sleep` `difftime` | implemented (`sleep`'s EINTR path untested) | `libc-test-time.c`: realtime after 2020, monotonic advance across a 20 ms sleep, CPU clock advance, EINVAL and EFAULT cases, difftime beyond LONG_MAX |
| `gmtime` `gmtime_r` `timegm` | implemented | `libc-test-time.c`: 324 generated cases including both tm_year limits (EOVERFLOW beyond), timegm round trips |
| `localtime` `localtime_r` `tzset` `tzname` `timezone` `daylight` | implemented (D-016) | `libc-test-time.c`: 24 zones (POSIX strings, TZif v1–v3 files), 1,168 generated cases, RFC 8536 cases, rule periods (overlapping ends, southern and cross-year periods, order-swapping rules), invalid TZ, TZ changes, `/etc/localtime` (host), `..` refusal, 19 corrupted files, limit files, 4,200 fuzzed files |
| `mktime` | implemented (D-016) | `libc-test-time.c`: 1,456 generated cases (every tm_isdst hint, around transitions, normalisation) and hand-tested repeated/skipped hours |
| `strftime` | implemented (C locale) | `libc-test-time.c`: 261 generated cases over all conversions and modifiers, ISO weeks around new year, short buffers, out-of-range fields |

## Stage 0 checklist (criteria in docs/ROADMAP.md)

- [x] 1. Repository and docs (initial commit 2026-12-01)
- [x] 2. Build host inspected, versions recorded (2026-12-01, DEPENDENCIES.md)
- [x] 3. `make check-env` (2026-12-01; exits 1 and names every missing required tool)
- [x] 4. Toolchain verified (2026-12-01; D-009, probe is static x86_64 `ET_EXEC`)
- [x] 5. ELF audit script, tested both ways (2026-12-01; good + bad cases)
- [x] 6. Kernel image chosen (2026-12-01; D-010, booted with an initramfs in QEMU)

## Stage 1 checklist (criteria in docs/ROADMAP.md)

- [x] 1. `make` builds `build/bin/slophello`, static x86_64 ELF, ELF audit PASS (2026-12-01)
- [x] 2. Host run prints exactly `Slopinux slophello: boot ok` and exits 0; `--fail` exits 1
  (checked by `scripts/tests/slophello-test.sh`, 2026-12-01)
- [x] 3. `make initramfs` produces a newc cpio whose only file is `/init`, byte-identical to
  slophello (checked by `scripts/tests/initramfs-test.sh`, 2026-12-01)
- [x] 4. `make run-test` boots QEMU, sees the banner, VM powers off via `reboot`, no
  `Kernel panic`, QEMU exits 0 (2026-12-01, report in `build/reports/qemu-test-*.txt`)
- [x] 5. Test reports are written to `build/reports/` by every suite (2026-12-01)

## Stage 2 checklist (criteria in docs/ROADMAP.md)

- [x] 1. Every listed function and interface is `implemented` in the table above, each
  row naming its tests; exclusions are recorded and accepted by the owner (D-015 printf,
  2026-12-03; D-018 maths scope, 2026-12-03; D-062 `errno` subset, 2026-12-05)
- [x] 2. Unit and error-path tests pass on the host (`make check`) and in QEMU
  (`make run-tests`), 2026-12-03
- [x] 3. `make analyze` has no open findings (the three recorded fd exemptions excepted),
  2026-12-03
- [x] 4. Every runtime and test binary passes the ELF audit; `repro-check` byte-identical,
  2026-12-03
- [x] 5. a. UBSan trap build passes on the host and in QEMU (D-017); b. allocator debug
  mode detects overflow, double free and write after free (2026-12-02/03)
- [x] 6. Stage 2 #7 resolved and recorded in D-010 (2026-12-03)
## Stage 3 checklist (criteria in docs/ROADMAP.md)

- [x] 1. sloplibc process, signal, filesystem, socket and poll APIs, host and QEMU tests
  (2026-12-03)
- [x] 2. Original newc writer with directories, symlinks and `/dev/console` (D-020,
  2026-12-03)
- [x] 3. slopinit PID 1: mounts, console, environment, orphan reaping, signals,
  shutdown/poweroff/reboot (2026-12-03)
- [x] 4. Service manager and slopctl: units, available/enabled, dependencies, restart,
  start/stop/status (2026-12-03)
- [x] 5. Journal: sloplogd ring and sloplog filters/last/follow, host tests (2026-12-03)
- [x] 6. QEMU suite: normal poweroff, `slopctl reboot`, SIGTERM, SIGINT (2026-12-03)
- [x] 7. Initramfs device/symlink checks, ELF audit, reproducibility (2026-12-03)
- [x] 8. Oneshot `start_timeout`, including a QEMU hung-oneshot test (2026-12-03)
- [x] 9. Drain every service while waiting for a oneshot (2026-12-03)
- [x] 10. Count the unsent remainder of a dropped journal record (2026-12-03)
- [x] 11. `sloplog-test` uses a short socket path independent of the checkout (2026-12-03)
- [x] 12. Partial journal record drop count has a host regression test (2026-12-03)
- [x] 13. QEMU test with `sloplogd` absent and a QEMU `sloplog -f` test (2026-12-03).

## Stage 4 checklist (criteria in docs/ROADMAP.md)

- [x] 1. Multi-call dispatcher and libc helpers (2026-12-03)
- [x] 2. Filesystem commands (2026-12-03; `cp` regular files only)
- [x] 3. Text commands (2026-12-03)
- [x] 4. System-information commands (2026-12-03; numeric `id`/`whoami`)
- [x] 5. Host suite, QEMU smoke, ELF audit and reproducibility (2026-12-03)
- [x] 6. Stage 4 #5: `find`, `grep`, `sort`, `ps`, `kill`, `df`, `mount`, `umount`, `dmesg` (2026-12-03).

## Stage 5 checklist (criteria in docs/ROADMAP.md)

- [x] 1. Static x86_64 Slopsh passes the ELF audit; `repro-check` compares byte-identical builds.
- [x] 2. `docs/slopsh/README.md` documents the implemented Phase 1, 2 and 5 features and links their tests;
  `make slopsh-test` passes 154 host tests with success and error paths.
- [x] 3. Host and QEMU cover text pipelines, expansion, compound commands, multiline input,
  redirections, traps and job control. The host PTYs exercise `jobs`, `bg`, `fg`, Ctrl-Z and Ctrl-C.
- [x] 4. [POSIX subset and deviations](slopsh/README.md#posix-conformance-xcu-chapter-2) names the
  corresponding tests and describes the limits.
- [x] 5. Host PTYs cover editing, history and search, completion, highlighting and suggestions.
  History mode `0600`, `TERM=dumb` and byte-identical script behaviour with and without editor
  configuration are checked.
- [x] 6. UBSan shell and fault-injection variant pass ELF audits and all 160 tests; 12,288
  lexer/parser inputs (12,122 distinct) produced no crash, trap or timeout.
- [x] 7. `run-test-slopsh` drives `make run` through 49 serial checks including redirection,
  globbing, a function with a here-document, history and job control, then `slopctl poweroff`
  with no kernel panic. The same driver rejects the previous default (`make run` with the
  service self-test image).
- [x] 8. `make slopsh-bench` ran on 2026-12-04; results are in the [implementation reports](slopsh/README.md#implementation-reports).
- [x] 9. `make check` and all QEMU suites (ten on 2026-12-05) passed; the Stage 5 runs passed on 2026-12-04.
- [x] 10. The Stage 5 #13 features are in the host suite and the POSIX table; the
  criterion-10 script passes in the five slopinit self-test images (D-039).

## Stage 6 checklist (criteria in docs/ROADMAP.md)

- [x] 1. Real Stage 6 ext4 root on virtio: `run-test-stage6-system` PASS 2026-12-05
  boots the 256 MiB writable root twice; boot 1 creates bob and a journal record, boot 2
  logs him in and returns the record with `sloplog`. The earlier #1 marker probe
  (`run-test-stage6-disk`) also PASS 2026-12-04 (D-046).
- [x] 2. User/group/shadow database (2a), identity syscalls (2b) and the 10,000-input
  fuzz suite (2c) PASS 2026-12-04; `slopuser` writers, modes, atomicity, rollback,
  lock contention and injected `ENOSPC` PASS 2026-12-05 (D-051).
- [x] 3. Per-service `user`/`group`, passwd-derived environment, no path back to root,
  privilege-drop failure fails only the unit (2026-12-05, D-050; host parser tests and
  `run-test-slopinit` identity checks PASS). The QEMU service proves it runs as uid 1000
  with the configured gid and supplementary group, receives `HOME`/`USER`/`LOGNAME`/
  `SHELL` from the passwd entry, cannot read a 0600 root-only file and cannot
  `setuid(0)`/`setgid(0)`; units with a missing user or group fail while PID 1 keeps
  serving the control socket. A user in 256 supplementary groups makes `initgroups` fail
  with `E2BIG`; the child exits 127 before `exec`, only that unit is failed, and the
  journal records `initgroups failed: errno 7`.
- [x] 4. `login`/`passwd` on `ttyS0`, PBKDF2 vectors, locked accounts, correct
  environment and controlling terminal, 2-second failure delay and journal record:
  PASS 2026-12-05 (D-048; `run-test-login` 35 checks and the scratch-root/hash host
  suites; `passwd` is the only 4755 file in the login image).
- [x] 5. Persistent journal with recovery, rotation, credential-checked `/dev/log`
  and rate limiting PASS 2026-12-05 (D-053); `run-test-stage6-system` returns a boot-1
  record after a reboot, closing the post-reboot query criterion.
- [x] 6. One shared parser used by slopinit units and `/etc/slop/sloplog.conf`, with
  `file:line` diagnostics and a 10,000-input fuzz suite PASS 2026-12-05 (D-049; the
  journal's local parser was replaced in #9). Parser tests pass on the host and in QEMU.
- [x] 7. Readiness, `slopctl reload`, required-unit failure policy and `enable --now`:
  PASS 2026-12-05 (D-052; host parser/reconciliation checks and `run-test-slopinit`
  readiness, timeout, reload and required-failure checks)
- [x] 8. `make check`, `make run-tests` (fifteen QEMU suites), `make analyze`, the ELF
  audit, `repro-check`, the userdb/config fuzz suites, `journal-fuzz` (10,000 cases,
  1,424 valid records, three builds; D-058), `slopsh-fuzz` and the UBSan trap builds of
  `libc-test`, `slopcrypto`, `slopinit`, `slopctl`, `slopbox`, `slopuser`, `passwd`,
  `login`, Slopsh and `sloplogd` PASS 2026-12-05 (D-056). The UBSan binaries are
  exercised by the host suites and by `run-test-slopinit-ubsan`, `run-test-login-ubsan`
  (until 2026-12-06 this suite booted the normal login image; see the correction under
  D-056) and `run-test-stage6-system-ubsan` (unaffected by that wiring bug).
  `repro-check` compares all of them. `passwd` has an
  attributed partial independent review (D-059); a full review is a D-048
  production-readiness requirement, not a criterion-8 gate.
- [x] 9. Two-user integration boot PASS 2026-12-05 (33 checks): boot-1 bob logs in on
  boot 2, a service runs as alice, the boot-1 journal record is returned by `sloplog`,
  `id`/`whoami` resolve both users, and no root shell is reachable without credentials.

## Stage 9 checklist (criteria in docs/ROADMAP.md)

Evidence from 2026-12-05 in the emulated x86_64 setup of D-070 (Docker on an arm64
Mac). The build side and `make run-tests` ran in the container. The host suites ran in a
QEMU guest booted from the same image. Kernel 7.3.6-zen1-2-zen.

- [x] 1. `make` builds `build/bin/slopnet`, a static binary that passes the ELF audit.
  `repro-check` now compares `slopnet`, `slopnet-parser-test` and `resolv-test` too;
  two clean builds were byte-identical.
- [x] 2. Every new sloplibc function has host and QEMU tests: `libc-test-inet.c` and
  `libc-test-fs.c` (rows above). `inet_pton` covers the RFC 4291 §2.2 forms and
  malformed IPv4 and IPv6 inputs. `libc-test` passed on the host in all four builds and in QEMU
  (`run-test-libc`, `run-test-libc-ubsan`).
- [x] 3. `slopnet-fuzz`: 12,000 generated inputs per parser (netlink, DNS, DHCP). The
  inputs are truncated, oversized, odd-aligned and self-referencing (compression loops,
  forward pointers). No crash, UBSan trap or timeout. `slopnet-unit` gives each
  hand-made malformed reply a defined error. Fuzzing found one real bug: a malformed
  DNS reply could still hand out addresses. It is fixed, with a regression test that
  failed before the fix.
- [x] 4. The resolver (now sloplibc's `slop_resolve`, D-074) ran against
  `tests/sloplibc/dnsserver.py` on loopback. Cases:
  answers, CNAME chains, NXDOMAIN, SERVFAIL, wrong ID, source port and question
  (ignored), compression and CNAME loops, timeouts moving to the next server, TC
  completed over TCP, and `/etc/hosts` winning with no DNS query sent.
- [x] 5. `slopnet-test` (168 checks) covers success, exit 2 and exit 1 for every
  subcommand. Output formats are in [docs/slopnet/README.md](slopnet/README.md).
- [x] 6. `run-test-slopnet` (50 guest checks). The `network` unit brings up `lo` and the
  virtio card from `/etc/slop/slopnet/eth0.conf` (D-072). The suite then checks:
  - IPv4 and IPv6 addresses and default routes, and `check`;
  - ping to the gateway;
  - TCP to the host's server, by address and by its `/etc/hosts` name;
  - DNS over UDP and TCP through the test server;
  - deleting and re-adding a route, an address and the link state.

  The VM powers off with no kernel panic. The host side saw 4 TCP connections and 9 DNS
  queries; no internet is needed.
- [x] 7. `slopnet-unit` drives the DHCP client on a simulated clock and server: offer
  selection, ACK, NAK and restart, backoff, renewal at T1, rebinding at T2, and expiry
  removing the address. `run-test-slopnet-dhcp` (19 guest checks) gets
  `10.0.2.15/24 via 10.0.2.2 lease 86400` from QEMU's DHCP server and passes the
  gateway, TCP and DNS checks.
- [x] 8. Before merging `main`'s Stage 6 work (2026-12-05): `make check` passed, with the
  build-side checks and `check-env` in the container and the host suites in the guest.
  The guest's GCC cannot link, so `check-env`, `analyze`, `analyze-test` and
  `repro-check` fail there and were taken from the container run. `make run-tests`
  passed all 11 suites: slophello, libc, libc UBSan, five slopinit images, the Slopsh
  console session (49 checks), slopnet static and slopnet DHCP.

  After the merge (same day), every suite passed again except the parts that need
  `fakeroot`, which the dev image lacks: `check-env`, the Stage 6 disk image in
  `repro-check` (every other compared binary and archive was byte-identical) and
  `run-test-stage6-disk`. The 11 other QEMU suites passed. In the emulated guest,
  `libc-test-debug` takes about 82 s, over the libc script's 60-second per-run limit.
  The suite passed in all four builds with that limit raised to 300 s, run from a
  scratch copy of the script. The merge also exposed a test bug from `main`: the
  too-small `getgroups` buffer check failed for a user with exactly one group,
  because a size of 0 is a size query. That is fixed. Only the one-group path was
  exercised; the guest user has one group. A native x86_64 run is still to be done
  (*Known issues*).

- [x] Review of PR #67 (D-074, 2026-12-05, after merging `main` up to Stage 8 #3, #83):
  the resolver and `slop_tcp_connect` are in sloplibc (`slopresolv.h`), slopcrypto
  uses sloplibc's `getrandom`, and `slopnet up` uses the shared parser. Evidence, in
  the same emulated setup:
  - container: `analyze` PASS (184 C sources, 6 Rust crates), `analyze-test` PASS,
    `clippy` PASS (6 crates), `toolchain-check` PASS; a copy of `repro-check` without the two `fakeroot` images PASS
    (every other binary and archive byte-identical, `resolv-test` included);
  - guest (as the unprivileged user `slop`): `resolv-unit` 115, `resolv-fuzz` 12,000,
    `resolv-host-test` 72, `slopnet-test` 136, `slopnet-unit` 85 and `slopnet-fuzz`
    24,000 checks PASS, with every other host suite (`spam-unit` 543, `spam-fuzz`
    12,000 inputs per parser); `libc-test-debug` and `slopsh-fuzz`
    hit their time limits there and PASS with longer limits (*Known issues*);
  - QEMU: `run-test-slopnet` (59) and `run-test-slopnet-dhcp` (28) PASS, 9 of each
    run as `sloptest` (uid 1000); every other suite that needs no `fakeroot` PASS too:
    slophello, libc, libc UBSan, the five slopinit images, the Slopsh console (49
    checks), the console login (35), `run-test-rust`, `run-test-spam-unit`,
    `run-test-slopinit-ubsan` and `run-test-login-ubsan` (35; the normal login image,
    see the 2026-12-06 correction under D-056). The three `fakeroot` suites (`run-test-stage6-disk`,
    `run-test-stage6-system` and its UBSan variant) were not run.

- [x] Issues #84–#88 (D-084, 2026-12-05), in the same emulated setup. Each suite ran
  in the QEMU test guest or, for the boot suites, in the container:
  - #84: `hostcaps-test` 164 checks PASS. `slopnet-test` and `slopbox-test` as the
    unprivileged user `slop`: the permission cases ran (150 and 223 checks PASS). As
    root: both suites wrote a SKIP line ("running as root"; 149 and 221 checks PASS).
    As `slop` with `CAP_NET_ADMIN` and `CAP_SYS_MODULE` in the effective and ambient
    sets (`setpriv`): both wrote a SKIP line naming the capability (144 and 221
    checks PASS) and nothing in the guest's network changed. With `CAP_NET_ADMIN`
    only, `slopnet-test` skipped and the `insmod` case ran and got `EPERM` (223).
  - #85: systemd-resolved 262.2 in a throwaway container wrote `stub-resolv.conf` as
    `systemd-resolve` (uid 973), mode 0644, which the old rule refused.
    `run-test-slopnet` (84 guest checks) and `run-test-slopnet-dhcp` (47) PASS: root
    and `sloptest` resolve through an `/etc/resolv.conf` that leads to a file owned
    by uid 1001, both are refused that file when it is named with `-c`, and a
    group-writable one is refused. With the old owner rule in a scratch copy, exactly
    the three new lookups through the system file failed (81 other checks passed).
    `resolv-host-test` PASS as `slop` (72 checks) and as root (73, a named file of
    another owner is refused).
  - #86: `slopnet-test`'s writer cases PASS (mode 0644 under umask 000, 022, 077 and
    777, stale and symlinked temporary files, error clean-up). With the old writer
    in a scratch copy, "a writer killed in the middle leaves a temporary file of mode
    0644" failed (the file was 0666) and the other 149 checks passed. In QEMU,
    `slopnet up` under umask 000 and 077 left a root-owned 0644 `/etc/resolv.conf`
    and no temporary file. The `fsync` itself is not observable by a test.
  - #87, #88: comments only; the example in docs/slopnet/README.md compiles against sloplibc's
    headers with the project's warning flags.
  - `make run-tests TIMEOUT=300` in the container: PASS, all 19 QEMU suites
    (slophello, libc, libc UBSan, the five slopinit images, the Slopsh console 49
    checks, the console login 35, slopnet static and DHCP, the Stage 6 disk probe,
    `run-test-stage6-system` 33, `run-test-rust`, `run-test-spam-unit`, and the UBSan
    slopinit, login 35 and Stage 6 system 33 images), no kernel panic.
  - `make -k check` in the guest as the unprivileged user `slop` (the `:issues` dev
    image, whose guest has the compilers, the pinned Rust and `fakeroot`): every
    target PASS except three that fail there for reasons of the setup, each then
    passed another way. Passed in the guest: `check-env`, `toolchain-check`,
    `clippy`, `analyze` (185 C sources, 6 Rust crates; `slopnet/resolvfile.c` is
    new), `hostcaps-test` 164, `slopnet-test` 150, `slopnet-unit` 85, `slopnet-fuzz`
    24,000, `resolv-unit` 115, `resolv-fuzz` 12,000, `resolv-host-test` 72,
    `slopbox-test` 223 (regular and UBSan), `slopsh-test` 160 (regular and UBSan),
    `sloplog-test` 49 (both), the slopuser, passwd, slopcrypto, slopinit and fuzz
    suites, the initramfs checks, `repro-check` (two clean builds byte-identical,
    disk images included), `rust-test-run` 8, `spam-unit` 543, `spam-fuzz` and
    `elf-audit-test` (51 runs). The three: `libc-test-run`'s debug builds hit the
    script's 60-second limit and `slopsh-fuzz` its 90-second budget (both in *Known
    issues*); with the limits raised to 300 s in the guest's scratch copy both PASS
    (all four libc builds; 12,288 fuzz inputs). `analyze-test` needs `git`, and the
    guest's copy of the tree has no `.git`; it PASS in the container.
  - Native x86_64 (GitHub runner, the CI workflow of D-085 started by hand on the
    fork for commit `75c74c4`, this branch merged with `main`), run
    https://github.com/diffiii/slopinux/actions/runs/47580304151: `make check` PASS
    with no target failing, as an ordinary user, including `hostcaps-test` 164,
    `slopnet-test` 155 (the six permission cases ran and got `EPERM`; the writer
    cases PASS), `slopbox-test` 223, `resolv-host-test` 72, `libc-test` in all four
    builds, `slopsh-fuzz` with all 12,288 inputs, `analyze` (185 C sources),
    `analyze-test` and `repro-check`; `make run-tests` PASS, all nineteen QEMU
    suites, both slopnet suites included.
- [x] Issues #93, #95 and #96 (D-086, D-087, 2026-12-06). Local evidence only for the
  cheap checks, in the emulated setup of D-070; everything else is left to CI (owner
  decision, 2026-12-06):
  - Build in the x86_64 dev container: `make -j6 all slopnet-parser-test
    slopnet-initramfs slopnet-dhcp-initramfs` exit 0, no warnings, ELF audit run.
  - #96: `slopnet-unit` 94 checks PASS as `slop` (85 before); `slopnet-test`'s writer
    cases alone 16 PASS, including "a failed directory sync is reported, with the new
    file in place" (a mode 0300 directory; it ran, not SKIP). That this case fails
    with the old writer follows from the code; it was not run.
  - #95: documentation, and the QEMU stub at `/run/stub/resolve/stub-resolv.conf`
    (`/run/stub` root 0755; the directory and the file uid 1001, 0755 and 0644, as
    systemd-resolved 262.2 creates `/run/systemd/resolve`, checked in a throwaway
    container). The guest scripts passed `sh -n` only; `run-test-slopnet` and
    `run-test-slopnet-dhcp` were not run locally.
  - #93: the workflow parses (three matrix entries) and its `run:` scripts pass
    `bash -n`. As root with Docker's default capability set (`setpriv`,
    `CapEff: 00000000a80425fb`) in the test guest, the old `slopuser-test.sh` failed
    ("add succeeded on a read-only database") and the new `slopuser-test-run` PASS
    with two SKIP lines; as `slop` it PASS and ran the read-only case. The changed
    `passwd-test`, `libc-test` and `slopsh-test` scripts, the full root `make check`
    and a full-capability root run were not run locally.
  - Not yet recorded: the pull request's CI run (`make check`, `make check (root)`,
    `make run-tests`), which is the evidence for everything not run locally.

## Known issues

- Display (D-123, D-124, D-126, D-128): the default images have only the kernel's 80x25
  VGA text console. `gfx-initramfs` additionally loads `bochs.ko`, exposes root-only
  `/dev/fb0` + `/dev/dri/card0` and ships `slopgfx`; the default boot does not. The
  graphics path is 32 bpp XRGB only, has no double buffering, vsync, image scaling,
  alpha, Unicode text or GUI; P6 PPM images are decoded but not scaled and BMP/PNG
  are absent; the 5x7 font covers printable ASCII only and has no kerning, wrapping or
  anti-aliasing; a SIGKILLed `slopgfx` can leave the VT in `KD_GRAPHICS`, while
  SIGINT/SIGTERM restore `KD_TEXT` first. `make run-vga`/`run-vga-login` need a QEMU
  GTK or SDL backend; the tests are headless. The QMP tests type US keycodes only;
  `run-test-vga-shell` exercises one Ctrl-Alt-F2/F1 VT switch, and no test covers a
  non-default keyboard layout. Text on an inactive VT blocks in `read()` until that
  VT becomes active.
- SPAM profiles (D-093): retired profile directories (`profiles/.removed-NAME-HEX/`)
  and staging directories left by an interrupted `profile create`
  (`profiles/.create-HEX/`) are never cleaned up until work item #12; they keep
  their data on disk. `profile list` (and anything else that lists a state
  directory) fails above 32,768 directory entries (`fs::Fd::children` limit).
- SPAM core (D-097, D-090): one default user profile; several versions per name
  with aliases (#7); named/system scopes and ~/.local/bin integration are #8.
  Generic (non-SemVer) versions have only exact aliases. Database formats 1/2
  from development builds are refused, not converted (D-090). The owner accepted initially refusing owner-unreadable files
  and owner-unreadable/unsearchable directories. State/database are bounded and
  inactive data is retained until #12 cleanup policy. Mutations refuse dirty or
  unmanaged data rather than merging it. UTF-8 paths, safe ownership/modes and
  no-follow directory walks are required for state and trusted key paths.
  A failure after the pointer rename reports commit uncertainty; reopen/check the
  actual generation before retrying. Crypto remains without independent review.

- SPAM #4 limits (D-096): in-memory archive/verified-file storage, 128 MiB archive,
  256 MiB unpacked, 1 MiB index and 4,096 entries. Low-level extraction is
  into a fresh private staging directory only. A disk/permission error can leave
  that unpublished directory. #5 now provides atomic activation and retry recovery;
  inactive objects/generations are retained until cleanup is designed in #12.
- SPAM follow-up #81 is still open, non-blocking: `-N` is a SemVer pre-release, not a
  package revision (adding a separate revision field needs an owner decision). The
  other follow-ups #79 (wipe Ed25519's local signature), #80 (name the cause of a
  `BadSemver` error) and #82 (document cross-style pre-release constraints) were fixed
  on `main`.
  PR #78 is closed without merging; its C implementation was not reused for #4.

- Stage 6 #5b `passwd` is security-sensitive and has not had an independent review
  (D-048, D-057). A rigorous self-review on 2026-12-05 covered real-uid target selection,
  old-password reauthentication, symlink/hard-link/owner/mode checks, atomic shadow
  replacement, privilege drop, external commands, environment/argv, error paths and
  TOCTOU; it found no privilege-escalation defect and recorded low-severity residuals
  (a user can hold the password-database lock while being prompted; no rate limit on
  old-password guesses against one's own account; some password buffers are not zeroed;
  a shadow line longer than the 1 KiB replacement buffer cannot be edited but fails
  safely). Since #70/#71 (D-082, D-083) no prompt holds the lock and the buffers are
  wiped; the 1 KiB limit stands, and there is still no per-account failure counter:
  the two-second delay after a wrong old password is friction, not a limit (parallel
  runs are not slowed, and a right guess is visible as soon as PBKDF2 ends). The host suite runs `passwd` from a scratch root with simulated IDs and
  injected privilege-drop failures, including a UBSan-trap test build; the QEMU login
  image exercises the real 4755 setuid path and password change, but the successful
  post-write drop itself is only observed indirectly (the process exits). The test build
  relaxes the root-owner check for scratch files and must never be installed. An
  independent review is still required.
- The Stage 6 #5b login image is an initramfs and loses `/etc` and home changes at
  poweroff; the Stage 6 #9 ext4 image and the two-boot suite now exercise the same
  getty/login path on a persistent root. Both images use public test salts
  (`config/slop/login-overlay`, `config/slop/stage6-overlay`). Login journals failures
  only; there is no successful-session accounting, attempt counter, account-expiry
  check, `su`, PAM or password-quality policy.
- `sloplogd` accepts at most four concurrent root-only ingest clients (PID 1, login and
  two spare slots); a fifth connection is closed without a drop counter (#162). The socket is
  protected only by its 0600 mode and the root-owned `/run/slop` directory.
- `slopuser`'s lock-contention, `ENOSPC` and fsync-failure paths use a held `flock`,
  a stopped holder and injected failures, not a full or failing filesystem. `passwd`
  covers the shared lock and read-only/unsafe-file paths. Multi-file edits are committed
  through an intent record and finished by the next locked edit (D-083, replacing
  D-051's rollback); if root deletes the staged files of a pending change by hand, the
  next edit takes them for published (`slopuser check` lists them first).
- **`passwd` stopped while it holds the account lock (D-083 residual, accepted after
  the PR #90 review removed the "shield"):** the caller may signal its own setuid
  `passwd`, so it can SIGSTOP it during the short locked write. The `flock` stays held
  while it is stopped; every other account edit (`passwd` of any user, every locking
  `slopuser` command, `slopuser check`) gives up after 10 s and writes nothing; logins
  and other readers are not affected. The caller or root ends it with SIGCONT (the
  change completes) or SIGKILL (the kernel drops the lock; the old hash stays and the
  next edit removes the staged file). A user who knows their own password can repeat
  this to block account edits until root kills the stopped process; it grants no
  privilege and corrupts nothing. Tested on the host with the test build stopping
  itself; not closed with privilege changes.
- **`slop.rescue` (D-077):** a kernel command-line word gives a root shell on the
  console without credentials. It adds nothing for someone who can already edit the
  kernel command line (`init=/bin/slopsh`), but protecting the boot loader and the
  console is left to the administrator until Stage 10 chooses a boot loader. Processes
  the shell leaves running are ended (SIGTERM, then SIGKILL; at most 8 s) before the
  boot continues; one that survives SIGKILL (blocked in the kernel) is only logged.
- **A group- or world-accessible `/etc/shadow` locks every login (D-076, intended).**
  Every image the project builds has it root:root 0600, and `make-disk-image.sh`
  refuses a disk image where it is not; an administrator's `chmod 644 /etc/shadow` is
  repaired from a `slop.rescue` boot.
- The Stage 6 criterion 8 UBSan trap builds now exist for every named component and are
  wired into `make check`, `repro-check` and three UBSan QEMU suites (D-056). `passwd`
  still has no independent security review; D-057 records only a self-review.
- The D-018 maths functions favour accuracy and simplicity over speed: about 0.6 µs
  (`exp`, `log`, `atan`), 0.9 µs (`sin`) and 1.3 µs (`pow`) per `double` call on the
  build host (measured 2026-12-03 with a scratch loop, not a maintained benchmark), where
  a tuned libm takes tens of nanoseconds. Faster paths can come later, with the same
  generated table as the guard.
- The maths table checks results to within 1 ulp; internal errors below that cannot be
  seen by it (dropping π/2's or the atan table's low parts passes; recorded in the
  per-function rows).
- Time zones and `strftime` follow RFC 8536 and C17 where glibc differs (all-year DST,
  footers without transitions, type 0 first, POSIX rules before 1970, rule periods
  across 1 January and order-swapping rules, `%C` below year 1000, `mktime` on
  repeated/skipped hours without a hint); see D-016.
- printf follows C17, not glibc, for `%#g` after a rounding carry (`1.00000e+06`, where
  glibc prints `1.e+06`); see D-015.
- A UBSan trap reports nothing beyond SIGILL; find the check that fired with `objdump -d`
  at the faulting address (D-017).
- The kernel is the host's `linux-zen` image at `/boot/vmlinuz-linux-zen`, which follows
  package upgrades (D-010). A QEMU result is tied to a kernel only through its report's
  `kernel version:` line. Its embedded config could not be extracted, so serial-console
  and initramfs support are proven by an actual boot, nothing more. `KERNEL=` overrides
  the path.
- The initramfs is uncompressed. The Stage 1/2 test archives contain only `/init`; the
  slopinit archives (self-test variants, no-journal and `slopsh-initramfs.cpio`) contain
  slopinit, its tools, Slopbox, Slopsh, test services, units and `/dev/console`.
- At shutdown slopinit logs `umount /dev failed: errno 16` (EBUSY) in every slopinit
  boot, including the ext4 root, because PID 1 still holds `/dev/console` open. The
  filesystem is synced and powers off cleanly in every suite; the message should still be
  handled explicitly (#161).
- Slopsh `$(...)` costs one fork per substitution and its output is never split into
  fields, so `for f in $(ls)`-style scripts need rewriting (D-027); glob results are
  sorted by insertion sort, bounded by the 4,096-argument limit. Backquotes and
  `$((...))` are syntax errors.
- Slopsh here-documents use `memfd_create(2)`; a project-built kernel must keep
  `CONFIG_MEMFD_CREATE` (D-028). `cd` is physical only (no `-L`, no `CDPATH`), and
  case patterns treat expansion results literally, and a here-document inside
  `$(...)` must have its body before the `)`; all go into the POSIX deviation
  table (Stage 5 #7).
- `make run` runs the interactive development shell as root with no login; its output is
  not journaled, and the initramfs cannot keep history across boots. The Stage 6 #9 ext4
  image uses getty/login instead. An interactive shell ignores SIGTERM (POSIX), so the
  `shell` unit has `stop_timeout = 1` and is killed one second into a shutdown.
- Slopsh job control (D-030) has no `kill` builtin (`kill %1`), lists no jobs in
  subshells, sends no SIGHUP to jobs when it exits, and `wait` does not return for a
  stopped job. A Ctrl-C typed in the instant between starting a command and handing it
  the terminal reaches the shell instead (it abandons the rest of the line once the
  command ends). Two host tests rely on short sleeps (0.2–0.3 s) to let a command take
  the terminal or `wait` block; the suite passed in all 9 runs after they were added (2026-12-04).
- Slopsh's prompt is configured only in `~/.slopsh.conf` and only when the editor
  starts (D-101); `PS1`/`PS2`, executable startup files and dynamic prompt commands
  are not supported. The left prompt is limited to 200 cells, the right prompt to 120,
  and the right prompt is hidden on a terminal too narrow for both. A blank line keeps
  the previous status and duration; only a command that runs replaces them.
- Slopbox `cat` reads with `fread` into a large buffer, so on a terminal it prints
  nothing until end of input (Ctrl-D) (#160). Slopbox `wc` ignores its options when it
  reads standard input (`printf 'a\n' | wc -l` prints all three counts; with a file
  operand they work) (#158), and Slopbox `printf` exits 0 when writing its output
  fails (`printf a >&-`; `echo` correctly exits 1) (#159).
- The journal is disk-backed (D-053): `/var/log/slop/journal.log` plus rotated
  `journal.log.N` files, mode 0600, 1 MiB and four files by default. It accepts four
  root-only ingest connections and a query blocks the daemon while its response is
  written. The rate table and the END counters reset when `sloplogd` restarts. `/dev/log`
  records carry no priority and no kernel-log capture exists; the first line of a datagram
  is the self-declared ident. The Stage 6 #9 suite returns a boot-1 record after a reboot;
  host and QEMU tests prove survival of a daemon restart, truncated/corrupt-tail recovery,
  rotation, filters and every `/dev/log` rejection/counter path.
- PID 1's fallback when `sloplogd` is absent is covered by the `slopinit-nolog` QEMU image:
  a `logger` unit points at the missing binary with `restart = always`, and PID 1 records
  the failed exec and keeps retrying with backoff; a `console = no` oneshot writes 80 KiB,
  overflowing the 64 KiB forwarding queue, and completes without blocking PID 1; PID 1
  keeps serving the control socket and supervising `selftest`; `sloplog` exits 1 with
  "cannot connect". Mutation-checked: `restart = no` on `logger` and a queue that waits
  for room instead of dropping both fail the boot.
- A `sloplogd` that dies mid-run (PID 1 reconnecting and flushing its queue to a restarted
  daemon) is not tested in QEMU; the host `logfwd-test` covers only the partial-record
  drop on a lost connection (#163).
- Slopinit runs units without `user` as root, exposes control and journal sockets only
  to root (mode 0600), and stops a service tree by process group, not a cgroup.
  Per-service users (Stage 6 #4, D-050) resolve their IDs at unit load, so a database
  change needs the Stage 6 #8 reload; cgroups wait for a later stage. The self-test
  image's fixed test accounts are fixtures, not the Stage 6 #9 system database.
- A `oneshot` is waited for during boot and is killed after `start_timeout` (default
  30 s; `0` disables the timeout). A `notify` unit is waited for up to `ready_timeout`
  (default 30 s; `0` disables) and a missed deadline is final: it is not retried by the
  restart policy, and its running dependents are stopped and failed (D-052). While PID 1
  waits for a oneshot or notify readiness, it drains service output but does not serve the
  control socket or `signalfd`; a `slopctl start` of such a unit can wait up to that
  timeout. Socket activation and targets are not implemented; reload and `enable --now`
  are (D-052). A failed reload action is reported but not retried automatically.
- The notify readiness socket is owned by the unit's uid/gid (per-unit users, Stage 6
  #4, D-050); units that share a uid, including every root unit, are kept apart only by
  the session check. `/run/slop/notify/` is root-owned 0711 so an
  unprivileged unit can reach its own socket without listing the directory.
- `mount`/`umount2` have no host test because the host must not be mounted; slopinit's
  QEMU suites exercise them.
- GCC `-fanalyzer` cannot model `dup2` replacing descriptors 0–2; `setup_console` and
  `child_exec` carry a local `-Wanalyzer-fd-leak` exemption for that deliberate pattern.
  Every `dup2`, `setsid`/`setpgid`, `sigprocmask`, `open`, `close`, `chdir` and `execve`
  result in those paths is checked at runtime. It also cannot follow pointers stored in a
  reallocated array; `slopbox/fs.c` `collect_names` and `slopbox/sort.c` `merge`
  carry local `-Wanalyzer-malloc-leak` exemptions, and so does `slopsh/functions.c`
  `save_variable`, whose record goes into the caller's `local` frame list (D-028).
- `cppcheck` is not installed (optional); static analysis uses GCC `-fanalyzer`
  (`make analyze`, part of `make check`). `strace` 7.3 is available for debugging.
- The ELF audit resolves relative linker-map input paths from the repository root, so builds
  must run `make` from the repository root.
- Stage 9 was built and tested in the emulated x86_64 setup of D-070 (Docker on an
  arm64 Mac, host suites in a QEMU guest), not on a native x86_64 host. There,
  `slopsh-fuzz` is close to its fixed 90-second budget: one run on 2026-12-05 stopped
  after about 10,800 of its 12,288 inputs (no crash, trap or per-input timeout), the
  final run finished all of them in 67.45 s. `libc-test-debug` needs about 82 s
  there, over the libc script's 60-second per-run limit. The guest's GCC cannot link,
  so `check-env`, `analyze`, `analyze-test` and `repro-check` run in the container
  instead (D-070). The dev image has no `fakeroot`, so the Stage 6 disk and root
  images, `run-test-stage6-disk`, `run-test-stage6-system` and its UBSan variant were
  not run on this branch, and it has rustc 1.100.1, not the pinned 1.96.0, so
  `check-env` fails there. The guest has no Rust toolchain: `clippy` and
  `toolchain-check`'s Rust check run in the container, and `rust-test-run`'s sysroot
  audit case cannot run in the guest (its other seven cases pass). Native x86_64
  `make check` and all QEMU suites have since passed (2026-12-06, *Next tasks* item 7),
  but `libc-test-debug`'s 60-second limit still fails on that slow host (#163).
- The slopnet network images contain the booting kernel's `virtio_net`, `failover`
  and `net_failover` modules (D-071), so they are built only by `make run-tests`, not
  by `make check`, and are reproducible only for one kernel. There is no module
  autoloading.
- slopnet limits (docs/slopnet/README.md): no search domains, cache, EDNS or DNSSEC; the DHCP
  client uses no jitter, no ARP probe or DECLINE, no INIT-REBOOT, no option overload
  or relays, takes the first router only, and needs a server that honours the
  broadcast flag; no DHCPv6 or IPv6 autoconfiguration of our own. Commands that
  change the network are tested only in QEMU; on the host only their refusal paths
  are checked, and only when the user is not root and holds no `CAP_NET_ADMIN`
  (`scripts/tests/hostcaps.py`, D-084; AGENTS.md §7). sloplibc has no `struct timeval`,
  so a C caller of `SO_RCVTIMEO`/`SO_SNDTIMEO` declares it itself (docs/slopnet/README.md shows
  `poll` instead).
- The system's `/etc/resolv.conf` and `/etc/hosts` may have any owner (D-084), and
  only the file at the end of root's symlinks is checked, not the directories on the
  way: if root points either into a directory ordinary users can write (such as
  `/tmp`), any user can supply the file once its target is gone. Documented in
  `slopresolv.h` (D-086); a full-path check (an `openat` walk) is the recorded option
  if a deployment needs it.
- `make check` as root is for the throwaway CI container only (D-087): never run it
  as root on a developer host (AGENTS.md §7).
- The `slopnet dhcp` QEMU test runs against QEMU's built-in DHCP server only; renewal,
  rebinding, NAK and expiry are covered by the simulated-clock host test, not by a
  real server.
- QEMU accelerator and deadlines (D-081): the KVM path runs in CI (since 2026-12-06)
  and on an x86_64 developer host (2026-12-10, e.g. `run-test-gfx` 12.12 s). QEMU's
  default CPU model is kept
  under KVM, so QEMU may print a "host doesn't support requested feature" warning into
  a captured serial log (none in the CI job logs; the serial logs were not checked); no
  suite matches on it. The Mac (D-070), the slowest host, has only whole-suite totals
  for the multi-boot suites, so their per-boot deadlines rest on those totals split by
  the per-boot shares measured on x86_64 (run 47648592442); a per-boot TCG run on the
  Mac would replace the estimate. The UBSan console-login suite booted the normal image
  until 2026-12-06 (D-056 correction); since the fix it has run on the Mac and in CI
  (KVM and TCG), and the UBSan setuid `passwd` runs in QEMU only in that suite.
  GitHub's runners vary from run to run (two TCG runs of the same binaries: normal code
  1.1-1.75x, UBSan code up to 2.7x), so a later, slower TCG run can raise a deadline
  again by the rule. `run-test-spam-unit` took 71-73 s under CI's TCG on two Stage 8
  branches; its deadline is now 180 s (`SPAM_UNIT_TIMEOUT`).
- The Stage 6 root image (D-080) relies on the kernel's ext4 journal replay; Slopinux
  has no `fsck`, so damage the journal cannot repair stays, and a corrupted journal
  makes the root unmountable. `run-test-stage6-crash` covers three cut points per run,
  with QEMU's `cache=writethrough`, not a real disk's write cache or media errors.
- Linker scripts, response files, version scripts and linker plugins are not listed on
  linker-map `LOAD` lines and are outside the audit's map check. None is used today; any
  future linker script must live in the repository (ARCHITECTURE.md §4.1).

## Next tasks (in priority order)

1. Display (owner request 2026-12-10, D-123–D-128). Phases T, G0/G1a, G2a and G3 are
   implemented: VGA text, the explicit `tty` key, dual-console tests, the `bochs` module
   in `gfx-initramfs`, `/dev/fb0` + `/dev/dri/card0`, `sloplibc` `mmap`/`ioctl_int`,
   `slopgfx info/clear/image/text/demo`, 32 bpp fills, rectangles, lines, bounded P6 PPM
   images, RGB blits, an original 5x7 bitmap font with centered text and
   `KD_GRAPHICS`. Next is G4 (keyboard/input/GUI); image scaling/alpha, BMP/PNG (PNG
   needs its own inflate, likely Rust), a key-driven viewer and DRM/vsync are separate
   decisions. A killed `slopgfx` process can leave the VT in graphics mode. The default
   images do not load graphics modules or include `slopgfx`.
2. Stage 8 — SPAM (D-064): item #6 is implemented and tested (D-089); #98, #100 and
   #102 are merged into `main`, and so is item #7 (PR #106, `bbc1175`); its alias
   tree amendment (D-090, 2026-12-06) had three points that the owner confirmed as
   implemented. Item #8 is merged (D-093, PR #110), including the PR #110 review
   fixes and the relayed answers to D-093 I–N and (a)–(h); the owner should confirm
   the relayed answers (D-093 records their provenance). PR #121 (#11 part 1, an
   isolated build sandbox) is open. Next on this chain: #9 part 2,
   repository integration, once the metadata library PR (D-091) lands. Start with
   [docs/spam/HANDOFF.md](spam/HANDOFF.md); docs/spam/README.md/D-089, D-090 and D-093 describe the
   contracts (D-090 supersedes D-089's v1/v2 readability). #10
   uses the merged resolver/TCP API
   with its own I/O limits. #14 is the original compiler `slopcc` (D-064, D-095),
   worked on in parallel: see item 2.
   #81 remains a non-blocking follow-up (#79, #80 and #82 were fixed on `main`).
2. Stage 8 #14, slopcc ([docs/slopcc/README.md](slopcc/README.md) §2, §7): the compiler work
   resumed on 2026-12-12 after the pause of 2026-12-07. 14a (lexer and preprocessor)
   is in review (PR #108: `main` merged, the two findings of the second review round
   fixed); 14b (the parser, D-111, PR #112 on `stage8-14b-slopcc-parser`) is stacked on
   it, with its 2026-12-12 finding fixed and the updated 14a branch merged; 14c
   (semantic analysis, D-113, PR #122 on `stage8-14c-slopcc-sema`) is stacked on 14b,
   with its second review round fixed and the updated 14b branch merged; 14d (code
   generation for integer and pointer code, D-140, PR #185 on
   `stage8-14d-slopcc-codegen`) is stacked on 14c; 14e (floating point, D-143, PR #188 on
   `stage8-14e-slopcc-float`) is stacked on 14d; 14f (variadic functions, structures
   by value, the rest of the ABI, `__int128`, builtins, `__asm__`, D-144, branch
   `stage8-14f-slopcc-abi`) is stacked on 14e and runs 14e's libc-test acceptance part.
   Next is 14g (the assembler `slopas`); handoff in docs/slopcc/README.md §7. The owner answered
   every compiler question on 2026-12-06 and 2026-12-07 (D-095 items 1-29): the
   archiver is `sloparc` and the criteria wording the agents added is approved; the
   choices of the 2026-12-12 review rounds marked "awaiting the owners" are in D-095,
   D-111, D-113, D-140 and D-143.
3. Stage 7 (bugs and known issues, D-032), deferred until after Stage 8 (D-064). It
   collects the Slopbox issues (`wc` options on standard input #158,
   `printf` exit status on write errors #159, `cat` buffering on a terminal #160), the low-severity
   `passwd` residuals recorded in D-057 and the other *Known issues*; its proposed
   criteria need the owner's confirmation before it starts. A bug that blocks current
   work is still fixed in that work.
4. A full independent review before `passwd` is called production-ready (D-048,
   D-059). The D-057 residuals are hardened on `main` (#70, #71; D-082, D-083); the
   review should look at what remains: the stopped-lock-holder
   residual and the delay that is not a guessing limit (D-083), the `slop.rescue` boot
   (D-077) and the refused shadow modes (D-076). Still open there: a per-account
   failure counter for `passwd`.
5. Record a kernel config once a project-built kernel is approved (D-010).
6. CI (D-085): Actions is enabled and has passed on `Slopinux/slopinux`; the owners
   can make the `make check` and `make run-tests` jobs required checks for merging;
   both are repository settings only they can change.
   `ci.yml` no longer passes `TIMEOUT=120`, and `run-tests` requires KVM (D-081);
   its KVM runs and the x86_64 TCG runs (manual `qemu_accel=tcg`) are recorded above.
   Re-derive a deadline by the rule when a suite changes much, from a TCG run's
   `qemu-timing:` lines. The root `make check` job (D-087) passes on current pull
   requests (e.g. PR #154, 2026-12-10).
7. Stage 9 follow-ups: native x86_64 `make check` and all nineteen QEMU suites
   passed again on 2026-12-06 on the SPAM branch before `main` was merged into it
   (evidence above); the merged tree is verified by CI. Port `scripts/dev-container/`
   to `main` so the emulated setup is reproducible; `make run` now has networking (D-098).
