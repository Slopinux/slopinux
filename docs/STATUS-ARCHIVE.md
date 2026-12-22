# Status archive (to 2026-12-22)

Frozen: do not edit or add to it. This is `docs/STATUS.md` as it was at `8c0bf3d6`, before
D-234 moved the current state to one file per component. Everything below this line is
unchanged; "this file" and "the top of this file" in it mean this archive.

---

# Status

Last updated: 2026-12-22. Only verified facts go here (see AGENTS.md §5).

**SPAM key generation #464 (2026-12-22, Claude Opus 5.6).** `spam key generate` names
its files only when both are complete, the public one first (D-233). The regression test
stops the real program halfway through the private key: main left a partial `k`, now
nothing stays and the retry works. It also covers an error and a kill at both
checkpoints and a name taken during the run. `run-test-spam-publish` failed on the
first version (its guest has no `/proc`), so unnamed files are now linked directly
where the kernel allows it; the `/proc` fallback was checked by hand with strace.
PASS: Clippy, `spam-unit-run` (7,604) and `spam-core-run` (as a user and as root in a
user namespace), `spam-build-run` (2,537), `spam-http-repo-run` (885 commands),
`run-test-spam-publish` and `run-test-spam-repo` (KVM). Full `make check` and
`make run-tests` are left to CI.

**#465 test fixes (2026-12-22, Claude Opus 5.6).** slopas lacked `int`, which the
sandbox probe of #437 uses, so `slopas-diff` and `slopcc-codegen-sources` failed. It now
encodes `int $N` as GNU as does, including the one-byte `int $3`; both suites and
`slopas-test` pass. The new operand class also needed a case in the `slopas-fuzz`
generator (found by `stage2-slopas-fuzz` in CI). `run-test-gfx` failed in CI: a second mouse click overflowed QEMU's
PS/2 queue on a busy guest, and the script barrier required its own line. The test now
waits for the first click and accepts a barrier after a prompt. Its limit is 300 s
(owner decision): the full run took 112 s and 141 s on a loaded KVM host. TCG was
not measured. `analyze` reported the descriptors that slopbox (#346) and the
denied-control test (#357) keep open on purpose; both now hold them where the
analyzer sees it. `slopcc-libc-compare` lists `slopgfx/channel.o`, `slopgfx/pty.o`
and slopbox's guard. `analyze`, `slopcc-libc-compare`, both slopbox suites (433
checks) and both graphics suites (330) pass.
The #434 test of recipe-only names expected the ordinary message from the building
commands as root too, where SPAM refuses first (D-112), so `spam-core-run`,
`spam-http-repo-run` and `spam-https-repo-run` failed in `make check (root)`. The test
now expects that refusal; the three suites pass as root (in a user namespace) and as an
ordinary user.

**Combined review branch (2026-12-22, Claude Opus 5.6).** `integration/approved-346-463`
combines all 38 open PRs on e6804ed0: #346, the desktop stack (#348 to #376), #424,
the SPAM stacks (#426 to #439), #442, Stage 10 (#450 to #453) and #460 to #463.
`slopgfx/seat.c` keeps session isolation (#462), the Live device wait (#453) and
the viewer without a mouse (#352). Follow-ups: the Apps menu's Linux VT entry returns
Live users to tty1 like F2; the terminal icon follows the lowercase title (#347);
the nine commands of #346 are in the Stage 10 images.
PASS on the combined code: `make all`, `clippy`, both graphics host suites (330
checks before the last SPAM-only merges), `decisions-check`, Stage 10 layout, seven
installer boots and six Live boots (KVM, OVMF, SlopBoot c634b51). PASS on the SPAM
stack top before merging: `spam-core-run` (11,771 commands, non-root), `spam-unit-run`
(7,604) and `spam-build-run` (2,529). Two older #437 commits lack a model credit, so
the attribution job reports them. Full `make check` and `make run-tests` are left to CI.

**#347 naming review (2026-12-22).** Merged main at `c3479024` and
lowercased component names in the newer documentation and test comments.
The slopsh script-version test passed with mixed-case and lowercase
version 2 markers (exit 2, empty stdout, lowercase diagnostic).
Both slopsh and slopbox passed ELF audits; `decisions-check` passed.
Full suites left to CI.

**#424 README review (2026-12-22).** The component list now links to
slopfetch's package availability section. Verified the link and heading locally.

**#424 guide review (2026-12-22).** The SPAM handoff and slopfetch guide
mark `main` as retired. Checked snapshot and targets lengths and SHA-256
hashes against their parent metadata for `core`, `extra`, `community` and
`dev`. None listed `slopfetch`; `dev` listed `slophello` 1.0.0 and 1.0.1.
Recheck the listings before adding new slopfetch install commands.

**slophello upstream (2026-12-20).** The standalone package now lives in
`Slopinux/slophello`. The Stage 1 source matches its `v1.0.0` tag byte for byte;
`make audit-slophello slophello-test` passed. The [tag release](https://github.com/Slopinux/slophello/actions/runs/50659366304)
succeeded. Check the [live channel notes](spam/LIVE-REPO.md) before installing.

**SPAM review #426 (2026-12-22, D-092 amendment).** Before the fix,
an HTTP primary redirecting to an unconfigured HTTPS origin returned
`net-https` and skipped a healthy mirror. A multi-hop downgrade likewise
skipped the configured HTTPS mirror. Both now permit mirror fallback with
zero connections to the forbidden destination. A downgrade still reports
`net-tls-downgrade` if all servers attempt one. PASS: SPAM unit (7,477),
core (11,662 commands, non-root), HTTP/HTTPS repository (874/774 commands),
publisher and HTTP/HTTPS QEMU, `decisions-check`.
The full local run was interrupted by a server restart. It exposed an
outdated HTTP fuzz model (scenario 10 expected no fallback); the updated
model passed a short run with `SPAM_FUZZ_COUNT=64`. Full coverage awaits CI.
Local `slopcc-libc-repro` hit the deep-path argument limit and the combined
make invocation incorrectly listed `.WAIT` as a command-line goal.

**SPAM repository redirects (#216, 2026-12-20, D-092 amendment).**
Before the fix a redirect to an unconfigured loopback port succeeded. Check
scheme, host and effective port on every hop against this repository's own
servers before lookup. A refused origin permits mirror fallback. Local PASS:
`spam-unit-run` (7,477 checks), `spam-http-repo-run` (874 commands) and
`spam-https-repo-run` (771 commands). Private file checks remain in #216.

**SPAM publisher directory lock (#216, 2026-12-20, D-116 amendment).**
Reproduced a second writer succeeding after the locked `.lock` was unlinked.
Publisher commands now lock the opened directory, reject `/`, and require
publisher ownership and no group/other write permission before cleanup.
Stop old writers before upgrading: file and directory locks do not interact.
Local PASS: `spam-unit-run` (7,462 checks), `spam-core-run` (11,662 commands,
including replacement of `.lock` during publication; root-only cases skipped),
`run-test-spam-publish` (46 checks, KVM, including foreign ownership as root),
`decisions-check`. Redirect restrictions and private file checks remain in #216.

**SPAM review #439 (2026-12-22, base #438 f47f34ff).** `paired_recipes`
checks that invalid and snapshot-only signatures cannot authorize recipe
deletion and that withdrawing 1.0.0 preserves both 2.0.0 archives.
Targeted non-root PASS: 43 publisher and 11 client commands, including
the output check for private keys. Four ELF audits passed (incremental
build with Rust opt-level 0), as did `decisions-check`. Full suites await CI.

**SPAM review #438 (2026-12-22, D-138 question 6 decided).** Builds wait for
the directory lock at lookup and publication. Cleanup remains nonblocking and
names the actual cache directory if an entry changes. Reproduced both `busy`
failures and the missing directory before the fix. The audited build fixture
passed 15 targeted checks across five cases; `decisions-check` passed.
Full suites pending CI. Upgrade older writers before using cleanup.

**SPAM withdrawn recipes (2026-12-21, D-130/D-139, stacked on #438).**
`repo clean` matches signed historical pairs to signed binary removals.
Missing or unverifiable history leaves recipes on disk. Local PASS: QEMU
publisher 46, repository 61, core 218, build 72; unit 7,538 checks.

**SPAM cache cleanup (2026-12-21, D-138, stacked on #437).** `cache clean`
checks both caches first, locking the build cache independently of the work
area. `spam-build-run` passed 2,496 checks including contention and link refusal.

**#437 follow-up (2026-12-22).** Added `fchroot` (472) to the filter and
sandbox probe. Its isolated regression failed before the fix; all 42 BPF
checks passed afterwards. The probe compiled and `decisions-check` passed.
Full sandbox and guest runs are left to CI.

**SPAM build filter (#437, 2026-12-22, D-112, stacked on #434).** The script
and descendants inherit a mandatory x86_64 seccomp filter. Added `open_tree_attr`
after its unit case failed. All 41 isolated BPF checks passed after the fix.
The probe compiled; namespace limit, ABI, errno and fork/exec checks inside
the sandbox await CI (including QEMU).

**#434 recipe-only names (2026-12-22, Claude Opus 5.6).** The refusal said that
source installation is not implemented, although this branch adds it. `install`,
`info`, `fetch-recipe`, `build` and `install --build` now all say that a recipe is
used only with its binary. The extended `selection` case failed with the old
message and passes now; full suites are left to CI.

**#433 build fix (2026-12-22, Claude Opus 5.6).** Merging main kept two identical
`linkat` definitions, one from each side, so sloplibc did not compile. The second
definition and prototype are removed; both files now match main. `make all` passes.

**SPAM HTTPS recipe sources (2026-12-20, D-133 option a, stacked on #426).**
`spam build DIR --ca FILE --sign-key FILE` uses explicit source trust and
same-origin redirects. Local PASS: `spam-unit-run` (7,480 checks),
`spam-build-run` (2,412 checks, non-root, loopback TLS and stand-in runner),
`run-test-spam-build` (62 checks in QEMU), `decisions-check`. Recipe
distribution and `install --build NAME` are still open (D-139).
CI follow-up (#428, 2026-12-21): reproduced the obsolete HTTP-only
recipe fuzz invariant with seed `0x5a3`. Check the serialized scheme
against the parsed TLS flag. `spam-fuzz-run` PASS (12,000 inputs per
family), `clippy-spam-fuzz` and `decisions-check` PASS.

**#429 publisher fixtures (2026-12-22).** Applied the #431 isolated scratch
directory and repository snapshot regression at the base of the recipe stack.
Both test scripts match the focused #431 run byte for byte and parse cleanly.
Full runs are left to CI.

**SPAM #459 (2026-12-22, GPT-6.3 Astra).** The D-112 overlap check recognizes
unrelated `nsfs` namespace handles while requiring a path for the requested ID.
The isolated `mountinfo` table from `spam-sandbox-test` had 3 failures against
439f6645 and passed all 55 checks after the fix. Targeted Clippy and
`make -j1 decisions-check` passed. Full sandbox and guest coverage awaits CI.

**SPAM export #457 (2026-12-22, GPT-6.3 Astra).** D-232 uses #433's
`publish_private` for atomic no-replace export. Requires `O_TMPFILE`, hard
links and `/proc/self/fd`. Before the fix `SIGXFSZ` left 8 bytes; now the
directory stays empty and retry succeeds. Focused `spam-lock-test.py` usage
(21 commands), two writers, dangling symlink, SPAM ELF audit (opt-level 0),
library Clippy and decisions-check passed. Full suites and QEMU await CI.

**slopgfx #455 (2026-12-22).** A busy desktop client keeps its first 16
pending inputs and stays connected. Additional events are lost while full.
Two overflow checks failed before the fix. Normal and UBSan host suites
passed 175 checks each, including ordered recovery and socket closure;
`decisions-check` passed. Full CI and guest validation pending.

**slopbox #346 closed stderr (2026-12-22, Claude Opus 5.6).** With stderr closed,
`tee` and `xxd` could write their messages into an output file. The dispatcher
now reserves descriptor 2 before an applet opens files. Both new content checks
failed before the fix; normal and UBSan slopbox suites pass 433 checks each.
Full suites are left to CI.

**slopbox #346 follow-up (2026-12-22).** `tee` checks stdout before opening
files and stops reading when the last output fails. All five new checks
failed on `5306b6ba` (three timeouts, wrong status and duplicate data).
After the fix, the slopbox ELF audit and all 19 targeted `tee` checks passed.
Full suites are left to CI.

**slopbox #346 review (2026-12-22).** After merging main at `c3479024`,
seven new checks failed in each host suite. `xxd` now checks open descriptors
via `fileno` before truncation, protects stdin and hard links, and rejects
offset-only records before padding. `tee` reports broken stdout and finishes
both file copies. Normal and UBSan slopbox suites passed 424 checks each;
`decisions-check` passed. Full builds and guest checks await CI.

**Greeter wipe checks (#376, 2026-12-22).** The authentication suite passed
with both `prompt` wipes removed before the fix. It now checks the audited
normal and UBSan `slopgfx` binaries. Removing either wipe separately failed
both builds' checks. With both restored, `slopuser-auth-test-run` passed
with no skips and `component-selectors-test` passed 17 checks after updating
its disassembly fixture for `login_verify` and `prompt`. Full suites left to CI.

**Graphical password renewal (#376, 2026-12-22).** After merging #371
at `9f9fd3f9`, compilation reproduced the missing fourth argument.
The greeter now rejects mandatory renewal through the shared verifier.
Both graphics binaries and both test binaries passed ELF audit. Verified
`slop_wipe` calls in the prompt and verifier in both graphics builds.
The `renew` guest regression awaits CI. The slopcc build now supplies
the login headers and link inputs. Dry runs checked include flags and
matched all four graphics link lists to GCC in order; no slopcc build run.

**Graphical login review (#376, 2026-12-22).** The prompt watches the VT
supervisor. Text restoration waits for both login processes to release
their pipe. Discard pending input, distinguish cancel, rejection and
prompt failure, and set the D-093 terminal environment. Document the
`no_new_privs` limit on `passwd`. Normal and UBSan compilation of the
three changed C files, GCC analysis, Python frame and prompt parsing
smoke checks and `decisions-check` passed. Full builds and the expanded
guest checks in `run-test-gfx` remain for CI.

**Graphical login (2026-12-19, D-217).** The dedicated graphics image
accepts `slopgfx login` from its serial root shell. A keyboard-only
prompt verifies a local account, then the desktop starts a terminal
under its UID/GID. No root desktop, clipboard or SlopUI during login.
After a first timeout during shutdown, full `make run-tests` passed
with 240 graphics checks including masking, wrong password and root
rejection, no serial echo, Alice's UID 1000 and clean poweroff. The
normal and UBSan graphics builds passed ELF audits and 283 host checks
each. Static analysis passed 37 C sources after descriptor cleanup.

**Login wipe review (#371, D-082).** The binary check now requires wipes
in both `login_verify` and `main`. Removing the verifier wipe passed the
old test and failed the new one in both builds. With it restored, the
auth suite and `make run-tests` passed (51 console checks per build).
Local `make check` hit the 510 s `userdb-fuzz` debug timeout, also seen
in isolation. All three builds passed 10,000 cases each on the serial
run before a server restart interrupted the remaining checks; check CI.

**Login policy (2026-12-19, D-216).** The console now uses
`slopuser/login-policy.c` for trusted account verification, password
wiping, failure journaling and retry delay. Normal and UBSan login
binaries passed the ELF audits and 51 QEMU checks each.

**Desktop icon review (#369, D-218).** `test_manager` samples the launcher
colour for every catalogue entry. Breaking the four previously unchecked
titles passed all 289 original checks and now fails four. Breaking all seven
trips every new check. With the mappings restored, normal and UBSan host
graphics suites passed 296 checks each, along with `decisions-check`.
Full host and QEMU runs are left to CI.

**SlopPad integration (#368, 2026-12-22).** Merged #360 at `588c0920`.
SlopUI checks the app type before printing a requested line or number.
Normal and UBSan host graphics passed 300 checks each, along with the
directory fixtures, gfx-lab and `decisions-check`. Full suites left to CI.

**SlopPad review (#368, D-213).** Ctrl+S repeats and unchanged saves
preserve filenames. Failed writes and closes trigger cleanup. The footer
reports exhausted names and oversized typing or paste. Five regression
checks failed before the fixes. Normal and UBSan host graphics suites
passed 287 checks each. QEMU graphics passed 225 checks including a
1.4-second Ctrl+S hold, a subsequent edit and both UTF-8 copies.
Full `make run-tests` passed. The first `make check` missed slopsh's
SIGTTIN notification in `test_interactive_job_control`; the unchanged
standalone slopsh suite passed all 183 tests on retry.

**Alpine wallpaper (2026-12-19, D-215).** Render the sunset and three
mountain ridges once into the retained desktop background. Graphics
host suites passed 283 checks per build including restoration after
the last window closes. SlopFiles passed `make check` and `make run-tests`
(217 graphics checks); integrated SlopPad passed `make run-tests` (222).

**Desktop icons (2026-12-19, D-218).** All seven applications have
matching launcher and taskbar icons. Task titles scale to fit. Normal
and UBSan graphics builds passed 282 checks each and the ELF audits.

**SlopPad (2026-12-19, D-213).** `slopgfx desktop pad` edits notes up to
128 lines of 64 cells. Reuse the text field editor, desktop clipboard
and scoped automation for the active line. Save copy writes a new UTF-8
file in the guest's temporary `/tmp`. No reopening or shutdown prompt.
Normal and UBSan host graphics suites passed 280 checks each; ELF audits,
analysis (36 C sources), decision and dependency checks passed.

**SlopFiles review #360 (2026-12-22).** Up finds a surviving ancestor,
search-only parents permit traversal and 65-cell paths report “Path too long”.
All three failed before the fix. Both graphics host variants passed 274
checks plus 10 directory checks each as a non-root user, including sorting,
symlinks, preservation and truncation. `decisions-check` passed. Full host
and guest suites left to CI by owner request.

**SlopFiles (2026-12-19, D-212).** `slopgfx desktop files` browses
directories and displays file types and regular-file sizes. The unprivileged
client supports keyboard and pointer navigation, plus SlopUI path, selection,
Up and Refresh controls. See `/etc/slop/files.sl`. Read-only, no symlink
traversal, 64-cell paths, up to 512 entries. Both graphics host variants
passed 274 checks each, ELF audits and analysis (35 C sources) passed,
as did decision and dependency checks.

**#359 Cut on close (2026-12-22).** Closing a focused field window keeps
queued edits through Ctrl+X under the existing deadline. Ctrl+A/Ctrl+X/close
failed before the fix. Normal and UBSan graphics tests passed (293 each),
as did `decisions-check`. Full checks and QEMU are left to draft CI.

**Clipboard review #359 (2026-12-22).** Queued Ctrl+C survives focus
changes and drains earlier edits before close within the existing deadline.
Cut and paste still require focus. A paste in another window can precede
the source commit (see the slopgfx README). Both regressions failed before
the fix. After merging #357 at `3af16875`, its resize test failed because
it expected raw Ctrl+V. It now checks the focused window's FIELD_PASTE
payload and serial. `make -j1 slopgfx-test-run decisions-check` passed
(280 checks, test ELF audit and three gfx-lab groups). Full suites and
QEMU were not run locally for this revision.

**Desktop clipboard (2026-12-19, D-211).** Copy, cut and paste a line
between Text Fields windows with Ctrl+C/X/V. Copies survive source closure
but not desktop teardown. Both host variants passed 267 checks each,
ELF audits and analysis of 34 C sources passed. `run-tests` passed with
208 graphics checks on KVM (81.45 s), including a fresh clipboard and
pasting into another process after the source exits.

**#357 Enter during resize (2026-12-22).** Field windows retain `ACTIVATE`
between typed keys. The a/Enter/b/Ctrl+V regression failed before the fix.
Normal and UBSan graphics tests passed (284 each), as did `decisions-check`.
Full checks and QEMU are left to draft CI.

**#357 Text Fields review (2026-12-22, D-210).** Resize preserves queued
field keys and still drops pointer presses. Cross-app `get` reports denial.
The resize and both diagnostic regressions failed before the fixes.
Before merging #356 at `08d3ccc9`, `make -j1 slopgfx-test-run` passed
272 checks, the ELF audit and all three
gfx-lab groups, including the #356 focus checks in the host suite.
UBSan was interrupted by a server restart. Full suites and QEMU await CI.

**#354 decoder coverage (2026-12-22).** Added a guard page after the
fixture input and four cases for the stored block, dynamic code lengths,
pixel cap and Paeth predictor. Both audited builds passed 88 fixtures,
500 zlib comparisons and 500 short-buffer checks. Full suites left to CI.

**Display G2e review #354 (2026-12-22, D-207).** PNG now ignores the
unused high bytes of grayscale and RGB transparency keys and handles the
reserved chunk-name bit under the unknown-chunk rules. Both acceptance
cases failed before the fix. Normal and UBSan each passed 245 checks,
84 decoder fixtures and 500 Python zlib comparisons with matching short
buffer rejections. `decisions-check` and `make run-tests` passed (190
framebuffer checks including the split-IDAT viewer screenshot). The first
`make check` timed out in `userdb-fuzz` (debug allocator, 510 seconds).

**#356 focus review (2026-12-21, D-209).** The focus outline uses the
button text colour. Both Increment backgrounds failed the new host checks
with the old white outline. Normal and UBSan graphics suites now pass
255 checks each. QEMU verifies that a click on Pause clears Language
focus and a scripted pause/resume clears Increment focus. Removing each
clearing condition separately broke its corresponding test. `make run-tests`
passed; the graphics suite passed 201 checks on both KVM and TCG.

**SlopUI Text Fields (2026-12-19, D-210).** `slopgfx desktop fields`
opens two editable lines with Polish input, selection, horizontal scrolling
and a private clipboard. The example `/etc/slop/fields.sl` uses `slopui set`
and `get` on the selected instance. The 64-cell limit applies per line.
Normal and UBSan host graphics suites passed 263 checks each, including
invalid field payloads, Polish editing and paste capacity. Both binaries
passed ELF audits, analysis passed for 34 C sources, and the decision and
dependency checks passed.

**SlopUI focus (2026-12-19, D-209).** Tab and Shift+Tab traverse enabled
Counter buttons. Space and Enter activate the outlined control. Script
targets remain independent of keyboard selection. Both graphics suites
passed 253 host checks each; normal and UBSan binaries passed ELF audits.
`check` and `run-tests` passed including 195 graphics checks under KVM.

**SlopUI buttons (2026-12-19, D-208).** Counter and Palette share drawing
and hit testing. Counter exposes increment, pause/resume and language to
`slopui click` and `get` under the existing single-window grant. See the
graphics overlay's `/etc/slop/counter.sl`. Both host variants passed 250
checks each, including disabled hits and mismatched action acknowledgements.
`run-tests` passed including 192 graphics checks on KVM (87.49 s), with
translated output, three scripted clicks and read-only rejection.

**Display G2e (2026-12-19, D-207).** Both image commands decode 8-bit,
non-interlaced PNG with a fixed-workspace RFC 1950/1951 decoder. Supports
all five colour types and filters, palette transparency, split IDAT and
alpha over the selected background. Normal and UBSan graphics builds
passed 245 checks each; ELF audits, analysis (32 C sources), dependency
and decision checks passed. A host cross-check against Python zlib passed
500 independent streams and rejected each undersized output buffer.
`run-tests` passed including 189 graphics checks on KVM (72.42 s).

**#352 viewer review (2026-12-22).** Redraw fills only the margins. Both
geometry regressions failed with the old full-screen fill. The host suites
passed 245 checks each (normal and UBSan), including Q, Esc, F2, arrow
repeat and SYN_DROPPED recovery. Both graphics ELF audits, decisions-check
and both simulated capture checks from #351 passed. Viewer renderer SIGKILL,
restart with Q and F2 VT recovery await guest verification in CI.

**#351 screenshot review (2026-12-22).** Centered PPM and text captures
now wait for all sampled pixels in one frame. Local simulated QMP replays
failed on the first frame before the change and passed on the third after it.
The delayed-frame checks reject `any`, unconditional success and success
on timeout. Guest verification is pending CI.

**Display G2d (2026-12-19, D-206).** `slopgfx view FILE [--background RRGGBB]`
opens one BMP or PPM on supervised tty1. Fit and actual size are separate
zoom bases. Zoom up to 16×, pan with arrows, centre with Home and hide the
key strip with H. No mouse or extra scaled buffer. Both graphics host suites
passed 239 checks each, including crop bounds, stride padding, zoom centre
and reset. Normal and UBSan binaries and tests passed the ELF audits.
`run-tests` passed including 187 graphics checks on KVM (87.26 s).
QMP verified both image formats, controls, zoom, panning, recentring,
actual size, fit and VT recovery on Esc and SIGTERM.

**BMP screenshot (2026-12-19).** Two #357 QEMU runs captured only console
colours after the serial image message. The BMP test now waits for all six
pixel samples in one scanout within the two-second hold. The delayed-frame
regression failed with the original single capture and passed with the
bounded wait. The same stale console appeared on the fitted PPM screenshot
in the next QEMU run; use the same wait for all five fit samples.

**Display G2c (2026-12-19, D-205).** `slopgfx image` detects Windows BMP
and P6 PPM by signature. BMP supports 24/32-bit RGB and standard 32-bit
bitfields. Explicit V4/V5 alpha blends against `--background RRGGBB`
(default black). Both host builds passed 230 checks each, including every
truncated prefix of the V4 fixture. `run-tests` passed with 176 graphics
checks on KVM (69.48 s), including the scaled BMP's three opacity levels,
margin colour and VT release. ELF audits, analysis (29 C sources), decision
and dependency checks passed. No compressed or paletted BMP, profiles or PNG.

**Benchmark CI fix #349 (2026-12-22).** GCC emitted `memcpy` for the scene
copies in `desktop_bench` while slopcc copied inline. Both copies now call
`memcpy` explicitly. Targeted `nm -u` comparisons with GCC 16.2.1 and the
existing local slopcc reproduced the GCC-only symbol in normal and UBSan
`bench.o` before the fix; all 21 undefined symbols matched in each pair
afterwards. Full `slopcc-libc-compare` and image checks remain with CI.

**Terminal integration #349 (2026-12-22).** Merged #348 through `105f7483`.
Both graphics host builds passed 220 checks each and `decisions-check` passed.
Full validation of this merge is left to CI. The earlier local run on
`f30314f7` logged `/bin/sh: Argument list too long` in `slopcc-libc-repro`
before the server restart interrupted the run.

**Terminal review #349 (2026-12-22, before integration).** Enable `IUTF8` before forking the
shell. In KVM, Backspace after `ł` previously left byte `0xc5` in the file;
the same `cat` test now writes exactly `7\n`. Reflow retains coloured partial
line and display erases and honours a newline replacing an old soft wrap.
All three host regressions failed before the fixes. `make check` and
`make run-tests` passed, including 217 graphics checks per host build
(normal and UBSan) and 165 on KVM with Linux 7.3.9-zen1-1-zen.

**Display G2b (2026-12-19, D-204).** `slopgfx image FILE.ppm --fit`
scales up or down to the screen, keeping proportions. `--scale 1..16`
replicates pixels. Both sample directly into the framebuffer with no
scaled allocation. Normal and UBSan host suites passed 221 checks each,
including thin images, padding, clipping and short RGB storage. ELF audits,
targeted analysis (28 C sources), decision and dependency checks passed.
`run-tests` passed, including 172 graphics checks on KVM (66.65 s):
invalid options, zoom geometry, fitted colour boundaries, black bars
and return to text mode.

**Display terminal accents (2026-12-19, D-203).** The terminal composes
67 ASCII-letter/mark pairs in place, including after a split PTY read or
resize. Checked the full set against Python's Unicode NFD data. Six new
host cases failed before implementation. Both builds now pass 214 checks,
including two additional cases where reflow moves the base to the preceding
live row or into history. ELF audits and analysis of 28 C sources passed.
`run-tests` passed, including 164 graphics checks on KVM (67.42 s): a
decomposed `é` fits in column 29 and maximising rejoins `éŁ2`.
Stacked accents and double-width text remain unsupported.

**Display terminal glyphs (2026-12-19, D-202).** Added Latin-1 Supplement,
six arrows, 33 box-drawing characters and all 32 Block Elements. Full-cell
strokes join across text gutters. Normal and UBSan host suites passed 206
checks each; both binaries and both test builds passed the ELF audit.
`run-tests` passed, including 163 graphics checks on KVM (63.79 s), with
a framebuffer check of both joins in `┌─┐`. Targeted analysis passed on 28
C sources. Mixed-weight boxes and combining accents remain unsupported.

**Display terminal (2026-12-19, D-201).** `slopgfx desktop terminal` decodes
UTF-8 across PTY reads, displays Polish letters and accepts them with right
Alt and optional Shift. Resize reflows automatically wrapped lines, colours,
cursor and scrollback within a fixed memory bound. Other non-ASCII glyphs
render as `?`. Both host suites passed 199 checks each, including an erased
continuation that previously overwrote the next hard line on resize.
`run-tests` passed before the final keyboard change. Final `run-test-gfx`
passed 162 checks (KVM, 64.36 s), including the wrap and rejoin of `Ł2` and
Shift+AltGr+L through slopsh. Targeted analysis passed on 27 C sources.

**Display review #348 (2026-12-22, D-199).** Benchmark layers now use IDs
above the wallpaper and all six window slots. Restore the original scene
before freeing their shared block. Discard clicks before HELLO establishes
client bounds. The three new host checks failed before the fixes; normal
and UBSan now pass 191 checks each. KVM passed 165 graphics checks including
both benchmarks and denial of inspect and press after relaunch in slot one.
`decisions-check`, `object-deps-test` and `run-tests` passed. The first
`run-tests` stopped at two staged-stop assertions in `passwd-lock`; the
unchanged suite passed all 226 checks on the full rerun.

**#453 integration (2026-12-22).** Merged #452 at `7e58f237`, including
the #451 mount and ext4 sentinel checks for all six Live cases and the
full stick hash for USB boots. The loader check uses #453's gitlink
`c634b51`. Both Stage 10 ELF audits, 10 pin checks, three layout tests
(also under umask 077), three Live host tests, decisions-check, Slopgfx
build/audit, 172 graphics checks and gfx-lab passed. No ISO or QEMU run.

**Live review #453 (D-231, 2026-12-22).** Live input discovery now shares
four seconds of retries. Esc and F2 exit to tty1. The session reports the
failure and prints the manual desktop command after a failed launch.
Slopgfx build/audit, 172 host checks, gfx-lab, Stage 10 tool audits and
two layout tests, and decisions-check passed. Simulated console responses
confirmed the harness now rejects ignored T and a wrong fallback reason.
No ISO, QEMU or full suites run for this revision. Next: run all six
`run-test-live` boots including USB graphics, F2 and delayed mouse attach;
CI runs `stage10-test` but neither Stage 10 media gate. Preserve c634b51
when merging Slopinux/slopboot#1 before this PR.

**Slopinux Live modes (D-231, 2026-12-21).** SlopBoot c634b51 offers
G for Slopgfx with a PTY terminal and T for text; the eight-second default
is text. Esc or unavailable graphics leads to the tty1 root console.
`run-test-live` passed five KVM/OVMF boots (G, T, default, V and G without
a mouse), including uid 65534 in the graphical terminal. The seven Stage 10
installer/disk boots, two layout tests and eight SlopBoot firmware tests
passed. Two Live builds with kernel 7.3.9-zen1-1-zen matched by SHA-256.
Full host and guest regressions launched separately. Physical hardware and
integration with the pending graphical application PRs remain untested.

**#452 SlopBoot revision review (2026-12-22).** The media targets previously
built a loader one commit behind in the offline regression. They now require
the committed gitlink by default (D-230). All 10 pin checks, two layout
tests, `decisions-check` and the real 5632-byte EFI audit including six
negative cases passed. Uncommitted loader edits remain possible. Full suites
and media boots were not rerun for this fix; verify the separate OVMF gates
before release.

**SlopBoot (D-230, `stage10/slopboot`, 2026-12-21).** The `slopboot`
submodule pins `Slopinux/slopboot` at 4ddb418. Initialize it with
`git submodule update --init -- slopboot` before building media.
`make slopboot` passed the PE checks and six negative cases; the separate
firmware suite passed seven OVMF failure cases. Extracted `BOOTX64.EFI`
from disk, installer ISO and Live ISO matched the standalone 5632-byte
build by SHA-256. KVM/OVMF passed `run-test-stage10` (seven boots) and
`run-test-live` (optical default, USB verbose, checked `/proc/cmdline`)
with Linux 7.3.9-zen1-1-zen. Layout and decision checks passed. The full
host and guest suites were launched separately. Hardware remains untested.

**#451 Live test review (2026-12-22).** The old check accepted a mounted
USB partition, mounted optical disc and `/dev/sda2` root. All three are
now rejected. `make -j1 stage10-test` passed both ELF audits, layout and
Live host regressions including a USB tail write. Sentinel creation and
ext4 signature/label checked separately. Next: run `run-test-live` with
the new serial markers, ext4 disk and full USB hash; the boot results
below predate these checks. CI omits both Stage 10 firmware targets.
Merged #450 through a3089b43. The Live-only welcome files now use its explicit
0644 copy rule; the regression reproduced a 0600 motd before the fix.

**Stage 10 Live (D-229, `stage10/live-iso`, 2026-12-21).** `make live-iso`
builds `slopinux-live.iso` separately from the installer. Two builds with
7.3.9-zen1-1-zen matched byte for byte. KVM/OVMF passed optical and USB
boots, including a writable 1 GiB USB image with PS/2 disabled, keyboard
input, mount checks, poweroff and unchanged secondary disk. All seven
installer boots passed after sharing the system tree. Physical hardware
remains untested. See the README for raw USB writing and root access risks.

**PR #451 CI (2026-12-21).** The passwd lock probe now rechecks the
transaction stage after `waitpid` confirms SIGSTOP. CI had stopped a
staged writer after rename, invalidating the password for later checks.
The KVM regression forced that late stop and passed all 227 checks
in 73.09 s with unchanged deadlines. Full host and guest suites started
separately. Production `passwd` is unchanged.

**Stage 10 review #450 (2026-12-22).** Merged `main` through 439f6645. D-228
now checks guest block-cache invalidation before read-back. The firmware
test measures virtio reads after confirmation via QMP. A simulated QMP
exchange rejected zero and one-byte-short reads and accepted 321 MiB.
The layout regression reproduced 0700 and 0775 `/init` modes before
the fix. All four source/builder mask pairs and Stage 6 link parity passed
afterwards, as did both ELF audits (7/7) and `decisions-check`. #346 is
open; whichever PR merges second must keep the command sets in sync.
Next: rerun `run-test-stage10` on the revised installer; no media builds,
firmware boots or full suites in this review. Earlier boot results below
apply to the original revision.

**Stage 10 UEFI installation (D-228, `stage10/boot-install`, 2026-12-21).**
`make image` produces a 321 MiB disk with a FAT32 ESP and a 256 MiB ext4
root. `make iso` adds an El Torito installer. See the README for VM usage.
The installed system uses serial login and a persistent journal. Test accounts,
test services and fixed passwords are absent. First boot provisions the
requested user and root, then permanently replaces setup with slopinit.
`stage10-test` passed (two 7/7 ELF audits and layout), as did `decisions-check`.
KVM `run-test-stage10` passed seven firmware boots on Linux 7.3.9-zen1-1-zen:
wrong size, nonempty last byte, cancellation, verified installation, password
mismatch, resumed setup and persistence. Two build directories reproduced
both outputs byte for byte. The first full `run-tests` hit the 60 s boot-line
wait in `run-test-login-ubsan-slopcc` during a rebuild; the correct boot line
appeared later. Media testing is separate from the default regression suites.

**Combined review branch (2026-12-22, Claude Opus 5.6).** `integration/approved-430-446`
combines #430, #444, #445 and #446 on c3479024. #444 conflicted only in the
status history. #445 conflicted in `slopuser/auth.c`: main's `auth_aging_at`
rules are kept and `auth_aging` reads the day through `aging_time`, so the
fixed test day (#440) covers both checks and writes. Passed on the combined
code: `passwd-test-run`, `passwd-test-ubsan-run`, `slopuser-auth-test-run`,
`logfwd-test-run` (12), `stage6-journal-test` and `decisions-check`. The
slopcc suites, full `make check` and `make run-tests` are left to CI.

**Review #430 (2026-12-21, Claude Opus 5.6).** After merging main at c3479024,
null-based address constants (the `offsetof` idiom) are recognized through
`_Generic` (#398). The dot, arrow and array forms trapped falsely before the
fix and pass now; a real null read still traps. `slopcc-ubsan-test` passed
4,289 checks covering 1,395 cases. Full `make check` passed on 19e43386
(kernel 7.3.9-zen1-1-zen). `make run-tests` was not rerun locally after
the merge and is left to CI.

**Combined review branch (2026-12-21, Codex GPT-6).** `integration/approved-120-449`
combines #120, #408, #409, #435, #443 and #449 on cb625b87. Only the status
history and decision index conflicted. Local integration checks passed for
slopbox (275 each) and sloplog (91 each) in normal and UBSan builds,
authentication and the VGA console (11). Both normal and UBSan guests
passed slopinit and console login (121 checks each for login).
GNU as comparisons were enabled for slopas (7,184 checks). Codegen passed
695 checks each with relative and absolute build paths. The self-host
comparison passed its control and 25 mutations with `PYTHON="python3 -B"`.
Rust linker, package policy, bootstrap and decision checks passed.

**#425 relative libc paths (2026-12-21).** Resolve suite binaries from the
repository root before changing into each scratch directory. The overlap
test now exercises a relative path even with an absolute BUILD. It reproduced
exit 127 before the fix and passed with both BUILD forms afterwards.
All four libc variants and 22 limit checks passed.

**#425 package-order review (2026-12-21).** The ELF audit now receives
the interpreter and its options as separate arguments. The real package
transitions failed with `PYTHON="python3 -B"` before the fix and passed
with python3, -B and -I -B afterwards. `slopcc-libc-repro` passed both clean
builds and the package-order regression. After merging main the journal
replays (4), KVM Stage 6 crash (93) and system (54) checks passed.

**Review #425:** incorporated #436's journal checks from `c51689c6`.
The original reader accepted both a shell history suggestion and a record
from another service. It now requires the service, numeric PID and exact
message. PASS: four replay tests, QEMU Stage 6 system (54), crash (93)
and `decisions-check`.

**Stage 7 slopcc fixes (2026-12-20, `stage7-hard-slopcc`).** #367 preserves
aggregate values across side effects (D-221); `argvalue` now gets 5 and 6
instead of 999 in both new cases. #395 applies D-081 to the shared compiler
suite limits. #396–398 check folded and `_Generic`-selected floating stores
against the field width and preserve address-only context through `_Generic`.
Passed with and without `-O1`: `slopcc-run-test` (490 checks),
`slopcc-codegen-test` (687) and `slopcc-ubsan-test` (4,277 checks covering
1,391 cases). `slopcc-limits-test` and `slopcc-stage2-suites-check` passed.
PR #430 depends on #425. Full `make check` passed, including all 11 `-O1`
suites and two byte-identical clean slopcc builds. Full `make run-tests`
passed on KVM (38 QEMU boot PASS reports, kernel 7.3.9-zen1-1-zen).

**Stage 7 ordered fixes (2026-12-20, branch `stage7-medium-issues`).**
Assembly output keeps empty macro gaps (#361, D-220). The pragma writer
protects trailing backslashes (#362); the current directive filter already
rejects the reported `#pragma foo`, so the regression feeds the writer directly.
Anonymous member qualifiers, selected `_Generic` lvalues, `_Alignas` across
declarations and static `_Bool` fields are covered by #364–366 and #377.
Empty `.data` after TLS and overlapping wrap names now respect alignment
and exact matches (#378–379); slopas rejects subtraction-first symbol
expressions (#381). Passed: `slopcc-test` (426), `slopcc-diff` (400 runs),
`slopcc-sema-test` (876), `slopcc-sema-diff`, `slopcc-codegen-test` (687),
`slopld-test` (851), `slopas-test` with GNU as (7,168).
Stage 6 retries logger startup and excludes old console echoes (#382):
the two replay cases and QEMU crash (93) and system (54) checks passed.
Private libc fixtures (#390) passed forced overlap, limits and all four
GCC variants. `slopcc-packages` pins the unoptimized recipe input (#401);
the prepared tools reproduced the packaged `slophello` byte for byte
after default → `-O1` → default builds in one directory.
The owner's extra build fix defers repeated `$(SLOPB)` prefixes to the inner
make. The deep worktree reproducer failed with `Argument list too long`
before the fix and passed afterwards, including command replay. The second
clean slopcc build now exercises a long path. Keep tagged libc outputs for
the post-run UBSan comparison; only the two stream fixtures are private.
Full `make run-tests` passed on KVM (7.3.8-zen1-1-zen). After the host
toolchain update and installation of qemu-user 11.1.4, full `make -k -j7
check` passed in a fresh build tree (Rust 1.100.1, 7.3.9-zen1-1-zen),
including instruction counts, both reproducibility tests, UBSan comparisons
and byte-identical stage 2/3 tools at both optimization levels.

**Review #408.** Paired records containing only whitespace or a blank
command after a real one passed before the fix. Both now fail with the
offending paths. `PYTHON="python3 -B"` previously raised FileNotFoundError.
With real stage 2/3 trees the control and all 25 planted differences pass
with both the default and that override. `decisions-check` passed.

**Issue #400: slopcc self-host comparison validates both command records (branch
`fix/400-command-records`, 2026-12-20, OpenCode DeepSeek V4.1 Flash 1214).** `scripts/slopcc-build.py compare` now rejects a missing, empty, non-NUL-terminated or empty-command record in either tree with a clean failure and message before normalizing paths, instead of passing two empty/truncated records or raising `FileNotFoundError`; `tests/slopcc/selfhost_compare_test.py` adds paired `record-empty` and `record-truncated` cases and `record-missing` (23 planted differences in all), checking the error messages. Verified on synthetic tiny stage-2/stage-3 trees under `build/test/synth/` (not committed; no real stage-2/3 trees exist in this worktree): `BUILD=... SLOPCC2=... SLOPCC3=... PYTHON=python3 python3 tests/slopcc/selfhost_compare_test.py` PASS (control and 23 cases) after the fix; before the fix only the 3 new cases failed (paired empty and truncated records passed the comparison with 0 and 4 recorded commands; the missing record raised `FileNotFoundError`). Not run: `make slopcc-selfhost-compare-test`, `make check`, `make run-tests` with the real built stage-2/stage-3 trees.

**Optional Rust review fixes (#286, `fix/286-rust-port`, D-227, 2026-12-21).**
The `std` guest now checks `ReadDir: Send + Sync`, four Linux error kinds,
partial vectored I/O, exec failure after closing standard streams, large
dual-stream output without a reader thread and reaping on read errors.
The trait check failed to compile before the fix; all 11 runtime cases
reported failures before their fixes. `run-test-rust-std` passed on KVM
(kernel 7.3.9-zen1-1-zen, 25 link inputs, ELF 7/7), as did `gcc -fanalyzer`
on the changed C fixture.

`rust-linker-test` passed after reproducing the bad links, replacement of
non-regular outputs, missing strip and verbatim options, stale bootstrap
caches and foreign `.rlib` members. A separate Slopinux cross-link with
rustc 1.100.1, `-lstatic:+verbatim=odd.a` and both `-Cstrip` modes passed;
the host Linux target's RELRO options remain outside this linker's scope.
`elf-audit-test` passed 56 cases plus parser tests; `toolchain-check` now
passes with `BUILD=build/286-relative/r6`. PASS: `decisions-check`,
`decisions-check-test`, `run-test-images-test`, `run-tests-order-test`,
`initramfs-deps-test`.

Clean rebuild: `build/286n/rust-native-toolchain/rust-1.100.1-x86_64.slpkg`,
108,369,042 bytes, SHA-256
`5f6007846d540186dcaa1103102d87d921d8cfe7b6bb37fec1fbd11e1f311ccc`.
Unstripped ELF and map audits passed (261 inputs for `rustc`, 27 for
`rust-slopld`); package audit 2,065 checks, 0 failed, 70 entries,
257,591,725 unpacked bytes, stripped tools 212,765,120 and 1,107,328 bytes.
`run-test-rust-native` passed all 10 checks on KVM in 65 s with 2 GiB and
kernel 7.3.9-zen1-1-zen: SPAM install/verify, compile, link, run, remove,
and base `slophello`. This supersedes the older #243 measurements. Local
test key only; nothing published. Adding the host's `crt1.o` to a copy of
the rebuilt `libstd` produced `E_RLIB_MEMBER`. The full `make run-tests`
passed under KVM. `make -k -j6 -Otarget check` passed including both
reproducibility suites. Both commands used
`KERNEL=/usr/lib/modules/7.3.9-zen1-1-zen/vmlinuz`: the initial check
without that override could not read `/boot/vmlinuz-linux-zen`.

**Review #409.** Both assembler builds rejected undefined `..ext` and
`..weak` despite explicit global and weak bindings. Restricting the
temporary-symbol diagnostic to locals retains both relocations. PASS:
`slopas-test` (6,616), also with `SLOPAS_TEST_GAS=1` (7,164 including
the updated object against GNU as), and `decisions-check`.

**slopas: labels whose names begin with two dots (issue #372, branch `fix/372-dot-labels`,
2026-12-20, OpenCode agent DeepSeek V4.1 Flash 1214).** GNU `as` 2.47 leaves labels whose
names begin with `.L` or two dots (`..`, `...`, `..foo`) out of the symbol table unless a
directive makes them global or weak or a relocation names them; `assym.c` now gives all of
them the temporary handling `.L` names already had. New `tests/slopcc/as/obj/dot-labels.s`
covers an ordinary local label, `..two`, `..`, `...` and an explicitly global `..global`
label. It failed on `slopas` and `slopas-ubsan` before the fix and matches GNU `as` after.
PASS: `make slopas -j2` (builds and audits `slopas`, `slopas-ubsan`, `slopas-fuzz`);
`SLOPAS_TEST_GAS=1 make slopas-test` (7,164 checks, 0 failures, both builds and GNU `as`
comparison of the object cases); a manual GNU `as` comparison of 15 dot-label/directive
forms (all equal). Not run: `slopas-diff`, `slopas-fuzz`, `make check`, `make run-tests`.
No decision record needed: this matches GNU `as` without a new design choice.

**slopcc codegen paths (#448, 2026-12-21).** The driver tests now resolve
`BUILD` and `SLOPCC_TOOLS` from the repository root before running either
compiler in a scratch directory. Reproduced `FileNotFoundError` at `-S`
default output. Both new path checks in `test_run_selftest.py` failed before
the fix and passed afterwards. `slopcc-codegen-test` passed 691 checks each
with relative and absolute `BUILD` and with `-O1` and both paths relative.

**CI #433, journal flood fixture (2026-12-21).** A fast reader reproduced
both failures: the helper exited 1 without a loss note, sending zero quiet
records in flood-first order. Limiting pressure flushes to one byte during
enqueue in the test helper alone keeps the queue under pressure. Host PASS:
`logfwd-test-run` (12), `sloplog-test` and `sloplog-test-ubsan` (82 each),
`decisions-check`. Full suites left to CI.

**Integration of six approved PRs (2026-12-21, Codex GPT-6).** Branch
`integration/approved-407-422` combines #407, #410, #412, #413, #415
and #422 on main at ddb98053. Conflicts were confined to this file.
Local checks passed for decisions, component selectors, libc test limits,
slopas, slopcc parsing, semantic analysis, libc math and execution
(490 checks each at default settings and with `-O1`), and Stage 6 crash
recovery (93 checks). Codegen passed 691 checks with an absolute `BUILD`.
With a relative `BUILD`, the codegen runner could not find `bin/slopcc`
on both ddb98053 and the combined branch.

**Integration of 16 approved PRs (2026-12-21, Codex GPT-6).** Branch
`integration/approved-2026-12-21` combines #330, #336 (including #338),
#404, #405, #406, #411, #414, #416, #417, #418, #419, #420, #421, #423
and #436 on main at 9a9de1cb. Both slopsh regression targets remain in
`.PHONY` and `check`. The decision index retains D-194, D-196 and D-197.
Local targeted checks passed, including HTTP fixtures (182), slopsh paths
and exclusions (7 and 16), SPAM units (7,471), slopcc optimisation (1,404)
and libc comparison fixtures (50). KVM passed the password lock suite (226),
Stage 6 crash and system suites (93 and 54), and both package banner boots.
Full `make check` and `make run-tests` are left to integration CI.

**CI #432, issue #440 (2026-12-21).** The slopcc job spanned UTC midnight;
the artifact shows an inactivity refusal for Alice. In `passwd-test` a
test-only day now controls both shadow checks and writes. The new fixture
failed against the old binary (day 20808 instead of 20000, renewal refused).
It checks refusal without mutation on day 20001 and renewal on day 20000.
PASS: GCC normal and UBSan passwd suites, auth including hook audit (0 skips),
KVM console login (74), decisions-check. slopcc suites started separately;
full check and run-tests left to CI.

**Review #423:** compare one sequence of memory operations, traps and fences
per retained block, allowing only loads to disappear. All three reorderings
were missed before the fix. All 24 self-tests and 1,404 optimisation checks passed.

**slopcc -O1 test gaps (issue #386, branch `fix/386-opt-test-gaps`, 2026-12-20, OpenCode
agent (DeepSeek V4.1 Flash 1214)).** Tests and docs only; no compiler source changed.
`tests/slopcc/opt/atomic.c.in` adds `store_wide` and an `asm` assertion for
`__atomic_store_n(p, 0x123456789abcL, RELEASE)` (`movabsq` + `movq`, no `movl`);
`atomics()` in `tests/slopcc/test_opt.py` generates that large 64-bit constant store at
every order/kind of object (1,800 → 1,820 accesses). `threadlocal.c.in` adds
`unused_pointer` and checks that an unused `__builtin_thread_pointer()` keeps `threadptr`
in the IR and `movq %fs:0` in the assembly (with `-O1` and `--opt-passes=dce`).
`tests/slopcc/optkeep.py`'s assembly comparison now checks locked/trap/fence
instructions with operands (register names and frame offsets canonicalized), every store
outside the frame by mnemonic, direction and memory operand, and every surviving load
with the same fields; it has a 21-case self-test run by `slopcc-opt-test`. Temporary
fault checks, all reverted: splitting `x86reg.c` `store()`'s 64-bit constant into two
`movl` made `slopcc-opt-test` FAIL 7 of 1,404 checks; making `IR_THREADPTR` removable in
`odce.c` FAILed 5 of 1,404 (the four new directives and `optkeep.ir`); writing an
O1-only volatile global constant store as `movb` in `x86reg.c` FAILed `kept` alone on
`trap_order` and `volatile` (1 of 1,404). Final PASS: `make -j2 slopcc-opt-test` (1,404
checks: 31 case programs each built 6 ways, 93 sources, 1,820 atomic accesses, 6,535
integer and 19 floating expressions folded, 15 not) and `python3
tests/slopcc/optkeep.py` (PASS, 21 cases). `docs/slopcc/README.md` §18 and
`docs/TESTING.md` counts updated. Not run: full `make check`, `make run-tests`,
`slopcc-codegen-fuzz-opt`, `slopcc-opt-suites`, `decisions-check`, QEMU suites.

**Stage 6 crash CI on #415 (2026-12-21).** The boot-1 log showed `rw-1`
after the next command was sent and an empty journal query after a successful
socket write. Use the existing write deadline for the root probe and retry
only empty reads within the original query deadline. Both new timing cases
failed before the fix. PASS: seven replay tests, KVM crash (93) and system
(54), decisions-check. Full suites left to CI.

**Review #421:** a relocation into a literal no longer bounds the preceding
bytes. With GCC's `.LC` labels retained in the fixture, equal suffix pointers
pass and shortened literals fail. Without labels both cases explicitly fail
as ambiguous when the extent cannot be established. The unmodified comparator
missed the shortened literal and rejected the equal one. All 50 regression
cases and `slopcc-libc-compare` passed after the change.

**tests/slopcc/libc_compare.py: embedded NULs in unnamed constants (issue #388; branch
`fix/388-reloc-nul`, 2026-12-20, OpenCode agent (DeepSeek V4.1 Flash 1214)).**
`reloc_target()` no longer stops at the first NUL for an unnamed constant: it compares
the complete bytes before the terminating NUL where the extent is known — from a
`SHF_STRINGS` section's entry, the next symbol or constant boundary in the object, or
slopcc's `.Lstr` label extents read from its assembly — and reports a relocation target
whose extent could be alignment padding or is otherwise not established as an explicit
FAIL line instead of silently truncating. New negative tests in
`tests/slopcc/libc_compare_test.py` and `m1.c.in`: `embed-nul` (slopcc `"x\0b"` against
GCC `"x\0a"`), `embed-nul-equal` (both compile `"x\0b"`) and `embed-nul-ambiguous`
(GCC's embedded-NUL literal before an aligned symbol reports "no established extent" /
"could be padding"). Built the four slopcc tools and their audits with `make -j2` on the
absolute paths of the `.audit-slopcc`, `.audit-slopas`, `.audit-slopld` and
`.audit-sloparc` targets. With the first two new cases before the fix,
`make slopcc-libc-compare-test` failed at `embed-nul` (reported PASS, expected FAIL; 45
cases) while `embed-nul-equal` passed. After the fix, PASS (46 cases) both from `make
slopcc-libc-compare-test` and from `BUILD="$PWD/build" CC=gcc AR=ar python3
tests/slopcc/libc_compare_test.py`. Also checked `named_contents` over a locally
compiled `sloplibc/src/strftime.c` pair (the two named tables and their string
relocations equal; slopcc's `.Lstr` extents from its assembly). Not run locally: `make
check`, `make run-tests`, `make slopcc-libc-compare` (full slopcc-libc build), `make
slopcc-libc-repro`, `make analyze` and the QEMU suites.

**Review #420:** only the two unoptimised slopcc recipes pass the explicit
`--unoptimised-slopcc` argument. Both misleading GCC directory names failed
the new tests before the fix. Selection (16) and component limits (92) passed.

**slopsh `SLOPSH_LEFT_OUT` is scoped and cannot empty the suite (#393, branch
`fix/393-slopsh-left-out`, 2026-12-20, OpenCode / DeepSeek V4.1 Flash 1214).**
`tests/slopsh/test_slopsh.py` refuses a `SLOPSH_LEFT_OUT` that leaves no test to run,
names a test outside D-149's three 1 MiB-stack tests
(`test_deep_recursion_through_nested_bodies`,
`test_eval_and_dot_nesting_with_a_small_stack`,
`test_nesting_limits_with_a_small_stack`) or is used on any build but the unoptimised
slopcc run trees (`build/slop-run` plain and `build/slop-ubsan` UBSan; not the GCC build,
its UBSan suites or `build/slop-O1-*`); unknown names are still refused. The new
`scripts/tests/slopsh-left-out-test.py` and `make slopsh-left-out-test` (in `make check`)
drive the suite script with a stand-in runner and check every case, the approved
selection on both unoptimised slopcc builds and the Makefile's `SLOPSH_SLOPCC_LEFT_OUT`
(also empty with `SLOPB_OPT=-O1`). Before the fix it FAILED (6 of 14 checks: `PASS
(0 tests)` for all tests left out, accepted on the GCC plain/UBSan and -O1 builds and for
one other valid test); after it `make slopsh-left-out-test` PASSED (14 checks) and
`make component-limits-test` PASSED (92 checks). Not run: the full `make check`,
`make run-tests`, any slopsh suite against real binaries, and `slopsh-test-slopcc`
(`make slopsh-left-out-test` uses a stand-in runner; no decision added).

**Review #419:** split the verifier's Python command into arguments. All 81
build checks and three target checks passed with default Python and `PYTHON="python3 -B"`.

**Issue #389: `make slopcc-libc` verifies its build (branch
`fix/389-slopcc-libc-verify`, 2026-12-20, OpenCode agent, DeepSeek V4.1 Flash 1214).**
`slopcc-libc` now runs `@$(SLOPB_VERIFY)` in its own recipe (elsewhere a missing or
changed output with current stamps made make print "Nothing to be done" and exit 0).
New `tests/slopcc/slopcc_libc_target_test.py`, run by `slopcc-build-check-test`, sets up
a stand-in verified build with current stamps and runs the real public target: a removed
`libsloplibc.a` and a changed `bin/libc-test` must fail with the verifier's message; after
restoring them the target must succeed and leave a tree `slopcc-build.py verify` accepts.
*Regression evidence:* before the Makefile fix the test failed both cases (`make
slopcc-libc` exited 0 with "Nothing to be done for 'slopcc-libc'"); after it,
`python3 tests/slopcc/slopcc_libc_target_test.py` PASS (3 checks), also PASS with
`SLOPB_OPT=-O1`, `SLOPB_TOOLS=/no/such` and `MAKEFLAGS='-j2 --jobserver-auth=3,4'` in the
environment; `python3 -m py_compile` PASS. *Not run:* `make slopcc-build-check-test`
(needs built slopcc tools), the full `make slopcc-libc` build, `make check` and
`make run-tests`; no DECISIONS entry was needed.

**Review #418:** reject symlink roots before resolution and verify root mode
0755. Direct and public-target tests cover failure and restoration. All 42
checks passed with default Python and `PYTHON="python3 -B"`.

**#402: `make slopcc-packages` verifies the prepared tree on every invocation (2026-12-20,
branch `fix/402-slopcc-packages-verify`).** `scripts/make-slopcc-packages.py --verify`
checks all 70 expected entries plus `SHA256SUMS`: paths, file and directory modes (0755
executables and directories, 0644 data), every digest and the exact sorted `SHA256SUMS`
entries, and rejects missing or unexpected files, directories, symlinks and entries. The
`slopcc-packages` target runs it as its recipe after `$(SLOPCC_PACKAGES)/SHA256SUMS`, so
the phony target always verifies and cannot race preparation under `make -j`. New
`slopcc-packages-test` (in `make check`; `tests/slopcc/slopcc_packages_test.py`) builds
a synthetic prepared tree with the real script, plants 12 defects (missing and changed
payloads/headers/recipes, an unexpected path, wrong executable/data/directory modes,
missing or tampered `SHA256SUMS` entries and a missing `SHA256SUMS`), requires failure
naming the path and a pass after restoration, and runs `make slopcc-packages` on
synthetic trees (stamp rule suppressed) for four of them. Regression before the fix:
`python3 tests/slopcc/slopcc_packages_test.py` failed at the control check (the script
had no `--verify`). After: `make slopcc-packages-test` PASS (34 checks); a synthetic
tree with all 50 sloplibc headers verified at 70 checksums (71 files) both with
explicit `--sources` and with `--verify` alone; `make -n slopcc-packages` lists the
verifier recipe; `make slopcc-stage2-suites-check` PASS (30 suites, 11 with -O1 and 16
left out with a reason). Not run: a full `make slopcc-packages` (stage 2 and all
component builds), full `make check`, `make run-tests`.

**Review #416:** the scripted timeout selects normal mode and restores
`OPT_DIFF`. All ten self-tests passed both normally and with `FUZZ_OPT_DIFF=1`.

**`slopcc-codegen-fuzz` time-out result (issue #383, branch `fix/383-fuzz-timeout`,
2026-12-20, OpenCode agent, DeepSeek V4.1 Flash 1214).** `build_unit` in
`tests/slopcc/codegen_fuzz.py` returned two values instead of `(error, lines, notes)` when
a generated program ran past 60 s, so its caller stopped with a Python `ValueError`
instead of printing a `FAIL` line; it now returns `..., lines, []`. The related time-out
paths report the time-out the same way instead of as status `-1000` or as undefined
behaviour: the sanitized `-O0` check build in `build_unit` and the `-O0`/`-O1` programs in
`build_unit_opt_diff` (which also no longer passes when both time out).
`tests/slopcc/codegen_fuzz_selftest.py` adds scripted time-out cases for all of these and
for `main()`'s `FAIL` line naming the programs and seed. Test run:
`python3 tests/slopcc/codegen_fuzz_selftest.py` — before the fix FAIL (5 of 10 cases),
after the fix PASS (10 cases). Not run: the full `make slopcc-codegen-fuzz` and
`make check` (no compiler build here).

**Review #414:** resolve the emulator on the host PATH, link the absolute probe
and log guest basenames separately. `qemu-insn-count-test` passed 20 checks
and logged 15 calls each with default BUILD, `build` and `build/slopcc-review`.

**#399: `QEMU_USER` reaches every counted run (2026-12-20, OpenCode agent, DeepSeek
V4.1 Flash 1214).** `tests/slopcc/opt_gain.py` and the fixed environment of
`tests/slopcc/insn_count_test.py` (the three deterministic runs and both jump-chain
runs) now pass `QEMU_USER` (default `qemu-x86_64`) to `scripts/count-insns.sh`; the
script removes it before starting the guest, so the guest environment stays fixed.
`qemu-insn-count-test` builds a wrapper around the emulator that logs its arguments and
execs the real emulator, checks every counted phase of the test (probe, status and
error cases, deterministic and chain runs) and both counted phases of
`opt_gain.one` for both stage-2 levels (`slopcc` and `slopas`), and checks that the
guest environment carries no `QEMU_USER` (3 new checks, 20 in all).
*Verified here:* `make -j2 qemu-insn-count qemu-insn-count-check` PASS (the plugin
declarations match `qemu-plugin.h`); `python3 -m py_compile` on both test scripts and
`sh -n scripts/count-insns.sh` PASS. Real `qemu-x86_64` is not installed on this host,
so the full `qemu-insn-count-test` was run only with a local, uncommitted stand-in
emulator that writes `insns:` lines without executing the guest: on the pre-fix tree it
failed 10 of 20 checks (the wrapper logged 6 calls, none for `ofold.c` or `chain.c`,
and `opt_gain.py` counted none through the wrapper); on this tree it passed 20 of 20
checks. Not run here: real `make qemu-insn-count-test`, `make slopcc-opt-gain`, `make
check`, `make run-tests`.

**Review #406:** explicit path checks survive Python optimisation. All seven
`slopsh-spam-path-test` checks passed normally and with `PYTHONOPTIMIZE=1`;
removing `.resolve()` failed both runs.

**Issue #394: slopcc slopsh suites' SLOPSH_SPAM path with a relative BUILD (branch
`fix/394-slopsh-spam-path`, 2026-12-20, OpenCode agent, DeepSeek V4.1 Flash 1214).**
`slopsh-test-slopcc` and `slopsh-test-ubsan-slopcc` now pass
`SLOPSH_SPAM="$(abspath $(BIN)/spam)"`, and `tests/slopsh/test_slopsh.py` resolves its
`SLOPSH_SPAM` override before creating the completion test's symlink. The new
`make slopsh-spam-path-test` (in `make check`) runs `make -n` with a relative `BUILD`
for both targets, checks the value is absolute and its placeholder symlink resolves
from the suite's work directory, and imports the test module with a relative override.
It failed 5 of 7 checks before the fix and PASSes 7 checks after it. PASS:
`make slopsh-spam-path-test` (7), `make -n BUILD=build/custom slopsh-test-slopcc`,
`slopsh-test-ubsan-slopcc` and `SLOPB_OPT=-O1 slopsh-test-slopcc` (absolute spam
path), `make component-limits-test` (92 checks), `make run-tests-order-test` (45
suites), and Python `compile()` syntax checks on both changed test files. Not run:
the full `make check`, `make run-tests`, real `slopsh-test-slopcc` /
`slopsh-test-ubsan-slopcc` runs (need the slopcc build) and QEMU suites; CI runs them.

**Review #405:** `libc-test-limits` checks the empty-selection diagnostic for
both inputs. All 22 checks passed; restoring the default-suite fallback failed.

**libc-test refuses empty suite selections (#391, branch `fix/391-libc-suites-empty`,
2026-12-20, OpenCode / DeepSeek V4.1 Flash 1214).** `scripts/tests/libc-test.sh` now
treats `LIBC_TEST_SUITES` as a custom selection whenever it is set, requires at least
one `TAG=PATH` word, and fails without a PASS line for empty or whitespace-only values;
unset still runs the four default builds, and malformed words are still rejected
individually. `scripts/tests/libc-test-limits.sh` gained regression checks for empty and
whitespace-only selections. Before the fix it FAILED (2 problems in 22 checks: status 0
and a PASS line for `'   '`); after it, `scripts/tests/libc-test-limits.sh` PASSED
(22 checks: 8 build tags, 13 runs each, with and without RUN_TIMEOUT; 4 refused values,
2 refused selections). `sh -n` passed on both scripts; manual runs with
`BUILD=build/issue391-manual` gave status 1 and no PASS line for `'   '` and `''`, and
the default branch (4 missing-binary failures) when unset. Not run: `make check`,
`make run-tests`, `decisions-check` (no decision added).

**Review #404:** the nested HTTP fixture lives under `BUILD/test`, created on
demand. Direct Python and `make BUILD=build/custom httpfixture-test` passed 168 checks each.

**Issue #375: the bare-status scan visits nested test directories (branch
`fix/375-httpfixture-subdirs`, 2026-12-20).** `scripts/tests/httpfixture-test.py` now
scans both `scripts/tests/` and `tests/` with `rglob("*.py")` (previously `glob("*.py")`
missed `scripts/tests/gfx_lab/` and other subdirectories) via the new
`scan_python_tests` helper. A regression check writes `assert "404" not in msg` into a
nested file of an isolated temporary tree for each of the two trees and requires the
scan to catch it; simulating the old top-level scan for `scripts/tests/` failed it
(`httpfixture-test: FAIL (1 of 164 checks)`). PASS after the fix:
`python3 scripts/tests/httpfixture-test.py` and `make httpfixture-test` (168 checks).
Not run: full `make check`, `make run-tests` and QEMU suites; CI runs them.

**Review #336:** `slopuser passwd` and `passwd` validate attempts before
writing shadow and clear the record only after the update succeeds (D-194).
Both SIGKILL regressions failed before the change. The tests compare both
files and cover a refused invalid shadow edit, successful resets and malformed
attempt state. PASS: account administration (regular and UBSan), authentication,
regular passwd, KVM passwd lock (226 checks) and console login (74 per build).
The timing assertion failed under parallel load before the change (regular)
and afterwards (UBSan, 593 ms difference against a 1,400 ms minimum).
`passwd-test-ubsan-run` passed on its own with the original threshold.
`decisions-check`, full `make check` (default BUILD) and `make run-tests`
(KVM, `build/system`) passed. With the longer `build/regression` path,
`slopcc-libc-repro` exceeded the host's shell argument length limit.

**#336 (2026-12-20).** Integrated #338 through fc0d74bb, including main
through #387 and the updated QEMU suite count.

**#336 slopcc parallel passwd regression (2026-12-20).** Five waiters
timed out in CI while the first hash held the pending lock. In this burst
only, allow one hash step for the lock and freeze policy time so a slow
hash cannot expire the cooldown. The focused slopcc run returned six
authentication failures and one increment (4 → 5). Both host passwd
builds, authentication, slopcc comparison and 74 limit checks passed.

**#336 integration with #217 (2026-12-20).** The slopcc authentication
test failed to link without `attempts.o`. Added it and merged #338's
probe build; `slopcc-libc` and `slopcc-libc-compare` passed. The limits
test now covers both blocked diagnostics and the attempt-charge stop
(74 checks passed). Host slopuser, authentication and both passwd suites
passed, as did KVM login (74 per build) and lock protection (226 checks).

**#336 review (2026-12-20, D-194/D-196).** Merged #338 and deferred the
attempt-reset diagnostic until after unlock and hash cleanup. A malformed
attempt record injected after verification refused the change without
touching shadow. After repairing the record, a second edit failed while the
first was blocked on stderr before this fix and succeeded after it. Both
the changed-hash and reset cases passed the focused host regression.
Full `make check` passed including both passwd suites and 158 authentication
checks. `make run-tests` passed on KVM (226 lock checks and 74 per login build).

**#338 (2026-12-20).** Merged main through #387. With the passwd lock and
slopcc package suites, `run-tests-order-test` verified 46 suites.

**#338 integration with #217 (2026-12-20).** Apply the per-build hash and
stop limits to the full-pipe regression and all stop stages. The limit
probe now distinguishes the diagnostic helper from lock holders and models
the prompt stop. `component-limits-test` failed four cases before adaptation
and passed all 74 afterwards. The image and suite-order checks passed (41 suites).
The slopcc build rejected the missing `passwd-lock-probe` object; included
the probe in the program list and verified `slopcc-libc` and its comparison
with GCC. Both host passwd suites and all 218 KVM lock checks passed.

**PR #338 review (2026-12-20, D-196).** `passwd` captures transaction
errors, including account and shadow lookup details, then unlocks and wipes
hashes before writing to stderr. With the changed-hash diagnostic blocked
on a full pipe, a second edit timed out before the fix and succeeded after it.
Full `make check` passed (both passwd builds and reproducibility), as did
`make run-tests` on KVM, including 218 passwd lock checks.

**#336 review (2026-12-19).** Integrated #338 and extended its signal protection
to the shared attempt lock and pending verification lock. The caller regains
normal signal permissions before new-password prompts. QEMU reproduced the
caller stop before the fix; `run-test-passwd-lock` now passes 226 checks,
including EPERM during verification and a root reset of another account.
Both login suites pass 74 checks each. Both host `passwd` suites passed,
including the stop just after the durable charge, as did `slopuser-auth-test-run`,
`decisions-check` and `object-deps-test`.

**PR #336, #118 (2026-12-18, D-194).** Root and all console logins are exempt.
Non-root `passwd` durably charges before verification; interruption retains the
charge. A new state file is root:root even when passwd inherits the caller's gid.
Abort and SIGKILL regressions failed before the fix. PASS: `slopuser-auth-test-run`,
`slopuser-test-run`, `passwd-test-run`, `passwd-test-ubsan-run`, `decisions-check`,
`object-deps-test`, `run-test-login` and `run-test-login-ubsan` (72 checks each).

**PR #338, #119 (2026-12-19, D-196).** D-083 now marks the caller-stopped
holder as historical throughout. Protect the passwd transaction after
all prompts. The original binary permitted six caller stops during locked writes;
the new QEMU probe requires denial at all three stages and checks that a waiting
root edit completes. Privileged stops still exercise timeout and recovery.
PASS: `run-test-passwd-lock` (218 checks), `run-test-login` (53), `passwd-test-run`,
`passwd-test-ubsan-run`, `slopuser-auth-test-run`, `decisions-check`, `object-deps-test`.

**#338 lock probe (2026-12-19).** Forcing a missed staged stop reproduced
#336's authentication failures. Restoring the original password via `passwd`
before retrying passed all 218 QEMU checks with that forced miss.

**#330 (2026-12-20).** Merged main through #387; retained the D-197
publication regression and the slopcc package reports.

**#330 review (2026-12-20, D-197).** Removing or upgrading alpha@2
published beta → delta before the fix. Both CLI regressions now see
beta → alpha@1 → charlie in `graph` and both beta aliases; `check` passes.
Use format 5 for generations whose strict requirements change the graph;
read formats 3 and 4 and still write 4 for ordinary graphs. `spam-unit-run`
passed 7,471 checks, Clippy passed for library, CLI and unit tests, and
`make run-tests` passed on KVM. Full `make check` passed including 11,732
SPAM core commands and two byte-identical clean builds.

**#403: distinct QEMU banners for the two spam-build suites (branch
`fix/403-qemu-banners`, 2026-12-20, OpenCode agent DeepSeek V4.1 Flash 1214).**
`tests/spam/spam-build-selftest.rs` prints `spam-build-selftest: PASS (N checks)` for the
ordinary suite and `slopcc-package-selftest: PASS (N checks)` for the suite of
`tests/spam/slopcc-package.rs`; `run-test-spam-build` and `run-test-slopcc-package`
require the matching banner in `Makefile`. `run-test-images-test` requires each target's
banner and image variable and checks that swapping the two banners or images fails.
Before the fix it failed with `run-test-slopcc-package: BANNER is spam-build-selftest:
PASS (`; after it PASS (55 run-* images, 11 slopcc suites, 17 deadlines of 9). Also PASS:
`make run-test-images-test`, `make -j2 $PWD/build/bin/spam-build-selftest` (compiled),
`make clippy-spam-build-selftest`, `make -j2 $PWD/build/.audit-spam-build-selftest`
(`spam-build-selftest: audited`), `decisions-check`. Not run: the QEMU image builds and
boots (`run-test-spam-build`, `run-test-slopcc-package`), full `make check` and
`make run-tests` (CI).

**Issue #374: restore the short-form `HTTP 404` expiry assertion (2026-12-20, branch
`fix/374-http-404`).** `answered_status()` in `tests/spam/httpfixture.py` now also
matches the stale short detail `HTTP 404` beside SPAM's two current wordings, still
ignoring ports and paths such as `127.0.0.1:40469` and `/404/`. `messages()` in
`scripts/tests/spam-http-repo-servers.py` restores the short-form expiry case and an
expiry behind a `/404/` path beside the existing longer wording; `httpfixture-test.py`
adds the short-form, expiry-path and `/404/` negative cases. `make httpfixture-test`
FAIL 2 of 169 checks before the helper change and PASS 169 after; `make -j2
spam-http-repo-run` PASS 868 commands (report `build/reports/spam-http-repo-20261220T162742Z-818027.txt`).
Not run: `make check`, `make run-tests`, QEMU suites.

**Review #435 (2026-12-21).** The new 1 KiB file-size limit test left a
partial destination in both GCC builds before the fix. For new names `cp`
now publishes an anonymous file via `linkat` after copying (D-224). This
requires `O_TMPFILE` and permission to link the open inode. Existing files
still use in-place writes. PASS: slopbox normal and UBSan with both GCC
and slopcc (275 checks each), KVM libc normal and UBSan including linkat,
slopsh console (52), decisions-check. Full suites left to CI.

**Stage 7 security fixes (#131, #132, #133, #116, #115).** `cp` creates targets
exclusively and never grants set-ID bits (D-224); `rm -r` anchors recursive
removal to open directories (D-224). `slopinit` processes readiness peers
non-blocking with the timeout enforced (D-225). Expired/max-age/day-zero
passwords require authenticated renewal through `passwd` before a shell (D-222).
`sloplogd` separates trusted and untrusted retention rings with a per-uid byte
quota and merged chronological queries (D-223). Passed: `slopbox-test` and
UBSan (274 checks each), `sloplog-test` and UBSan (88 checks each),
`slopuser-auth-test-run` (87 checks), `passwd-test-run` and UBSan, `run-test-login`
and `run-test-login-ubsan` (58 QEMU checks each), `run-test-slopinit`,
`run-test-slopinit-ubsan` and `run-test-slopinit-sigterm`. Full `make check`
passed on the same commit in a short-path worktree, including the slopcc build
of every component and its `-O1` suites; full `make run-tests` also passed
(38 QEMU boot PASS reports, kernel 7.3.9-zen1-1-zen on 2026-12-21). The deep
worktree hits main's known `Argument list too long` build issue (fixed only in
open PR #425, not mixed into this branch).

**Issue #392: whitespace-only component build/archive selectors rejected
(`fix/392-component-selectors`, 2026-12-20).** `scripts/tests/journal-fuzz-test.sh`,
`slopcrypto-test.sh` and `slopuser-auth-test.sh` now fail with a clear "must name at
least one …" diagnostic when `JOURNAL_FUZZ_BINS`, `SLOPCRYPTO_TEST_BINS`,
`SLOPCRYPTO_TEST_ARCHIVES` or `SLOPUSER_AUTH_TEST_BUILDS` is whitespace-only instead of
word-splitting to zero entries and skipping the loop; unset defaults and the named slopcc
subsets are unchanged. New `scripts/tests/component-selectors-test.py` / target
`component-selectors-test` (in `make check`, docs/TESTING.md) runs the three suites in a
fake build tree: 17 checks, the eight whitespace-only cases all passed silently before the
fix. Run locally: `python3 -B scripts/tests/component-selectors-test.py` FAIL (8 of 17
checks) before the fix and PASS (17 checks) after it; `make component-selectors-test` PASS
(17 checks); `make component-limits-test` PASS (92 checks: 7 suites, GCC's limits and
slopcc's); `sh -n scripts/tests/journal-fuzz-test.sh scripts/tests/slopcrypto-test.sh
scripts/tests/slopuser-auth-test.sh` PASS. Not run locally: the full `make check` and
`make run-tests`, builds and QEMU suites. No decision record needed.

**Issue #380: nonliteral `__builtin_nan*` arguments (branch `fix/380-builtin-nan`,
2026-12-20, OpenCode agent (DeepSeek V4.1 Flash 1214)). Implemented and unit-tested.**
`__builtin_nan`, `__builtin_nanf` and `__builtin_nanl` now reject any argument that is
not a plain string literal during semantic analysis with `not supported yet: a
non-string-literal argument to '...' (no Slopinux source uses one)`; this covers pointer
expressions and a cast of `""` to `const char *`, which previously reached an internal
compiler error in code generation (`floating builtin without a value`). Empty literals
still fold to quiet NaNs and a nonempty literal keeps its payload diagnostic. Added
regression cases to `tests/slopcc/sema/constraints.cases` (`builtin-nan-nonliteral`,
`builtin-nan-payloads`), `tests/slopcc/sema/valid.cases` (`builtin-nan-empty-literals`)
and `tests/slopcc/codegen/refused.cases` (`nan-nonliteral`), and documented the refusal
in `docs/slopcc/README.md` §13. PASS with `make -j2 slopcc-sema-test slopcc-codegen-test`:
`slopcc-sema-test` (864 checks) and `slopcc-codegen-test` (691 checks). Before the fix
the new cases failed: `make slopcc-sema-test` (4 of 864 checks) and `make
slopcc-codegen-test` (4 of 691 checks, the latter with the internal error). Not run:
`make check`, `make run-tests`, QEMU and the other slopcc suites.

**Issue #373: slopas numeric local labels and references with leading zeros (2026-12-20,
OpenCode agent/DeepSeek V4.1 Flash 1214).** slopas checks numeric label and reference
spelling before converting their digits: definitions and forward/backward references with
leading zeros (`01:`, `01f`, `01b`) are refused with
`FILE:LINE: error: numeric local label 01: leading zeros are not supported`, while `0`,
`10` and `99` remain valid. New cases: `tests/slopcc/as/err/numeric-leading-zero.s`/`.err`
(definition, forward reference, backward reference) and
`tests/slopcc/as/obj/numeric-valid.s`/`.dump` (`0`, `10`, `99`, both directions). Before
the fix `slopas-test` failed the new error case on `slopas` and `slopas-ubsan` (status 0,
4 failures including the two object checks); after it `make -j2 slopas-test` PASS (6,620
checks) and `SLOPAS_TEST_GAS=1 make -j2 slopas-test` PASS (7,168 checks, the valid cases
compared with GNU as 2.47); GNU as 2.47 also refuses the three leading-zero forms
directly; `make decisions-check` PASS. Not run: `make check`, `make run-tests`,
`slopas-diff`, `slopas-fuzz`, full `analyze`. No new decision record (follows D-142
choice 6).

**Issue #384: `slopcc-libc-math` with a relative `BUILD` path (branch
`fix/384-libc-math-build`, 2026-12-20, OpenCode agent DeepSeek V4.1 Flash 1214).**
`tests/slopcc/libc_math.py` built its paths from `BUILD` as given, and a make
command-line `BUILD=build/review` stays relative; `run_libc_test` starts the
built executable with the scratch directory as working directory, so `make
BUILD=build/review slopcc-libc-math` raised `FileNotFoundError`. `BUILD` and the
paths derived from it or the environment (`SLOPCC_TOOLS`, `SLOPLIBC_START`,
`SLOPLIBC_LIB`, `LIBC_TEST_OBJS`) now resolve against the repository root.
`tests/slopcc/test_run_selftest.py` now imports `libc_math.py` with relative
and absolute `BUILD` paths (and relative/absolute derived paths), runs
`run_libc_test` with a stand-in executable in both scratch directories, and
requires the same absolute paths and the same three passing checks; before the
change it failed with the same `FileNotFoundError`, after it passes. PASS:
`python3 tests/slopcc/test_run_selftest.py` (`slopcc-run-selftest: PASS`),
`make -j2 BUILD=build/review slopcc-libc-math` (65 checks),
`make -j1 BUILD="$PWD/build/review" slopcc-libc-math` (65 checks),
`python3 -m py_compile` on both files. Not run: full `make check` and
`make run-tests` (left to CI/coordinator per instructions).

**slopcc issue #363: type specifier counters past 255 (branch `fix/363-specifier-counters`,
2026-12-20, OpenCode agent DeepSeek V4.1 Flash 1214). Fixed.** The `unsigned char`
type specifier counters in `struct specs` (`slopcc/cc.h`) wrapped at 256, so 256 copies
of `void`, `int`, `char`, `_Bool`, `__int128`, `struct S`, `union U` and the other
data-type specifiers became valid declarations, while 257 or 258 copies of `long`
became `long`/`long long`. All twelve counters are now `unsigned` (32 bits): a
translation unit has at most `CC_MAX_TOKENS` (8,000,000) tokens, so no counter or sum
in `specs_type` can wrap. The other narrow parser counters were checked and are
already bounded: `parser.ntokens` (`unsigned long`, 8,000,000-token limit),
`parser.nest` (`unsigned`, 512), `dop`/`type.nparams` (`unsigned`, 1024),
`node`/`tag` depth and nest (`unsigned`, 1024), `type.depth` (`unsigned short`, 1024)
and `tok.param` (`unsigned short`, 256 macro parameters); local parser counters are
`unsigned`, `unsigned long` or `size_t`, bounded by the token limit, nesting limits or
the 256 MiB arena. `tests/slopcc/test_parse.py` now generates cases for 255 to 258
repetitions of all 12 counters (13 spellings, including `struct S` and `union U`),
with exact diagnostics, on both builds.
Before the fix `tests/slopcc/test_parse.py` FAILED (54 of 554 checks; the 256/257
repetitions and 258 `long` were accepted). After: `make -j2 slopcc` PASS (build and
ELF audits); `make -j2 slopcc-parse-test` PASS (554 checks: 20 tree cases, 118
malformed inputs and the generated cases, each on `slopcc` and `slopcc-ubsan`; every
recursion through 12 counting functions); `make -j2 slopcc-test` PASS (422 checks);
`make -j2 slopcc-sema-test` PASS (852 checks). Not run locally: full `make check`,
full `make run-tests`, `slopcc-parse`, the fuzz suites and stage 2.

**Issue #385: -O1 tests cover atomic exchange and compare-exchange operands used later
(branch `fix/385-atomic-exchange-test`, 2026-12-20, OpenCode agent/DeepSeek V4.1 Flash
1214).** `tests/slopcc/run/atomics.c.in` gains run cases at 1, 2, 4 and 8 bytes in which
`__atomic_exchange_n`'s operand and `__atomic_compare_exchange_n`'s desired value are
used after the access (the compare-exchange on both outcomes); `atomics.out`'s final
`checks` rises from 6526 to 6538. With a temporary fault in `slopcc/x86.c`
`read_modify_write()` exchanging straight from the operand's register, the new `-O1`
cases failed on all four widths (`failed=4`); an analogous temporary clobber of the
compare-exchange desired register failed 8 checks (`failed=8`). Both faults were
reverted (`slopcc/x86.c` unchanged) and the suites passed again. *PASS here:*
`make -j2 slopcc-opt-test` (1,395 checks, 31 case programs, 93 kept sources, 1,800
atomic accesses), `make -j2 slopcc-run-test` (31 programs, 490 checks, selftest),
`SLOPCC_OPT=-O1 make -j2 slopcc-run-test` (31 programs, 490 checks, selftest).
*Not run locally:* the full `make check`, the full `make run-tests` and
`slopcc-opt-suites`, QEMU, and other suites (no production code changed).

**slopcc 14n: the compiler as a SPAM package built from source (Stage 8 #14n, branch
`stage8-14n-slopcc-package`, stacked on 14m, D-219, 2026-12-20, owner request, Claude
Opus 5.5). Implemented, not yet accepted.** `make slopcc-packages` puts together the
starting package `slopcc-bootstrap` (stage 2's four tools), `slopcc` and `slophello`,
ready for `spam package`, and the recipes of the last two. `make run-test-slopcc-package`
(new, last in `make run-tests`) builds both from source in QEMU with the real sandbox,
the first with the starting package, the second with the `slopcc` just built and
published in a local test repository; both must equal the ordinary build byte for byte,
and `slophello` is installed and run. SPAM and slopcc are unchanged; docs/slopcc/README.md
§20. Nothing is signed for or sent to the live repository: the key holder's procedure is
in docs/spam/LIVE-REPO.md.
*After the review of PR #387 (same day):* the suite passed a recipe that copied the
starting tools instead of compiling them. Those tools now carry one more byte in the test,
and a copying recipe is built as a standing check; the changed recipe that passed before
fails now, naming the four tools. `slopcc-libc-repro` also compares two `slopcc-packages`;
the image script refuses unknown arguments (`initramfs-deps-test`, 30 checks). D-219 has
13 choices that await the owners.
*PASS in the `slopinux-dev:latest` container (QEMU under TCG):* `run-test-slopcc-package`
(49 checks, 96 s, `spam build slopcc` 74 s of it), `run-test-spam-build` (62 checks, its
self-test now shares code with the new suite), `run-tests-order-test` (45 suites),
`run-test-images-test` (55 images), `clippy-spam-build-selftest`, `decisions-check`. The
new suite fails, naming the files, with `-O1` in the recipe and with one changed byte in
the expected library. Signing the three trees twice with a throwaway key gave identical
archives.
*Not run locally:* `make check` (`slopcc-libc-repro` included: only its new part, two clean
`slopcc-packages` builds, was run by hand), the rest of `make run-tests`, `repro-check`,
`analyze`.
*CI on `f1ced8d9` (run 50576567369):* `make run-tests` passed, the new suite in 15 s under
KVM, and so did `make slopcc-stage2-suites`; `slopcc-libc-repro` with its new part passed in
both `make check` jobs. Those jobs failed on `slopcc-libc-test`, and `make
slopcc-components-test` on `slopuser-test-slopcc`, `slopuser-test-ubsan-slopcc` and
`slopcrypto-test-ubsan-slopcc`.
*Merged 14m at `a27221e0` (same day)*, which has longer limits for those suites. The prepared packages and recipes
did not change (same `SHA256SUMS`). PASS after the merge: `slopcc-stage2-suites-check`,
`slopcc-limits-test`, `component-limits-test`, `libc-test-limits`, `run-test-images-test`,
`run-tests-order-test`, `object-deps-test`, `initramfs-deps-test`,
`clippy-spam-build-selftest`, `decisions-check`. The QEMU suite was not booted again; its
390 s hold D-081's rule (4 x 96 s on the D-070 host).

**14l up to date with the thread features, and slopsh's tests on the `-O1` build (branch
`stage8-14l-slopcc-opt`, PR #221, D-151, 2026-12-20, owner request, Claude Opus 5.5).**
Merged 14k four times (`e0b03289`, `14874503`, `db703960`, `8f954a76`). *The optimiser and
the new IR operations (docs/slopcc/README.md §18 "Atomic and thread-local objects"):* five faults, all wrong code
at `-O1` only, found by reading each pass and fixed: the operands of `xchg`, `xadd` and
`cmpxchg` were not counted as read, so their computation was deleted; an unused load with a
memory order was deleted; an `_Atomic` local became a register and its accesses vanished; a
`seq_cst` store was a plain `mov`; the address of a thread-local object was taken with
`leaq %fs:`, which both assemblers refuse. Traps, the code after them, the thread pointer, file-scope
`__asm__` and 14k's checks on atomic pointers were already kept. No pass moves an
instruction. `tests/slopcc/optkeep.py` now compares with and without `-O1` what may not
change, on every case program, every C source and the fuzzer's units; five new cases and
1,800 generated accesses; each fault put back alone fails at least two of the new checks.
*The `-O1` slopcc build* has the thread library and the UBSan builds (1,848 commands, 1,270
files replayed); its comparison with GCC's passes with no allowance of its own (572
objects, 60 programs).
*Owners' decision 329.b:* the CI job `make slopcc-components-test` ends with
`slopcc-slopsh-opt-test`, both slopsh suites on the `-O1` build with no test left out; the
three tests with a 1 MiB stack pass there, plain and UBSan. slopcrypto's branch audit does
not run on the `-O1` build (its list is a review of unoptimised output) and was not added.
*Time limits (2026-12-20):* the `-O1` build's suites keep the limits 14i, 14j and 14k
measured for unoptimised code. The other limits that runs with `-O1` meet were checked in
the D-070 test VM, one run at a time: they hold 4 times over, except four for GCC's own
compiles (Known issues); none was changed (README §18 "The time limits of the `-O1` runs",
which names what was not measured there). The three 1 MiB-stack tests need 0.25 s of 20 s.
D-151 choices 25 to 27, 29 and 30 await the owners.
*PASS in the `slopinux-dev` container:* `slopcc-opt-test` (1,395 checks, 31 case programs), with `-O1`
`slopcc-run-test` (490 checks), `slopcc-codegen-test` (683), `slopcc-codegen-sources` (400
runs), `slopcc-codegen-fuzz` (600 programs), `slopcc-float-consts`, `slopcc-abi-matrix`
(1,595 signatures), `slopcc-ubsan-test` (4,238), `slopcc-ubsan-fuzz` (1,152 cases),
`slopcc-ubsan-sources`; `slopcc-codegen-fuzz-opt` (1,500 programs); `slopcc-opt-gain`
(2.990×, `.text` 63.9% smaller, 68 sources), `qemu-insn-count-test` (17),
`slopcc-libc-compare-test` (43), `slopcc-test` (422), `slopcc-parse-test` (450),
`slopcc-sema-test` (852), `run-test-images-test`, `run-tests-order-test`,
`object-deps-test`, `decisions-check`. FAIL there, as GCC's own build does:
`slopcc-libc-math` and `slopcc-ubsan-libc` (libc-test crashes under Rosetta) and 6 of
slopsh's 183 tests.
CI on `d5082573` (run 50566540771): `make slopcc-components-test` passed, in it `slopsh-test`
and `slopsh-test-ubsan` of the `-O1` build with 183 tests each, none left out; `make
run-tests` passed; the two `make check` jobs had not finished when the next push replaced
the run.
CI on `5ff749aa` (run 50568205153): `make run-tests` passed; both `make check` jobs and
`make slopcc-components-test` failed only on the time limits that 14i to 14k have raised
since.
After the last merge, PASS: `component-limits-test` (92 checks), `libc-test-limits` (20),
`run-test-images-test` (54 images), `run-tests-order-test` (44), `decisions-check`; in the
test VM `slopcc-opt-test` (1,395), `slopcc-codegen-test` with `-O1` (683), and both slopsh
suites on the `-O1` build, 182 of 183 tests each: `test_completion_hook_with_the_real_spam`
fails there with GCC's build too (spam refuses the VM's work directory as unsafe).
Not run locally: the full `make check` and `make run-tests`, `slopcc-opt-suites` as a whole,
`slopcc-libc-repro`, any Slopinux image in QEMU, the component suites other than slopsh's
on the `-O1` build.

**14k with the thread library, and two owners' decisions (branch
`stage8-14k-slopcc-ubsan`, PR #218, D-150, 2026-12-20, owner request, Claude Opus 5.5).**
Merged 14j (`635fa26d`). The slopcc build makes 274 UBSan objects (232 before): the
thread library, the fork, key, pthread and thread parts of libc-test, 19 of slopgfx and 4
of slopnet are new; the 20 UBSan programs are the same. No refusal by slopcc, slopas or
slopld, and no undefined behaviour in a Slopinux source showed up.
*The thread features with the checks:* the pointers of the six `__atomic_*` builtins are
now checked for null and alignment, which GCC does not do; every other feature needed no
change (docs/slopcc/README.md §16 "The thread features with the checks"; D-150 choices 21
to 27 await the owners). *Owners' decisions of 2026-12-19:* no check for a missing return
value, and the plan row is corrected (331.a); the compiler's own tools, the allocator's
test programs and the three Rust test programs stay outside the slopcc UBSan build
(332.a, 14 programs named in D-150 choice 14).
*Tests:* the UBSan host suites run in the CI job `make slopcc-components-test` beside
14j's, in a directory of their own. `run-test-libc-ubsan-slopcc` boots with two
processors and `run-test-slopinit-ubsan-slopcc` fails on an unmount message, as their GCC
twins do. PASS in the `slopinux-dev:latest` container: `slopcc-libc` (1,848 commands,
1,270 files replayed), `slopcc-libc-compare` (572 objects, 60 programs; ten new named
entries, D-150 choice 18), `slopcc-libc-compare-test` (43 cases),
`slopcc-build-check-test` (71), `slopcc-ubsan-test` (4,238 checks; 14 wrong before the
atomic checks), `slopcc-ubsan-fuzz` (1,152 cases), `slopcc-ubsan-sources` (394 runs),
`slopcc-test` (422), `slopcc-parse-test` (450), `slopcc-sema-test` (852),
`slopcc-codegen-test` (683), `slopcc-run-test` (490), `run-tests-order-test` (44 suites),
`run-test-images-test` (54), `object-deps-test` (747), `initramfs-deps-test` (28),
`decisions-check`, and the UBSan host suites but those below. FAIL there:
`slopcrypto-test-ubsan-slopcc`, `slopuser-test-ubsan-slopcc` and
`passwd-test-ubsan-slopcc` on fixed time limits (Known issues), `slopsh-test-ubsan-slopcc`
on 2 tests that fail with GCC's build there too, and `slopcc-ubsan-libc` on 4 of 463
checks, where the output of both builds holds an assertion of `qemu-x86_64` itself.
The report that `tests/slopcc/ubsan_fuzz.py` starts children from worker threads does
not hold on this branch: all its child runs come from the main thread of a process with
one thread; nothing was changed.
CI on `650da9dc` (run 50559548622): `make run-tests` passed, the four UBSan QEMU suites of
the slopcc build among its 44; the other three jobs had not finished when the next push
replaced the run.
Not run locally: `libc-test-ubsan-slopcc`, `slopsh-fuzz-ubsan-slopcc` (only timed without its
limit, PASS in 211 s), `slopcc-libc-repro`, the full `make check` and `make run-tests` (CI).
*14j merged again (2026-12-20, `f0bea241`, with `main` at `69735db1`):* one conflict, the
slopcc row below; the docs keep the text of every layer. The compiler's new classes for
nested packed members change no UBSan object: the sources from before the merge, built with
the new slopcc, give all 572 objects, 6 archives and 60 programs byte for byte. Four
objects and four programs of the merged build differ because `main` changed `gfx-test.c`,
`parser-test.c` and `resolv-test.c`. `run-test-images-test` finds each of the four UBSan
QEMU suites booting as its GCC twin does, and now requires all eleven slopcc suites; taking
`QEMU_SMP` or `UNEXPECTED_PATTERN` away, or changing a login or boot time limit, fails it.
CI on `e0b03289` (run 50561065416): `make run-tests` passed; `make slopcc-components-test`
failed in `slopuser-test` alone, on the plain and the UBSan build, both in the step whose 15 s
hold one password hash (Known issues); the other 14 UBSan host suites and `slopnet`'s and the
resolver's passed, `libc-test-ubsan-slopcc` and `slopsh-fuzz-ubsan-slopcc` (22 s of 90 s)
among them. Both `make check` jobs failed in `slopcc-libc-test` alone (14i's open time limit);
`slopcc-ubsan-libc` (473 checks) and `slopcc-libc-repro` passed there. PASS in the container
after the merge: `slopcc-libc` (1,848 commands, 559 files hashed, 1,270 replayed),
`slopcc-libc-compare` (572 objects, 60 programs, no new entry), `slopcc-libc-compare-test`
(43), `slopcc-build-check-test` (71), `slopcc-ubsan-test` (4,238), `slopcc-ubsan-fuzz`
(1,152), `slopcc-ubsan-sources`, `slopcc-codegen-sources` and `slopcc-sema` (394 runs each),
`slopcc-abi-matrix` (1,595 signatures), `slopcc-test` (422), `slopcc-parse-test` (450),
`slopcc-sema-test` (852), `slopcc-codegen-test` (683), `slopcc-run-test` (490), `slopcc-diff`
(394 runs, 353 sources), `slopld-diff` (79 links, 26 runs identical), `decisions-check`,
`object-deps-test` (747), `initramfs-deps-test` (28), `run-tests-order-test` (44),
`run-test-images-test` (54 images, 11 twins), `httpfixture-test` (153),
`slopuser-auth-test-ubsan-slopcc` (with `main`'s fail-closed cases, none skipped) and eight
quick UBSan host suites. `MIN_RUNS` is 394; `MIN_LINKS` stays 79. Not run locally: QEMU, the
suites with fixed time limits, `slopcc-libc-repro`, the full `make check` (CI).
*14j merged a third time (2026-12-20, `43b5290e`, with `main` at `08d0a4d1`):* only `docs/`
changed; the slopcc row below and the `slopcc-diff` row of docs/slopcc/README.md conflicted,
both sides kept. PASS in the container: `decisions-check`, `object-deps-test`. CI on
`14874503` (run 50566119731): `make run-tests` failed in `run-test-stage6-crash` alone, a
suite of the default build whose programs and script are `main`'s: in boot 1 the test sent
its record before `sloplogd` had bound its socket ("connect: No such file or directory").
Not a slopcc or UBSan program, and not changed here; reported to the owner. Every other
QEMU suite of the run passed, the eleven of the slopcc build among them.

**Stage 6 journal race (#382, 2026-12-21).** The same failure occurred
in #432, run 50682572005. Reuse #425's isolated startup fix (`dbe3960b`)
and check the service, PID and message even when slopsh displays a history
suggestion during the query. The history and wrong-service cases failed
before the stricter check. Local PASS: `stage6-journal-test` (4), QEMU
`run-test-stage6-crash` (93), `run-test-stage6-system` (54), `decisions-check`.

*14j is merged, and the UBSan suites have time limits of their own (2026-12-20):* merged 14j
at `6148996d` and then `main` at `ff3bf590` (PR #217, the same tree); the Makefile comment
above the suites, `run-test-images-test` and the docs conflicted, both sides kept. CI on
`db703960` (run 50567516900): `make run-tests` and `make slopcc-components-test` passed,
both `make check` jobs failed only at `slopcc-debug` runs of `slopcc-libc-test`, whose 60 s
14i has replaced since. D-150's second open question is answered by D-081's and D-191's
rule, from measurements in the D-070 test VM and of TCG boots: `slopcrypto-test` 1,950 s, a
password step 355 s, `passwd` until it stops under the lock 695 s, `sloplog-test` 20 and 10
s, `slopsh-test` 30 s, `slopsh-fuzz` 300 s (a variable now), libc-test 120 and 1,980 s by
tags of its own, `slopcc-ubsan-libc` 5,190 s; in QEMU libc-test 90 s, slopinit 150 s, the
console login 3,990 s, a Stage 6 boot 2,040 s, a password step 375 s (README §16 "The time
limits"). `journal-fuzz`, `userdb-fuzz`, `config-fuzz` and every other step keep theirs, and
so does every GCC build. Run with the final values in the dev container on the Mac:
`component-limits-test` (92 checks, four times beside three busy loops), `libc-test-limits`,
`run-test-images-test`, `run-tests-order-test`, `object-deps-test` and `decisions-check`
pass; of the UBSan suites `slopcrypto-test`, `slopuser-test`, `sloplog-test`, `journal-fuzz`
and `slopsh-fuzz` (164 s) pass. `passwd-test` fails there only with fd 2 or 12 closed and
`slopsh-test` only in two descriptor tests, both with GCC's builds too (Rosetta), and
`slopcc-ubsan-libc` under `qemu-x86_64` in 1 of 463 checks: `getcwd` in GCC's reference run
(Known issues). Not run with the final values: the four QEMU suites and the steps in the VM
(measured with every limit lifted), `make check` and `make run-tests` (CI).

**14j up to date, and four owners' decisions on it (branch `stage8-14j-slopcc-components`,
PR #217, D-149, 2026-12-19, owner request, Claude Opus 5.5).** Merged 14i (`b7cd2e63`: the
thread library, `slopcc -c`, about a hundred changes of `main`). `make slopcc-libc` now
also builds `slopfetch`, `slopbox-find-race-test` and `thread-fault`, which `main` added:
37 component programs; 975 commands, 675 files replayed, 39 programs audited, no refusal
by slopcc, slopas or slopld. `slopcc-libc-compare` (297 objects, 37 programs) needed six
new named entries, five calls GCC makes by itself and one folded static (D-149 choice 8;
they await the owners). The decisions:
(1) *A CI job for the components' suites* (328.d): the job `make slopcc-components-test`
runs every host suite of the slopcc build on every pull request (choice 1).
(2) *slopsh's tests run on the `-O1` build* (329.b): that build comes with 14l. Until then
three tests with a 1 MiB stack are left out of `slopsh-test-slopcc`, by name and with the
note "moves to the `-O1` build in 14l", in `SLOPSH_SLOPCC_LEFT_OUT` (open question A).
(3) *A reviewed list of slopcc's jumps for slopcrypto's branch audit* (330.b): 61
functions, 84 conditional jumps in `scripts/tests/slopcrypto-branches-slopcc.txt`, each
with the condition it tests; none was found to test key material, and seven test a result
computed from the private key that the function reports to its caller (choice 4). It is a
review of the jumps in today's output only; slopcc makes no promise about timing and none
was measured. (4) *The exceptions are named* (338.a): GCC alone builds `malloc-debug`,
`malloc-test`, `sandbox-probe`, the C parts of the Rust tests and the four tools
themselves (choice 15). PASS in the `slopinux-dev:latest` container: `slopcc-libc`,
`slopcc-libc-compare`, `slopcc-libc-compare-test` (37 cases), `slopcrypto-test-run` (GCC's
table, the script having changed), `slopcrypto-test-slopcc` (95 s), `slopgfx-test-slopcc`
(170 checks), `thread-fault-test-slopcc`, `decisions-check`, `object-deps-test`,
`run-tests-order-test` (39 suites), `run-test-images-test` (47), `slopcc-diff` (390 runs,
350 sources), `slopcc-build-check-test` (56), `slopld-diff` (78 links, 26 runs
identical) and `slopas-diff` (715 of 715); the floors `MIN_RUNS` 390 and `MIN_LINKS` 78
are this branch's counts too. Seven wrong lists (one missing) and a
mutant of `ec_scalarmult` with a branch on the scalar's bit each failed the branch audit.
On the container's case-insensitive file system `slopfetch-test` stops on two directory
names that differ only in case, with both builds (47 of 47 checks on a tmpfs), and
`slopsh-test-slopcc` fails the six tests that also fail there with GCC's build
(docs/slopcc/README.md §17). CI on `8f140d5e` (run 50546714513): the first run of `make
slopcc-components-test` passed, every suite, `slopsh-test` with 180 tests and the three
left out, in 8 min 24 s (6 min 37 s for the target); `make run-tests` passed. Not run
locally: the other suites of the slopcc build, `slopcc-libc-repro`, the full `make check`
and `make run-tests` (CI).
*14i merged again (2026-12-19, `fe3d369e`, with `main` at `76f6967a`):* the slopcc build
gains `login-tty-survivor` (38 component programs) and follows `logfwd-test`'s new link;
986 commands, 683 files replayed, 40 programs audited. PASS in the container:
`slopcc-libc`, `slopcc-libc-compare` (300 objects, 38 programs, no new entry),
`slopcc-libc-compare-test` (37), `slopcrypto-test-slopcc` (the branch list unchanged),
`logfwd-test-slopcc` (10 checks), `slopinit-test-slopcc`, `slophello-test-slopcc`,
`slopcc-diff` (393 runs, 352 sources), `slopld-diff` (79 links, 26 runs identical), `slopas-diff` (718 of 718),
`decisions-check`, `object-deps-test` (745), `run-tests-order-test` (40 suites),
`run-test-images-test` (49). CI on `2dc31161` (run 50548455216): `make run-tests`
passed; both `make check` jobs failed in `slopcc-sema`, `slopcc-codegen-sources` and
`slopcc-libc-math` (fixed by the third merge) and in `slopcc-libc-test` (below).
*14i merged a third time (2026-12-20, `e5a650c1`):* every file of `build/slop/` stayed
byte-identical. PASS in the container: `slopcc-sema` and `slopcc-codegen-sources` (393 runs
each), `slopcc-sema-test` (852), `slopcc-codegen-test` (683), `slopld-test` (848, 3
skipped), `slopcc-libc-compare`, `slopcc-libc-compare-test` (37),
`slopcc-build-check-test` (56), `slopcc-diff` (393 runs), `slopld-diff`, `slopas-diff`,
`decisions-check`, `object-deps-test` (745), `run-tests-order-test` (40 suites),
`run-test-images-test` (49). `slopcc-libc-math` links again; its two programs crash under
Rosetta like GCC's own libc-test (4 of 65 checks), so CI decides. Each suite of `make
slopcc-components-test` now prints its run time and result (`suite-time:`).
**Known issue: the CI job `make slopcc-components-test` fails on a slow runner.** Its
second run failed in `journal-fuzz`, `slopcrypto-test`, `slopuser-test` and `passwd-test`,
each on a fixed time limit that fits GCC's code; that runner was about 3 times slower than
the first one for slopcc's unoptimised code. No hang and no wrong result (measurements in
docs/slopcc/README.md §17). *Settled below (the limits by D-081's rule).*
**Known issue in 14i's layer:** `slopcc-libc-test` failed in both `make check` jobs of
that run: the `limited` run of `slopcc-debug` was stopped at 60 s. `limit_for_tag` in
`scripts/tests/libc-test.sh` gives GCC's `debug` build 360 s (D-191) but has no entry for
the tag `slopcc-debug`, which gets the default. Fixed by 14i on 2026-12-20.
*14i merged a fourth time (2026-12-20, `873de1d0`, with `main` at `69735db1`):* conflicts in
the `Makefile`'s list, this file and `scripts/tests/slopuser-auth-test.sh`, both sides kept.
Three test objects of the slopcc build changed, because `main` changed their sources
(`gfx-test.c`, `parser-test.c`, `resolv-test.c`); built from the sources before the merge,
the new slopcc gives every object and program byte for byte, so 14f's new classes for nested
packed members change nothing in the components. Fixed: `run-test-slopinit-slopcc` did not
fail on an unmount error ("slopinit: umount "), as its default twin does since `main`'s
change; `run-test-images-test` now compares all seven slopcc QEMU suites with their twins (the
other six matched). CI's last boot of that suite has no such line; the stricter target itself
runs in CI only. CI on `635fa26d` (run 50553592922): `make slopcc-components-test` (8 min
22 s) and `make run-tests` passed; both `make check` jobs failed in `slopcc-libc-test` alone
(the time limit above). PASS in the container: `slopcc-libc`,
`slopcc-libc-compare` (no new entry), `slopcc-libc-compare-test` (37),
`slopcc-build-check-test` (56), `slopcc-sema` and `slopcc-codegen-sources` (393 runs each),
`slopcc-abi-matrix` (1,595 signatures), `slopcc-test` (422), `slopcc-parse-test` (450),
`slopcc-sema-test` (852), `slopcc-codegen-test` (683), `slopld-test` (848, 3 skipped),
`slopcc-diff` (393 runs), `slopld-diff` (79 links), `slopas-diff`, `decisions-check`,
`object-deps-test` (745), `run-tests-order-test` (40 suites), `run-test-images-test` (49
images, 7 twins), `httpfixture-test` (149), `slopuser-auth-test` on both builds and twelve
quick component suites. `MIN_RUNS` 393, `MIN_LINKS` 79 and the floor of 38 programs are still
the counts. Not run locally: QEMU, `slopcc-libc-repro`, the full `make check` and the slow
component suites (CI).
*14i merged a fifth time (2026-12-20, `281ae914`, with `main` at `08d0a4d1`, 14g merged):*
only `docs/` changed; this file and the roadmap conflicted, both sides kept. PASS in the
container: `decisions-check` and `object-deps-test`. CI on `f0bea241` (run 50563283125), the
same tree but for `docs/`: `make run-tests` passed, the stricter `run-test-slopinit-slopcc`
included; both `make check` jobs failed in `slopcc-libc-test` alone (`slopcc-debug limited`,
stopped at 60 s); `make slopcc-components-test`, its fourth run, failed on the same four
suites' time limits as the second (18 min, a slow runner). So that job has passed twice and
failed twice.
*14i is merged, and the slopcc build has time limits of its own (2026-12-20):* merged 14i
at `43a4bc8c` and then `main` at `7071964f` (PR #212, the same tree); only this file and
the roadmap conflicted. The four suites that
failed on slow runners get limits by D-081's and D-191's rule from measurements in the
D-070 test VM: `journal-fuzz` 600 s, `slopcrypto-test` 1,200 s, a password step of
`slopuser-test` and `passwd-test` 330 s, and 505 s until `passwd` stops under the lock;
`sloplog-test` (20 and 10 s) and `slopsh-test` (15 s), whose steps break the rule there
too, follow (D-149 question C, README §17 "Time limits"). GCC's limits (90, 120, 15, 20,
10, 5 and 5 s) and every check are unchanged. New: `make component-limits-test` (in `make
check`) pins both builds' limits. CI on `43b5290e` (run 50567239670): `make run-tests` and
`make slopcc-components-test` (8 min 33 s) passed, both `make check` jobs failed only at
`slopcc-debug limited`, whose limit 14i has fixed since. PASS in the container:
`slopcc-libc` (986 commands, 683 files reproduced), `component-limits-test`
(74 checks, 46 of which fail on the old scripts), `run-test-images-test` (49 images, 7
twins), `run-tests-order-test` (40 suites), `libc-test-limits` (16 checks),
`decisions-check`, `object-deps-test` (745); on both builds `journal-fuzz`,
`slopcrypto-test` and `slopuser-test`. In the D-070 test VM, on both builds:
`sloplog-test` (82 checks) and `slopsh-test`, and GCC's `passwd-test`. slopcc's
`passwd-test` ran in the container only, with the same three failures of that environment
as GCC's there. Not run locally: QEMU, `slopcc-libc-repro`, the full `make check` and
`make slopcc-components-test` (CI).
*Deadlines for the slopcc build's QEMU suites, and a defect in the new limits test
(2026-12-20):* CI on `9b273ecb` (run 50582731238): `make slopcc-components-test` and `make
run-tests` passed, so the new limits hold there; both `make check` jobs failed in
`component-limits-test` only (5 of 74 checks). The defect was the test's: it counted the
polls of a loop that waits for a stand-in to start, more than 50 of them on a loaded
runner. The stand-in for `sleep` now waits for the stand-in that is starting, and that one
starts late on purpose, with which the first version fails 6 checks. Under load (three
runs at once beside 12 busy loops on 4 processors) it passes and the first version fails as
on CI; on the scripts before the limits 46 of 74 checks still fail. Then five of the seven
QEMU suites of the slopcc build got deadlines by D-081's rule from TCG runs on the D-070
host, all seven PASS there: `run-test-libc-slopcc` 90 s, `-debug` 870 s,
`run-test-slopinit-slopcc` 150 s, `run-test-login-slopcc` 3,480 s,
`run-test-stage6-system-slopcc` 1,980 s a boot, and 360 s a password step (D-149 question
C, README §17). GCC's images keep every deadline; `run-test-images-test` pins both. **Known
limitation, not observed:** `passwd-test` requires a wrong password to take 1.4 s longer
than a right one (a 2 s delay, so 0.6 s of room), while one hash of the slopcc build takes
4.7 to 13.6 s on CI and up to 81 s in the D-070 VM, so a slow runner could fail it without
a defect. PASS in the container: `slopcc-libc`, `component-limits-test` (74),
`run-test-images-test` (49 images, 7 twins, 9 deadlines), `run-tests-order-test` (40
suites), `decisions-check`, `object-deps-test` (745), and `run-test-libc-slopcc` (19 of 90
s) and `run-test-slopinit-slopcc` (34 of 150 s) under TCG with the new deadlines. Not run
with them locally: the other slopcc QEMU suites (CI).

**slopcc's build of sloplibc with the thread library, and `slopcc -c` (branch
`stage8-14i-slopcc-libc`, PR #212, D-145, 2026-12-19, owner request, Claude Opus 5.5).**
Merged 14f (`38947619`), 14g (`1903cb10`) and 14h (`e0ceee76`), each with the thread
features of D-200 and D-214. `make slopcc-libc` then builds sloplibc and libc-test, the
thread library and its four `.S` files included, without a change to the build or its
check, and no GCC takes part. `slopcc-libc-compare` now compares thread-local objects (it
passed over them) and lists the one call GCC adds, `memset` in `netdb.o` (`GCC_CALLS`,
D-145 choice 7). New: `slopcc -c` runs the `slopas` of slopcc's own directory (the owners'
decision, D-145 choice 2; docs/slopcc/README.md §15). PASS in the `slopinux-dev:latest`
container: `slopcc-libc` (371 commands, 248 files replayed), `slopcc-libc-compare` (121
objects), `slopcc-libc-compare-test` (23 cases; 6 wrong before the change),
`slopcc-build-check-test` (52), `slopas-diff` (713 of 713), `slopcc-diff` (390 runs, 350
sources), `slopcc-codegen-test` (587 checks), `slopcc-codegen-sources` (390 runs, all
compiled, every `-c` object byte-identical to slopas's of the `-S` output), `slopcc-test`
(422), `slopcc-parse-test` (450), `slopcc-sema-test` (828); `-fanalyzer` clean on `main.c`
and `driver.c`. Under `qemu-x86_64` both slopcc-built libc-tests give byte for byte the
output of GCC's builds (the same checks fail in both). CI on `afea35d4` (before `-c`)
passed `make run-tests`. Also PASS here: `slopld-diff` (78 links, 77 with a `PT_TLS`, 26
runs identical; `MIN_LINKS` is 78) and `sloparc-test` (133). Not run locally: `slopcc-libc-repro`, the full `make check` and `make run-tests` (CI).
*`main` merged again (2026-12-19):* 14f `252240a2`, 14g `10b8b497` and then `c44a94b5`, 14h
`d1a6d298`, with `main` at `76f6967a`. `main` adds `libc-test-fork.c` to libc-test and links
it with `--wrap=free`: without that option in `scripts/slopcc-libc.mk` `slopcc-libc` failed
("undefined symbol __real_free"); the two QEMU boots of the slopcc build get `QEMU_SMP=2`
like the GCC build's. PASS in the container: `slopcc-libc` (377 commands, 252 files
replayed), `slopcc-libc-compare` (123 objects, no new allowance),
`slopcc-libc-compare-test` (23), `slopcc-build-check-test` (52), `slopcc-diff` (393 runs, 352
sources; `MIN_RUNS` is 393), `slopas-diff` (718 of 718), `slopld-diff` (79 links, 26 runs
identical; `MIN_LINKS` is 79), `slopcc-test` (422), `slopas-test` (6,612),
`object-deps-test` (745 files), `decisions-check`. `slopcc-codegen-sources` and
`slopcc-sema` failed on one of 393 runs each: slopcc refused `__atomic_load_n` and
`__atomic_store_n` on the `volatile int` of `main`'s new `tests/rust/optional-init.c`.
*Then 14f `e92b60c6`, 14g `81878b52` and 14h `ecdf1d24` (2026-12-19):* with 14c's fix
(`1fd09fcb`), 14d's alignment of redeclared objects and 14h's check of the entry address.
Every file of `build/slop/` stayed byte-identical, and no link is refused. All the suites
above PASS again with the same counts, and now `slopcc-codegen-sources` (393 runs, all
compiled), `slopcc-sema` (393 runs), `slopcc-sema-test` (852), `slopcc-codegen-test` (683)
and `slopld-test` (848, 3 skipped). Not run locally: `slopcc-libc-math`, the fuzz suites,
`slopcc-libc-repro`, the full `make check` and `make run-tests` (CI).
*Then 14f `02f61e34`, 14g `6673fdd4` and 14h `14954e08` (2026-12-20), the last two with
`main` at `69735db1` (14a to 14e):* conflicts in the `Makefile`'s lists, `MIN_RUNS`,
README.md and the docs, the text of every layer kept. Every file of `build/slop/` stayed
byte-identical, 14f's new classes for nested packed members included. PASS in the
container: the suites above with the same counts (README §15), `slopcc-abi-matrix` (1,595
signatures) and `slopcc-parse-test` (450). `MIN_RUNS` stays 393 and `MIN_LINKS` 79.
CI on `e5a650c1` failed only at `slopcc-debug limited` of `slopcc-libc-test`, killed at the
default 60 s (limits below).
*Then 14f `3610d2fa` and 14h `e3e5328f` (2026-12-20), each with `main` at `08d0a4d1` (14g
merged):* only the `Makefile`'s lists, a comment of `repro-test.sh`, `MIN_RUNS` and the docs
conflicted; 14g was already part of this branch, so nothing outside `docs/` changed. `MIN_RUNS` (393),
`MIN_LINKS` (79) and every count stay. A new build of `build/slop/` gives the same 254
files byte for byte. PASS in the container: the suites of the entry above and
`sloparc-test` (133 checks). CI on `873de1d0`, the same tree but for `docs/`: `make
run-tests` passed; both `make check` jobs failed only at `slopcc-debug limited`, with
`slopcc-libc-math`, `slopcc-libc-repro` and every fuzz suite of the compiler passing.
*Then `main` at `b841b990` (14a to 14h, 2026-12-20):* PR #212 is now against `main`. Again
nothing outside `docs/` changed by the merge and every count stays (`main` alone: 392
runs). *Time limits of `slopcc-libc-test`:* D-191's rule now covers the slopcc build too:
`slopcc` 120 s (4 x 29.3 s) and `slopcc-debug` 2,670 s (4 x 666.7 s) per run, from the runs
measured in the D-070 test VM (D-145, README §15); no other limit changed. The new
`make libc-test-limits` (in `make check`) pins the limits of all six builds and
`RUN_TIMEOUT`; before the change it failed for exactly the two slopcc builds.
PASS in the container: the suites of the entries above with the same counts (README §15),
254 files of `build/slop/` byte-identical, `libc-test-limits` (16 checks). Not run locally:
`slopcc-libc-test` itself (Rosetta cannot run it) and the full `make check` (CI).

**slopcc compiles the thread features completely (branch `stage8-14f-slopcc-abi`, D-200,
2026-12-19, owner request, Claude Opus 5.5).** With the 14e branch merged in: the six
`__atomic_*` builtins at 1, 2, 4 and 8 bytes and on pointers (`mov`, `xchg`, `lock xadd`,
`lock cmpxchg`), `__builtin_thread_pointer`, `__builtin_trap` (`ud2`) and `__asm__` outside
a function; every C source of Slopinux compiles again (docs/slopcc/README.md §14 "Atomic
builtins"; six choices await the owners, D-144 items 23-28). PASS in the
`slopinux-dev:latest` container: `slopcc-codegen-sources` (365 runs, all compiled),
`slopcc-run-test` (31 programs, 490 checks; new `atomics`, `trap`, `threadabi`,
`argvalue`), `slopcc-codegen-test` (583 checks), `slopcc-abi-matrix` (795 signatures),
`slopcc-sema-test` (852 checks), `slopcc-sema` (365 runs of 324 sources), `slopcc-codegen-fuzz` (1,500 programs of seed 21; of
10,000 of seed 14 one differed, program 643's atomic section: GCC `-O2` reads the operand of
`__atomic_add_fetch(&c, c, ...)` again after the `lock xadd`, at every width, README §14, so
the generator reads that operand as `volatile`; the whole run then passed in CI, and 800
programs of seed 21 here with GCC's `-frounding-math`),
`decisions-check`, `object-deps-test`, `-fanalyzer` on the changed sources. A probe outside
the suites: libc-test with all 68 C sources of sloplibc and all its 24 parts compiled by
slopcc, the thread tests among them, gives under `qemu-x86_64` exactly the output of the GCC
build (the same 8 checks fail in both; not looked into, GCC's build has them too).
**The owners' decision on structure arguments (2026-12-19, D-144 choice 7):** an argument
passed in memory is copied when it is evaluated if a later argument may change its object, so
`f(x = mk(1), g())` passes the value assigned whatever `g` does to `x`. `run/argvalue` gave 75
wrong values of 153 before the fix; the assembly of 9 of Slopinux's sources changed (one
copy more where a structure is named before a call in the argument list; none passes an
assignment). The ABI matrix and
`slopcc-libc-math` now run their programs without core dumps and report a time-out as one.
After the merge of the 14e branch with assembly input (D-214) all the suites above again (800
fuzz programs of seed 35), `slopcc-diff` (365 runs, 324 sources, with `main` merged), `slopcc-test` (422),
`slopcc-sema-fuzz` (12,000 inputs) and `slopcc-float-consts`. The `__atomic_*` builtins take
`volatile` objects (`tests/rust/optional-init.c`): the IR marks the access, the instructions
are those for a plain object. `slopcc-libc-math` links libc-test with `--wrap=free`, which it
needs since `main` came in; locally it links and passes the ELF audit, but the programs crash
under Rosetta, GCC's own build too. Not run locally: the full `make check` and
`make run-tests` (CI).
**Fixed after the maintainer's review (2026-12-20, D-144 choice 12):** structures with a
packed structure inside were passed and returned in the wrong class (a scalar's alignment was
tested at its offset in the inner structure, not in the argument), so calls between slopcc's
and GCC's code read garbage. `slopcc-abi-matrix` never nested a packed structure; it now has
100 more types (1,595 signatures in all), of which 22 fail in both directions before the fix.
No Slopinux source changes: the assembly of all 365 runs is the same before and after.
Suites again, each PASS except as said above for Rosetta: `slopcc-abi-matrix`,
`slopcc-codegen-test`, `slopcc-run-test`, `slopcc-codegen-sources`, `slopcc-sema`,
`decisions-check`, `object-deps-test`; `slopcc-libc-math` links and crashes under Rosetta.
**`main` at `08d0a4d1` merged in (2026-12-20), which brought the assembler `slopas`
(14g):** it assembles all that 14f's code generator writes to GNU `as`'s objects: the
run-test programs in `slopas-diff`, and, outside the suites, all 377 real source runs, the ABI
matrix and the static floating data (README §11 "Handoff"). One suite at a time in the
`slopinux-dev:latest` container, PASS: `slopas-diff` (687 inputs, 35 of them assemblies of
`slopcc -S`; 855,911 instructions, 10,120,190 bytes, all the same), `slopas-test` (6,612 checks),
`slopcc-test` (422), `slopcc-sema` (377 runs of 336 sources), `slopcc-sema-test` (852),
`slopcc-codegen-test` (583), `slopcc-codegen-sources` (377 runs, all compiled, 2,282,153
lines), `slopcc-run-test` (31 programs, 490 checks), `slopcc-abi-matrix` (1,595
signatures), `slopcc-float-consts`, `decisions-check`, `object-deps-test` (714 files).
`slopcc-libc-math` links and crashes under Rosetta, as GCC's own libc-test does. Not run on
this merge: `slopcc-diff`, `slopas-fuzz`, the other fuzzers and the parser suites; CI runs
them.
**`main` at `a48aa604` merged in (2026-12-20), which brought the linker `slopld` and the
archiver `sloparc` (14h):** slopld links what 14f's code generator and slopas produce (the
run-test programs and the ABI matrix) as GNU ld does and refuses nothing; GNU ld only adds a file
symbol for objects without one (README §12). One suite at a time in the
`slopinux-dev:latest` container, PASS: `slopld-diff` (79 links, 26 runs identical; 353,253 relocations exact, 20,235,727 bytes),
`slopld-test` (848 checks, 3 runs of GNU-linked programs skipped under Rosetta),
`sloparc-test` (133), `slopas-diff` (716 inputs, all the same), `slopcc-diff` (392 runs of
351 sources, 3,891,475 tokens), `slopcc-codegen-sources` (392 runs, all compiled, 2,338,387
lines), `slopcc-run-test` (31 programs, 490 checks), `slopcc-abi-matrix` (1,595 signatures),
`decisions-check`, `object-deps-test` (743 files).
`slopcc-libc-math` links and crashes under Rosetta as before. Not run on this merge: the
fuzzers, the parser and analysis suites, `slopas-test` and `slopcc-codegen-test`; CI runs them.

**slopbox data and pipeline applets (branch `slopbox-more-applets`, D-198, 2026-12-19,
owner request, DeepSeek V4.1 Flash).** `slopbox` gains eight applets: `strings`
(printable ASCII plus tab, `-n`, `-t d|o|x`), `xxd` (normal and `-p` dumps, `-r`
reverse of both, `-l`, `-s`, `-c`, `-g`, `-u`, optional output file, same-file
refusal), `hexdump` (`-C`, `-x`, `-b`, default two-byte words, `-n`, `-s`, `-v`,
duplicate-row squeezing and final offsets), `base64` (76-column encode, `-d` decode
with whitespace, unpadded final groups and strict validation), `tee` (raw copy,
`-a`, continues after an output failure), `cut` (`-b`/`-c`/`-f`, `-d`, `-s`, lists
with ranges, attached short values), `seq` (signed 64-bit bounds-safe loops) and
`uniq` (`-c`, `-d`, `-u`). Each has a narrow subset recorded in D-198 along with
its limits; the slopinit initramfs, login initramfs and Stage 6 root image symlink
lists and their archive tests include all eight names, and `docs/STATUS.md`
component rows were updated (`slopbox` now 402 host checks). Evidence on the
branch tree: `make slopbox-test` and `make slopbox-test-ubsan` PASS 402 checks each;
`make analyze` PASS (279 C sources, 30 Rust crates); `make decisions-check` PASS;
`make decisions-check-test` PASS (9 checks); `make object-deps-test` PASS (600
dependency files are read); `make slopinit-initramfs-test` PASS (113 checks);
`make login-initramfs-test` PASS (68 checks); `make run-test-slopinit
KERNEL=/usr/lib/modules/7.3.8-zen1-1-zen/vmlinuz` PASS under KVM (13 s, kernel
7.3.8-zen1-1-zen) and `make run-test-login KERNEL=/usr/lib/modules/7.3.8-zen1-1-zen/vmlinuz`
PASS (51 checks, 27 s whole run); `make stage6-root-image` built the image and
`debugfs` listed the eight new `bin/` symlinks. Not run: the full `make check`,
`make run-tests` and `repro-check` (CI runs them). The duplicate component rows
around `sloplog` and `slopbox` were consolidated so the table is contiguous.

**Display WM1–WM3 (2026-12-19, D-199).** `slopgfx desktop` can launch
up to six clients from Apps (F1), including after the last client exits.
Alt+T opens a terminal. The numbered panel tracks focus and minimisation;
Alt+1 through Alt+6 select tasks, Alt+F9 hides the current task. A hidden
client still receives frame acknowledgements. Reusing its slot after exit
creates a fresh channel with no script grant. Both graphics host builds
passed 188 checks each; `run-test-gfx` passed 159 checks on KVM (61.28 s
of 120 s), including four dynamic terminals alongside Counter and Palette,
shell output in window six and a refused seventh launch.

**slopcc's floating point and the thread features (branch `stage8-14e-slopcc-float`,
D-200, 2026-12-19, owner request, Claude Opus 5.5).** With the 14d branch merged in,
thread-local `float`, `double` and `long double` objects compile without code of their
own. PASS in the `slopinux-dev:latest` container: `slopcc-run-test` (22 programs, 352
checks; the new `floatthreads` uses them across both compilers and in real threads, and
`float` states the sign of 57 zero results, the forms GCC folds wrongly among them,
README §13),
`slopcc-codegen-test` (561 checks), `slopcc-codegen-sources` (361 runs with `main` merged:
101 compiled, 260 refused, 0 failed), `slopcc-sema` (361 runs of 320 sources), `slopcc-float-consts` (about 112,000 values), `slopcc-codegen-fuzz`
(the generated programs of seed 14, all 10,000, and 400 of seed 99; GCC now runs with
`-frounding-math`, which stops its wrong fold, D-143 choice 13), `slopcc-sema-test` (848),
`decisions-check`, `object-deps-test`. After the merge of the 14d branch with assembly input
(D-214) all of these again (400 fuzz programs, seed 34) and `slopcc-test` (422),
`slopcc-diff` (361 runs, 320 sources, with `main` merged) and `slopcc-sema-fuzz` (12,000 inputs). The fuzzer's
table of known GCC disagreements is empty since then: with `-frounding-math` no program
needs an entry (D-143 choice 12). Not run locally: the full `make check` and `make
run-tests` (CI).

**slopcc generates code for thread-local and atomic objects (branch
`stage8-14d-slopcc-codegen`, D-200, 2026-12-19, owner request, Claude Opus 5.5).** With
the 14c branch merged in: `_Thread_local` objects with the local-exec model (`.tdata`,
`.tbss`, `%fs:x@tpoff`), reads and `=` of `_Atomic` integers (`mov`, `xchg`); the
`__atomic_*` builtins, `__builtin_trap`, `__builtin_thread_pointer` and `__asm__` outside
a function are refused for 14f. PASS in the `slopinux-dev:latest` container:
`slopcc-run-test` (17 programs, 267 checks; the new `threads` runs four real threads),
`slopcc-codegen-test` (645 checks), `slopcc-codegen-sources` (359 runs with `main` merged:
98 compiled, 261 refused, 0 failed), `slopcc-sema` (359 runs of 318 sources),
`slopcc-codegen-fuzz` (4,000 of the 10,000 programs, the rest in CI),
`decisions-check`, `object-deps-test`, `-fanalyzer` on the changed sources. After 14a's
assembly input (D-214) came in through 14c: `-S` and `--dump-ir` refuse a `.S` file, and
these suites again (400 fuzz programs), `slopcc-test` (422), `slopcc-diff` (359 runs, 318
sources, 4 objects, with `main` merged), `slopcc-sema-test` (836) and `slopcc-sema-fuzz` (12,000 inputs). By
the owner's decision of 2026-12-19, `slopcc-run-test` runs its programs without core dumps
and reports a time-out as a time-out (before: a `core` file could stay behind, and a
program that hung looked like one killed by signal 1); the code generation fuzzer does the
same. With `xchg` replaced by `mov` in the assembly, `threads` fails (8 to 25 of 20,000
rounds). Fixed after the maintainer's review (2026-12-19): an object's alignment is the
strictest one any of its declarations asks for; a declaration between the first and the latest
was ignored (`extern int x; _Alignas(64) int x; extern int x;` gave offset 4, D-140 choice
14; 14 of the 22 shapes tested were wrong before). Not run locally: the full `make check` and `make run-tests` (CI).

**slopcc's semantic analysis types the thread features (branch
`stage8-14c-slopcc-sema`, D-200, 2026-12-19, owner request, Claude Opus 5.5).** With the
14b branch merged in: `_Atomic` constraints and conversions, the type-generic
`__atomic_*` builtins with constant memory orders, `__builtin_thread_pointer`,
`__builtin_trap` and file-scope `__asm__`; `_Thread_local` needed only tests. After `main`
came in, `slopcc-sema` failed on `tests/rust/optional-init.c`, which uses
`__atomic_load_n` and `__atomic_store_n` on a `volatile int`: the builtins now take
`volatile` objects and, for a load, `const` ones, with values of the unqualified type.
PASS in the `slopinux-dev:latest` container with that change: `slopcc-sema-test` (836
checks: 119 constraint cases, 46 valid programs), `slopcc-sema` (350 runs of 309 sources
without diagnostics, 7,716 items of the sources and 479 of the cases equal to GCC's, 235
wrong programs rejected by both), `slopcc-sema-diff`, `slopcc-sema-fuzz` (12,000 inputs;
GCC check of 2,000), `slopcc-parse-test` (450), `slopcc-parse` (350 runs, 72,783 types),
`slopcc-parse-fuzz` (12,000 inputs), `slopcc-test` (422), `slopcc-fuzz` and
`decisions-check`; before it, with `main` merged: `slopcc-diff` (350 runs, 4 objects) and
`object-deps-test`. `-fanalyzer` on the analysis sources as of the thread features only.
`-fsyntax-only` and `--dump-types` refuse a `.S` file. `slopcc-sema-fuzz` also found a
third difference from GCC, an overflow in the condition of `?:` in a constant expression
(D-113, awaiting the owners), and a fourth where GCC is stricter than C17: an undefined
shift under a unary operator in an operand that is not evaluated (README §9). Not run
locally: the full `make check` and `make run-tests` (CI). Code generation is not part of
this branch.

**slopcc parser reads the thread features (branch `stage8-14b-slopcc-parser`, D-200,
2026-12-19, owner request, Claude Opus 5.5).** After the thread library reached main,
`slopcc-parse` failed with 16 problems: `_Atomic`, `__asm__` outside a function, the six
`__atomic_*` builtins, `__builtin_trap` and `__builtin_thread_pointer`. The parser now
accepts the forms the sources use and refuses the others by name. PASS in the
`slopinux-dev:latest` container: `slopcc-parse-test` (448 checks: 20 tree cases,
118 malformed inputs), `slopcc-parse` (332 runs of 292 sources, 0 not-supported
diagnostics, 61,438 declaration types equal to GCC's), `slopcc-parse-fuzz` (12,000
inputs: 4,166 accepted; GCC accepts all 750 saved programs), `slopcc-test` (340),
`slopcc-diff` (328 runs identical to `gcc -E`), `object-deps-test` and
`decisions-check`. Code generation, `slopas` and `slopld` are not part of this branch.

**slopcc: assembly sources (2026-12-19, D-214, Claude Opus 5.5).** `slopcc -E` on a
`.S` file predefines `__ASSEMBLER__` and accepts `$` directly before a name or number, so
sloplibc's four `.S` files preprocess as with GCC; C input is unchanged. Local, in the
x86-64 container: `slopcc-test` PASS (420 checks, 88 case files), `slopcc-diff` PASS (323
runs, 282 sources, 3,282,125 tokens with `main` merged; the 4 `.S` runs also give GCC's object),
`slopcc-fuzz` PASS (12,000 inputs, 129 unmodified files), `analyze.sh` on slopcc PASS.
After a review, a `$` that macro replacement joins to a name or number is an error, and the
`-E` writer's spacing no longer depends on the length of the tokens. Ten choices await the
owners (D-214). Merged into the parser branch the same day: every mode but `-E` refuses a
`.S` file, and `slopcc-parse` and `slopcc-parse-fuzz` read C sources only. On that branch:
`slopcc-test` (422 checks, 90 case files), `slopcc-diff` (335 runs, 294 sources, 3,379,627
tokens, 4 objects, with `main` merged), `slopcc-fuzz` (12,000 inputs, 140 unmodified files),
`slopcc-parse-test` (450 checks), `slopcc-parse` (332 runs, 61,482 types), `slopcc-parse-fuzz`,
`decisions-check` and `object-deps-test` PASS.

**#217 integration (2026-12-19).** The order test now checks the `.WAIT`
barrier in the parallel QEMU suite list. The optional native Rust guest has
an explicit image target. Both checks failed after merging main and passed
after the integration fixes (38 suites and 46 image references).

**#108 integration (2026-12-19).** After merging main, `slopcc-diff` reported
15 problems. The preprocessor now defines the GCC memory-order constants and
the dry run includes the thread fault and optional Rust guest C commands.
PASS: 315 preprocessing runs (275 sources, zero exceptions), 338 preprocessor
checks and 12,000 generated fuzz inputs. This covers preprocessing only.

**Five reviewed PRs combined (2026-12-19, Codex GPT-6).** Branch
`merge-reviewed-prs-5` integrates #294 (journal fairness), #327 (DNS deadlines),
#333 (console reset), #334 (SPAM output escaping) and #339 (thread and Rust
tests) on `4e47f405`. Only this file conflicted. Both sides' entries are retained.
Local PASS on the combined tree for `make all` with ELF audits, `decisions-check`,
`object-deps-test` (590 files) and `make -j8 -k -Otarget run-tests` with KVM.
The PR tracks the full host suite and root CI results.

**#294 review (2026-12-19).** Queue pressure may reconnect once per supervisor
pass even when a previous outage left a loss note pending. The recovery burst
failed before the fix. `logfwd-test-run` (10), both `sloplog-test` variants
(82 each) and `run-test-slopinit` passed.

**#333 review (2026-12-19).** When a nonstandard discipline rejects TCGETS,
restore N_TTY before reading the speed. Otherwise repeat the IXON-off reset
after switching. The new Ctrl-S + N_NULL pty case failed before the fix.
PASS: 77 host auth checks, 37 QEMU login-termios checks, decisions-check
and object-deps-test.

**#333 CI (2026-12-19).** Renamed getty's private header to `getty-terminal.h`
so the analyzer resolves `terminal.h` in the graphics tests to slopgfx again.
PASS: `analyze` (273 C sources, 30 Rust crates), `slopuser-auth-test-run`,
`slopgfx-test-run` (170) and QEMU `run-test-login-termios` (37).

**PR #333, review fixes (2026-12-18, D-195).** Resume output before any line
discipline switch or drain; handle both Ctrl-S and TCOOFF. Two consecutive CRLF
lines no longer produce an empty second line. The host pty and CRLF cases and the
QEMU Ctrl-S case failed before the fixes. PASS: `slopuser-auth-test-run`,
`passwd-test-run`, `console-image-test` (11), `decisions-check`, `object-deps-test`,
`run-test-login-termios` (37) and `run-test-vga` (11). The termios console harness
streams nested make output even with parallel output synchronization.
Follow-up: `make analyze` caught descriptor leaks on failed pipe setup or a short
fixture write in the bare-CR test. After closing all opened ends on those paths,
`slopuser-auth-test-run` and `analyze` (260 C sources, 30 Rust crates) PASS.

**#339 review fixes (2026-12-18).** The three GCC analyzer failures are fixed:
closed descriptors and initialized pipes in the execvp/default-PATH tests, and
`mapping_stats` closes `fd` even when `read` fails; `/proc` is mounted once per
process. `ANALYZE_ROOTS=tests/sloplibc make analyze` passes 34 C sources. The TLS
`memsz` overflow test now uses `align = 64`, intentionally exercising the overflow
check rather than alignment rejection. The fork stress child wait is 20 s. The
rust-package comment now matches the PT_NOTE retag. With the pinned rust-src
archive, `run-test-rust-std` passed in QEMU (threads, fs, process, network, tls).
PASS: `libc-test-run` four variants, `malloc-test-run`, `rust-linker-test`,
`run-qemu-test` (36), `run-test-rust`, `run-test-rust-std`, `decisions-check`,
`object-deps-test`.

**PR #120, integration with main (2026-12-18).** The supervisor opens the unit's
selected tty both before and after vhangup (D-124, D-188). D-170 already covers
account expiry/inactivity; #116 tracks the remaining policy. `/run` keeps main's
root:root 0755 check and adds a 10% tmpfs capacity cap (D-103). Host `sloplog-test`,
`decisions-check`, `object-deps-test` and QEMU `run-test-login` (91), `run-test-vga`
(11) and `run-test-slopinit` PASS. The journal client escapes control bytes.

**#309 review fix (2026-12-18).** `test_channel` now checks that a Palette COMMIT
with snapshot 1 is rejected without changing the peer's waiting, slot or snapshot
state, and that a later snapshot 0 succeeds. Removing the snapshot check fails
that assertion; restoring it gives 134/134 in both host graphics suites.

**#307 review (2026-12-18).** GCC reported an out-of-bounds store in
`session_parse` before the loop bound was explicit. Targeted `-fanalyzer` on
`app.c`, both host graphics suites (129 checks each), `run-test-gfx` (81),
`decisions-check` and `object-deps-test` passed after the change.

**SPAM #180 / #330 (2026-12-19, D-197).** `remove` and `upgrade` apply
strict repository claims only to requirements the removed version could
satisfy, including provided versions. Other installed requirements keep normal
provider matching. Unrelated removal skips the repository list. Regression
fixtures reproduced failures for local `--with`, later claims and a missing
second state. Using discovery alone also lost a needed provider during upgrade.
Host tests passed: unit 7,465 checks, core 11,689 commands, HTTP repository 868,
HTTPS repository 766, Clippy (library, CLI, unit) and decision checks. QEMU
`run-test-spam-unit`, `run-test-spam-core` and `run-test-spam-repo` passed.
Root CI caught the missing-state test restoring a 0644 file as 0600. The
fixture now moves the original out and back, preserving ownership and mode;
the four focused provider and removal cases passed as an ordinary user.

**Sixteen reviewed PRs combined with main (branch `merge-reviewed-prs-4`, 2026-12-18,
owner request, Claude Opus 5.5).** #272, #274, #277, #295, #319, #320, #321, #322, #323,
#325, #326, #328, #329, #332, #335 and #337, each reviewed and approved, are merged here
on top of main (`f46f2966`, after #340-#342). STATUS and the decision index conflicted
and keep both sides. #337 conflicted in code with #272: its store audit keeps #272's
full paths, so every store message names `STATE/store/DIGEST/...` (the merge commit
lists the details). Four decisions are renumbered because the open slopgfx stack holds
D-179 to D-186: D-180 (#323) is D-187, D-183 (#325) D-190, D-181 (#335) D-191 and D-184
(#337) D-192. Host PASS on the combined tree: `make all` with the ELF audit,
`decisions-check`, `spam-unit-run` (7,460), `spam-core-run` (11,644 commands),
`spam-build-run` (2,393), `spam-config-run` (187), Clippy for the spam library and
`spam`, `slopinit-test-run`, `sloplog-test` (70), `logfwd-test-run` (8), `slopnet-test`
(162), `slopnet-unit` (94), `slopbox-test` (260), `libc-test-run` (four variants),
`slopsh-test` (183), `analyze` (259 C sources, 30 Rust crates) and `object-deps-test`
(560). Not run locally: the full `make check` and `make run-tests` (CI runs them with
the parallel suites of D-189).

**CI suites run in parallel (branch `ci-parallel-make`, D-189, 2026-12-17, owner
request, Claude Opus 5.5).** All three CI jobs use `make -j$(nproc) -k -Otarget`;
`run-tests` lists its suites as prerequisites, the timing-dependent slopsh, `spam-http-run`
and `spam-https-run` suites run at the quiet end of `check`, and the console harnesses read their nested make without
output sync. Host PASS from a clean build on 4 CPUs (KVM, ordinary user): `make -j4 -k
-Otarget check` in 708 s and `run-tests` with the same options in 105 s;
`console-image-test` 9 cases, 3 of which fail with the old harnesses. The root job was
not run locally; CI runs it. Combined with #341 and #342 (2026-12-17), the same two
commands PASS in 737 s and 105 s from a clean build; `userdb-fuzz` took 128 s there.

**`userdb-fuzz` time limit (branch `userdb-fuzz-limit`, 2026-12-17, owner request,
Claude Opus 5.5).** Since `f26d3425` (PR #296) the debug build needs 70-126 s on this
host, depending on the directory order of the corpus, and up to 75 s in CI's serial job;
the old 90 s limit failed PR #340's parallel CI run 50148188065. The limit is now 510 s
(D-081's rule; numbers in TESTING.md). On a deliberately overloaded host (24 busy loops
on 12 CPUs) `make userdb-fuzz` failed with 90 s and passed with 510 s (debug build
139 s). sloplibc is unchanged.

**Objects that ignored header changes (branch `fix-stage6-deps`, 2026-12-17, owner
request, Claude Opus 5.5).** The Makefile never read the `.d` files of 11 objects:
`stage6-journal-record`, `stage6-crash-writer`, `sandbox-probe`, `resolv-test`, the
`slopnet-parser-test` objects and the opt-in Rust guest's init. In an old `build/` the
two Stage 6 programs kept objects from before `errno` changed and failed to link, which
broke the images that contain them; clean builds (CI) were not affected. All 11 are read
now. The new `make object-deps-test` (in `make check`) failed for exactly these 11 and
passes for all 556; the stale `build/` that failed rebuilt both objects and linked.
`make -j12 -k check`: every suite passed except `userdb-fuzz`, whose debug build hit its
90 s limit. That is not caused by this change: since `f26d3425` (PR #296) the same run
takes 74 s alone on this host instead of 10 s, and it passes alone.

**Managed journal identity and rate limiting (issue #136, 2026-12-16).** `slopinit`
now sends a unit's resolved identity in optional `uid=<uid> gid=<gid>` fields of the
managed `RECORD` header only for non-root units (root units and the fixed `login`
writer omit them); `sloplogd` parses the fields, attributes the record to that
identity, and applies the shared per-uid `rate_allow` token bucket to explicit
non-root managed uids, counting drops in the existing `rate_limited` counter (D-171).
Root and absent-identity writers stay unlimited, so the existing 600/1000-record
bursts pass. `sloplog` reports the shared counter as `journal record(s)
rate-limited`. Regression tests failed before the fix: `make sloplog-test` failed 3
of 59 (`a non-root managed identity is rate-limited`, `a managed record carries its
unit uid/gid, not the daemon's`, `rate-limited managed records are counted`; 0
accepted records and `rate_limited` unchanged); after the fix `make sloplog-test` and
`make sloplog-test-ubsan` PASS 59 checks, `make logfwd-test-run` PASS 8 checks
(non-root header carries `uid=1000 gid=1002`, root header omits the fields), `make
slopinit-test-run` PASS, and `make run-test-slopinit` PASS in QEMU (KVM, 12 s,
kernel `7.3.7-zen1-1-zen`, `KERNEL=/usr/lib/modules/7.3.7-zen1-1-zen/vmlinuz`)
including the new guest check that the `serviceuser` record carries uid 1000 gid
1002. `make decisions-check` PASS; `make analyze` PASS (233 C sources, 30 Rust
crates). Not run: full `make check`, the other QEMU suites and `repro-check`; CI runs
them. Retention issue #115 is unchanged.

**SPAM directory-limit error (issue #176, branch `spam-children-error-path`, 2026-12-17).**
Merged `main` (#266, #279 and later) into the branch and resolved conflicts: the
audit helpers keep one `shown_root` passed as a full path (store object root,
active tree, alias tree), `Fd::children(shown)` receives it, `audit_tree` no
longer adds `inside(alias, e)` (no duplicated alias prefix), and the new
repository-cleanup test calls `dir.children(".")`. `Fd::children(shown)` returns
`Error::TooManyEntries(path)` above 32,768 entries and
`Error::Invalid("invalid directory entry name")` for an invalid name. The
generic CLI message names the directory and limit and says to move only entries
spam did not create; only callers that know nothing changed (the read-only
profile listing) add `nothing was changed`. Post-commit repository cleanup keeps
code `cleanup`, names the directory and limit, and says "the next successful
update deletes them" (true with #279's empty-list update cleanup); the build-tree
and sandbox `/bin` messages no longer claim nothing changed, and the `fs.rs`
comment matches. Regression: `scripts/tests/spam-profiles-test.py`'s
`oversized_profiles` checks `profile list` in JSON and human output names the
directory, `32,768` and `nothing was changed` and leaves the directory unchanged;
`scripts/tests/spam-repo-test.py` checks `spam check` repairs a link and removes
a leftover before failing without claiming nothing changed, and checks an
oversized `repo remove --forget` returns `cleanup` with the directory, `32,768`
and "the next successful update deletes them", keeps the state file, and after
removing the extra entries `repo update` deletes that state file. Tests expecting
relative audit paths from #266 now use the full paths. Evidence (host x86_64):
`make spam-unit-run` PASS 7,457 checks; `make spam-core-run` PASS 11,608
commands; `make spam-config-run` PASS 187 commands; `make spam-build-run` PASS
2,391 checks (root-only case skipped); Clippy PASS for `spam-library`, `spam`,
`spam-unit`, `spam-fuzz`, `spam-fault`, `spam-core-fixture`, `spam-repo-fixture`,
`spam-core-selftest`, `spam-repo-selftest`, `spam-publish-selftest`,
`spam-build-fixture`, `spam-http-selftest`, `spam-https-selftest`,
`spam-http-test` and `spam-https-test`; `make decisions-check` PASS. Not run
locally: full `make check`, QEMU suites and `repro-check`; CI runs them.

**Issue #278: `TESTING.md` archive-source and HTTPS entries (2026-12-17, branch
`docs-testing-archive-sources`).** The `http-repo-cases` entry in `docs/TESTING.md`
now matches the current unit cases: 33 repository URL refusals, `https://` accepted
(D-120; the command line requires `--ca`), local and `https://` mirrors refused, and
archive sources (a relative path below the URL then each mirror in order, a local
relative path, full `http://` and `https://` URLs unsupported in HTTP and local
repositories with no request from a local one, and a path that is no URL path
unsupported over HTTP). The outdated comment in `spam/src/repo_transport.rs` was
already fixed by #192 (commit e72dbe19); no code changed. Verification: `make
decisions-check` PASS; no links check target exists; no build or test suite was run
(documentation only).

**Issue #81: `-N` packaging revisions documented as unsupported (2026-12-17, branch
`docs-spam-revision-semver`).** Documentation only, per the owners' decision of
2026-12-16 (Option 1). `docs/spam/README.md` ("Formats and versions") now states that
appending a Debian/RPM-style `-N` packaging revision to a version is not supported
because SemVer reads `-N` as a pre-release identifier: `2.4.1-1` sorts before `2.4.1`
and is not matched by `*`, `>=2.4` or `2.4.1`; no package revision field is added.
The stale statements that #81 was open or awaiting a decision in this file,
`docs/spam/HANDOFF.md` and `docs/spam/README.md` now record the decision. Evidence:
`make decisions-check` PASS; `make decisions-check-test` PASS (9 checks); no code
changed and no build or test suite was run.

**Issue #138: slopnet DHCP removes its lease state on expiry, NAK and stop
(2026-12-17, branch `fix-138-slopnet-dhcp-cleanup`).** `slopnet dhcp` now blocks
SIGTERM/SIGINT and polls a `signalfd` with the DHCP socket; any exit after a lease
calls `remove_lease`, which restores `/etc/resolv.conf` before deleting the route and
address. A file-static `wrote_resolv` tracks whether this process replaced the
resolver, so a later lease without option 6 restores it too; restoration writes the
nameservers configured under `/etc/slop/slopnet` through the new
`net_config_nameservers` (an empty list if the configuration cannot be read). D-187
records the design. Tests: the new guest checks failed before the fix
(`run-test-slopnet-dhcp`, 4 checks: lease address and default route remained, lease
nameserver remained, fallback `10.0.2.4` absent; report
`build/reports/qemu-test-20261217T172931Z-1404042.txt`) and pass after it
(`run-test-slopnet-dhcp` PASS, report `qemu-test-20261217T173131Z-1412856.txt`;
`run-test-slopnet` static regression PASS, log
`qemu-test-20261217T173258Z-1426452.log`, all under KVM with kernel 7.3.7-zen1-1-zen).
Host: `slopnet-test` PASS 162 checks (five new configured-nameserver checks through
`slopnet-parser-test config-nameservers`), `slopnet-unit` PASS 94 checks,
`slopnet-fuzz` PASS 24,000 checks, both binaries passed the ELF audit,
`decisions-check` and `decisions-check-test` PASS, `analyze` PASS (257 C sources, 30
Rust crates). Limitations: SIGKILL or a crash cannot run cleanup; DHCPv4 has no server
authentication.

**Issue #313: `df -h` and `echo -h`/`--help` (2026-12-17, branch
`slopbox-help-h-dispatch`).** `run_command()` in `slopbox/main.c` used to answer both
`--help` and `-h` for every applet before dispatch. Command table entries now declare
which lone second argument the dispatcher answers (D-190): most applets keep both help
forms, `df` keeps only `--help` and handles `-h` as human-readable sizes, and `echo`
keeps neither so `-h` and `--help` print as text. New `slopbox-test.sh` checks cover
`df -h` without a path (human header, root row, no 1K header), `echo -h` / `echo --help`
through both `slopbox echo` and the `echo` symlink, top-level `-h`/`--help`, `ls`/`pwd`
`-h`/`--help`, and `df --help`. Before the fix the old binary printed
`usage: df [-h] [PATH...]` for `slopbox df -h` and `usage: echo ...` for `slopbox echo -h`
and `slopbox echo --help`; after it `make -j$(nproc) slopbox-test slopbox-test-ubsan`
PASS 258 checks each on the tree merged with `origin/main` (normal and UBSan builds,
reports under `build/reports/`) and `make decisions-check` PASS. Not run locally:
`make check`, `make run-tests`, `make analyze`, the QEMU suites.

**Issue #301: useless `spam upgrade NAME` advice at the 256-version limit
(2026-12-17, branch `spam-upgrade-limit-advice`).** `upgrade::plan` now computes
`single = name.is_some() || roots.len() == 1` and passes it to both `too_many`
call sites and to `archive_limit`, so a full `upgrade` that would exceed 256
installed plus upgraded versions suggests `spam upgrade NAME` only when several
names are outdated; `upgrade NAME` and a single-outdated-name full upgrade plan
the same set and give no hint. `outdated`'s human warning applies the same rule
when one package is outdated (count 1). D-134 and the README upgrade Limits
section document it. The new `limits()` block in
`scripts/tests/spam-upgrade-test.py` installs 256 metapackage versions (`sgall`
and 255 dependencies), publishes `sg000` 1.1.0, and checks `outdated`, `upgrade
--dry-run`, `upgrade` and `upgrade sg000`: the refusal is `invalid`, names the
numbers, changes nothing and gives no hint; the existing 129-outdated-name case
still requires the hint. Before the fix the targeted `limits` run failed on the
`outdated` hint (the full upgrade still printed "spam upgrade NAME upgrades one
name at a time"). Evidence (host x86_64, rustc/Clippy 1.100.1; CI pins 1.96.0):
targeted `spam-upgrade-test.py` through a scratch driver PASS 510 commands (was
501); `make spam-unit-run` PASS 7,457 checks; Clippy PASS for `spam-library`,
`spam`, `spam-unit`, `spam-fault`, `spam-core-fixture` and `spam-repo-fixture`;
`make decisions-check` PASS. Merged `origin/main` (`982035f8`) into the branch and
resolved the `docs/STATUS.md` conflict keeping both sides; the same four checks
passed on the merged tree (`spam-upgrade-test.py` 510 commands, `spam-unit-run`
7,457 checks, Clippy for the six targets, `decisions-check`). **Not run locally:**
`make check`, `make run-tests`, the full `spam-core-run`/HTTP suites and QEMU; CI
runs them.

**Issue #181: `spam check` audits every store object and reuse errors name the object
(branch `spam-check-store-objects`, 2026-12-17, D-192).** `Store::audit_store` and
`store::audit_scope_store` now walk `STATE/store/` in bounded sorted order for every
`spam check`, with or without an active generation and for every `--profile` (the
store is scope-wide; retained `stage-<32 hex>` directories are ignored and any other
unmanaged entry is reported). Objects not covered by the checked profile's records
are audited by archive SHA-256 against the directory name, archive structure,
checksums and decompressed index through a new `package::inspect` (no publisher key
is recorded for unprofiled objects; signatures are checked when staged and for the
checked profile's records), and `root/` against the archive manifest; damage names
`store/<sha>/...` (root/archive/root-missing/top-level stray). `spam doctor` reuses
the walk for objects no active profile covers (area `store`, reported once;
`--fix` still changes nothing). `store::stage_object` wraps reuse of a damaged
existing object in `Error::Store` (code `modified`):
`the store object STATE/store/<sha>/ of package NAME@VERSION is damaged: DETAIL;
remove STATE/store/<sha>/ so the next install fetches the archive again`; build
dependencies keep their `build` error class with the same message, and rollback
still maps a missing target store object to `not-found` via `store::missing_object`.
README, D-192 and the D-136/D-139 follow-ups record the behavior; removal of unused
objects remains Stage 8 #12 work. Fail-before: on the pre-fix `main` binary the new
`spam-core-test.py` assertion failed because `spam check` returned `ok` (exit 0) on
a damaged object after its package was removed, and the same object's reuse error was
`modified, missing or unmanaged files: store/<SHA>/root/bin/beta; mutation refused`
(no package, object path or recovery). After the fix on the host (x86_64 Linux):
`make spam-unit-run` PASS (7,457 checks); `make spam-core-run` PASS (11,625 commands;
2 SKIPs as uid 1000: a foreign-owner pending pointer and a read-only doctor of a
root-owned system state); `make spam-build-run` PASS (2,393 checks; one SKIP as
non-root); Clippy PASS for `spam-library`, `spam`, `spam-unit`, `spam-fault`,
`spam-core-fixture`, `spam-repo-fixture` and `spam-build-fixture`; `make
decisions-check` PASS. **Not run:** `make check`, `make run-tests`, QEMU suites,
`spam-fuzz-run`, the HTTP/HTTPS/repo host suites and root-only cases. **Limitations:**
an unprofiled object cannot be signature-checked (no accepted key is recorded; its
archive digest/structure/checksum and extracted files are checked); `check` stops at
the first damaged object; no command repairs or deletes store objects.

**SPAM #191 / #327 (2026-12-19).** Refresh the DNS cap per mirror and
before possible redirects, skipping expired deadlines. A silent lookup reaching
another job's deadline no longer poisons either a queued job or a second mirror.
Synchronous DNS can delay timeout reporting; job expiry takes priority over
attempt timers (D-118). Before the review fix both mirrors returned `resolve`;
without timeout priority the stalled job returned `connect-timeout`.
Host HTTP suite passed 395 checks and unit suite 7,460. QEMU `run-test-spam-http`,
Clippy (library, CLI, unit, HTTP) and `decisions-check` passed.

**Issue #135: console terminal state resets before every login prompt (2026-12-17,
branch `fix-135-login-termios`).** `getty` now calls `reset_terminal()` before every
prompt. It installs the complete baseline: `BRKINT|IGNPAR|ICRNL|IXON|IMAXBEL` input
flags (all other input flags off), `OPOST|ONLCR` output flags (others off),
`ISIG|ICANON|ECHO|ECHOE|ECHOK|IEXTEN|ECHOCTL|ECHOKE` local flags (others off),
`CS8|CREAD|HUPCL|CLOCAL` control flags (line-size, stop-bit, parity and hardware-flow
bits off), the configured baud unless it is `B0`/`BOTHER` (then `B9600`), and the
standard `c_cc` array (`VINTR` ^C, `VQUIT` ^\, `VERASE` DEL, `VKILL` ^U, `VEOF` ^D,
`VSTART` ^Q, `VSTOP` ^S, `VSUSP` ^Z, `VEOL` 0, `VREPRINT` ^R, `VDISCARD` ^O,
`VWERASE` ^W, `VLNEXT` ^V, `VMIN` 1, `VTIME` 0). It calls `tcflow(0, TCOON)`, applies
`TCSANOW` without IXON or CRTSCTS and restores N_TTY if necessary before
`tcsetattr(..., TCSAFLUSH, ...)`: on the serial console `TCSETSF` waits for
queued output, which a stopped tty can never drain; `TCSAFLUSH` then discards stale
input. A reset failure is reported and retried. `sloplibc` adds the complete termios
flag/`c_cc`/flow-control constants and `tcflow()` over `TCXONC`; `auth_read_line()`
now ends a line at CR, CRLF or LF instead of ignoring CR and depending on ICRNL. The
test-only helper `tests/login/tty-survivor.c` in `build/login-survivor-initramfs.cpio`
and `scripts/tests/login-termios-test.py` (`make run-test-login-termios`, also in
`run-tests` and `console-image-test`) cover Ctrl-C at `Password:`, `no-icrnl`,
`verase-a`, `iuclc`, `tcooff`, Ctrl-S, an all-fields corruption checked against the complete
baseline, and `no-cread`. Decision D-195 (renumbered to avoid a parallel PR's
decision number when `origin/main` 982035f8 was merged on 2026-12-17).
Evidence (x86_64 host and KVM, kernel 7.3.7-zen1-1-zen, 2026-12-17): before the fix
the new suite failed 11 of 19 checks, including ECHO not reset, CR not ending the next
user name, and the baseline not restored, followed by failed setup logins
(`build/reports/login-termios-20261217T175615Z-1672014.txt`); the new host CR line
reader case failed `slopuser-auth-test-run`
(`build/reports/slopuser-auth-20261217T175549Z-1669834.txt`). After the fix:
`make run-test-login-termios` PASS 34 checks
(`build/reports/login-termios-20261217T181310Z-1857161.txt`); `run-test-login` PASS
51 checks (`login-console-20261217T175919Z-1701984.txt`); `run-test-login-ubsan` PASS
51 checks (`login-console-20261217T180127Z-1735690.txt`); `console-image-test` PASS
7 cases (`console-image-20261217T180345Z-1756788.txt`); `slopuser-auth-test-run` PASS
(`slopuser-auth-20261217T181232Z-1849333.txt`); `libc-test-run` PASS in all four host
variants (`libc-20261217T175739Z-1680695.txt`); `login-initramfs-test` PASS 59 checks;
`initramfs-deps-test` PASS 28 checks; `decisions-check` and `decisions-check-test`
PASS; `make analyze` PASS (258 C sources, 30 Rust crates; report
`build/reports/analyze-20261217T180945Z-1825565.txt`). After merging `origin/main`
982035f8 (D-195 renumbering): `slopuser-auth-test-run`, `libc-test-run` (four host
variants), `login-initramfs-test` (59), `decisions-check`, `decisions-check-test`
(9) and `run-test-login-termios` (34 checks,
`build/reports/login-termios-20261217T190158Z-2120485.txt`) PASS. **Not run
locally:** full `make check` and `make run-tests`, `run-test-stage6-system`,
`run-test-userdb-recovery`. Residuals: Ctrl-S sent while a program still owns IXON and
blocks writing can stop the predecessor before getty runs; a leftover process holding a
usable console descriptor is issue #117 (its vhangup hardening is not in this tree).

**Issue #280: thread-stack and Rust-port test gaps closed (2026-12-17, branch
`tests-thread-rust-gaps`, DeepSeek V4.1 Flash).** New tests cover locks across
`fork`/`slop_clone` (shared heap, pthread keys and timezone stress with a 20 s child
limit; `test_shared_heap` also clones), reliable zone-worker overlap, environment
retired-entry cleanup in a fork child (libc-test links with `-Wl,--wrap=free`),
group/shadow userdb cleanup under 32 MiB, TLS mapping count/bytes and failed-clone
cleanup, a synthetic static-TLS program-header rejection table with startup exit
127 and limited-address-space failure, execvp EACCES/ENOEXEC/empty/default PATH
cases, initial-thread `pthread_getattr_np` EOPNOTSUPP, randomized `posix_memalign`
allocator traces, the `Sha256Ctx` C/Rust layout probe, `QEMU_SMP=2` for libc and
Rust QEMU suites (with runner cases), Rust linker PC32/duplicate/TLS/TLSGD and
relocated-value cases, one bad package-audit fixture per rule, native package
pre-install absence and post-remove `lib/rustlib` checks, and the optional Rust
std regressions (startup descriptors 0-2, connect deadline after signals, signal
during `output()`, repeated `ReadDir` error). Evidence on this host (x86_64,
rustc 1.100.1, kernel 7.3.7-zen1-1-zen): `make -j8 libc-test-run` PASS (four
variants), `make -j8 rust-test-run` PASS (8 cases), `make -j8 malloc-test-run`
PASS, `make rust-linker-test` PASS (linker and package policy), `make
run-qemu-test` PASS (36 cases), and under KVM `run-test-libc`, `run-test-libc-ubsan`
and `run-test-rust` PASS with `smp: 2` in their reports. Mutation checks in scratch
edits (all reverted): removing the timezone locks fails `test_zone_workers` on one
CPU (taskset) and multi-CPU, removing `slop_env_child_locked` fails the fork env
test, removing either userdb group or shadow free fails the limited run, leaking
the TLS mapping on join or skipping failed-start cleanup fails the thread test,
removing the fork-path locks fails the fork/clone stress test, and disabling each
new linker or package audit check fails `rust-linker-test`. Not run: full `make
check`/`make run-tests`, opt-in `run-test-rust-native` (no local
`rustc-1.100.1-src.tar.xz`). `run-test-rust-std` was run on 2026-12-18 as above. No #286 code fixes were
made.

**slopbox `find` swapped-directory race (issue #134, 2026-12-17, branch
`fix-134-slopbox-find-race`).** `slopbox/find.c` now walks with directory descriptors:
children are examined with `fstatat(fd, name, AT_SYMLINK_NOFOLLOW)`, opened with
`openat(fd, name, O_RDONLY|O_NOFOLLOW|O_DIRECTORY|O_CLOEXEC)` and read through
`fdopendir()`, and each opened child directory's inode is compared with the `fstatat()`
result. The top-level operand is still opened normally (a trailing-slash symlink
operand resolves, as GNU find does) and its inode is compared with the `lstat()`
result, so a swap between `lstat()` and `open()` is refused; matching, output and the
options are unchanged. The new host regression `tests/slopbox/find-race-test.c` (built
as `slopbox-find-race-test`, run by `slopbox-test.sh`) waits for find to start, renames
a victim tree of 1,000 long-named directories away and links the operand to a mirrored
protected tree. Before the fix it failed 3/3 with `find printed protected-only-secret
from the swapped symlink target` (`find left the tree`); after the fix it passes. A new
QEMU target `run-test-slopbox-find-race` (script
`scripts/tests/slopbox-find-race-test.sh`, added to `make run-tests`) runs the same
helper as PID 1. Evidence (2026-12-17, host x86_64, gcc): `make -j8 slopbox-test
slopbox-test-ubsan` PASS 239 checks each (including the new symlink-operand output
checks); the helper's ELF audit PASS; `make -j8 analyze` PASS (258 C sources, 30 Rust
crates); `make decisions-check` PASS; `make -j8 slopsh-test` PASS 183 tests (a first
run had one unrelated interactive job-control assertion fail; the rerun passed);
`make -j8 KERNEL=/boot/vmlinuz-linux-zen run-test-slopbox-find-race` PASS under KVM
(1 s, banner `slopbox-find-race: PASS`); `run-test-slopinit` PASS (12 s) and
`run-test-slopsh` PASS 52 checks (14.57 s) under KVM, kernel 7.3.7-zen1-1-zen. After
merging origin/main 982035f8 into `fix-134-slopbox-find-race` (2026-12-17), the merged
tree passed `make -j8 slopbox-test slopbox-test-ubsan decisions-check` (248 checks each,
both ELF audits) and `make -j8 KERNEL=/boot/vmlinuz-linux-zen
run-test-slopbox-find-race` PASS under KVM (2 s, banner `slopbox-find-race: PASS`). Not
run locally: full `make check` and `make run-tests`; CI runs them.

**Nine more reviewed PRs combined with main (branch `merge-reviewed-prs-3`, 2026-12-17,
owner request, Claude Opus 5.5).** #292, #293, #296, #299, #302, #303, #304, #306 and
#308, each reviewed and approved, are merged here on top of #298. Only this file
conflicted; every entry is kept. PASS on the combined tree: `make all` with the ELF
audit, `check-env`, `decisions-check`, `thread-fault-test`, `libc-test-run` (four
variants), `rust-test-run` (8), `userdb-fuzz` (10,000 cases in three builds),
`slopbox-test` and `slopbox-test-ubsan` (245), `slopsh-test` and `slopsh-test-ubsan`
(183), `slopuser-test-run`, `passwd-test-run`, `slopuser-auth-test-run`,
`slopinit-test-run`, `logfwd-test-run` (4), `sloplog-test` (63), `slopfetch-test` (47),
`slopgfx-test-run` and `slopgfx-test-ubsan-run` (123), `spam-unit-run` (7,457),
`spam-archive-run` (744), `spam-core-run` (11,603 commands), `spam-http-repo-run` (866),
`spam-https-repo-run` (766), `analyze-test`, `analyze` (259 C sources, 30 Rust crates),
and in QEMU `run-test-libc`, `run-test-libc-ubsan`, `run-test-rust`,
`run-test-slopinit`, `run-test-login` (51) and `run-test-gfx` (72). Not run locally: the
full `make check` and `make run-tests`; CI runs them. Changes are requested on #294,
#307, #310 and #311; #309 and #312 (approved) wait for those, and #295 (approved) waits
for #272. Follow-up outside these PRs: #313.

**SPAM archive test cleanup (2026-12-17):** repeated `spam-archive-run`
could fail before the first case when removing an unpacked 0500 directory.
The host test now makes only opened scratch directories writable before
removal. The new regression failed before the fix with `ENOTEMPTY` on
`previous/locked`. After the fix, the default build and two consecutive
`BUILD=build/cleanup-regression` runs passed (744 checks, 210 cases,
0 skipped each), as did `decisions-check`. Full `make check` started
separately. No runtime or image changes.

**sloplibc #281 (2026-12-17)** — reject nonregular TZ files without waiting
on FIFOs, wipe shadow copies before release, retain destructor-less keys during
teardown, and preserve the original worker launch error with a reusable handle.
An unmap refused by the kernel can leave a mapping until process exit (D-156).
All four regressions reproduced before the fix. PASS: `thread-fault-test`,
`libc-test-run` (four variants), `rust-test-run` (8), `userdb-fuzz` (10,000
cases in three builds), targeted GCC analysis, `decisions-check`, QEMU libc,
libc-UBSan and Rust. Full `check` and `run-tests` left to CI.

**Issue #163: sloplogd outage QEMU test and `libc-test` per-run limits (2026-12-17,
branch `tests-sloplog-restart-timeout`).** `run-test-slopinit` now kills `sloplogd` in
`test_persistent_journal()` and starts the new `outage` oneshot while PID 1 waits to
restart it: the service writes a marker record and 80 KiB that overflows PID 1's 64 KiB
forwarding queue, and the selftest requires the restarted daemon (new pid) to contain the
queued record and the dropped-bytes note as well as the earlier /dev/log and managed
records (#163). `scripts/tests/libc-test.sh` now applies D-081's measurement rule per
build (D-191): 60 s for the default and UBSan builds, 360 s for `libc-test-debug` and
870 s for `libc-test-ubsan-debug`; `RUN_TIMEOUT=N` overrides every run and non-positive or
non-numeric values are refused before any run. Evidence (native x86_64 host, 2026-12-17):
`make libc-test-run` PASS in all four builds and its log records 60/360/60/870 s;
`RUN_TIMEOUT=300 make libc-test-run` PASS with 300 s for all four; `RUN_TIMEOUT=abc
scripts/tests/libc-test.sh` exited 2 before running; `make slopinit-initramfs-test` PASS
104 checks; `make run-test-slopinit`, `-reboot`, `-sigterm`, `-sigint`, `-ubsan` and
`-nolog` PASS under KVM with kernel 7.3.7-zen1-1-zen (14-15 s of 120 s; nolog 2 s of
60 s), including the new outage checks in the normal and UBSan images. Mutation check:
a scratch edit making `logfwd` never reconnect after a lost connection failed exactly
the two new journal checks (`a record written while sloplogd was down reaches the
restarted journal`, `the dropped-bytes note reaches the restarted journal`); restoring
the code passed again. `make analyze` PASS (257 C sources, 30 Rust crates);
`make repro-check` PASS on the final tree. A full `make -j8 check` passed every touched
suite and its `repro-check` but failed in the unrelated `spam-https-repo-test.py`
`mirror_moves` assertion (`('future', 4, 5)`). `make run-tests` and a slow D-070 host
rerun were not run (D-191 cites the recorded 79-86 s and 213-216 s measurements).

**Fifteen more reviewed PRs combined with main (branch `merge-reviewed-prs-2`, 2026-12-17,
owner request, Claude Opus 5.5).** #256, #258 to #260, #262, #264 to #267, #270, #275,
#276, #279, #284 and #285, each re-reviewed and approved, are merged here in number
order. Only this file and the index in `docs/DECISIONS.md` conflicted. PASS on the
combined tree: `make all` with the ELF audit, `check-env`, `decisions-check`,
`spam-unit-run` (7,457), `spam-core-run` (11,603 commands), `spam-http-repo-run` (866),
`spam-https-repo-run` (766), `spam-build-run` (2,391), `spam-fuzz-run` (500 inputs each),
`slopbox-test` and `slopbox-test-ubsan` (236), `slopsh-test` (183), `slopuser-test-run`,
`passwd-test-run`, `slopuser-auth-test-run`, `libc-test-run` (four variants),
`slopinit-test-run`, `slopgfx-test-run` and `slopgfx-test-ubsan-run` (102),
`sloplog-test` (63), `mkcpio-test` (53), `login-initramfs-test` (59), `run-qemu-test`
(31 cases), `analyze-test`, `analyze` (257 C sources, 30 Rust crates), and under KVM with
kernel 7.3.8-zen1-1-zen `run-test-slopinit`, `run-test-login` (51) and `run-test-gfx`
(59). Not run locally: the full `make check` and `make run-tests`; CI runs them. #272 and
#274 still have changes requested, and #277 (approved) waits for #274. Follow-ups
outside these PRs: #297 and #300 (#301 is fixed on branch
`spam-upgrade-limit-advice`).

**Issue #300: spam HTTPS suite waits for refused-handshake counters (2026-12-17, branch
`tests-https-refused-counter`).** `scripts/tests/spam-https-repo-test.py` adds
`wait_tls_settled(server, timeout=2.0)`, which waits until every accepted TLS connection
has been counted as a completed handshake or a refusal, and calls it before the refused
server's counter resets and assertions in `mirror_moves`, `refused_redirect`, `set_ca`
and `certificate_change`. The fixture increments `accepted` when a connection arrives but
`refused` later in the connection thread after handling the client's alert, which can be
after `spam` exits and either miss the check or land after the reset for the next command
(issue #300; probably the transient #265 counter mismatch). Evidence: with a temporary
`time.sleep(0.05)` before `self.refused += 1` in `tests/spam/httpfixture.py`, the
unmodified test failed `AssertionError: ('untrusted', 4, 5)` at the `accepted == refused`
assertion; after the change `mirror_moves,set_ca,certificate_change,refused_redirect`
PASS (104 commands) with 0.05 s and with 0.3 s sleeps; the sleep was removed and
`make spam-https-repo-run` PASS (766 commands); `make decisions-check` PASS. Not run:
`make check`, `make run-tests`, the other host suites and QEMU suites. `tests/spam/httpfixture.py`
is unchanged.

**SPAM issue #206: full upgrade holds packages whose repository removed them (2026-12-17, branch `spam-upgrade-removed-held`).** `upgrade::Status::Removed` now distinguishes the first repository that has an installed name but removed every version of it (D-130) from `Status::Absent` (no repository lists the name). Both still report JSON status `not-offered` and the same row text, `outdated`, and `upgrade NAME` refusal; `Status::held()` includes `Removed` but not `Absent`, so a full `spam upgrade` lists only removed-repository names under `held` (JSON rows as in `outdated`, human `held NAME: repository R removed every version of it: …` with the reason) per the owner decision of 2026-12-16 recorded under D-134. `spam-unpublish-test.py` `basics()` now pins the full `upgrade --dry-run` JSON `held` row and human line; `spam-upgrade-test.py` `sources()` pins that an absent name is not held; `upgrade-cases.rs` covers the status text and `Status::held`. The new unpublish assertion failed on the old binary (`held: []`, expected `app`), then passed after the fix. Evidence (host x86_64, uid 1001, rustc/clippy 1.100.1): `make spam-unit-run` PASS 7,458 checks; `make spam-core-run` PASS 11,605 commands (report `build/reports/spam-core-20261217T174923Z-1594079.txt`); a focused driver ran the complete `spam-upgrade-test.py` suite and unpublish `basics()` PASS 529 commands; `make clippy-spam-library clippy-spam clippy-spam-unit decisions-check` PASS. Not run locally: `make check`, `make run-tests`, QEMU suites, `repro-check`, root variants; CI runs them.

**Issue #178: line breaks in names and paths stay inside one escaped line (2026-12-17,
branch `spam-display-line-escapes`).** `cli::fail` now prints errors through
`display::line` instead of `display::lines`, and every human output producer
(`cli.rs`, `query.rs`, `repo_cli.rs`, `upgrade.rs`, `publish_cli.rs`, the direct
certificate warnings of `repo_install.rs` and `build`'s cleanup error) escapes each
embedded name, path or message with `display::line` before joining SPAM's own lines;
`display::lines` remains only for line breaks SPAM itself adds. `--json` values and
error messages are unchanged (raw text, JSON-escaped by the encoder). `display.rs`,
docs/spam/README.md and D-114 state the rule. Regression tests: `line_breaks` in
`scripts/tests/spam-profiles-test.py` (a table of `doctor`, `search`, `cache clean`,
`export` and `lock` with line breaks in paths or arguments, the exact `--json`
install path, an unmanaged profile entry `x<LF>check: PASS` on
stderr and exact JSON error, and a state path with a line break in the old-layout
error), and newline unmanaged entries in `repositories/` and `cache/` in
`terminal_text` of `scripts/tests/spam-repo-rules-test.py`. Fail-before: the pre-fix
tree failed `spam-core-run` in `line_breaks` on `lock`'s raw newline, and a pre-fix
`spam check` printed `.../repositories/z` then a forged `check: PASS` line (same for
`cache/`), while `--json` was one line with the exact newline. Evidence after the
fix (native x86_64 host, uid 1001): `make spam-core-run` PASS 11,616 commands;
`make spam-unit-run` PASS 7,457 checks; `make spam-config-run` PASS 187 commands;
`make spam-http-repo-run` PASS 866 commands; Clippy PASS for `spam-library`, `spam`,
`spam-unit`, `spam-fault`, `spam-core-fixture` and `spam-repo-fixture`;
`make decisions-check` PASS. Not run locally: the full `make check` and `make
run-tests`, QEMU suites, `spam-fuzz-run`, `spam-https-repo-run`, `spam-build-run`
and `make analyze`; CI runs them.

**Issue #142: passwd refuses expired and inactive non-root accounts (2026-12-16).**
`auth_account_disabled()` in `slopuser/auth.c` now holds the shared shadow aging
rule (D-170). `login` calls it only after a correct password (main did not yet
enforce these fields because D-102/PR #120 is unmerged); `passwd` reads the hash
and the four aging fields together (`struct shadow_state`, `read_shadow_entry`),
verifies the old password first and then refuses a non-root change with
`passwd: the account NAME may not change its password: account expired` (or
`password inactive`); root may still reset a disabled account. Under lock, passwd
checks the hash and aging again. A new password resets the last-change day.
Evidence (host, gcc, 2026-12-16): `make -j4
passwd-test-run` failed 8 checks on the unfixed binary (expired and inactive
accounts with the correct old password rewrote the hash); after the fix `make -j4
passwd-test-run passwd-test-ubsan-run slopuser-auth-test-run slopuser-test-run`
PASS (`passwd-test` and its UBSan build cover expired/inactive accounts: wrong old
password remains an authentication failure with no state leak, correct old password
is refused with the exact message and unchanged hash/mode/no temporary file, and
root can still reset them; `slopuser-auth-test` 73 checks includes 13 aging-rule
boundary cases); `make run-test-login
KERNEL=/lib/modules/7.3.7-zen1-1-zen/vmlinuz` PASS 47 checks under KVM (existing
login/passwd suite; it has no aging guest cases). Not run: the guest
`passwd-probe`/`passwd-account-test.py` harness is not on `main`, and `make check`,
`make run-tests` and `run-test-login-ubsan` were not run in this session.

**`scripts/analyze.sh` source-discovery errors (issue #223, 2026-12-16).**
`analyze.sh` no longer discards `find`'s stderr/status: both the default repository
search and the `ANALYZE_ROOTS` search write `find` output and stderr to temporary files
under `build/test/analyze` (removed after the search) and fail, naming the search root,
exit status and `find` diagnostic and writing a `result: FAIL` report, when `find` exits
non-zero or writes an error. The discovered C file list is unchanged.
`scripts/tests/analyze-test.sh` adds an unreadable-directory case (a valid source beside
a locked directory containing a bad source; skipped only when permissions are not
enforced, e.g. as root) for both searches: before the fix both runs were accepted and the
test failed 2 checks; after it `make analyze-test` PASS. `make analyze` PASS (233 C
sources including the two debug builds, 30 Rust crates). Not run locally: `make check`,
`make run-tests`, CI; the permission case is skipped in CI's root job.

**Issue #140 console-login initramfs home ownership (2026-12-16, branch
`build-login-initramfs-home-owner`):** `scripts/mkcpio.py` accepts `--owner
PATH:UID:GID` for an existing entry (validated relative path, decimal 32-bit
uid/gid, duplicate or unknown entries refused; output stays deterministic), and
`scripts/make-slopinit-initramfs.sh` keeps `/home` 0755, sets every immediate
home directory 0700, looks up its account's uid/gid in the staged `/etc/passwd`
and passes `--owner home/NAME:UID:GID`; `.profile` stays 0644 owned 0:0. The
login archive now carries `/home/alice` 40700 1000:1000, `/home/locked` 40700
1001:1001 and `home` 40755 0:0. `login-initramfs-test.py` asserts the home
modes/owners (also `home/expired` 1002:1002 when that fixture exists; it is not
on `origin/main`), `mkcpio-test.py` covers `--owner` success, device entries,
32-bit bounds, reproducibility and rejection paths, and `login-console-test.py`
now expects `~/.local/bin` on alice's PATH, her home writable and `/home/locked`
unlistable. Fail-before: the pre-fix archive failed `login-initramfs-test` 2 of
59 checks (alice and locked homes 0:0 0755) and `mkcpio-test` failed 3 of 48
checks (`--owner` unsupported). Evidence after the fix: `make mkcpio-test` PASS
(53 checks); `make login-initramfs && make login-initramfs-test` PASS (59
checks); `make vga-login-initramfs vga-login-initramfs-test` PASS (61 checks);
`make slopinit-initramfs slopinit-initramfs-test` PASS (104 checks); rebuilding
`build/login-initramfs.cpio` produced byte-identical output (`cmp`); `make
run-test-login KERNEL=/usr/lib/modules/7.3.7-zen1-1-zen/vmlinuz` PASS (49
checks, KVM, including home write/permission and PATH checks). Not run:
`run-test-login-ubsan`, `make check`, `make run-tests`.

**SPAM issue #194: refused-certificate warning names the refused server (branch
`spam-tls-warning-host`, 2026-12-16).** `download::Event::MirrorFailed` now carries
the URL the attempt failed on (after redirects), and `repo_http` builds the refusal
warning and its per-server de-duplication key from that URL instead of the configured
mirror URL; failed-attempt descriptions use the recorded failed URLs too. Regression
case `refused_redirect` in `scripts/tests/spam-https-repo-test.py`: two configured
mirrors redirect to `repo2.test` with a certificate from another CA and a third mirror
serves; the warnings of `repo add`, `update` (text and `--json`) and `install --json`
must name `repo2.test:PORT`, with one warning per refused server. It failed on `main`
(warning named `127.0.0.1:PORT`), and passes after the fix. Evidence on the host
(x86_64 Linux, rustc 1.100.1): `make spam-unit-run` PASS 7,446 checks; `make
spam-https-repo-run` PASS 760 commands; `make spam-http-repo-run` PASS 862 commands;
`make spam-http-run` PASS 387 checks; `make spam-https-run` PASS (42 + 42 unit
checks, fuzz 400 and 100 cases, 278 script checks); Clippy PASS for `spam-library`,
`spam`, `spam-unit`, `spam-fault` and `spam-http-test`; `make decisions-check` PASS.
**Not run here:** `make check`, `make run-tests`, `make analyze`, `make
spam-fuzz-run`, the QEMU suites and root variants. README and D-120 now state that a
warning names the URL that failed after redirects.

**`spam` audit mismatch at a tree/store root (issue #177, 2026-12-16).**
`audit_profile` now receives the shown root path from `Store::audit`
(`STATE/profiles/NAME/current/tree`) and `aliases::audit_tree` (`aliases/ALIAS`);
`audit_object` passes `store/SHA-256/root` to `audit_payload`. A name mismatch
reports the directory with a trailing `/`, the first unexpected or missing entry
(the sorted symmetric difference, bounded to one name), and the profile or store
object through that path, instead of an empty `prefix`; profile/alias entry
errors also carry their tree path. Existing terminal-safe escaping still covers
names. Tests: `spam-core-test.py` pins top-level extra/missing entries in the
active tree and in a store object (plus a nested active-tree mismatch),
`spam-alias-test.py` pins alias root/nested mismatches, and `spam-build-test.py`
updates the damaged build-dependency sentence to name the object, `root/bin/` and
the escaped first unmanaged entry. Evidence (local x86_64 host, uid 1000): before
the fix `make spam-core-run` failed at `missing or unmanaged files in store/`;
after it `make spam-core-run` PASS 11,474 commands and `make spam-unit-run` PASS
7,446 checks; Clippy PASS for `spam-library`, `spam`, `spam-unit`, `spam-fault`,
`spam-build-fixture`, `spam-core-fixture` and `spam-repo-fixture`;
`make decisions-check` PASS; `spam-build-test.py`'s `dependencies()` and
`dependency_refusals()` PASS (288 checks via a focused driver), while the full
`make spam-build-run` stops earlier in `hostile_destdir()` with the pre-existing
`AF_UNIX path too long` in this long worktree path (issue #190, unrelated).
**Not run locally:** `make check`, `make run-tests`, QEMU suites, root-only cases.
CI runs them.

**Issue #195 (2026-12-16, branch `spam-progress-finish-ca`).** In `download()`
(`spam/src/repo_install.rs`), a failed per-run CA lookup is now collected in
`trust_error` and breaks the run loop like `outcome`, so `render.finish()`
always runs before the error is returned; the error text and precedence are
unchanged. The new `progress_ca_failure` section of
`scripts/tests/spam-https-repo-test.py` downloads from two https:// repositories,
changes the second repository's stored CA copy while the first archive is
delayed, and checks the repository-damaged error, that the second server is
never contacted, and that the terminal output is complete. The test passes on
the old code too because `Progress` clears its updating line on each job's
`Finished` event, so a completed earlier run leaves no line for `finish()` to
clear; this is a latent-path fix with no observable output change in the current
normal flow. Evidence on the host (x86_64 Linux, rustc/clippy 1.100.1):
`make spam-unit-run` PASS 7,446 checks; `make spam-http-repo-run` PASS 862
commands; `make spam-https-repo-run` PASS 760 commands (including the new
section); Clippy PASS for `spam-library`, `spam` and `spam-unit`; `make
decisions-check` PASS. Not run: `make check`, `make run-tests`, QEMU suites.

**Issue #198 (`spam upgrade` archives over 128 MiB, 2026-12-16, branch
`spam-upgrade-archive-limit`).** `upgrade::plan` now sums the signed lengths of
the selected repository targets and calls `upgrade::archive_limit` before
fetching: an upgrade above 128 MiB is refused `invalid` with nothing changed,
naming the total and the limit, and a full upgrade points to `spam upgrade NAME`
(`upgrade NAME` has no hint to give). Before the fix the refusal came from
`install::fetch_selected` as "repository archives of one install exceed 128 MiB".
README upgrade Limits and D-134 document the limit. Evidence: the four new checks
in `tests/spam/upgrade-cases.rs` failed to compile before `archive_limit` existed
and pass after it; `make spam-unit-run` PASS 7,450 checks; Clippy PASS for
`spam-library`, `spam-unit` and `spam` (host Clippy 1.100.1; CI pins 1.96.0);
`make decisions-check` PASS. Not run: `make check`, `make run-tests`, the
`spam-upgrade-test.py` host suite and QEMU (no Docker daemon on this host).

**Issue #208: stale build-cache, allocator and '#12' statements (2026-12-16).**
Docs and comments only. `spam/src/cache_clean.rs` and `docs/spam/README.md` now say
`STATE/build-cache/` and `STATE/build/` exist and `cache clean` leaves them pending
D-138 question 6. The STATUS SPAM row and known issues mark trusted-metadata load
as quadratic before D-121 and not re-measured, and record that superseded state
files are deleted after each successful update (D-114 round 2) while retained
states of removed repositories stay until resumed, forgotten or dropped (D-114, answers 164 and 166.b).
`spam/src/package.rs` and `spam/src/repo_metadata.rs` put the old allocator in the
past. `docs/spam/DECISIONS.md` D-136 choice 2 and D-138, `docs/spam/HANDOFF.md`,
`spam/src/repo_cli.rs` and `spam/src/profile.rs` replace stale `#12` claims with
current `spam clean` and state-cleanup behaviour. No code behaviour changed.
Evidence: `make decisions-check` PASS; `make decisions-check-test` PASS (9 checks);
`make -j4 "$PWD/build/bin/spam" "$PWD/build/.audit-spam"` built and audited `spam`;
`make clippy-spam-library` clean; grep for the corrected stale phrases finds
nothing in the changed files. Not run: `make check`, `make run-tests`, QEMU
suites (docs/comments only). **Left unchanged:** the
user-facing message at `spam/src/doctor.rs:180` still says "no cleanup command
exists yet" for a `.create-` note; it is a code string, not a comment, and awaited
a code change outside this docs-only issue.

**Issue #199: `spam env shell` default PATH (2026-12-16, branch
`spam-env-shell-default-path`).** When the caller's PATH is unset or empty,
`spam env shell NAME` now sets
`PATH=STATE/profiles/NAME/current/tree/bin:/bin:/usr/bin` instead of the
profile's bin alone, so system commands remain reachable while the profile's
programs stay first (owners' answer 10; `/bin:/usr/bin` is slopsh's
`SH_DEFAULT_PATH`). A set, non-empty PATH is unchanged
(`profile-bin:<caller PATH>`). New unit checks (no PATH, empty PATH,
PATHX/XPATH) failed before the fix: `make spam-unit-run` FAIL 3 of 7,446, then
PASS 7,446 checks. The doctor integration expectation for no PATH was updated.
D-136 item 14(a) and its follow-up record the change; `docs/spam/README.md` and
`docs/TESTING.md` say the same. Evidence (native x86_64 Arch Linux host,
rustc/Clippy 1.100.1; project pins 1.96.0): `make spam-core-run` PASS 11,470
commands (2 SKIPs as uid 1000: a foreign-owner pending pointer and a read-only
doctor of a root-owned system state); Clippy PASS for `clippy-spam-library`,
`clippy-spam-unit` and `clippy-spam`; `make decisions-check` PASS. **Not run
locally:** `make check`, `make run-tests`, the QEMU suites
(`run-test-spam-core`) and the other host suites; CI runs them.

**slopbox `wc` options on standard input (issue #158, 2026-12-16, branch
`slopbox-wc-stdin-options`).** `cmd_wc` handled no file operands by recursively
calling `cmd_wc(2, {"wc", "-"})`, dropping the parsed options, so `wc -l` on a pipe
printed all three counts. It now substitutes the implicit `-` operand in the same
invocation, like `head` and `tail`; named-file behavior is unchanged. The new
`scripts/tests/slopbox-test.sh` checks cover default standard input, `wc -l`/`-w`/`-c`
on standard input, an explicit `-` operand and default named-file output; the three
option-on-stdin checks failed before the fix (`2 3 14` instead of `2`, `3`, `14`) and
pass after it. Evidence: `make -j$(nproc) slopbox-test slopbox-test-ubsan` PASS,
229 checks each with both ELF audits (`build/reports/slopbox-20261216T065457Z-*.txt`).
Not run locally: `make check`, `make run-tests`, QEMU suites, `repro-check`,
`make analyze`; CI runs them.

**Repro-check summary line (#210, 2026-12-16).** `scripts/tests/repro-test.sh`'s
`checks:` line now names `spam-sandbox-test`, `spam-sandbox-selftest` and
`sandbox-probe` (Stage 8 #11 part 1), which the script already compared; the
comparisons are unchanged. Verification: `sh -n scripts/tests/repro-test.sh`
PASS; `repro-check` was not run locally.

**slopbox printf write errors (issue #159, 2026-12-16).** `slopbox printf` now checks
every write and flushes standard output before returning, printing `write error` on
stderr and exiting 1 when a write or flush fails. The two new host regression cases
(`printf a >&-` and `printf 'a\n' >&-`) failed before the fix: the first exited 0 with
no diagnostic, the second exited 1 with no diagnostic. `make -j slopbox-test
slopbox-test-ubsan` PASS, 225 checks each (normal and UBSan builds). Direct probes:
`printf a >&-` and `printf a >/dev/full` both exited 1 with `printf: write error` on
stderr; `printf '%s %d\n' hi 42` still exits 0 with `hi 42`. Not run locally: `make
check`, `make run-tests`, the QEMU suites and `repro-check`; CI runs them.

**Live SPAM repository at https://spam.piwo.ovh (owner request, 2026-12-13).**
The signed repository `main` is served at that URL (root SHA-256
`3f787ea82c732012deffe4aba8425709f19231c2b957defa76821b8ef04cd6fb`). It holds
`hello` 1.0.0 x86_64 (archive SHA-256
`a4cddee0639158e197ee3acdd82a96d12e33d2b5d769cd2c2f2180e642821d74`, 3,785
bytes), made from `build/bin/slophello` with `spam package` and published with
`spam repo create`/`spam repo publish`. The TLS chain is `piwo.ovh` → GTS `WE1`
→ `GTS Root R4`; the system's `GTS_Root_R4.pem` has SHA-256
`7e8b80d078d3dd77d3ed2108dd2b33412c12d7d72cb0965741c70708691776a2`, and clients
copy it with `cp -L` to a regular file before `--ca` because SPAM refuses the
symbolic link at `/etc/ssl/certs/GTS_Root_R4.pem`. Targets, snapshot and
timestamp expire 2027-12-31; root 2036-12-31. The role and package test keys
are kept outside the tree (0700; no offline backup has been made). The first
publishing run briefly kept a copy in the build tree; that copy and the
extracted raw seed were removed, and a scan of the key directory, `build/` and
`/tmp/opencode` found only the key files and test-generated keys. No rotation
was made: there is no evidence the build copy left the publishing environment,
and this is test infrastructure; a rotation runbook is in the live-repository
document. Details, update procedure and the package signing-key rule (D-146)
are in [docs/spam/LIVE-REPO.md](spam/LIVE-REPO.md). Evidence this session:
locally, `repo add https://… --ca` with a `cp -L` regular copy of the anchor,
`update`, `install hello`, running the installed binary and `check` PASS in a
scratch state; the same commands also passed with the anchor copy before the CA
symlink was found; a QEMU Slopinux image (slopinit, slopnet, virtio-net and
`spam`) added the live repository in the system scope over HTTPS, installed
`hello`, ran it as root and then as `alice`, and `scripts/run-qemu.sh test`
reported PASS (banner, clean poweroff, no panic) in 62 s under KVM; report
`build/spam-live-repo/reports/qemu-test-20261213T024548Z-320286.txt`. After the
key-file security fixes, the same image rebuilt with the final `spam` binary
re-ran PASS in 63 s (report
`build/spam-live-repo/reports/qemu-test-20261213T033046Z-380388.txt`). This is
test infrastructure, not a production trust root. The QEMU image and build
script were ad hoc and are not committed. **Review fixes (2026-12-16):**
`LIVE-REPO.md` and the references in `AGENTS.md`, `HANDOFF.md` and the SPAM
README now say key location (no offline backup), the system-scope commands use
a root shell and a root-owned CA copy, `ROOT` is explained, the upload uses the
versioned-files allowlist with `repository.json.new` + rename, and the QEMU
check is marked ad hoc.

**Package signing keys accept `spam key generate` files (D-146, 2026-12-13).**
`spam build --sign-key` and `spam package --sign-key` now also read the 97-byte
private key file `spam key generate` writes, so one generated key file signs
repository roles and packages; the README walkthrough generates
`~/keys/packages`, packages with it and publishes the result. The 32-byte and
64-hex forms stay accepted; a 97-byte file is parsed only with the key-file
header and exact length, and a corrupt one is refused with no output and no
cache entry. A `.pub` path, a 32-byte header-only file and a key inside a
repository or SPAM state directory are refused too, the last with the publisher
commands' key-hygiene rule; a missing key parent directory names the path. The
docs no longer claim the key-file header rejects a renamed public key: a raw or
64-hex public key renamed away from `.pub` and set to mode 0600 is still
accepted as a legacy seed, which the README warns about and D-146 asks the
owners to close. Evidence before the review fixes (local, uid 1000):
`spam-unit-run` PASS 7,446 checks; `spam-build-test.py` PASS 2,380 checks
through a short `BUILD=/tmp/opencode/sb` (the Makefile's `spam-build-run` path
hit `OSError: AF_UNIX path too long` in the unchanged `hostile_destdir` socket
case before the new package check, because this worktree's path is longer than
the CI checkout); the real `build/bin/spam package` with the generated
`packages` key file rebuilt the live `hello` archive byte-identically (SHA-256
`a4cddee0…821d74`). After the review fixes (local, 2026-12-16, uid 1000):
`spam-build-test.py` PASS 2,391 checks (a build with the 97-byte key file, a
key inside a SPAM state directory refused, a missing key parent naming the
path); Clippy for the spam library, `spam` and `spam-build-fixture` PASS; `make
decisions-check` PASS. Not run: `spam-unit-run` after the review fixes, `make
check`, `make run-tests`, the QEMU suites; CI runs them.

**Archive-location documentation alignment (PR #215, 2026-12-16).**
`docs/spam/README.md` now states consistently that package archives come only
from the repository's own servers (a full URL is refused, D-118 171.b): the
repository-metadata note no longer says the commands download absolute
`http://` locations, and the specification note names the HTTP repositories
implementation section instead of pointing at §11 itself.

**slopinit reload identity (#137, 2026-12-17, branch `slopinit-reload-identity`).**
`service_definition_equal()` compares `has_user`, `user`, `home`, `shell`, `has_group`,
`group`, `uid`, `gid` and the supplementary group snapshot, so `slopctl reload` restarts a
running unit whose unit `user`/`group` line changed or whose account resolves to
different uid/gid/home/shell/membership values. The list keeps the primary gid first and
sorts the rest, so reordering `/etc/group` leaves a unit unchanged. On reload,
`reload_keep_running_groups()` keeps a running unit's valid snapshot when the fresh
group-list lookup fails for a reason other than E2BIG and the user and primary gid are
unchanged: the named/full plan is `unchanged`, the pid and list are kept, and PID 1 logs
the lookup failure (`FILE:LINE`); boot failures, changed user/gid and E2BIG keep the
per-unit failure. D-052 now states that `slopctl restart` does not pick up `/etc/group`
membership changes, and ARCHITECTURE.md and D-050 were corrected from `initgroups` to the
load-time `setgroups` snapshot. Host evidence (`make slopinit-test-run`): PASS 208 checks
(new checks cover named-unit filtering, adoption, callback reason, unchanged full/named
plans, and E2BIG/changed user/gid/stopped failures). QEMU evidence (`make run-test-slopinit`,
KVM, kernel 7.3.7-zen1-1-zen): PASS 183 selftest checks (real `/etc/passwd`/`/etc/group`
rewrites; sorted two-group membership; reordered lines keep pid; revoked membership
restarts; malformed unrelated line keeps a no-group unit's pid/list and logs the reason;
restart after repair keeps the valid snapshot; uid/gid/home/shell and `Groups:` via
`/proc/PID`). `make decisions-check`: PASS. **Not run:** full `make check`, `make
run-tests`, other QEMU suites and the UBSan image.

**Nineteen reviewed PRs combined with main (branch `merge-reviewed-prs`, 2026-12-17,
owner request, Claude Opus 5.5).** #244 to #255, #257, #261, #263, #268, #269, #271 and
#273, each reviewed and approved separately, are merged here in number order. Only this
file and `scripts/tests/spam-unpublish-test.py` (#248 and #249 add a block at the same
place; both are kept) conflicted. PASS on the combined tree: `make all` with the ELF
audit, `check-env`, `decisions-check`, `spam-unit-run` (7,446), `spam-core-run`
(11,596 commands), `spam-http-repo-run` (862), `spam-build-run` (2,360, in a long
checkout path, #190), `slopbox-test` and `slopbox-test-ubsan` (227), `sloplog-test`
(63), `libc-test-run` (four variants), `rust-test-run` (8 cases), `slopuser-test-run`,
`slopsh-test` (183), `slopgfx-test-run` (80), `analyze` (251 C sources, 30 Rust crates),
and under KVM with kernel 7.3.8-zen1-1-zen `run-test-stage6-system` (54, #269 and #273
together) and `run-test-slopinit`. Not run locally: the full `make check` and
`make run-tests`; CI runs them. The other 18 reviewed PRs (#256, #258 to #260, #262,
#264 to #267, #270, #272, #274 to #277, #279, #284, #285) have changes requested.
Follow-ups outside them: #287, #288, #289 and #290.

**Stage 6 home modes (issue #139, branch `build-stage6-home-modes`, 2026-12-16).**
`scripts/make-stage6-root-image.sh` now sets `/root` and `/home/alice` to mode
0700 and leaves `/home` at 0755. Ownership in the ext4 image needed no script
`chown`: `make-disk-image.sh` chowns the tree to 0:0 inside fakeroot and then
`/home/alice` to 1000:1000, so `/root` is 0:0 and `/home/alice` is 1000:1000.
`scripts/tests/stage6-system-test.py`
checks `/root`, `/home` and `/home/alice` modes and owners on boot 1, asserts
bob cannot read `/home/alice/userdemo-id` on boot 2, and moves the positive
identity read into alice's session. Evidence: the new test on the pre-fix image
copy failed as expected, `FAIL (3/50)` (`/root is root-only mode 0700`,
`/home/alice is alice-only mode 0700`, `bob cannot read alice's home`; report
`build/reports/stage6-system-20261216T120811Z-40309.txt`), and `debugfs` showed
`/root` and `/home/alice` at mode 0755. After the fix: `debugfs` on
`build/stage6-root.img` showed `/root` mode 0700 owner 0:0, `/home` mode 0755
owner 0:0 and `/home/alice` mode 0700 owner 1000:1000;
`KERNEL=/usr/lib/modules/7.3.7-zen1-1-zen/vmlinuz make run-test-stage6-system`
(KVM) PASS 50 checks; `run-test-userdb-recovery` PASS 86 checks;
`run-test-stage6-crash` PASS 93 checks; removing `build/stage6-root.img`,
rebuilding and comparing with the saved copy was byte-identical (sha256
`4b108afb595ea1678cbc68776434307750cb9f5cf8f7c3a880d6dfd507a84ff6`). Not run
locally: `make check`, `make run-tests`, the UBSan Stage 6 suites and
`repro-check`; CI runs them.

**SPAM clean finish-loop fault matrix (issue #197, 2026-12-16).**
`scripts/tests/spam-history-test.py` gained `clean_finish_matrix`: it starts
from a state whose oldest removed generation is already a partly emptied
`.clean-g-...` directory (aliases/ and database.json gone, directories already
0700, previous.json and tree/ left) beside two older listed states. It asserts
the dry-run plan finishes that removal first, then injects an error and a
SIGKILL at each of the 10 checkpoints (`locked`, `checked`, the finish loop's
`generation-emptying` and `generation-removed`, then the three checkpoints of
each remaining removal). After every fault `check` passes, the history is a
chain and every listed state complete, the retired directory is present through
the emptying checkpoint and gone from the removal checkpoint on, and the next
`clean --yes` leaves exactly the four kept generations. No production bug was
exposed.
Evidence (host Arch Linux x86_64, rustc 1.100.1): `make -j4 spam-core-run`
PASS 11,589 commands (report
`build/reports/spam-core-20261216T074604Z-1622993.txt`); a mutant replacing
the finish loop's hook with `store::no_fault` failed in `clean_finish_matrix`
on the missing `generation-emptying` label, and the restored tree passed
again. `make decisions-check` PASS. Not run locally: `make check`, the root
variants, QEMU (`make run-tests`), `repro-check`.

**slopuser home mode (issue #141, 2026-12-16, branch `slopuser-home-mode-0700`,
based on `main` 4ab90c05).** `prepare_home()` creates a new account's home with
`mkdir(home, 0700)` instead of 0755; an existing home is still adopted and chowned
without changing its mode. Host regression: `scripts/tests/slopuser-test.sh` asserts
alice's new home is mode 700. Guest regression: `scripts/tests/stage6-system-test.py`
asserts bob's home is mode 0700/1001:1001, that bob can create and read a private file,
and that alice can neither list `/home/bob` nor read `/home/bob/private`. Evidence:
before the fix `make -j4 slopuser-test-run` FAIL (1 problem: `add created alice's home
with mode 755, want 700`) and `make -j8 KERNEL=/usr/lib/modules/7.3.7-zen1-1-zen/vmlinuz
run-test-stage6-system` on a pre-fix image FAIL (3/50: bob's home is bob-only mode 0700,
alice cannot list bob's home, alice cannot read bob's private file; bob's private file
create/read passed); after it `make -j4 slopuser-test-run slopuser-test-ubsan-run
passwd-test-run` PASS (both slopuser test builds and passwd; `passwd-test-ubsan-run`
also passed after the fix earlier in the session) and `make -j8
KERNEL=/usr/lib/modules/7.3.7-zen1-1-zen/vmlinuz run-test-stage6-system` PASS (50
checks, KVM). Not run locally: `make check` and `make run-tests` as a whole, the UBSan
Stage 6 QEMU suite, and other unrelated suites.

**Refused ingest connections (issue #162, 2026-12-16).** `sloplogd` accepts at most
four concurrent root-only ingest connections and closed a fifth without counting it.
The query protocol's END footer now ends with `<refused_ingest>` (appended; older
clients ignore it and newer clients keep their previous value when an older daemon omits
it, D-053). `sloplog` prints its increase on stderr, and `sloplogd` writes one stderr
line per refusal burst (consecutive refusals until an ingest connection is accepted).
Evidence: the new `sloplog-test` checks failed before the fix (the old END footer had
seven fields); after it, `make sloplog-test` PASS 61 checks and
`make sloplog-test-ubsan` PASS 61 checks, including four accepted ingest writers, a
refused fifth, the counter, absence of stored refused records, `sloplog`'s message, and
one line per burst across two bursts. `make decisions-check` PASS. Not run: `make
check`, `make analyze`, `make run-tests`, QEMU (CI runs them).

**slopbox `cat` on a terminal (issue #160, 2026-12-16).** `slopbox cat` now copies
with `read(2)`/`write(2)` in `slopbox/text.c`, passing each chunk through as it
arrives (retrying `EINTR` and short writes; open/read/close errors still name the
path and write errors still report "write error"; binary-safe for files and stdin;
`-` still means standard input), so an interactive terminal shows each line before
Ctrl-D. Regression test `scripts/tests/slopbox-cat-pty-test.py`, run by
`scripts/tests/slopbox-test.sh`, drives `cat` on a pseudo-terminal with echo and
output processing off, requires two lines to arrive before end of input, then sends
Ctrl-D and checks exit status 0 and empty stderr; new `slopbox-test.sh` cases also
cover binary stdin, `cat -` and a `/dev/full` write error. Evidence: before the fix,
`make -j$(nproc) slopbox-test` FAILed 1 of 224 checks ("cat writes each line to a
terminal before end of input"); after the fix, `make -j$(nproc) slopbox-test
slopbox-test-ubsan` PASSed 227 checks in both the normal and UBSan builds (reports
under `build/reports/`). Not run locally: `make check`, `make run-tests`, QEMU,
`make analyze`, `repro-check`; CI runs them.

**SPAM single-server metadata timeout wording (#182, 2026-12-16, branch
`spam-metadata-timeout-wording`).** `repo_http::over_servers` passes a per-file
deadline only when the repository has more than one server, as `download_all` and
D-118's time limits already state; with one server the per-attempt limits alone
apply, so an attempt cut by its total limit reports `TotalTimeout` ("download
took too long") instead of `JobTimeout` ("the file took longer than its overall
limit over all servers"). Multi-server per-file limits over servers and passes are
unchanged. Tests first: `misbehaviour` in `spam-http-repo-test.py` failed before
the fix (`drip` timestamp message was the overall-limit wording) and passes after;
`configured_limits` in `spam-http-repo-servers.py` now requires the same
one-server wording. Evidence (x86_64 host, uid 1000, rustc 1.100.1):
`make -j$(nproc) spam-http-repo-run` PASS (862 commands; report
`build/reports/spam-http-repo-20261216T070124Z-1503519.txt`); `make -j$(nproc)
spam-unit-run` PASS (7,446 checks; report
`build/reports/spam-unit-20261216T070057Z-1502961.txt`); `make -j$(nproc)
clippy-spam-library clippy-spam clippy-spam-fault decisions-check` PASS.
**Not run:** `make check`, `make run-tests`, the root variant of the HTTP suite,
QEMU suites; CI runs the full checks.

**slopgfx fuzz test comment (issue #152, 2026-12-16).** `test_fuzz()` in
`tests/slopgfx/gfx-test.c` parses each mutated PPM from an exactly sized `malloc`
copy; its comment claimed an over-read "cannot stay inside the 128-byte scratch
buffer unnoticed". That overstated detection: sloplibc `malloc` has no guard
pages or redzones and UBSan does not catch heap over-reads, so a small over-read
can land in allocator metadata or a neighbouring block. The comment now says the
copy only makes it less likely that a small over-read reads valid-looking bytes
from the scratch buffer, and explicitly says it does not detect over-reads.
Comment only, no behaviour change. Evidence: `make slopgfx-test-run` PASS 80
checks in the normal build; `make check`, `make run-tests` and the QEMU suites
were not run (comment-only change), CI runs them.

**Issue #143: strftime %z overflow on LONG_MIN tm_gmtoff (2026-12-16, branch
`sloplibc-strftime-gmtoff-min`).** `%z` now takes the offset magnitude in unsigned
arithmetic (`0UL - (unsigned long)off` for a negative `tm_gmtoff`) and casts the combined
hours/minutes value, below `(LONG_MAX + 1) / 36 + 60`, back to `long` for `put_num()`, so
no signed negation overflows for any caller-supplied offset. A regression case in
`tests/sloplibc/libc-test-time.c` sets `tm_gmtoff` to `LONG_MIN` and requires `%z` to
print `-256204778801521530`. Evidence (host x86_64): before the fix, with the test only,
`make -j$(nproc) libc-test-run` FAILED in the UBSan builds (`libc-test-ubsan` and
`libc-test-ubsan-debug` exited 132/SIGILL, 32 problems; the default and debug-allocator
runs passed), report `build/reports/libc-20261216T064612Z-1465637.txt`; after the fix,
`make -j$(nproc) libc-test-run` PASS (default and debug allocator, each with and without
UBSan traps), report `build/reports/libc-20261216T064655Z-1468743.txt`. **Not run
locally:** `make check`, `make run-tests`, `make analyze`, `make decisions-check`, and the
QEMU suites (`run-test-libc`, `run-test-libc-ubsan`); CI runs them. No decision record is
needed for this bug fix.

**Tests #190 (2026-12-16, branch `tests-spam-build-unix-socket`).**
The socket case of `hostile_destdir()` in `scripts/tests/spam-build-test.py` now
plants the socket node with `os.mknod(dd / "s", stat.S_IFSOCK | 0o600)` instead of
binding a Unix domain socket at the absolute path under the build directory, which
exceeded Linux's 108-byte `sun_path` limit from long checkout/worktree paths.
Evidence from this worktree: the old script failed with `OSError: AF_UNIX path too
long` at `hostile_destdir()`/`sock`; after the fix `make spam-build-run` PASS 2,360
checks, 1 SKIP (the root refusal, not uid 0). **Not run:** `make check`, the QEMU
suites and CI.

**Issue #192 (2026-12-16):** fixed the stale comment in
`spam/src/repo_transport.rs` (`archive_source`, `Location::Url`): it said an HTTP
repository's update already fails on a full-URL entry. Since `2fea530` removed
`repo_cli::own_servers`, an HTTP update accepts such an entry (owners' answer
171.b, D-118); only installing that package is refused there with `Unsupported`,
before any request. Comment only, no behaviour change, no test needed. Verified:
`make -j4 clippy-spam-library` PASS. Not run: `make check`, `make run-tests`,
the SPAM test suites and QEMU suites.

**Docs fix for #183 (2026-12-16, branch `docs-dependencies-dev-image`).** Four rows
of `docs/DEPENDENCIES.md` (the `openssl` command, the `libcrypto`/`openssl kdf`
cross-check and the pubkey and X.509 generator tools) named the dev container as
`slopinux-dev:issues`, a tag that no longer exists; they now name the `slopinux-dev`
image and its Stage 9 build host row. Historical `slopinux-dev:issues` mentions in
`docs/STATUS.md`, `docs/slopnet/DECISIONS.md` and `tests/spam/data/README` are left
unchanged. Verification: `grep -n 'slopinux-dev:issues' docs/DEPENDENCIES.md` finds
nothing; `make decisions-check` PASS. No build or test suite was run (documentation
only).

**`; mutation refused` only on mutation commands (issue #179, 2026-12-16).**
`cli::message` now gives `modified, missing or unmanaged files: PATH` without
the suffix (so `doctor` and other `cli::message` callers inherit the neutral
text); `cli::fail` adds `; mutation refused` only when the command is not
read-only (`!read_only(&Options)`) or for publisher commands. `check`, `verify`
and `profile list` no longer append it; `remove` and other mutations still do.
`scripts/tests/spam-core-test.py` checks verify/check/profile list without the
suffix and remove with it; before the fix `make spam-core-run` failed on
`verify`'s message, after it `spam-core-run` PASS 11471 commands. Also PASS:
`make spam-unit-run` (7446 checks) and Clippy for `spam-library`, `spam-unit`
and `spam`. Not run locally: `make check`, `make run-tests`, QEMU (CI runs them).

**`spam import` names every missing listed package (issue #204, 2026-12-16).**
When the deciding repository removed every version of a listed name,
`import::plan` now records the identity with the repository's removal records
and keeps scanning the rest of the file instead of returning `Error::Missing`
early; other names collected as missing are kept, and the final refusal is the
usual "nothing was imported: ... offers no ..." message rather than "not
installed or not owned: ...". `scripts/tests/spam-unpublish-test.py` exports
`aaa@1.0.0` and `app@1.0.0` into a fresh state and asserts both names and the
removal records appear; before the fix `make spam-core-run` failed with the old
`not installed or not owned: app (...)` message, after it `spam-core-run` PASS
11471 commands. The README import note mentions the removal records; D-135 is
unchanged. Also PASS:
`make spam-unit-run` (7446 checks) and Clippy for `spam-library`, `spam-unit`
and `spam`. Not run locally: `make check`, `make run-tests`, QEMU (CI runs them).

**Doctor reports installed packages their repository unpublished (issue #205,
2026-12-16).** For every profile that passes the audit, `doctor` now adds the
entries of `repo_cli::gone` to its `notes`, naming the profile. This is the same
warning `spam check` gives (D-130) and it leaves the report passing. In
`scripts/tests/spam-unpublish-test.py` (`basics()`) the new assertion failed
before the fix (`notes: []`) and passes after it; `make spam-core-run` PASS 11471
commands. The README doctor section documents the note. Also PASS:
`make spam-unit-run` (7446 checks) and Clippy for `spam-library`, `spam-unit`
and `spam`. Not run locally: `make check`, `make run-tests`, QEMU (CI runs them).

**`spam info` still works when the repository list is unusable (issue #196,
2026-12-16).** `repo_cli::installed_gone` treats a failed clock read or repository
snapshot as an unknown removal annotation (`removal: null`) instead of failing
the whole `info` command. A damaged `repositories/list.json` therefore leaves
`spam info NAME` of an installed package working and showing its installed
version. `scripts/tests/spam-unpublish-test.py` damages the list in `basics()`
and asserts this; before the fix `make spam-core-run` failed with `invalid` on
that `info` call, after it `spam-core-run` PASS 11471 commands. The README note
for `info` says so. Also PASS: `make spam-unit-run` (7446 checks) and Clippy for
`spam-library`, `spam-unit` and `spam`. Not run locally: `make check`,
`make run-tests`, QEMU (CI runs them).

**Doctor's remedy for damaged CA certificates names `repo set-ca` (issue #203,
2026-12-16).** `repo_cli::Health` now carries `ca_damage` (from `Damage::ca`), and
`doctor` uses it to choose the remedy: for a damaged stored CA file it says
`spam repo set-ca NAME FILE (or spam repo remove NAME and spam repo add it again
with --ca FILE; see the message)`; a damaged trusted metadata state still says
remove and add again fresh. `scripts/tests/spam-doctor-test.py` turns a
repository entry into an `https://` entry with a stored CA file, damages one byte
and asserts the remedy; before the fix `make spam-core-run` failed with the old
remedy `spam repo remove other and spam repo add it again (see the message: it
starts fresh)`. After the change `spam-core-run` PASS 11472 commands and the
README mentions the CA remedy. Also PASS: `make spam-unit-run` (7446 checks) and
Clippy for `spam-library`, `spam-unit` and `spam`. Not run locally: `make check`,
`make run-tests`, QEMU, the root variant of the doctor suite (CI runs them).

**Duplicate `Sha256Ctx` layout asserts removed (issue #201, 2026-12-16).**
`sloplibc/rust/ffi.rs` no longer repeats the `Sha256Ctx` size and `used` offset
asserts at the end of the file; the fuller set beside the type remains. Evidence:
`make rust-test-run` PASS (8 cases); Clippy for `sloplibc` and `rust-test` PASS.
Not run locally: `make check`, `make run-tests`, QEMU (CI runs them).

**`spam files` prints nothing for a package with no files (issue #189,
2026-12-16).** `cli::output` no longer writes a line break when a command's
human text is empty, so plain `spam files NAME` for a package with no files (such
as a metapackage) writes nothing; `--json` still prints `[]`.
`scripts/tests/spam-meta-test.py` checks the plain command's stdout is empty:
before the fix `make spam-core-run` failed with `plain files kit: got b'\n',
want b''`; after it `spam-core-run` PASS 11471 commands. The metapackage note in
`docs/spam/README.md` now says the plain command prints nothing. Also PASS:
`make spam-unit-run` (7446 checks) and Clippy for `spam-library`, `spam-unit`
and `spam`. Not run locally: `make check`, `make run-tests`, QEMU (CI runs them).

**SPAM completion: `build` no longer offers `--system` (issue #207, 2026-12-16).**
`spam/src/completion.rs` gives `build` its own common options (`--user`, `--root`,
`--json`, `--verbose`) without `--system`: `build` writes, so the system scope is
always refused (D-112). `tests/spam/completion-cases.rs` (`building()`) expects
the new list and asserts that `build /r --` does not offer `--system`. Both checks
failed before the fix (`make spam-unit-run`: `FAIL (2 of 7447 checks)`) and pass
after it (`PASS (7446 checks)`; the table check for `build --system` is gone with
the option). Clippy for `spam-library`, `spam-unit` and `spam` PASS;
`build/bin/spam completion build /r --` lists the options without `--system`.
Not run locally: `make check`, `make run-tests`, QEMU, the full `spam-core-run`
(CI runs them).

**Rust host stack combined with main (PRs #228 to #243 through #243, 2026-12-16,
owner request, Claude Opus 5.5).** The #238 and #239 review fixes and `main`
(slopfetch, D-147) are merged into `rust-r6-native`. Only `Makefile`,
`docs/DECISIONS.md` and this file conflicted; both sides are kept. Host PASS on the
combined tree: `make all` with the ELF audit, `decisions-check`, `slopfetch-test`,
`sloplog-test` (58), `libc-test-run` (four variants), `rust-test-run` (8 cases),
`rust-linker-test`, `malloc-test-run`, `slopcrypto-test-run`, `slophello-test`,
`slopbox-test` (223), `slopsh-test` (183), `analyze` (251 C sources, 30 Rust crates)
and `spam-unit-run` (7,446). Not run locally: the full `make check` and
`make run-tests` (CI runs them) and the opt-in Rust guests; the native package has
not been rebuilt since the `-L` fix below. Review follow-ups: #280, #281 and #282;
slopcc needs `_Thread_local` before its stack merges (#283; D-200).

**Review #243:** the Rust linker is now `rust-port/rust-slopld.rs` and
`bin/rust-slopld` (D-169). `make rust-linker-test` passed the host linker
and package-policy fixtures. The 2026-12-15 measurements below describe
the previous package, before the rename and unstripped ELF/link-map checks.
The new audit found `__tls_get_addr` undefined in the old unstripped tools.
The static module resolver passed `run-test-rust-std` under KVM, including
a direct DTPOFF address check. Bootstrap also links auxiliary tools, so
each output now gets a separate map; the audit matches the selected map
against the compiler binary. Host map fixtures, `make run-tests` (KVM)
and `repro-check` passed with kernel 7.3.8-zen1-1-zen. The long worktree
path still exceeds the AF_UNIX limit in `spam-build-run` during `make check`.
The rebuilt package audit passed 1036 checks (70 entries, 257,238,627 bytes;
stripped `rustc` 212,429,248 and `rust-slopld` 1,074,448 bytes; archive
SHA-256 `085b65f234fd5e4d921a607f7539356dc525dfa3521b893bb0de4d2fdc7bcbc9`).
Its unstripped tools passed ELF and link-map audits (261 and 27 inputs).
The `native-init` C probe object moved out of `build/r6/` so the base audit
does not reject it as an optional Rust input. `run-test-rust-native` passed
9 checks under KVM in 64 s (`QEMU_MEM=2048`, kernel 7.3.8-zen1-1-zen),
including both removed executable links and the base `slophello`.

Library search (2026-12-16, owner request, Claude Opus 5.5): `rust-slopld` now
applies every `-L` to every `-l`. rustc writes `-lfoo` before the user's `-L`, so
`rustc -L dir -lstatic=foo` always failed with `cannot find -lfoo`. The new cases in
`scripts/tests/rust-linker.py` failed before the fix; `make rust-linker-test` and
`decisions-check` pass after it, and a host rustc 1.100.0 link with a user library
fails with the old linker and succeeds with the new one. The package was **not**
rebuilt: the package sizes, hash, link-input counts and `run-test-rust-native`
result above describe the linker before this fix.

**Rust host R6 native compiler package gate passed (`rust-r6-native`, D-169, 2026-12-15).**
`rust-port/compiler.py` built the static-Cranelift native `rustc 1.100.1` and the
original `rust-port/slopld.rs` static linker from the hash-checked local
`rustc-1.100.1-src.tar.xz` (SHA-256 `0478d9d8…a5ad`, only under `build/r6/`),
with the built-in `x86_64-unknown-slopinux` target, static/local-exec TLS and
gzip-compressed target `.rmeta` metadata. It produced the signed test-key
`rust-1.100.1-x86_64.slpkg` (108,352,359 bytes; payload 63 entries,
257,715,516 bytes < 256 MiB; stripped `rustc` 212,912,576 bytes and `slopld`
1,099,024 bytes). `scripts/rust-package-audit.py` PASS: 888 checks, 0 failed.
The stripped packaged `rustc` + `slopld` compiled and ran a host smoke program.
`make KERNEL=/usr/lib/modules/7.3.7-zen1-1-zen/vmlinuz run-test-rust-native`
(KVM, QEMU 11.1.4, `QEMU_MEM=2048`, 63 s) PASS with 9/9 checks and the exact
`rustc-native: PASS` banner: uid 1000 SPAM install/verify of the signed package,
`rustc 1.100.1 --version`, compile/link/run `tests/rust/native-hello.rs`
(`native rustc: hello`, `threads ok`, `fs ok`), SPAM removal, executable link
removed and base `slophello` still working, clean poweroff. A 1 GiB guest
OOM-killed `spam install`; 2 GiB is the tested size. This remains opt-in only:
default images, `make`, `make check` and `make run-tests` never build, install
or link the package. Limits: no proc macros, Cargo, self-hosting, unwinding or
guest inline assembly; the package uses a deterministic test signing key and is
not a distributed release. Base/regression: `make check-env` OK,
`run-test-rust-std` PASS (R5 guest), `run-test` PASS (base slophello),
`scripts/elf-audit.py` for the native init PASS, host packaged-rustc smoke
PASS, `decisions-check` PASS; local long-path `spam-build-run` remains the
pre-existing `make check` stop.

**Rust host R5 opt-in core gate passed (`rust-r5-std`, D-168, 2026-12-15).**
Review #242 (2026-12-16): the expanded guest failed on the old adapters,
then `run-test-rust-std` passed under KVM with exact directory entries,
recursive removal and sibling preservation, checked open flags, long names,
swapped streams, SIGPIPE, post-wait kill, socket timeouts and error kinds.
See D-168 for the concurrent deletion limit.
CI flagged the process-lifetime `/dev/null` reservations as leaked. Track
their ownership explicitly; GCC `-fanalyzer` and the R5 KVM guest passed.
The separate `x86_64-unknown-slopinux` target, `rust-port/` adapters and C
ABI shim cross-built upstream `std` from hash-checked local
`rust-src-1.100.1.tar.xz` (host rustc/cargo 1.100.1). The static guest linked
only 24 allowed inputs (13 target rlibs, port objects, `start.o`,
`libsloplibc.a`) and passed ELF audit 7/7. QEMU PASS (`rust-std: PASS`):
`println!`, `thread::scope` with `Mutex`/`Barrier`, four TLS destructors,
`std::io::pipe`, args/env/paths, filesystem create/read/seek/sync/permissions/
copy/rename/symlink/read_dir/remove, `Command` output/status/ENOENT, TCP echo
with `ToSocketAddrs`, UDP loopback and the main TLS drop. GCC `-fanalyzer`
PASS on `rust-port/platform.c` and `tests/rust/optional-init.c`. Base regression
on this branch: `libc-test-run` PASS (four variants, including 32 MiB),
`rust-test-run` PASS (8 cases), `clippy-sloplibc`, `clippy-rust-test` and
`decisions-check` PASS. All upstream sources stay under `build/`; nothing
enters base `make`, `make check` or `make run-tests`. Local `make check` now
passes `check-env`; in this long workspace path it stops in the existing
`spam-build-run` AF_UNIX path-length test (CI uses a short path). R6 on
`rust-r6-native` followed (above); no default-image change.

**Optional Rust package (D-167, 2026-12-15, `rust-optional-package` on PR #241).**
Owner approved upstream `std`, `rustc` and necessary toolchain components
only as an explicit SPAM install on sloplibc. Package **PLANNED**, no artifact
or default image change. `decisions-check` passed; the local `make check` Clippy
version gate was fixed by ce832fe6 in #229. R4 full KVM `run-tests` passed on
f121256f.

**Rust host R4 gate passed (`sloplibc-r4-unix` on PR #240, D-165/166,
2026-12-15).** Checked Rust 1.96 Unix call sites. Added returning handlers,
alternate signal stacks, current-worker stack queries, vector and positional
I/O, PATH exec, canonical paths and address lists over the native resolver.
Host PASS: four libc builds, Rust (8 cases), targeted Clippy, resolver unit
(115), fuzz (12,000), host (72), slopbox (223), slopsh (183), ELF audit (51
plus parser tests), `make analyze` (246 C sources, 30 Rust crates) and
`decisions-check`. KVM PASS: libc, libc UBSan, Rust (16 checks). Fixed the
optimized guard-fault test by publishing its expected address atomically.
Full R3 `run-tests` passed on 25d3e940. R4 full regression tracked on its PR.
Local `make check` was blocked by Arch Clippy version formatting; ce832fe6 in
#229 fixed that check. No new dependencies. Main stack bounds unknown; no
posix_spawn or named services.
This tests the native ABI via `no_std`; upstream `std` is R5.

**Rust host R3 gate passed (`sloplibc-r3-complete` on PR #239, D-163/164,
2026-12-15).**
Review #239: keep the exit-handler thread counted during worker joins.
`slop-last-thread` timed out before the fix; `make libc-test-run` passed
afterwards, including late detachment after kernel task exit under 32 MiB.
Public pthread creation, attributes, identity, join, detach
and exit, serialized process callbacks and static TLS destructors. Rust tests
now use the public ABI directly. Reviewed shared state and documented caller
obligations in ARCHITECTURE.md. No upstream `std`, unwinding or cancellation.
Host PASS: four libc builds including 32 MiB tests and parallel exit registration,
Rust (8 host cases), slophello, allocator debug and scaling, slopsh (183),
slopbox (223), ELF audit (51 plus parser tests), `make analyze` (244 C sources,
30 Rust crates; final thread tests also checked separately). KVM PASS:
libc and libc UBSan (260 joined stress workers, 161 detached per guest,
competing joiners, stale IDs after fork), Rust (15 checks including 64 TLS
destructor runs). Full `run-tests` tracked on the PR; #237 and #238 passed
in isolation. Local `make check` was blocked at check-env because Arch reports
bare `clippy 0.1.100` for rustc 1.100.1; ce832fe6 in #229 fixed that check.

**Rust host #3i (`sloplibc-thread-stdio` on PR #238, D-162, 2026-12-14).**
Review #238 (2026-12-16): flush-all rechecks direction while waiting for
an update stream. The forced write-to-read regression failed before the
fix and `make libc-test-run` passed afterwards. Reset the simulated read
state before the real fork probe; `make run-test-libc` passed under KVM.
Per-stream locks serialize complete operations. The open list is protected
against concurrent flush-all and close. A fork child resets busy streams with
an error. Host regression reproduced mixed records before the fix. PASS:
four libc variants (2048 records and blocked FIFO), Rust (8 cases), slopsh
(183 tests), slopbox (223 checks), ELF audit (51 runs plus parser tests),
GCC analyzer on stdio, printf and the stream test, KVM libc, libc UBSan and
Rust (14 checks). Local `make check` was blocked by the Clippy version check,
fixed by ce832fe6 in #229. Full KVM `run-tests` tracked on the PR. The #236
snapshot passed `run-tests`.

**Rust host #3h (`sloplibc-thread-userdb` on PR #237, D-161, 2026-12-14).**
Passwd, group and shadow records, member lists and diagnostics are per-thread;
trust policy is process-wide. Worker exit frees the three buffers after key
destructors. Five isolation assertions failed in KVM before the fix. PASS
afterwards: four host libc variants including 40 failed 1 MiB reads in separate
workers under 32 MiB, userdb fuzz (10,000 cases, three builds), GCC analyzer
on the parser, storage and tests, slopuser, passwd and slopinit host suites,
Rust (8 host cases), KVM libc, libc UBSan, Rust (14 checks) and console login
(47 checks). Local `make check` was blocked by the Clippy version check, fixed
by ce832fe6 in #229. Full KVM `run-tests` tracked on the PR.

**Rust host #3g (`sloplibc-thread-env` on PR #236, D-160, 2026-12-14).**
Environment calls are locked. Each thread retains its last `getenv` result
through libc writes until its next lookup or exit. Zone reloads snapshot TZ
and TZDIR together. Direct `environ` traversal still requires excluding writers.
KVM reproduced two stale-result failures before the fix. PASS after: four
host libc variants, Rust (8 host cases), KVM libc, libc UBSan and Rust (14
checks), Clippy for sloplibc, rust-test and spam-library, GCC analyzer on env,
its test and tz, slopsh (183 tests), spam-unit (7446 checks), ELF audit suite
(51 runs plus parser tests). Local `make check` was blocked by the Clippy version
check, fixed by ce832fe6 in #229. Full KVM `run-tests` tracked on the PR; #234
and #235 passed in isolation.

**Rust host #3f (`sloplibc-thread-calendar` on PR #235, D-159, 2026-12-14).**
Four failures reproduced in KVM before the change: worker clobbered the creator's
`strtok`, `gmtime`, `localtime` and `tm_zone`. All four now pass, including the
new TZif reload/round-trip workload. PASS: `libc-test-run` (four variants),
`slophello-test`, `rust-test-run` (8 cases), GCC analyzer on `tz.c` and
`libc-test-time.c`, KVM `run-test-libc`, `run-test-libc-ubsan`, `run-test-rust`.
Local `make check` was blocked by the Clippy version check, fixed by ce832fe6
in #229. Full `run-tests` tracked separately on the PR. The #233 snapshot passed
full `run-tests`.

**Rust host #3e (`sloplibc-thread-keys` on PR #234, D-158, 2026-12-14).**
`pthread.h` and Rust FFI now expose `pthread_key_create`, `pthread_key_delete`,
`pthread_getspecific` and `pthread_setspecific`. Worker exit runs bounded key
destructors before join. Thread creation remains private. PASS: `libc-test-run`
(four variants), `rust-test-run` (8 cases), Clippy for sloplibc and rust-test,
GCC analyzer on the keys and their C tests, ELF audits and KVM `run-test-libc`,
`run-test-libc-ubsan`, `run-test-rust` (13 checks). Local `make check` was
blocked at the Arch Clippy version check, fixed by ce832fe6 in #229. Full
`run-tests` tracked separately on the PR.
The isolated #232 snapshot passed `make run-tests`.

**Rust host #3d (`sloplibc-heap-lock` on PR #233, D-157, 2026-12-14).**
Internal workers may now use the shared heap. One private futex mutex covers
the arena and process copying. Other shared libc state is not yet thread-safe.
Host PASS: `libc-test-run` (four variants), `malloc-debug-run`, `malloc-test-run`
(four variants, at most 64 visits), `rust-test-run` (8 cases), `clippy-rust-test`.
KVM PASS: `run-test-libc`, `run-test-libc-ubsan`, `run-test-rust` (12 checks
including concurrent vector growth). Local `make check` was blocked by the
Clippy version check, fixed by ce832fe6 in #229. Full `run-tests` tracked
separately on the PR.

**Rust host #3c (`sloplibc-thread-start` on PR #232, D-156, 2026-12-14).**
Internal joinable workers have a guarded stack, fresh TLS, kernel TID exit
notification and creator-side cleanup. No public pthread ABI. Callbacks must
avoid unsynchronized state, especially malloc and stdio. Host `libc-test-run`
PASS (four variants, including 160 short-lived workers under RLIMIT_AS),
`rust-test-run` PASS (8 cases), Clippy PASS for `rust-test` and `sloplibc`,
ELF audits PASS. KVM `run-test-libc`, `run-test-libc-ubsan`, `run-test-rust`
PASS (12 Rust checks). Local `make check` was blocked by the Clippy version
check, fixed by ce832fe6 in #229. Full `run-tests` for #231 finished
successfully; #3c is tested separately.

**Rust host #3b, TLS errno (D-155, `sloplibc-tls-errno` on PR #231,
2026-12-14).** C and Rust now access `errno` through `__errno_location()`;
the unknown-error string buffer also lives in TLS. The fresh-context test
failed in QEMU before the change and passed afterwards. `make all` PASS,
`slophello-test`, `libc-test-run` (four variants), `rust-test-run` (8 cases),
`clippy-sloplibc`, `clippy-rust-test`, KVM `run-test-libc`, `run-test-libc-ubsan`
and `run-test-rust` PASS. Full `run-tests` started separately. Local `make check`
was blocked at the Arch Clippy version check, fixed by ce832fe6 in #229. No
concurrent thread test yet.
Integration issue raised with the owner: the separate PR #227 branch rejects
`_Thread_local` in `slopcc/cgen.c`; coordinate TLS support before combining.

**Rust host #3a, initial-thread static TLS (D-154, `sloplibc-static-tls` on
PR #230, 2026-12-14).** `slop_start_main` installs static TLS before `main`.
`readelf -lW`: `libc-test` TLS filesz 3, memsz 40, alignment 8192; `rust-test`
TLS filesz 0, memsz 1, alignment 1; `slophello` no TLS. PASS: `slophello-test`,
`libc-test-run` (four variants), `rust-test-run` (8 cases), `clippy-rust-test`,
ELF audits, KVM `run-test-libc`, `run-test-libc-ubsan`, `run-test-rust`.
Full local `make run-tests` PASS on an isolated snapshot of `1a7016bf` under KVM
(an earlier interrupted run mixed objects from two branches). Local `make check`
was blocked at the Clippy version check, fixed by ce832fe6 in #229. `errno`
remains global; no secondary threads yet.

**Rust host #2, static ABI (`sloplibc-rust-abi`, on PR #229, 2026-12-14).**
See ARCHITECTURE §4 for the static bridge and Rust 1.96 reference. The new
cross-language layout check failed before the `SockaddrIn` fix (C alignment
4, Rust 2). With `repr(C, align(4))`, `rust-test-run` PASS (8 cases),
`run-test-rust` PASS (10 checks as PID 1, KVM), ELF audit PASS, no undefined
symbols (`nm -u`), `clippy-rust-test`, `clippy-sloplibc`, `decisions-check` PASS
on rustc 1.100.1. Local `make check` was blocked at the Clippy version check;
ce832fe6 in this PR fixed it. Full `run-tests` launched separately. Rust 1.96
`std` source calls have not been verified; that is part of the future port, not
the current `no_std` bridge.

**Rust host #2, memory subset (2026-12-14, `sloplibc-rust-memory`).**
`getauxval(AT_PAGESZ)` and `mprotect` are available in C and Rust; Rust also
binds `mmap` and `munmap`. `libc-test-run` PASS in four variants; `rust-test-run`
PASS (8 cases, 9 checks in the plain run); `clippy-sloplibc`, `clippy-rust-test`
and `decisions-check` PASS. KVM `run-test-libc` and `run-test-libc-ubsan` PASS
including a child stopped by SIGSEGV on the guard page; `run-test-rust` PASS
(9 checks). Full `make check` was blocked by the Clippy version check below,
fixed by ce832fe6 in #229.

**Rust host workstream #1 (D-153, 2026-12-14).** `sloplibc` now implements
`posix_memalign`; over-aligned Rust allocations use it and ordinary `free`.
At this point the heap was single-threaded (superseded by D-157). Host PASS: `libc-test-run` (four variants),
`malloc-test-run` (four variants and Rust scaling), `rust-test-run` (8 cases),
`clippy-sloplibc`, `decisions-check`. QEMU KVM PASS: `run-test-libc`,
`run-test-libc-ubsan`, `run-test-rust` with the installed 7.3.7-zen1-1-zen
kernel. `make check` stopped at check-env: Arch Clippy reports only `0.1.100`
and the script cannot verify the match with rustc 1.100.1; fixed by ce832fe6
in #229.

Planning baseline: `nm -D -u` on Arch rustc 1.100.1's x86_64 GNU `libstd-*.so`
shows 157 distinct strong `@GLIBC_` imports (81 names including `posix_memalign`
in `nm -g --defined-only` of `libsloplibc.a`, 76 absent) and 9 weak ones
(1 name present). This measures names only, not a native target's requirements
or ABI compatibility. Neither `std` nor `rustc` runs in the image yet.

**Desktop session isolation (#456, 2026-12-22, D-174).** The renderer now
requires `setsid()` before opening devices or starting clients. The supervisor
retains the VT and signal handling. `slopgfx` and its host test passed ELF
audit; all 170 checks and the graphics lab passed. The new serial test checks
both clients' session IDs and controlling terminals. Guest execution and
VT recovery verification are pending CI.

**Display terminal (2026-12-17, D-186):** `slopgfx desktop terminal`
opens interactive slopsh as uid 65534. The graphics boot service mounts
devpts. Focused US keyboard input, asynchronous PTY output, 16 colours,
256-line scrollback and resize. Single terminal up to 80×24 initially.
Normal and UBSan host suites passed 167 checks each, ELF audits and
`decisions-check` passed. KVM `run-test-gfx` passed 139 checks including
editing, uid, delayed output, Ctrl-C, focus and exit. Full suites started
separately. ASCII only, no reflow or clipboard.

**Display G8d (2026-12-17, D-185):** Linux companion uses a private
per-window stream. `make gfx-wayland-test` passed: full image, click,
36-byte pixel update, then no upload for an identical commit. `make
gfx-x11-test`, raw wire and local damage cases, 152 checks each normal
and UBSan, and `decisions-check` passed. Only Bars is a new guest app;
see the [client matrix](slopgfx/README.md#application-compatibility).

**Display G8c (2026-12-17, D-185):** `make gfx-x11-test` passed with
a Linux XCB client, including partial image, expose, pointer and graceful
close. Raw X11 cases passed including malformed requests and recovery
after a killed bridge. Host lab only. G8 guest `make run-tests` passed.
Next: local companion.

**Display G8b (2026-12-17, D-185):** Linux host-only Wayland experiment
passed `make gfx-wayland-test` (two padded frames, full pixel comparison,
callbacks and pointer) and `slopgfx-test-run` wire cases. Both C host
suites passed 152 checks each. No guest Wayland service. Next: X11 subset.

**Display G8a (2026-12-17, D-184):** `slopgfx desktop bars` runs the
framebuffer demo on a fixed software canvas. Normal and UBSan host
suites passed 152 checks each, `decisions-check` passed and KVM passed
126 graphics checks including click, Enter and maximise. Next: wire adapters.

**Display G7b (2026-12-17, D-183):** `slopgfx desktop --kms` flips two
DRM dumb buffers on the current single CRTC. `slopgfx bench --kms` reports
event receipt separately from copying (p95 13,807 µs in the documented
paired run). Default is still fbdev. Normal and UBSan host suites passed
150 checks each; both ELF audits and `decisions-check` passed. KVM
`run-test-gfx` passed 121 checks on 7.3.7-zen1-1-zen, including a busy
master fallback, killed renderer, cursor repair and both benchmarks.
Full check and run-tests passed; TCG passed 121 graphics checks (#312).

**Display G7a (2026-12-17, D-182):** `slopgfx bench` measures
600 synthetic drag reports over eight retained windows. Exposed-strip
damage reduced copied pixels from 95,121,200 to 48,503,426. See the
[benchmark table](slopgfx/README.md#frame-benchmark). Normal and UBSan
host suites passed 145 checks each, ELF audits, graphics analysis and
`decisions-check` passed and `run-test-gfx` passed 106 checks (KVM).
Next: DRM flip probe and alternating-buffer correctness.

**Display G6b launch cleanup (#310, 2026-12-17):** `make check` reported
three GCC `-Wanalyzer-fd-leak` errors on `dup2` in `automation.c` and
`peer.c`. Failed launches now explicitly close the remapped stdin, script
channel and grant descriptors before `_exit`. `make ANALYZE_ROOTS=slopgfx
analyze` passed (19 sources), the two host suites passed 143 checks each (with the Palette snapshot
regression), ELF audits passed and KVM `run-test-gfx` passed 103 checks after the change.
Full suites restarted with an absolute build path for `check`.

**Display G6b, scoped Counter actions (2026-12-17, D-181):** try
`slopgfx desktop --control 1 'slopui press counter/main/increment'`
at the graphics image's serial prompt. `--observe` permits only inspect
and wait. F8 revokes the grant; the upper-left panel shows its target.
The host suites passed 142 checks each, both ELF audits and `decisions-check`
passed. `run-test-gfx` passed 103 checks (KVM, 7.3.7-zen1-1-zen), including
the obscured counter, translation, stale/disabled/denied requests, a stopped
client, recovery and revocation. Full `check` and `run-tests` started separately.
One trusted script and one Counter per grant. G7 presentation is next.

**Display G6a, counter controls (2026-12-17, D-180):** Counter has Pause,
Resume and English/Polish labels. Protocol 3 pairs its state and revision
with the accepted frame. Both host suites passed 134 checks, both ELF
audits and `decisions-check` passed and `run-test-gfx` passed 86 checks
(KVM, 7.3.7-zen1-1-zen). Scoped script actions are next.

**Display G5b, private app launch (2026-12-17, D-179):** `slopgfx desktop`
still defaults to two counters. `slopgfx desktop counter palette` starts
two different processes; `slopgfx desktop palette` starts one centred colour
picker. The catalogue rejects paths and unknown names before taking the VT.
The common client loop handles protocol 2 for both. Both host suites passed
129 checks, both ELF audits and `decisions-check` passed and `run-test-gfx`
passed 81 checks (KVM, 7.3.7-zen1-1-zen), including mixed focus, palette
clicks and closing one app before interacting with the other. The original CI checks failed on the
`app.c` analyzer diagnostic, addressed in the review update above. G5b is complete;
G6 controls and script grants are next. Review follow-up 2026-12-18: `test_channel`
now sends a nonzero Palette snapshot, checks rejection leaves its protocol state
unchanged, then accepts zero.

**Display G5b, paired buffers (2026-12-17, D-178):** each private client
has two sealed-pool slots. Protocol 2 releases the previous frame on
replacement or the incoming slot on discarded resize. Busy and invalid
slots are rejected. Both host suites passed 123 checks including 128
seeded lifetimes, both ELF audits and `decisions-check` passed and KVM
`run-test-gfx` passed 72 checks (7.3.7-zen1-1-zen). Launch selection remains.

**Display G5b, lifecycle fuzzing (2026-12-17):** the normal and UBSan
host suites passed 121 checks each, including 128 seeded display sessions
over socket pairs. Cases cover superseded sizes, input, focus, slot reuse,
close, EOF and invalid commits. Both test ELF audits and `decisions-check`
passed. This increment changes only host tests and their build.

**Display G5b, maximise/restore (2026-12-17):** the title square and
left Alt-F10 reuse D-177. Each client remembers its own previous position
and size. Normal and UBSan host tests passed 120 checks each. `run-test-gfx`
passed 72 checks (KVM, 7.3.7-zen1-1-zen), including maximising an enlarged
window with the mouse and restoring it with the keyboard. Both ELF audits
and `decisions-check` passed. Full `run-tests` hit the local 240 s limit
during `run-test-stage6-crash` after Stage 6 system passed 54 checks.

**Display G5b, resize (2026-12-17, D-177):** drag the lower-right
corner to resize a counter. Superseded frames are released without
changing the retained window. A new shrink test caught an old-image
press disconnecting the client; it now passes. Both host suites passed
114 checks, both ELF audits and `decisions-check` passed and `run-test-gfx`
passed 70 checks (KVM, 7.3.7-zen1-1-zen). Full suites started separately.

**Display G5b, window close (2026-12-17, D-176):** X and left Alt-F4
request exit after the current frame. The first request starts a one-second
deadline, including for a stopped child. Host tests passed 108 checks each
(normal and UBSan), both ELF audits and `decisions-check` passed. KVM
`run-test-gfx` passed 65 checks on 7.3.7-zen1-1-zen, including a stopped
client and focus recovery. Full `check` and `run-tests` attempts during
the graphics work timed out locally at 100 and 120 seconds respectively;
neither is a complete result for this branch.

**Display G5b, client damage (2026-12-17):** the compositor compares each
sample against retained RAM and redraws only the bounding box of changes.
Identical commits still release the slot but schedule no repaint. Both host
builds passed 106 checks, including one-pixel and occluded changes; ELF audits,
`decisions-check` and `run-test-gfx` (59 checks, KVM 7.3.7-zen1-1-zen) passed.

**Display G5a (2026-12-16, D-175):** `slopgfx desktop` launches two
independently executable counter instances over private sequenced-packet
channels with fixed sealed buffers. Mouse clicks and focused Enter increment,
left Alt-Tab changes focus, X closes. `make libc-test-run` passed four builds;
normal/UBSan graphics tests and ELF audits passed (102 checks each). The
graphics UBSan build now includes generated header dependencies: an incremental
build after changing `desktop.h` had crashed with a stale test object, then
rebuilt and passed without cleaning. `run-test-gfx` passed 53 checks on KVM
(15.04 s) and TCG (19.80 s), including focus and continued interaction during
a sibling stop and after its death. `make analyze` passed 241 C sources and
30 Rust crates; `make decisions-check` passed. Local `make check` was blocked
by the Clippy version check, fixed by ce832fe6 in #229. G5b resize and graceful
close, general application launch, double
buffering and G6 automation remain open.

**Display G4b (2026-12-16, D-174, before G5a):** `make run-gfx QEMU_DISPLAY=gtk`, then
`slopgfx desktop` on serial. Two local windows, PS/2 pointer, click-to-raise,
title drag, Esc to exit and F2 to exit to tty2. QMP verified both drags,
stacking, text recovery after renderer SIGKILL and a fresh session after it.
`run-test-gfx` 45 checks KVM 13.82 s (7.3.8-zen1-1-zen); TCG 18.28 s before
the final pipe cleanup. One earlier 7.3.7 run missed the existing PPM fixture
pixels; not reproduced on 7.3.8. Both host suites 93 checks each, ELF audits
normal and UBSan, `make analyze` 238 C/30 Rust and `make decisions-check`
passed. `make check` was blocked at check-env (Clippy 0.1.100 vs rustc 1.100.1),
fixed by ce832fe6 in #229; see G4a. No IPC, absolute pointer, timing guarantee
or recovery from SIGKILL of the supervisor.

**Display G4a (2026-12-16, D-173, before G4b):** [session design and delivery gates](ROADMAP.md#display-session-design-d-173).
`slopgfx/scene.c` is a UNIT-TESTED experiment linked only into the two host
test binaries. Opaque windows, clipping, raise-on-click, incremental repaint
and removal; no input devices, IPC, automation or display timing yet.
`make slopgfx-test-run slopgfx-test-ubsan-run` passed 88 checks each including
72 reference frames, both ELF audits passed. `make analyze` passed (236 C,
30 Rust); `make decisions-check` passed. `make check` was blocked at `check-env`
(Clippy 0.1.100 vs rustc 1.100.1), fixed by ce832fe6 in #229; no QEMU run for
this host-only experiment.

**Issues #193, #200, #161 and #209 (2026-12-16).** `spam repo remove` and
`spam repo set-ca` now report a post-commit CA-file deletion failure through
`repos::cleanup_failed` with code `cleanup` ("the change is committed, but deleting
superseded trusted-state or CA files failed …") instead of `commit-uncertain`; the
change stands and the next successful update removes the old file (#193).
`cleanup_after_commit` in `tests/spam/repo-config-cases.rs` covers both commands;
`make spam-unit-run` PASS 7,452 checks. The SPAM argument-fuzz invariant now finds
the command and `--profile` as `cli::parse` does (leading options, option values,
`--`, and early `--help`/`--version`), with scanner self-checks (#200);
`SPAM_FUZZ_COUNT=500 make spam-fuzz-run` PASS (seed 0x5a3, argument family 42
accepted). `slopinit`'s shutdown calls `umount2("/dev", MNT_DETACH)` while the other
mount points keep normal unmounts (D-172, #161); `scripts/run-qemu.sh` test mode
adds `UNEXPECTED_PATTERN` (fixed string, recorded with its line count in the report
and a failure reason), every slopinit QEMU target sets it to `slopinit: umount `,
and `run-qemu-test` covers an unexpected line beside a valid banner and poweroff.
Evidence (host, kernel `/lib/modules/7.3.7-zen1-1-zen/vmlinuz`, KVM):
`make run-test-slopinit`, `-reboot`, `-sigterm`, `-sigint` and `-nolog` PASS
(12–13 s; `-nolog` 1 s), each report has `unexpected lines: 0` and a log
without `slopinit: umount `; `make run-qemu-test` PASS 30 cases; `make slopinit-test-run`
and `make decisions-check` PASS. Not run: the UBSan slopinit QEMU suite. CI on merge
`4ab90c05` (run `49037582621`, 2026-12-12) passed all three jobs; `make check` and
`make check (root)` logs show `libc-test: PASS (default and debug allocator, each
with and without UBSan traps)` at 23:03Z, and `make run-tests` shows `QEMU boot
(libc-test): PASS` (1 s). PR #202's description now says none of the suites run on
D-121 failed locally; the rest ran in CI, and records this merge confirmation
(#209). No such wording was repeated in STATUS.

**slopfetch, the second test program (2026-12-13; review fixes 2026-12-16).** A
new C17 freestanding component (`slopfetch/{main,info}.c`, `logo.h`) prints an
original slop-bowl logo and OS, Host, Kernel, Uptime, Packages, Shell, User,
Memory, CPU, Disk and Terminal. It starts no command and has no network;
`/etc/os-release`, `/proc`, `uname`, `getpwuid`, `statfs("/")` and the SPAM store
directory are read with bounded buffers. Flags: `--color`, `--no-color`,
`--no-logo`, `--help`, `-h`, `--version`; automatic color on a terminal only when
`NO_COLOR` is unset or empty (a non-empty `NO_COLOR` disables it).
`SLOPFETCH_SPAM_STORE` and `SLOPFETCH_OS_RELEASE` are test seams. os-release
values are trimmed before unquoting and an empty `PRETTY_NAME` falls through to
`NAME`; every byte outside printable ASCII is replaced with `?`. The Packages
field counts every SHA-256 store object, including unreferenced and
build-dependency objects (store objects are never removed by `spam clean`, so
upgrades add one and removals subtract nothing; D-148 asks the owners whether to
count the current generation's installed packages instead). Evidence:
`make slopfetch` and the ELF audit PASS; `make slopfetch-test` PASS 47 checks
(including PTY default color, `NO_COLOR=1`, empty `NO_COLOR`, os-release
trimming/empty fallback, negative store names and non-ASCII sanitization);
`make analyze` PASS (235 C sources); the live repository `main` also carries
`slopfetch` 0.1.2 x86_64 (archive SHA-256
`c41a025855e8238a640224188d3c876a4925445c922be6b9080866e184f2f9b9`, targets/
snapshot/timestamp version 5, root unchanged at `3f787e…d6fb`; 0.1.0 and 0.1.1
remain as earlier builds, 0.1.2 is the default), built outside the tree with
`spam package` and the live test `packages` key (not committed, so the archive
cannot be rebuilt from the tree alone); a host install and an ad hoc QEMU
Slopinux system install over the live HTTPS repository both passed, with the
QEMU root and `alice` running `slopfetch` and `/var/lib/spam` reporting two
packages; the QEMU report is
`build/spam-live-repo/reports/qemu-test-20261213T044307Z-476196.txt` and the
image is not committed. `hello` 1.0.0 remains published and unchanged. Details:
[docs/slopfetch/README.md](slopfetch/README.md); decision D-148; component state
UNIT-TESTED (no committed QEMU suite). Not run: the full `make check`/`make
run-tests` (CI runs them).

**sloplogd journal directory modes (D-147, 2026-12-13; review correction
2026-12-16).** `sloplogd` sets `umask(077)` before opening the journal, so
`ensure_directory`'s `mkdir(..., 0755)` created a missing `/var` and `/var/log`
with mode 0700. In an initramfs without `/var`, a system-scope SPAM state at
`/var/lib/spam` then correctly failed with "system state path must be searchable
by every user" — even though SPAM creates `/var/lib/spam` itself with 0755.
`ensure_directory` now creates missing intermediate parents 0755 and the journal
directory itself 0700 (D-053), setting modes through
`open(O_DIRECTORY|O_NOFOLLOW)` + `fchmod`; existing parent directories keep their
mode, and an existing journal directory is enforced to 0700. Journal files stay
0600 under the daemon's umask. Evidence (host, 2026-12-16): cases check
`deep`/`deep/log` 0755, `deep/log/slop` 0700 and a pre-existing 0700 parent kept
at 0700; `sloplog-test` and `sloplog-test-ubsan` PASS 58 checks each. The earlier
57-check host suite and interactive QEMU run with the initial 0755-everything
version showed `/var`, `/var/log` and `/var/log/slop` at 0755 and then
`spam --system repo add/update/install hello` over the live HTTPS repository
worked; the corrected version was not rerun in QEMU in this round. Existing
`/var`/`/var/log` directories already created 0700 by an older daemon are not
repaired; the administrator must fix those. D-147 in
`docs/sloplog/DECISIONS.md`.



**slopcc 14m: self-hosting (Stage 8 #14m, branch `stage8-14m-slopcc-selfhost`, stacked
on 14l, 2026-12-13; not merged; D-152, README §19). Implemented, not yet accepted.**
Stage 1 (`build/bin`, GCC) builds stage 2 (`build/slop-stage2-O0`, `-O1`: slopcc,
slopas, slopld, sloparc, linked against the `start.o` and `libsloplibc.a` stage 1 made),
which builds stage 3 (`build/slop-stage3-*`, the same makefile and 14i's driver with
stage 2's tools). **2026-12-20 (#227, Claude Opus 5.5):** 14l merged at `5ff749aa` (thread features,
sloplibc's thread library, `slopcc -c`, the UBSan build). Dev container: `make
slopcc-selfhost` PASS, stage 2 = stage 3 at `-O0` and `-O1` (317 files, 472 commands
each; 2 min 23 s with every GCC build before it); `slopcc-libc-stage2` PASS (1,270 files,
1,848 commands; 5 min 46 s); `slopcc-selfhost-compare-test` PASS (control and 20
differences); `slopcc-stage-ir` PASS (1,539 lines). Review findings fixed: the stage-2
suites run in a CI job of their own, `make slopcc-stage2-suites` (owners' decision of
2026-12-19, D-152 choices 7 and 12), because `make check` did not finish in CI's two
hours with them; `slopcc-stage-ir` notices each of the 22 order-sensitive places (6
were missed); `slopcc-stage2-suites-check` keeps the job's list complete. Each of the 30 suites failed without its tools
(for `qemu-insn-count-test` that shows nothing here: the container has no
`qemu-x86_64`). On stage 2's tools PASS: `slopcc-diff` (400 runs, 359 sources),
`slopcc-codegen-sources` (400 runs, `slopcc -c` included), `slopcc-codegen-test` (683
checks), `slopcc-run-test` (31 programs, 490 checks), `slopld-diff` (79 links) and
`slopld-test` (848 checks, 3 skipped); the floors of 14l (400 runs, 79 links) are still
the exact counts. Not run locally: the other 24 suites and the eleven at `-O1` on stage
2, `make check`, `make run-tests` (CI).
**2026-12-20, after CI's first complete run of the stage-2 suites** (run 50571674080: 1 h
42 min of 2 h, every suite passed but `slopas-test` and `slopcc-ubsan-libc`, stopped at
fixed time limits; run 50576567369 passed them all in 59 minutes): the suites are in two
CI jobs, `make slopcc-stage2-suites` and `make slopcc-stage2-opt-suites` (D-152 choice
12), and ten time limits have a value of their own on stage 2, 4 times what was measured
in the D-070 test VM (choice 13, `tests/slopcc/limits.py`, pinned by the new
`slopcc-limits-test`). Both jobs passed in their first run, 50599417993 on `65354e8f`, in 23
and 32 minutes; `make slopcc-components-test` passed; both `make check` jobs failed only in
`slopcc-libc-test` and `make run-tests` only in `run-test-login-slopcc`, on time limits of 14i
and 14j raised since. #395 aligned the shared GCC and linked-program limits
with D-081; `slopcc-limits-test` passed for both builds (docs/TESTING.md).
**2026-12-20, 14l merged at `d1a9a8b1`** (with 14k `8f954a76`, 14j `6148996d` and `main`
`ff3bf590`): `slopcc-ubsan-libc` has 14k's limits with both builds of the tools, so the two
entries stage 2 had for it are gone. Dev container, one at a time, PASS: `slopcc-limits-test`
(10 limits that depend on the build and that suite's 2), `slopcc-stage2-suites-check`,
`component-limits-test` (92 checks), `libc-test-limits` (20), `run-test-images-test` (54
images), `run-tests-order-test` (44), `object-deps-test` (759), `decisions-check`, and
`slopcc-ubsan-libc` on stage 2's tools under `qemu-x86_64` (463 checks; GCC's builds and
slopcc's fail the same 24 lines there). Not run after the merge: every other stage-2
suite, `make check`, `make run-tests` (CI).

**2026-12-13:** `make slopcc-selfhost` (new `slopcc-build.py compare`): at `-O0` and
`-O1` all 293 files of stage 2 and stage 3 byte-identical (4 tool binaries,
`libsloplibc.a`, 142 objects with `start.o`, 142 assembly files, 4 link maps after the
tree paths) and the same 436 recorded commands, stage 3 made by stage 2's tools only;
the ELF audit passes on the 16 binaries. `slopcc-selfhost-compare-test`: the control and
14 planted differences each fail and pass again; 7 of 7 mutants of `compare` killed.
**Follow-up #227 (2026-12-17):** sequence IR-emitting operands explicitly in
`l128.c`, `lbuiltin.c`, `lcheck.c` and `lmem.c`. `make slopcc-stage-ir` first
failed at byte 345, line 14; after the fix stage 1 and stage 2 produced identical
586-line dumps. `slopcc-libc-stage2` passed (1,092 files, 1,585 commands,
previously 369 differences), as did `slopcc-selfhost` at both levels, the
comparison control and 14 mutations, and stage 2's `slopcc-{run-test,ubsan-test,
opt-test,abi-matrix,codegen-sources,ubsan-sources}`. The original results are
in README §19.

**slopcc 14l: basic optimisation and the measured gain (Stage 8 #14l, branch
`stage8-14l-slopcc-opt`, stacked on 14k, 2026-12-13; not merged; D-151, README §18).**
`slopcc -O1` (or `-O`; off by default, other levels refused, `--opt-passes` for single
transformations): constant folding and propagation, dead-code elimination and
register allocation (scalar locals promoted to vregs, copies coalesced, linear scan
over `%r8`–`%r10` and `%rbx`, `%r12`–`%r15`); volatile accesses and 14k's traps are
kept. The instruction counter (`scripts/qemu-insn-count.c`, a QEMU user-mode plugin,
and `scripts/count-insns.sh`; `qemu-user` added to CI) and `make slopcc-opt-gain` on
two stage-2 builds through 14i's driver: the `-O1` stage-2 compiler and assembler
execute 2,902,001,400 instructions on the owners' workload against 8,627,047,985 at
`-O0` (2.973×, threshold 2×) and slopcc's `.text` is 487,172 bytes against 1,357,197
(64.1% smaller, threshold 25%); both met; all 236 counts identical in a second run in a
fresh container and again after the review round (QEMU 11.1.4; the check enforces the
thresholds, not the exact counts, which can change with CI's rolling `qemu-user`). `SLOPB_OPT=-O1` builds the whole slopcc build at `-O1`. Evidence,
2026-12-13, dev container, one suite at a time: `slopcc-opt-test` PASS (1,151 checks,
26 case programs each built six ways and assembled by both GNU `as` and slopas, 6,535
integer and 19 floating expressions folded, 15 not; under `qemu-x86_64`); `slopcc-codegen-fuzz-opt` 10,000 programs PASS;
`slopcc-codegen-fuzz` with `-O1` 10,000 programs PASS (the 2 known GCC `-O2`
disagreements); with and without `-O1`: `slopcc-codegen-test` 261, `slopcc-run-test`
(25 programs), `slopcc-ubsan-test` 4,103 checks (the same 702 traps), `slopcc-float-consts`
100 units, PASS; `slopcc-ubsan-fuzz`, `slopcc-ubsan-sources`, `slopcc-abi-matrix` (795
signatures), `slopcc-codegen-sources` (327 runs) PASS; `slopcc-libc-math` and
`slopcc-ubsan-libc` (396 checks) at `-O1` under `qemu-x86_64` give GCC's output;
`qemu-insn-count-test` 17 checks (with the liveness work bound), `qemu-insn-count-check`,
`slopcc-build-check-test` 72 cases, `slopcc-libc` at `-O0` and `-O1` (after the merge of 14k at `e1be90f5`, with its UBSan builds: 1,585 commands, 1,092 files replayed, each level) PASS; the
770 slopcc-built assembly files of both levels assemble to GNU `as`'s objects. On the
`-O1` build `slopsh-test` fails only the GCC build's 6 tests (the 3 small-stack tests of
D-149 question A pass), `slopcrypto-test` fails its constant-time audit with the same
32 problems as at `-O0` (no function gains a conditional jump at `-O1`; no
constant-time claim), `journal-fuzz` 41 s → 20 s, `libc-test-debug` under
`qemu-x86_64` 32.7 s → 17.1 s. Mutation check: 48 mutants, 44 fail a suite (two of them,
the store masks, only through an assembly-text assertion: equivalent in behaviour),
4 survivors explained (README §18). Independent review of `58f766ba` (0 P1, 2 P2, 6
P3): liveness iterates in postorder (a 9,000-label backward chain 15.2 s → 0.84 s), the
build check takes one `-O0`/`-O1` in one fixed place, opt-test assembles with slopas
too, three new cases, D-151 choices 15–23; its claim that the byte-store mutant is not
equivalent was checked and does not hold (README §18). `analyze.sh` on the 11 changed C files PASS. Merged with 14k
at `195c207e` (the owners' decisions on D-145 A and B, D-149/D-150 renumbering); 14l's
record renumbered D-151. On the merged head, one suite at a time: `decisions-check`,
`run-test-images-test` (50 images, no make warning, no `%` stamp), `run-tests-order-test`
(42 suites), `slopcc-test` (340), `slopas-diff` (640 of 640 inputs: 14k's 628 plus 14l's
six new slopcc sources in both builds), `slopcc-build-check-test` (76 cases, the `-O`
cases with 14k's UBSan output paths), `slopcc-libc-compare-test` (22),
`slopcc-opt-test` (1,151, under `qemu-x86_64`), `slopcc-ubsan-test` with and without
`-O1` (4,103 checks, 702 traps each), `slopcc-libc` (1,585 commands, 1,092 files
replayed, the same as 14k: 14l adds no component) PASS. Not run: `make check`, `make
run-tests`, any QEMU boot, `repro-check`, `slopcc-libc-repro`, the full `analyze`. CI
passed on `6857a2b1` (all three jobs, the first full run for 14l): `slopcc-opt-test` PASS (1,151 checks, 26 case programs each built six ways),
`slopcc-codegen-fuzz` with `FUZZ_OPT_DIFF` PASS (10,000 programs), `slopcc-opt-suites`
PASS (11 suites with `-O1`), `qemu-insn-count-test` PASS (17 checks; `slopcc -S -O1
slopcc/ofold.c` 34,326,254 instructions on each of 3 runs; the jump chain 201,469,715 at
`-O0`, 494,175,100 at `-O1`), `slopcc-stage2-O0` and `-O1` PASS (390 recorded commands,
261 files replayed each), `slopcc-opt-gain` PASS (both thresholds met with CI's
`qemu-user`; its exact counts there are in a report inside the CI job, not quoted here).
Merged with 14k again at `d971c03f`: 14l now carries the maintainer-review fixes of 14g
(slopas refuses a section name used as a symbol; unreferenced undefined `.weak` symbols
are not written) and 14i (the build driver replays from a copy of the source
directories; `libc_compare.py` compares file-scope statics and their contents). The
stage-2 builds name their own source directories (`slopcc sloplibc slopinit sloplog
scripts`, D-151 choice 24; without `sloplibc` the replay fails). On that merged head,
one suite at a time in the dev container (QEMU 11.1.4): `decisions-check`,
`run-test-images-test` (50 images), `run-tests-order-test` (42), `slopcc-test` (340),
`slopas-diff` (640 of 640), `slopcc-libc` (1,585 commands, 1,092 files, 487 files hashed
and copied: 14k's 484 plus 14l's three new files in `scripts/`), `slopcc-libc-compare`
(732 named objects, the 16 listed statics), `slopcc-libc-compare-test` (36),
`slopcc-build-check-test` (81 cases: 14k's 71 and 14l's 10), `slopcc-opt-test` (1,151),
`slopcc-stage2` (390 commands, 261 files replayed, 362 files hashed and copied, each
tree), `slopcc-opt-gain` (2.973×, 64.1%; the slopas runs grew with 14g's fixes),
and `slopcc-libc` with `SLOPB_OPT=-O1` (1,585 / 1,092) and `slopcc-libc-compare` on it
(the same 732 named objects and 16 listed statics) PASS.

**Three test defects (owners' approval 2026-12-13, branch `test-defects-main`).**
(1) The HTTP repository suite's "no stale 404 detail" assertion looked for `404`
anywhere in a message that carries the server's random port, and failed in CI on
`127.0.0.1:40487`; `spam-build-test.py` had the same bare test the other way round (a
port with 404 in it could pass it). Both now use `answered_status()` in
`tests/spam/httpfixture.py`, which matches SPAM's two wordings ("server answered 404",
"the server answered HTTP status 404") and, since #374, the stale short detail "HTTP 404",
unit-tested by the new `make httpfixture-test`
(in `make check`), which also fails if any Python test under `scripts/tests/` or
`tests/` looks for a bare registered HTTP status code as a substring (`"404" in`). (2) `out[below(n)] ^= (uint8_t)(1 + below(255))` in the slopnet and
resolver fuzz tests, and the same shape in `gfx-test.c`'s PPM fuzz, left the order of
the two draws to the compiler; each is now two statements, value first, which an
experiment showed is GCC's order (index first gives netlink 6566, DHCP 3836, DNS 4398).
The four rebuilt test binaries are byte-identical to the unchanged ones, so every
stated count stays (netlink 6562, DHCP 3862, DNS 4367). No cheap automated check for
this pattern exists: `-Wall` (with `-Wsequence-point`) and `-Werror` compiled the old
lines without a warning. (3) `scripts/check-no-test-hooks.sh` reported "no test-only
hooks" with status 0 when `grep`, `sort` or `tr` was missing or failed, and passed a
hooked file whose name starts with `-` (grep read the name as options, or a name of
exactly `-` as standard input); it now checks each stage and exits 2 naming the tool,
passes `--` to grep, and passes a relative name starting with `-` as `./NAME`, so
every such name, `-` included, is read as the file. Known limit: a broken `grep` that
prints a match but exits 1 still gives "no test-only hooks" (only a missing or failing
tool is caught). Review round (P3-1, P3-2, P3-3): the auth suite's unreadable-file
case is skipped, with a counted SKIP line, only when `chmod 000` leaves the file
readable (root, or the Docker Desktop bind mount); on a tmpfs it runs. Evidence (Docker
`slopinux-dev`, x86_64 under emulation, uid 1000): `httpfixture-test` 25 checks FAIL
before (no helper), PASS after; the servers module of `spam-http-repo-test.py` PASS
287 commands and `spam-build-test.py` PASS 2,360 checks after the fix;
`slopuser-auth-test.sh` FAIL with 25 problems before the fix, PASS after; after the
review round, the two cases for a file named `-` FAIL (2 problems) before their fix
and the suite PASS after: on a tmpfs 0 skipped, on the bind mount 1 skipped (it had
failed there with 1 problem); `httpfixture-test` PASS 103 checks, FAIL 1 with one call
site put back to `"404" not in`; PASS 109 checks after the 2026-12-19 merge of main
(one check per scanned Python test, so the count grows with the tests);
`slopnet-parser-test unit`/`fuzz 12000`, `resolv-test unit`/`fuzz 12000`,
`slopgfx-test` and `slopgfx-test-ubsan` output byte-identical before and after;
`-fanalyzer` PASS on the three C files. **Not run locally:** the full
`spam-http-repo` suite (it runs installed programs), `make check`, `make run-tests`.
CI runs them.

**SPAM items 11 and 12 combined (Stage 8 #11 and #12, branch `stage8-11-12-spam`,
2026-12-12; merged in #202, `4ab90c05`).** `stage8-12-management` (below) with `stage8-11-build`
(item 11 merged with main, `f814bab7`) merged in, one merge commit. Where the two
items meet, each point has a test committed before its fix: completion knows
`build` and `package` and their options (D-137); `spam build` is a downloading
command and its sources and dependency archives use the configured download
limits, `--time-limit` keeps its meaning (D-132); the item-12 commands' treatment
of `[local-build]` packages and of the build's files (`STATE/build/`,
`STATE/build-cache/`, build-dependency store objects and archives), also while a
build holds the lock, is pinned in `spam-build-test.py` (D-133, D-136, D-138,
D-139). Nothing new is removed: `clean` keeps build-dependency store objects (D-139
C5), `cache clean` keeps `STATE/build-cache/` and removes build-dependency archives
in `STATE/cache/` like any cached archive (D-138), and doctor reports none of the
build's files (D-136); each is the
agent's choice awaiting the owners, recorded in those notes. Evidence (Docker
`slopinux-dev`, x86_64 under emulation, uid 1000, `build/test` on a tmpfs and the
tree mounted at `/w`: the Mac bind mount reports a symbolic link's mode as 0755 and
the worktree path is too long for a Unix socket): `spam-unit` PASS 7,444 checks;
`spam-fuzz` × 1,000 PASS; Clippy PASS for the spam library, sloplibc, `spam`,
`spam-unit`, `spam-fuzz`, `spam-fault`, `spam-core-selftest`,
`spam-build-fixture`, `spam-build-selftest` and `spam-archive`; `make
decisions-check` PASS; `spam-build-run` PASS 2,346 checks (2,278 + 18 for the
configured limits + 50 for the item-12 commands); `spam-archive-run` PASS 743;
`spam-sandbox-run` PASS 108, 8 SKIP (Docker's seccomp refuses `unshare`); `make
spam-config-run` PASS 187 (186 + the unreadable-file case, which the bind mount
skipped); through the scratch drivers: history 560, upgrade 501, lock 774,
repository rules 261, doctor 237, completion 29, metapackages 73, cache clean 265,
unpublish 139 commands; `spam-http-repo-servers.py` 287 and
`spam-https-repo-test.py` 756 commands (installed-program runs replaced by a file
check). After the review round and the merge of `main` with the D-121 allocator
(`2694d4b6`), on that allocator: `make all` OK; `spam-unit` PASS 7,446;
`spam-build-run` PASS 2,360 (+ 13 for `build --install`'s answer, + 1 for the
damaged-object message); config 187, lock 774, upgrade 501, history 560, doctor 237;
`spam-fuzz` × 1,000 PASS; `malloc-test-run` PASS; `make decisions-check` PASS;
Clippy PASS for the ten targets above. **Not run locally:** the full `spam-core-run`
(it stops at its first run of an installed `slophello`, which Rosetta refuses with
"bss_size overflow"), the full `spam-http-repo` suite, the root branches, the QEMU
suites, `make check`, `make run-tests`. CI runs them.

**SPAM item 12 combined (Stage 8 #12, branch `stage8-12-management`, 2026-12-12; not
merged, no PR yet).** The seven parts are merged onto `main` (`5dd0e033`), one merge
commit each: part 1 history (D-131), part 3 lockfiles (D-135, bringing part 2
`outdated`/`upgrade`, D-134), part 5 `doctor`/`env shell` (D-136), part 6
completion (D-137), part 7 `cache clean` (D-138), part 4 configuration (D-132, at
`60e9118b`). Where the parts meet, each point has a test committed before its fix:
completion knows every command and option of the seven parts and of `repo set-ca`,
`repo unpublish` and `repo clean` (D-137); `upgrade` and `import` read the configured
download limits (D-132); `outdated` and `upgrade NAME` name a package whose repository
removed every version of it (D-134); `rollback --dry-run` refuses what the lockfile
refuses (D-135); doctor finds no damage in history records, lockfiles or
configuration files (D-136). The behaviour no decision settles is the agent's
choice, awaiting the owners, in those notes. **Not built:** `tls_warnings` in
`upgrade`/`import --json` (question in D-134); doctor running `check`'s lockfile
check (D-136); `cache clean`'s build-cache part (D-138, waits for item 11).
Evidence (Docker `slopinux-dev`, x86_64 under emulation, uid 1000): `spam-unit`
PASS 7,098 checks; `spam-fuzz` × 1,000 PASS; Clippy PASS for the spam library,
`spam`, `spam-unit`, `spam-fuzz`, `spam-fault` and `spam-core-selftest`; `make
decisions-check` PASS; `make spam-config-run` PASS 186 commands; through scratch
drivers (the core runner's setup, only the named sub-suite): history 560, upgrade
501, lock 774, repository rules 261, doctor 237, completion 29, metapackages 73,
cache clean 265, unpublish 139 commands; every section of
`spam-http-repo-servers.py` 287 commands; `spam-https-repo-test.py` 756 commands
with the two runs of an installed program replaced by a file check. **Not run
locally:** `make check`, `make run-tests`, the full `spam-core` and
`spam-http-repo` suites (they run installed programs), the QEMU suites, the
foreign-owner cases (root). CI runs them.

**SPAM history, rollback and clean (Stage 8 #12 part 1, D-131, branch
`stage8-12a-history`, 2026-12-12).** `spam history` and `spam transaction list`
(one list, owners' answer 3), `spam rollback [ID]` (a new state equal to the
previous or a listed state, answers 1 and 2) and `spam clean` (keeps the current
state and the 3 before it, answer 4). Each new generation records the state it
replaced in `previous.json`; the database format stays 3. Every point the answers
left open is an agent's choice awaiting the owners, listed in D-131.
**Unfinished:** `spam cache clean` (answer 5) is not built, because `main` has no
download or build cache yet (since built by part 7, D-138, on the combined branch
`stage8-12-management`, its build-cache part unfinished); `clean` removes no store objects, unlisted
generations or retired profiles. Evidence (arm64 Mac, Docker `slopinux-dev`,
x86_64 under emulation, as uid 1000): `make spam-unit-run` PASS 3,689 checks;
`spam-fuzz 0x5a3 12000` PASS, 19 families (history records: 3,139 accepted);
Clippy PASS for the spam library, `spam`, `spam-unit`, `spam-fuzz`,
`spam-core-selftest` and `spam-fault`; `make decisions-check` PASS; the new
`scripts/tests/spam-history-test.py` PASS through a scratch driver with the core
suite's setup (494 commands; rollback 12 and clean 8 checkpoints, error and
SIGKILL at each; hostile trees). Two deliberate mutants were caught: `clean`
accepting a regular file in `tree/` (hostile case) and removing states newest
first (clean fault matrix). **Not run locally:** the full `make spam-core-run`
(it runs installed programs, which do not run in this container; the existing
alias, versions, resolver and profiles sub-suites fail the same way in this
driver on `origin/main`), the foreign-owner cases (they need root), `make
check`, `make run-tests` and `run-test-spam-core` (QEMU, with the new
system-scope checks). CI runs them on the PR.
**Independent review fix round (2026-12-12):** the review found no P1 or P2 and
seven P3 points, all handled (D-131 "Independent review"). A damaged history
(symbolic-linked record or generation, a listed state whose database is missing,
invalid or another state's) now refuses `history`, `rollback` and `clean` alike
with `invalid` and the path (choices 16 and 18); "removed" is said only when the
previous generation directory is gone ("no longer exists", no longer "removed by
spam clean"); a generation renamed away during a lock-free read counts as removed
(code reading only, the race is not tested); `clean` names the 32,768-entry bound
of `generations/` when it refuses; a new checkpoint `generation-emptying` inside
each removal makes the rename-before-removal tested (the review's surviving
mutant M8 is now killed); the QEMU system test checks that `clean` removed system
generations. Local results: `spam-unit` PASS 3,689 checks; the history suite PASS
560 commands (rollback 12 and clean 11 checkpoints, error and SIGKILL at each;
one entry above the bound); `make run-test-spam-core` (QEMU, TCG, in the
container) PASS 214 checks; Clippy PASS; three mutants killed (M8, listed
databases unchecked, a link to a listed generation reported as `io`). Known limit:
`history`, `clean` and now `rollback` take time growing with the square of the
number of states, caused by sloplibc's allocator on `main` (D-131 "Limits").

**Stage 8 #12 part 5 (D-136, 2026-12-12, branch `stage8-12e-doctor`, PR #170, stacked
on PR #129):** `spam doctor [--fix [--yes]]` and `spam env shell NAME`, from the owners'
answers 10 and 11 of 2026-12-06 (relayed by the project member who forwards the
owners' decisions); 25 details they leave open are built in the strictest reading
and listed in D-136 as the agent's choices, awaiting the owners. `doctor` runs
`spam check`'s own checks once per area and reports every problem: the state root,
`profiles/`, every profile (pending pointer, directories, database, audit), the
default profile's `~/.local/bin`, repository availability from the stored state
(nothing is fetched) and the `repositories/` and `cache/` directories. `--fix
--yes` makes only `check`'s repairs (pending pointers, links of a clean default
profile, `.tmp-` files of interrupted writes). `env shell` audits the named
profile and replaces itself with `$SHELL` or `/bin/slopsh`, PATH starting with
`STATE/profiles/NAME/current/tree/bin` and `SPAM_ENV=NAME`; sloplibc's Rust FFI
gained `environ`. **Local results (arm64 Mac, `slopinux-dev` container under
Rosetta):** build with every SPAM ELF audit and Clippy of the SPAM library, `spam`,
`spam-unit`, `spam-fault`, `spam-core-selftest` and sloplibc PASS; `spam-unit` PASS
5,416 checks; `spam-fuzz` PASS with every family × 12,000 (the argument family
accepted 897); the new host suite (`spam-doctor-test.py`, run alone through a
scratch driver with the core suite's helpers) PASS 188 commands as uid 1000 and 187
as uid 0, including the `--fix` matrix (9 checkpoints, error and SIGKILL at each);
`run-test-spam-core` PASS 202 checks in 19 s under TCG (`env shell` with the real
slopsh). Not run locally (CI runs them): the complete `spam-core` suite, `make
check`, `make run-tests`, `make analyze`, `repro-check`. State of the two commands:
INTEGRATION-TESTED locally, CI pending. **Independent review (2026-12-12):** one
P2 and eight P3 points fixed, each with a test that failed first (D-136 lists
them): `doctor --fix --yes` no longer repairs `~/.local/bin` beside a pending
pointer SPAM does not write, and `env shell` refuses such a profile; doctor's human
output escapes names; a shell that cannot start is named with its source; a
read-only doctor hedges on `.tmp-` files; doctor's findings name their entry; two
problems with the same error text are both reported. The two mutants that survived
the review now fail the suite. D-136 now has 25 choices and six owner questions.
After the fixes: Clippy of the six targets PASS; `spam-unit` PASS 5,416 checks; the doctor suite
PASS 222 commands as uid 1000 and 225 as uid 0 (root on the container's own
storage); `run-test-spam-core` PASS 202 checks in 24 s under TCG (`env shell` with the real slopsh); `decisions-check` PASS.

**SPAM completion and metapackages (Stage 8 #12 part 6, 2026-12-12; D-137).** On
`stage8-12f-completion`, stacked on PR #129 (`stage8-10b-http-repos`). Owner answers
13 and 14 (relayed by the project member who forwards the owners' decisions,
2026-12-06). `spam completion WORD...` prints the completions of the last word from
a table of commands and options (`spam/src/completion.rs`) and, read without the
state lock, installed package, profile and repository names. slopsh's Tab on an
argument of `spam` runs it (`slopsh/complete-hook.c`): only for plain literal
words of the line's first command, with `/dev/null` input and error, its own
session without a controlling terminal, at most 1 s and 64 KiB, every output line
checked; no answer falls back to file names.
Metapackages (an empty file list) needed no code change: a new module tests them
through install, queries, versions, remove/autoremove, the user scope's links and a
repository made with the real publisher commands. Named groups are postponed with
D-137. Evidence, run in the `slopinux-dev:latest` container on 2026-12-12:
`make spam-unit-run` PASS 5,757 checks (389 new); `spam-completion-test.py` 27 and
`spam-meta-test.py` 73 commands PASS through a driver that runs the spam-core
runner's set-up and one module (the full `spam-core-run` was not run locally);
`tests/slopsh/test_slopsh.py` 176 tests (5 new hook tests: 4 with a fake `spam`,
1 with the real one): all new tests pass in the normal and UBSan builds, the only failures
(`test_pipeline_setup_failure_does_not_run_a_partial_pipeline`,
`test_script_source_is_not_a_user_descriptor`) fail the same way on the unchanged
base in this container; `make clippy-spam-library clippy-spam-unit clippy-spam
clippy-spam-core-fixture` clean with Clippy 1.100.1 (CI pins 1.96.0);
`make decisions-check` PASS. Five mutants were caught (TESTING.md). Not run
locally: `make check`, `run-tests`, `analyze`, `repro-check`, QEMU; CI pending.
On a macOS bind mount every file reports as executable, so the slopsh PTY tests
were run from a container-local copy of `build/bin`.
CI's `make check (root)` on `2593d72` failed in `spam-completion-test.py`: after the
unsafe-mode case the test put the state root back to 0700, but as root `--root DIR`
without `--user` is the system scope, whose root must be 0755, so `spam
completion` (like `spam list`, which says "system state root must be owned by root
with mode 0755") rightly offered nothing. The test was wrong, not the command; an
ordinary user was not affected. The test now restores the mode spam made, and the
completion and metapackage checks print the value seen. Reproduced as uid 0 on
container-local storage: the old module failed at the same line, the fixed
completion module (27 commands) and the metapackage module (73) pass as uid 0
and uid 1000. The slopsh hook test with the real `spam` now lists the user scope's
repositories, so as root it never reads `/var/lib/spam`; the six completion tests
pass as uid 0 and uid 1000.
Independent review of PR #173 (2026-12-12): no P1, one P2, eight P3; each fix had
its test committed and failing first.
- **P2:** a fake `spam` could write `\033]0;TTYWRITE\007TTYTEXT` to `/dev/tty`
  on Tab. The helper now leads its own session (`setsid()`) without a controlling
  terminal; one that cannot start it does not run.
- **One command per line:** the hook runs only when `spam` is the first command
  on the line.
- **Silent `fork` failure:** a failed `fork` no longer prints
  `slopsh: fork: …` into the line being typed. `struct sh_launch` gained `quiet`.
- **Checked results:** the results of `close`, `kill` and the pause are checked.
- **`profile remove`:** no longer offers `default`.
- **New tests:** the three faults that survived the review (no 64 KiB check, no
  group kill, a pipe without close-on-exec) now fail new tests, and a `CHLD`
  trap runs once, following the shell's existing rule.

The rest went into D-137 as choices 11–18 and five owner questions.

Evidence, in the container on 2026-12-12:
- `tests/slopsh/test_slopsh.py`, normal and UBSan builds: 183 tests (12 hook
  tests: 11 with a fake `spam`, 1 with the real one); only the two failures
  above, which this container shows on the base too. The 13 completion tests also
  pass as uid 0 in both builds.
- `make spam-unit-run`: PASS 5,758 checks.
- `spam-completion-test.py`: 29 commands; `spam-meta-test.py`: 73. Both pass as
  uid 1000 and as uid 0, and `/var/lib/spam` was not created.
- The four Clippy targets: clean.
- `make slopsh slopsh-ubsan`, the fault-test shells and `spam` build with
  `-Werror` and pass the audit.
- `make decisions-check`: PASS.
- Seven deliberate faults, each caught: the review's three survivors, plus no
  session, an unchecked `setsid`, a `fork` that is not quiet, and an earlier
  command ignored.
- Not run locally: `make check`, `run-tests`, `analyze`, `repro-check`, QEMU.
  CI pending.

**SPAM `spam cache clean` (Stage 8 #12 part 7, D-138, 2026-12-12, branch
`stage8-12g-cache-clean`, stacked on `stage8-10b-http-repos`).** Removes the scope's
downloaded archives (`STATE/cache/<SHA-256>.slpkg`) and interrupted writes
(`cache/.tmp-…`) and nothing else (owners' answer 5 of 2026-12-06); `--yes` whenever
something would be removed (also with `--dry-run`), the scope lock for a real run,
`--dry-run`, `--json`, no `--profile`; any entry that is not what spam writes, or a
cache directory that is a link or of another owner or mode, refuses the whole command
with nothing removed. Everything beyond answer 5 is the agent's choice awaiting the
owners (D-138). **Unfinished:** removing build caches; this base has none, and the
build branch (`stage8-11c-build`, #11 part 3) is unmerged. Local results (Docker
container, 2026-12-12, as uid 1000): `spam-unit` PASS 5,454 checks; `spam-fuzz` PASS
(12,000 inputs per family); Clippy (image's 1.100.1) PASS for `spam-library`, `spam`,
`spam-unit`, `spam-fuzz`, `spam-fault`, `spam-core-selftest` and `spam-repo-selftest`;
the new host suite `spam-cache-clean-test.py` run alone through a scratch driver
PASS, 241 commands (18 hostile trees, 6 checkpoints with error and SIGKILL each);
`decisions-check` PASS; two deliberate faults caught (non-regular entries accepted;
a real run without the lock). `make run-test-spam-repo` (QEMU, TCG, in the container)
PASS, 61 checks, after a fix to the self-test: CI's first run on the PR failed there
because the root self-test read the guest's cache through `fs::absolute`, whose
state-path rule refuses `/home/guest` (owned by uid 1000) for root, so
"user: the cache is empty" failed whatever the cache held (59 checks, that one
FAIL; `cache clean` itself had exited 0); it now opens the directory directly, counts
three archives before and none after, and a new check pins the refusal. Not run
locally: `make check`, the root variant of the host suite, the rest of `spam-core`
and `repro-check` (CI runs them). CI passed on `981233c`, root job included.
**Independent review fix round (2026-12-12):** no P1 or P2, five P3 points and one
surviving mutant (D-138 "Independent review"). A hostile case links the cache
directory to another state's sound cache (the link-following mutant survived the old
suite and now fails it); a dry run leaves out a name that vanished between the
listing and its inspection, held at a new `cache-listed` checkpoint, while a real
run still fails (`io`, nothing removed); a cache above 32,768 entries is refused with
a message naming the directory, the limit, that nothing was removed and what to do;
D-138 and the README now state the `.tmp-` rule exactly (either case, as `spam
check`), that a real run may create `.lock`, the refused system-scope preview, six
questions for the owners and the build agent's separate build-lock proposal. Local
results (container, 2026-12-12): the host suite through the scratch driver PASS as
uid 1000 (275 commands, 19 hostile trees, 7 checkpoints) and as root (295 commands,
22 hostile trees); `spam-unit` PASS 5,454 checks; Clippy (image's 1.100.1) PASS for
`spam-library`, `spam`, `spam-unit`, `spam-fuzz`, `spam-fault`; `decisions-check`
PASS. The QEMU self-test is unchanged and was not rerun.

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
plus slopsh on an explicit `tty1`, no network) with `console=tty0` for the kernel log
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

**sloplibc heap scales with the number of blocks (D-121, supersedes part of D-013;
review round 2026-12-07):** `malloc` walked every heap block and `free` coalesced by
walking every block, so holding many allocations was quadratic (SPAM's targets parser:
8.5 s for 1,024 entries, 38 s for 2,048 under Rosetta). The allocator
(`sloplibc/src/malloc.c`, moved from `stdlib.c`) keeps boundary tags in its unchanged
32-byte header and free blocks on 171 size-class lists with a bitmap. After the PR #128
review every call is bounded: at most 24 headers for `malloc`, 5 for `free`, 59 for
`realloc` (measured maxima: 20 in every workload including the review's adversary,
which had made one call examine up to 16,006; 9 in the Rust test; 31 in the
differential traces). No header size is used before both sides' boundary tags agree;
`extend_heap` checks the last block; `realloc` of a freed block now ends the process
(the owner's decision). Heaps stay within 1.07 times D-013's on the ordinary workloads,
1.30 on `large` and 1.35 on the adversarial `scan`. The owner's decisions of 2026-12-07
are in D-121; one finding against the new rule that PID 1 does not allocate is under
*Known issues*. Evidence 2026-12-07 for this round: `malloc-test-run` and
`malloc-debug-run` PASS (container, and test VM as root), `libc-test-run` PASS in all four
builds as user (127 s) and root (129 s) in the test VM, `run-test-libc` and
`run-test-libc-ubsan` PASS, `ubsan-trap-run` PASS, `slopsh-test` PASS (171) and
`spam-unit-run` PASS (3,113); `make check`, `run-tests` and `repro-check` run in CI for
the pull request. 2026-12-11, after merging `main`: the review finding on the bounded
search is fixed: eight smaller entries of a class could hide a fitting free last block,
and `extend_heap` then computed a wrapped growth and `malloc` returned ENOMEM with an
unrestricted break. The validated last block is now reused when it fits (D-121; the
call examines 20). The new `malloc-test tail` case failed before the fix in all four
builds and passes after it; `malloc-test-run` and `malloc-debug-run` PASS, every other
`malloc-test` measurement unchanged, `-fanalyzer` clean on the touched files
(container). `libc-test-run` and the CI suites were not run locally. 2026-12-12, after
merging `main` again (container): `make all` builds and audits; `malloc-test-run` and
`malloc-debug-run` PASS with the measurements above unchanged; `spam-unit-run` PASS with
5,952 checks, as on `main`; `analyze-test` and `-fanalyzer` on `malloc.c` and its tests
clean. `libc-test` cannot start under Rosetta (exit 139, the same on `main`); run under
`qemu-x86_64` on a tmpfs, all four builds fail only the `finit_module` EPERM check, the
same single failure as `main`'s binaries.

**slopsh prompt configuration (owner request, D-101):** `~/.slopsh.conf` now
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
After merging `main` at `4ab90c0` (2026-12-13; the D-121 allocator, the SPAM build
sandbox's sloplibc code, sloptls): `slopcc-diff` PASS (274 runs, 237 sources, 3,021,952
tokens identical to `gcc -E`, no difference in any new or changed source),
`slopcc-test` PASS (338 checks), `slopcc-fuzz` PASS (12,000 inputs, 116 unmodified
files), `make decisions-check` PASS.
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
*Merge of `main` through the 14a branch (2026-12-13, `60810c0`, which carries `main`
at `4ab90c0`: the D-121 allocator, the SPAM build sandbox's sloplibc code, sloptls):*
conflicts only in the `Makefile` and `repro-test.sh` target lists and in docs (both
sides kept). The new sources showed one parser gap: `sloplibc/src/malloc.c` and
`malloc-debug.h` call `__builtin_memcpy` and `__builtin_ctzl`, which were not in the
builtin table, so `slopcc-parse` failed 4 runs of `malloc.c` ("undeclared"). Both are
added (with `__builtin_ctz` and `__builtin_ctzll`, as the table keeps whole families),
under the owner decision that slopcc supports the GCC constructs the sources use; the
`gnu` tree case and the malformed case `builtin-memcpy-arguments` failed before and pass
after. Evidence, directly in the `slopinux-dev:latest` container: `slopcc-test` PASS
(340 checks: 80 case files), `slopcc-diff` PASS (286 runs, 249 sources, 3,118,027
tokens identical to `gcc -E`, no exceptions), `slopcc-fuzz` PASS (127 unmodified files,
12,000 inputs: 2,325 accepted), `slopcc-parse-test` PASS (400 checks: 19 tree cases, 95
malformed inputs), `slopcc-parse` PASS (290 runs of 253 sources, 0 not-supported
diagnostics, 50,715 declaration types equal to GCC's), `slopcc-parse-fuzz` PASS (12,000
inputs: 4,076 accepted; GCC accepts all 750 saved programs), `decisions-check` PASS,
`analyze.sh` on `slopcc/builtin.c` PASS; no intermittent failure. Not run locally:
`make check`, `make analyze`, `repro-check`, `make run-tests`; CI runs them.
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
*Merge with `main` through the 14b branch (2026-12-13, `8d59cf13`; 14b at `03e06aa1`,
which carries `main` at `4ab90c05` through the 14a branch):* conflicts in the
`Makefile` check list, the `repro-test.sh` "checks:" line, the decisions index and the
docs, all resolved by keeping both sides. 14b added `__builtin_ctz`, `ctzl`, `ctzll`
and `__builtin_memcpy` to the builtin table (for `sloplibc/src/malloc.c` and
`malloc-debug.h`), but 14c's `builtin_call` had no case for them: its default gave the
call an error type with no diagnostic, so `slopcc -fsyntax-only` accepted every use,
also wrong ones, with status 0, and `--dump-types` of `malloc.c` showed
`builtin __builtin_memcpy: <error>` with unanalysed (`<none>`) operands. `slopcc-sema`
did not notice: it checked the status, the diagnostics and the declarations GCC can
compare, not the expression types. Fixed in `slopcc/sbuiltin.c`: the `ctz` family is
typed and checked as the `clz` family (an integer argument converted to the parameter
type, result `int`, no constant expression although GCC folds both families of a
constant: stricter than GCC under the owner's rule, README §9), `__builtin_memcpy`
converts its arguments as for `void *memcpy(void *, const void *, size_t)` and is never
constant, and a builtin without a case is now an internal error. Tests came first: the
`builtins` tree case, the constraint case `builtin-bit-counts-and-memcpy` and four
`wrong.cases` programs (`memcpy-*`) failed before the fix (the constraint case got only
the two `clz` errors, the wrong programs status 0); `slopcc-sema` now also fails a
source whose dump has a node typed `<error>` or `<none>`, which on the merge's code
fails all four `malloc.c` runs. The sema fuzzer's fixed function calls `__builtin_ctzl`
and `__builtin_memcpy`. No other new or changed source showed a refusal or a wrong
type, layout or constant. Evidence, 2026-12-13, dev container, one suite at a time on
`82e46a97`: `slopcc-test` PASS (340 checks); `slopcc-parse-test` PASS (400 checks);
`slopcc-parse` PASS (305 runs of 268 sources, 60,907 declaration types equal to GCC's);
`slopcc-sema-test` PASS (672 checks: 14 analysed-tree cases, 99 constraint cases, 29
valid programs, 12 owner-decided differences); `slopcc-sema` PASS (305 runs of 268
sources, 6,409 items of the sources and 446 of the cases equal to GCC's, 194 wrong and
29 valid programs, 12 differences); `slopcc-sema-diff` PASS (5,796 types, 3,260 values,
1,200 initialized objects from 4,321 elements); `slopcc-sema-fuzz` PASS (12,000 inputs,
GCC check of 2,000); `decisions-check` PASS; `analyze.sh` on `slopcc/sbuiltin.c` and
`tests/slopcc/sema-fuzz.c` PASS. Not run: the preprocessor's diff and fuzz suites,
`slopcc-parse-fuzz`, the full `analyze`, `make check`, `make run-tests`; CI runs them.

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
`-c` is refused until `slopcc` runs `slopas` itself. Twenty-two choices of the agent await the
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
D-140 (items 13-22) and pinned by tests; 12 of 14 mutants of the round's own changes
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
*Merge with `main` through 14c (2026-12-13, `15b17cc5`; 14c at `76338e85`):* conflicts
in the `Makefile` check list (14c's list plus the four code generation suites), the
decisions index (D-129 to D-139 from main, then D-140), ROADMAP item 14 (main's rows 9
to 13, this branch's row 14), STATUS (the claims table, the next-task list, the 14c and
14d paragraphs, and the slopcc row, rebuilt with eight columns: 14c's merged row had a
stray ` | slopcc<br>` that made nine). The new builtins `__builtin_ctz`, `ctzl`,
`ctzll` and `__builtin_memcpy` are refused at the border like every other builtin
("not supported yet ... (sub-item 14f)"); new refusal cases pin it (`bccdc8c1`). The
grown source set compiles or is refused cleanly: 314 runs, 89 compiled and assembled
(130,283 lines), 225 refused, 0 failed. The memory check between the passes, which had
survived the mutation pass, is now tested (`0db4e199`: near the memory limit a run
compiles or writes nothing; the mutant wrote 2 MiB to a pipe). Evidence on `0db4e199`,
one suite at a time: `slopcc-test` 340, `slopcc-parse-test` 400, `slopcc-sema-test`
672, `slopcc-run-test` 16 programs (247 checks), `slopcc-codegen-test` 405 checks,
`slopcc-codegen-sources` (89 / 225 / 0; 43 s), `slopcc-codegen-fuzz` (10,000 programs,
327 s), `decisions-check`, all PASS; no slopcc C file changed, so the analyzer had
nothing new to check.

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
directive (README §13). Thirteen choices of the agent await the owners (D-143, README §8),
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
`slopcc-sema-fuzz` after the analysis changed). GCC faults and one emulator effect found
(README §13): GCC 16.2.1 turns `0.0 - x` into `-x` even at `-O0` when `x` comes from an
integer (`-0.0` against C17 F.9.2; confirmed from the assembly), and its `-O2` computes
generated floating programs unlike its own `-O0`: seed 7 program 303 is a confirmed GCC
bug with a 12-line reproducer; seed 14 programs 629 and 4570 are the two the fuzzer
lists as known (D-143 choice 12), and differ under Rosetta only (they agree on native
x86_64 with the same GCC 16.2.1, so this is an emulator effect, not a confirmed GCC
fault; the entries were a Rosetta allowance until 2026-12-19, when `-frounding-math` made
them unnecessary and they were taken out). The second round corrected the first
round's account of them.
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
Second round (2026-12-13), after the independent review (no P1; two P2, nine P3):
the fuzzer's check build no longer excuses any GCC `-O2` disagreement, only the programs
of its table `KNOWN_GCC_O2` (seed 14 programs 629 and 4570), and a self-test
(`codegen_fuzz_selftest.py`, failing on the old fuzzer first) checks it; D-143 choice 12
and README §13 now state only facts checked in this session or the review's verdicts with
their confidence (`-fno-thread-jumps` does not remove program 629, so alternative (b) as
first written would not have made seed 14 pass; program 303's wrong code is on the path
that runs; a reproducer; "CI fails without this" was never seen in CI). Later issue
#225 corrected the two seed 14 entries: they differ under Rosetta only and agree on
native x86_64 with the same GCC 16.2.1, an emulator effect, not confirmed GCC faults;
they stay listed as a Rosetta allowance (until 2026-12-19: the table is empty now). The fuzzer now
sees the sign of zero (a subtraction with a constant left operand goes through a
volatile helper, since GCC also folds `-(double)-0.0L - k` wrongly); a mutant whose
`double` negation of ±0 gives +0 passes the old fuzzer and fails the new one. New tests
for the review's surviving mutants, each caught now with slopcc rebuilt from scratch: a
`long double` function whose only or last vreg is the `long double` (G9: SIGSEGV), halfway
constants past 12,000 digits (C4), `%al` before calls without a prototype (G10),
`unsigned long` 0 and 2^63 to each floating type at run time (G1), and `run/libcfloat`,
which runs sloplibc's `printf-float.c` and `difftime` compiled by slopcc. D-143's texts on
16-byte homes and on `long double` copies now say what the code does. Merged the 14d
branch with `main` (`265eadb1`); slopcc emits no `cmpXXsd` pseudo-op and no `fnstsw`
(for the assembler, PR #187). Evidence, 2026-12-13, dev container, one suite at a time,
on the merged head: `slopcc-run-test` PASS (20 programs, 316 checks);
`slopcc-codegen-test` PASS (329 checks); `slopcc-float-consts` PASS (100 units, about
112,000 values; 8 s); `slopcc-codegen-fuzz` PASS (10,000 programs, seed 14, 4,268,540
lines, the 2 listed Rosetta-only disagreements; 264 s) and 2,000 programs with seed 7
(none; 62 s);
`slopcc-codegen-sources` PASS (316 runs: 92 compiled, 137,422 lines of assembly, 224
refused, none for floating point, 0 failed; 38 s); `slopcc-test` PASS (340 checks);
`slopcc-parse-test` PASS (400 checks); `slopcc-sema-test` PASS (684 checks);
`slopcc-sema` PASS (316 runs); `slopcc-sema-diff` PASS (48 s); `slopcc-sema-fuzz` PASS
(GCC check of 2,000; 286 s); `decisions-check` PASS. No C source of slopcc changed in
this round. Not run: `make check`, `make run-tests`, `analyze.sh`; CI runs them.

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
(`slopcc-codegen-sources`): 92 compiled / 224 refused / 0 failed of 316 before (the 14e
base at `c3b0099d`), 320 compiled / 0 refused / 0 failed after (slopcc's four new
sources added; 2,044,933 lines of assembly). New suites:
`slopcc-abi-matrix` (763 signatures over 78 types, 1,526 calls in both directions, four
builds) and `slopcc-libc-math` (14e's second acceptance test: libc-test with sloplibc's
maths and printf compiled by slopcc); the run tests gain `int128`, `gnubuiltins`,
`variadic`, `structval` and `asm`; the fuzzer gains structures by value, variadic calls
and `__int128`. Known issue (local only): libc-test, also the plain GCC build, crashes
under the Mac's Rosetta emulation, so `slopcc-libc-math` fails locally; under
`qemu-x86_64` both slopcc builds give exactly the GCC build's output (every float, math,
mtrans and printf check passes; the same seven environment checks of the container fail
in all three); CI decides. Mutation check: 30 mutants, all killed (README §14; one
survived at first and led to a new `run/asm` case). Merged the 14e branch at `c3b0099d`
(`main`'s allocator with `__builtin_memcpy`, `__builtin_ctzl` and `__builtin_clzl`; the
cherry-picked 14b/14c builtin analysis resolved to the 14c version, 14f's duplicate sema
case dropped). Evidence, 2026-12-13, dev container, one suite at a time, on the merged
head: `slopcc-test` PASS (340 checks); `slopcc-parse-test` PASS (400 checks);
`slopcc-sema-test` PASS (684 checks); `slopcc-codegen-test` PASS (243 checks);
`slopcc-run-test` PASS (25 programs, 392 checks); `slopcc-abi-matrix` PASS (763
signatures, 1,526 calls in each of 4 builds; under `qemu-x86_64` too); `slopcc-float-consts`
PASS (100 units); `slopcc-codegen-fuzz` PASS (2,000 programs, seed 14, the one listed GCC
disagreement in that range; 10,000 programs with the ABI section were not run);
`slopcc-codegen-sources` PASS (320 runs, all compiled); `slopcc-libc-math` FAIL locally
(Rosetta, see above); `analyze.sh` on every changed C file PASS; `decisions-check` PASS.
Not run: `make check`, `make run-tests`, the full `analyze`; CI runs them.
Review round (2026-12-13; CI on `256f9bc1` passed all three jobs, `slopcc-libc-math`
included; the independent review found 1 P1, 3 P2, 8 P3), each fix test first: P1, a
`switch` on `__int128` compared its labels on 64 bits (wrong code; `run/int128` now
has signed and unsigned labels of 2^64 and more, equal in the low half, in [2^63,
2^64) and at the extremes; the analysis's duplicate check was already 128-bit, a sema
case pins it, 14c's code unchanged); P2, the x87 clobbers `"st"`/`"st(N)"` are refused
(D-144 choice 16), `run/asm` gains three cases that kill the review's surviving
mutants S1, S3 and S2b (S2b also under `qemu-x86_64`), and the ABI matrix gains
unions of `long double` with integers (kills A1) and checks every byte of a union;
P3, a zero divisor of every dividend faults (`run/int128`, kills L1), a run case reads
`%rax` after a MEMORY return (R1 shown equivalent in the emitted code), C1 shown
equivalent, D-144 choice 7 extended with the assignment-argument case and what GCC
does, the README's coverage statements corrected, and eight more choices recorded
(D-144 choices 15-22). From the 14i review: a copy of a constant size up to 16 bytes
(structures, `__builtin_memcpy`) is now loads and stores instead of `rep movsb`
(choice 15; volatile structures unchanged; only existing instruction forms; the real
sources grow from 2,044,933 to 2,047,031 lines). Evidence, 2026-12-13, dev container,
one suite at a time: `slopcc-sema-test` PASS (688 checks); `slopcc-codegen-test` PASS
(261 checks); `slopcc-run-test` PASS (25 programs, 392 checks; all 50 binaries also
under `qemu-x86_64`); `slopcc-abi-matrix` PASS (795 signatures, 1,590 calls in each of
4 builds; also under `qemu-x86_64`); `slopcc-codegen-sources` PASS (320 runs, all
compiled); `slopcc-codegen-fuzz` PASS (10,000 programs, seed 14, 5,606,177 lines, only the 2 listed GCC `-O2` disagreements; 864 s); `analyze.sh` on every changed C file PASS; `decisions-check` PASS.
Not run: `make check`, `make run-tests`, the full `analyze`; CI runs them.
Owners' decision of 2026-12-13 (D-144): in `__asm__`, a register operand narrower
than 64 bits written as a base or index register of a memory reference is refused with
an error at the operand that says to use a 64-bit operand; `run/asm`'s `leal 1(%1), %0`
now has a `long` operand; literal template text is not checked (the assembler's to
refuse). A scan of the emitted assembly finds no memory reference with a narrow base or
index register: 0 of 1,352,646 in the run tests and the ABI matrix, 0 of 1,211,753 in
the real sources. Recorded with no code change (D-144): a 128-bit shift branches on its
count (12 conditional jumps in `fe25519_mul` for six `u128 >> 51`, none with GCC), an
open question for the owners; nothing in slopcc's output is constant-time. Evidence,
2026-12-13, dev container, one suite at a time: `slopcc-codegen-test` PASS (281
checks); `slopcc-run-test` PASS (25 programs, 392 checks); `slopcc-codegen-sources`
PASS (320 runs, all compiled, 2,047,388 lines); `analyze.sh` on `slopcc/lasm.c` PASS;
`decisions-check` PASS.

**Stage 8 #14 part 7 (slopcc 14g, D-142, [docs/slopcc/README.md](slopcc/README.md) §11):** the
assembler `slopas` on branch `stage8-14g-slopas` (stacked on the 14c branch, restarted
from `ca5c8dc7`; the final 14c head `037f1b1d` merged in). `slopas [--64] -o OUT.o IN.s` assembles the GNU `as` AT&T subset
of a survey (sloplibc's `.S` files, `gcc -S` of every C source of the build, the 14d
contract and output) into ELF64 objects with GNU `as` 2.47's section contents, symbols
and relocations: a 427-row instruction table written from the Intel and AMD manuals,
GNU's encoding choices, its relaxation algorithm and NOP padding; everything else is
refused with `FILE:LINE`. Forty-one choices await the owners (D-142, README §8; twelve
added in the review round, two on 2026-12-13, sixteen on 2026-12-19), among them five differences from what slopld accepts (`R_X86_64_8`/`16`, alignments above 65,536,
sections outside its whitelist). Local evidence, 2026-12-12, in the
`slopinux-dev:latest` container: `slopas-test` PASS (674 checks on `slopas` and
`slopas-ubsan`; 971 with every case also checked against GNU `as`); `slopas-diff` PASS
(513 inputs, 475,640 instructions, 8,062,922 bytes, all the same; 527 with the 14d
branch's run-test programs; after the merge of the final 14c head `037f1b1d`: 513
inputs, 475,806 instructions, 8,063,626 bytes, all the same); `slopas-fuzz` PASS (10,000 grammar-directed programs the
same as GNU `as`, every table row and addressing form used; 12,000 UBSan inputs). The
fuzzing found three differences from GNU `as` (the jump over long NOP padding,
`xchg %eax,%eax`, `R_X86_64_32` for 32-bit `lea`), fixed with regression cases. 14d's
`slopcc-run-test`, `slopcc-codegen-sources` (83 sources) and `slopcc-codegen-fuzz` (30
units, 19.4 million lines) run with an `AS` that compares slopas with GNU `as` on every
file: all the same. sloplibc and libc-test assembled by slopas give GNU ld executables
identical to the GNU `as` ones; slopld (14h branch) links the same objects, the results
are identical to its GNU `as` links and pass the ELF audit. Fourteen mutants (REX bits,
ModRM special cases, imm8 selection, relaxation, addends, binding, alignment fill) all
fail `slopas-test` after four new cases. `-fanalyzer` is clean on the slopas sources.
After that merge, one suite at a time on the merged head: `slopas-test` PASS (674
checks), `slopas-fuzz` PASS (10,000 programs the same as GNU `as`; 12,000 UBSan
inputs), `slopcc-test` PASS (340 checks, 80 case files), `slopcc-parse` PASS (302 runs
of 270 sources with the slopas sources, 61,424 declaration types equal to GCC's),
`slopcc-sema` PASS (302 runs, 6,615 items of the sources and 321 of the cases equal to
GCC's, 190 wrong and 29 valid programs), `decisions-check` PASS.
Review round of 2026-12-12 (independent review, P1-1..P1-6, P2-1..P2-9, P3-1..P3-11):
every finding was reproduced and fixed test-first, or recorded as a choice awaiting the
owners; the final 14c head `edd17e5d` was merged in. Fixed among others: memory and time
that grew with the number of strings or sections, relaxation that refused a valid
chain of 21,000 jumps (now evaluating only the items that can change), the 511-byte
operand limit (operands may now be as long as a line), unlocated size errors after
relaxation, empty data before alignment padding (a difference from GNU `as` found by a
new random relaxation comparison), octal escapes with the digit 8 or 9 (refused), and a
CI analyzer finding in the jump writer. Every row of the table is checked against GNU
`as` (`rows.txt`, 2,443 forms with bytes and property-note bits); all 366 forms of
14e's floating-point code were already in the table and are an object case; 14e's
run-test corpus (16 assemblies) and six fuzz units (5.4 million lines) through a
comparing `AS` gave objects equal to GNU `as`'s. Every mutant of the review and 26 of
this round's own fail `slopas-test` (one review mutant is equivalent). On head
`d0468436`, one suite at a time: `slopas-test` PASS (5,988 checks), `slopas-diff` PASS
(515 inputs, 481,296 instructions, 8,091,309 bytes, all the same), `slopas-fuzz` PASS
(10,000 programs the same as GNU `as`, 418 of 418 rows; 12,000 UBSan inputs),
`slopcc-test` PASS (340 checks), `slopcc-parse` PASS (303 runs of 271 sources, 61,796
declaration types equal to GCC's), `slopcc-sema` PASS (303 runs, 6,720 items of the
sources and 446 of the cases equal to GCC's), the analyzer clean on the 11 slopas
sources and `as-fuzz.c`.
Merge with `main` through 14c (2026-12-13, 14c at `76338e85`, which carries `main` at
`4ab90c05`): conflicts in the `Makefile` audit and check lists, the decisions index and
STATUS, resolved by keeping both sides. `slopas-diff` then refused 8 of 539 inputs: GCC
writes `rep bsfq` (the `tzcnt` encoding) for `__builtin_ctz` in the new
`sloplibc/src/malloc.c`; slopas now accepts `rep bsf` with GNU's bytes (cases first).
No other new instruction or directive. On `25981d4e`, one suite at a time:
`slopas-test` PASS (6,004 checks), `slopas-diff` PASS (539 inputs, 515,547
instructions, 8,263,402 bytes, all the same), `slopas-fuzz` PASS (10,000 programs the
same as GNU `as`; 12,000 UBSan inputs), `slopcc-test` PASS (340 checks), `slopcc-parse`
PASS (317 runs of 280 sources, 63,900 declaration types equal to GCC's), `slopcc-sema`
PASS (317 runs, 6,946 items of the sources and 446 of the cases equal to GCC's, 194
wrong and 29 valid programs), `decisions-check` PASS; the analyzer clean on
`slopcc/asinsn.c`.
Against the later branches (2026-12-13): every assembly of the 14i branch's run-test
corpus and real sources and of the 14k branch's UBSan cases and instrumented sources
(1,051 files, 7.2 million lines) through slopas, refused lines blanked, then compared
with GNU `as`: all the same. Refused: `fnstsw` (now accepted with a memory operand and
`%ax`, cases first), and two questions for the owners, decided since: lines over 65,536
bytes (`longnames`, A) and 32-bit address registers (`leal 1(%ecx), %eax`, B). On `c3c7f298`:
`slopas-test` PASS (6,034 checks), `slopas-diff` PASS (539 inputs; with 14i's run-test
corpus 567 inputs, 565 the same, the two others A and B), `slopas-fuzz` PASS (10,000
programs, 420 of 420 rows; 12,000 UBSan inputs); the analyzer clean on
`slopcc/asinsn.c` and `slopcc/astab.c`.
The owners decided on 2026-12-13: slopas accepts lines of any length up to its input
limit (no line limit; D-142 choice 22), and 32-bit address registers stay refused in
slopas while slopcc refuses them in `__asm__`. Cases first (`064f9307`), then the change
(`f5bca6d2`: the line and operand buffers take the longest line of the input); the fuzz
generator now makes long names and lines (`2b79f02f`). A 16 MiB line of any kind takes
at most 0.43 s, a 64 MiB one-line input peaks at about 400 MiB. On `2b79f02f`:
`slopas-test` PASS (6,090 checks), `slopas-diff` PASS (539 inputs; with 14i's run-test
corpus 567 inputs, 566 the same: `longnames` now equal, `asm.c.in` still refused on
`leal 1(%ecx), %eax` until the compiler's change), `slopas-fuzz` PASS (10,000 programs,
289 with a name and 323 with a line over 65,535 bytes; 12,000 UBSan inputs); the
analyzer clean on `slopcc/asparse.c` and `slopcc/asopnd.c`.
The maintainer's review of `c3619285` (2026-12-13), cases first each time: a section's
name used as a symbol or a label (`jmp .text`, `.quad .foo` before `.section .foo`,
`.text:`) is now refused after the last line, at its first use (D-142 choice 25, the
fix the maintainer asked for; a name that never names a section stays an undefined
symbol; no input of `slopas-diff`, `.S` file or captured 14i/14k assembly uses one);
an undefined `.weak` symbol that nothing refers to is no longer written, as in GNU
`as` (`obj/weak-unused.s`; the fuzz generator now makes such names). On `3afb2191`:
`slopas-test` PASS (6,106 checks), `slopas-diff` PASS (539 inputs, all the same),
`slopas-fuzz` PASS (10,000 programs the same as GNU, 420 of 420 rows; 12,000 UBSan
inputs); the analyzer clean on `slopcc/assym.c`, `slopcc/asparse.c` and
`slopcc/asobj.c`.
Thread features (2026-12-19, D-200; D-142 choices 26-41 await the owners): after the
merge with `main` that brought threads, `slopas-diff` refused 37 of 616 inputs. slopas
now accepts `%fs:`, `lock`, `cmpxchg`, `xadd`, `@tpoff`, `@gottpoff`, `@dtpoff` (in
`.quad`), `.tdata`/`.tbss` with the flag `T`, `.pushsection`/`.popsection` and the number
suffix `L`, as GCC's output and sloplibc's `.S` files use them, and writes `STT_TLS`
symbols and the TLS relocations as GNU `as` does (427 table rows). `sigreturn.S` and
`thread-start.S` joined `slopas-diff`. One suite at a time: `slopas-test` PASS (6,862 checks, also against GNU
`as`), `slopas-diff` PASS (618 inputs, 595,644 instructions, 8,667,031 bytes, all the
same; 619 inputs and 599,851 instructions after the merge of 14c at `0a2ea394`),
`slopas-fuzz` PASS (10,000 programs the same as GNU `as`, 424 of 424 rows, 17 of 17
forms; 12,000 UBSan inputs), `decisions-check` and `object-deps-test` PASS.
slopld links thread-local objects since `079f02a5` (14h), whose `slopcc/elf.h` this branch now carries.
An independent review then found wrong objects written without a message, all fixed with
regression cases: a reference to a numeric label or `.` in a mergeable section (every
`%rip`-relative one, and any with an addend) and one through a `.L` alias of an undefined
symbol had a relocation without a symbol, so the linked address was wrong. The object
writer now refuses any relocation whose symbol is not written. Also fixed: which `.L`
symbols are written and in what order, the type and size of `.set` aliases, and
`_GLOBAL_OFFSET_TABLE_` named in the input, which is refused where GNU `as` writes `GOTPC`
relocations (choice 35). After the merge of 14c at `8f817d1e`: `slopas-test` PASS (6,468
checks, 6,962 with GNU `as`), `slopas-diff` PASS (619 inputs, 601,053 instructions,
8,698,203 bytes, all the same), `slopas-fuzz` PASS (10,000 programs the same as GNU `as`;
12,000 UBSan inputs), `decisions-check` and `object-deps-test` PASS, the analyzer clean on
the 8 changed slopas sources.
A second review round then compared random inputs of names, sections, aliases and
directives with GNU `as`. Matched now: the fill at the end of a mergeable section, the
symbol order after `=` and `.size`, `PC32` for a call to a label made global later, a
jump through a global alias of a weak label, a comment after a register operand. Refused now: defining `_GLOBAL_OFFSET_TABLE_`,
constants used before their value where GNU `as` writes relocations, `.size`, `.weak` and
types other than `@object` on common symbols, a second, different visibility, the `.size`
of an unwritten `.L` symbol that GNU `as` refuses, `#NO_APP` as the first line (choices
35-40). No source or compiler output uses any of the refused forms.
Results: `slopas-test` PASS (6,600 checks, 7,142 with GNU `as`), `slopas-diff` PASS (619
inputs, 601,446 instructions, 8,701,211 bytes, all the same), `slopas-fuzz` PASS (10,000
programs the same as GNU `as`; 12,000 UBSan inputs), `decisions-check` and
`object-deps-test` PASS, the analyzer clean on the changed sources; 7,466 files and
15,800 directive programs of the reviewer's generators (and wider copies of them): no
object different from GNU `as`'s and none accepted that GNU `as` refuses.
After the merge of 14c at `1ff66870` (assembly input for `slopcc -E`, D-214) `slopas-diff`
takes all four `.S` files of sloplibc from `slopcc -E`: PASS (619 inputs, 602,125
instructions, 8,704,557 bytes, all the same).
Also PASS there: `slopas-test` (6,600 checks), `slopas-fuzz` (2,000 programs), `slopcc-test`
(422), `slopcc-diff` (359 runs of 319 sources), `slopcc-sema-test` (812),
`slopcc-sema-fuzz`, `object-deps-test` and `decisions-check`.
After the merge of 14c at `ac94fe12`, which brought `main` at `76f6967a`: `slopcc-diff`
(362 runs of 321 sources, 3,617,768 tokens), `slopcc-test` (422 checks), `slopas-test`
(6,600), `object-deps-test` and `decisions-check` PASS.
The maintainer's review of 2026-12-19 found that an assignment to `.` (`. = .+8`, `.set .,8`,
`.equ .,8`) wrote no padding, without a message. It is refused now with a located error
(D-142 choice 41); reading `.` is unchanged. `slopas-test` PASS (6,612 checks, 7,158 with
GNU `as`), `slopas-diff` PASS (622 inputs, 611,945 instructions, 8,769,595 bytes, all the
same), `slopas-fuzz` PASS (10,000 programs the same as GNU `as`; 12,000 UBSan inputs).
After the merge of 14c at `1fd09fcb` (`volatile` objects in the atomic builtins):
`slopcc-sema` (362 runs of 321 sources without diagnostics, 8,297 items of the sources and
479 of the cases equal to GCC's, 235 wrong programs rejected by both), `slopcc-sema-test`
(836 checks), `slopcc-test` (422), `slopas-test` (6,612), `slopas-diff` (622 inputs,
611,964 instructions, 8,769,758 bytes, all the same), `object-deps-test` and
`decisions-check` PASS.
After the merge of `main` at `3b1759ac` (2026-12-20), which brought 14d's code generator:
`slopas-diff` PASS (659 inputs, among them 19 assemblies of `slopcc -S` from the run-test
corpus; 699,688 instructions, 9,256,186 bytes, all the same), `slopas-test` (6,612 checks),
`slopas-fuzz` (10,000 programs the same as GNU `as`; 12,000 UBSan inputs), `slopcc-test`
(422), `slopcc-sema` (371 runs of 330 sources, 8,698 items of the sources and 479 of the
cases equal to GCC's), `slopcc-codegen-test` (645 checks), `slopcc-codegen-sources` (371
runs: 99 compiled, 147,313 lines, 272 refused, 0 failed), `object-deps-test` (702 files)
and `decisions-check` PASS. Not run on that merge: `slopcc-diff`, `slopcc-run-test`,
`slopcc-codegen-fuzz` and the parser and analysis fuzzers; CI runs them.
After the merge of `main` at `69735db1` (2026-12-20), which brought 14e's floating point:
`slopas-diff` PASS (670 inputs, among them 26 assemblies of `slopcc -S`, with the
floating-point programs; 736,684 instructions, 9,455,643 bytes, all the same),
`slopas-test` (6,612 checks), `slopas-fuzz` (10,000 programs the same as GNU `as`; 12,000
UBSan inputs), `slopcc-test` (422), `slopcc-sema` (373 runs of 332 sources, 8,820 items of
the sources and 479 of the cases equal to GCC's), `slopcc-codegen-test` (561 checks),
`slopcc-codegen-sources` (373 runs: 102 compiled, 154,458 lines, 271 refused, 0 failed),
`slopcc-run-test` (22 programs, 352 checks), `slopcc-float-consts` (100 units, about 112,000 values),
`slopcc-codegen-fuzz` (10,000 programs, seed 14), `object-deps-test` (706 files) and
`decisions-check` PASS. Not run on that merge: `slopcc-diff` and the preprocessor, parser
and analysis fuzzers; CI runs them.
Not run: `make check`, `make analyze`, `repro-check`, `make run-tests`; libc-test does
not run in the emulated container for any build; CI runs them.
**Stage 8 #14 part 8 (slopcc 14h, D-141, [docs/slopcc/README.md](slopcc/README.md) §12):** the
static linker `slopld` and the archiver `sloparc` on branch `stage8-14h-slopld` (stacked
on the 14c branch, merged at `ca5c8dc7` and, in the fix round, at `037f1b1d`). `slopld [-static] [--wrap=S]... [-Map=FILE] -o
OUT INPUT...` links ELF64 x86-64 objects and archives into a static `ET_EXEC` (three
page-aligned LOAD segments R/RX/RW, `PT_GNU_STACK` RW, no `PT_INTERP` or dynamic
section), with the five relocation types the build uses and overflow checks, GNU ld's
archive rule, weak and common symbols, `--wrap`, and the link map the ELF audit reads;
`sloparc rcs ARCHIVE OBJECT...` writes a System V / GNU archive with index and long-name
table, byte-identical to `ar rcsD`. Scope from a survey of the build's 68 links and 6
archives; everything else is refused by name. Twenty-two choices awaited the owners
(D-141, README §8; 35 after the fix round below). Local evidence, 2026-12-12, in the `slopinux-dev:latest` container:
`slopld-test` PASS (562 checks on `slopld` and `slopld-ubsan`: 71 hand-written cases with
exact expected results, 384 relocations checked against the psABI model, 135
malformed-object, 36 malformed-archive, 53 command-line, 13 file and 9 limit cases);
`slopld-diff` PASS (68 real links by GNU ld and slopld, both audited; slopld 265,727
relocations exact, 16,799,846 bytes compared; 25 of 26 program runs identical, the
GNU-linked `slophello` does not start under Rosetta); `sloparc-test` PASS (123 checks:
the build's 6 archives, 268 members, identical to `ar rcsD`; 5 hand-made archives read by
`ar t`, `nm -s`, GNU ld and slopld; determinism; 23 diagnostics); `slopld-fuzz` PASS
(12,000 inputs through the UBSan builds: 10,800 links, 3,009 accepted, 3,693 archives,
2,964 accepted, 0 failures; 400 accepted links checked against the relocation model,
`readelf` and the ELF audit). The fuzz run found that a name with a new-line went raw
into a diagnostic (fixed: control bytes are written as `\xNN`; regression case).
`-fanalyzer` with the project's flags is clean on the 14 new C files; `slopcc-parse` and
`slopcc-sema` (which take the new sources) PASS. Twenty-three deliberate mutants (relocation arithmetic and range checks, bounds checks,
archive lookup and rescan, segment and stack flags, alignment, the weak, strong and
common rules, the archive index, diagnostic escaping; docs/slopcc/README.md §12) were
each run against the suites: 22 caught (all by `slopld-test` or `sloparc-test`; three of
the five also run through `slopld-fuzz` by it, the rescan mutant also by
`slopld-diff`), one equivalent. Not run: `make check`,
`make analyze`, `repro-check`, `make run-tests`; CI runs them.
*Fix round (2026-12-12, PR #186, after an independent review):* each fix with a test
committed first and seen to fail. (1) A size-0 common symbol with an otherwise empty
`.bss` was written as undefined (the audit then failed), and an empty output section
holding a symbol got no header or an offset past the file; both fixed (before: 2 of 564
checks failed). (2) An output or map naming an input, or the map naming the output (by
name or as another name of the same file), overwrote it; now refused before anything
is written (before: 41 of 503). (3) sloparc left symbols with bindings other than
local, global and weak out of its index (GNU ar indexes binding 10); now refused by name
(before: 4 of 126). (4) A common symbol did not link an archive member that defines it,
unlike GNU ld 2.47; slopld now follows GNU ld's observed rule, case by case against GNU
ld (before: 5 of 522). (5) Archive rescans scanned the whole index each pass (a
2,000-member chain with 2,000,000 unwanted entries: 14.9 s); now only the entries that
can link a member are examined, with the same selection (0.1 s; the new 30,000-member
bound test took over 60 s per link before). (6) Control bytes in usage messages are
escaped; a diagnostic cut at 1023 bytes says so; a stack note with flags other than
executable is refused naming them; a failed removal of a partly written output is
reported. The first round's claim that its 23rd mutant was equivalent was wrong (an
object with binding 10 tells it apart); after fix 3 it is. The 10 mutants that survived
the review each have a killing case or are shown equivalent (M23, after fix 3); 4 of 8 mutants of the new rescan code survived all three
suites until three cases pinned the link order (2 equivalent). Not atomic writes and
13 more choices are recorded in D-141 (items 21, 23 to 35). Evidence, dev container,
code at `b19206b1` plus documentation: `slopld-test` PASS (621 checks: 84 cases, 403
relocations against the model, 141 malformed-object, 37 malformed-archive, 54
command-line, 27 file, 10 limit cases); `sloparc-test` PASS (133 checks, 28 diagnostic
and usage cases); `slopld-fuzz` PASS (10,800 links, 3,094 accepted; 3,726 archives, 3,004
accepted; 0 failures; 400 saved links, 8,219 relocations exact; the generator now makes
empty sections and size-0 commons and finds fix 1's bug when it is put back);
`slopld-diff` PASS (68 links, slopld 266,037 relocations exact, 16,827,405 bytes; 25 runs
identical, `slophello` not comparable under Rosetta); `slopcc-parse` and `slopcc-sema`
PASS (306 runs of 274 sources); `-fanalyzer` clean on the 15 C files of 14h;
`decisions-check` PASS. Not run: `make check`, `make analyze`, `repro-check`, `make
run-tests`; CI runs them.
CI run 49001093321 on `1334a39e` failed `slopld-test` in one case,
`archive-common-member-common` (GNU-linked run exit 48, slopld's 0). From the outputs'
bytes both linkers did the same: neither linked `def.o`, and `foo` is `main.o`'s 4-byte
common in both. The program exited with the low byte of `foo`'s address, and the
layouts differ (GNU ld 0x403030, slopld 0x402000), so the case was wrong, not slopld. The
local run never compared it: Rosetta does not start GNU ld's `.bss`-only layout, and the
runner printed a line and passed. Now the case exits with `foo`'s distance from a
`.bss` label (4; GNU ld's bytes give 4 as well). A GNU-linked run that cannot execute is
a counted `SKIP` naming the case, in `slopld-test` and `slopld-diff`. `slopld-test` also
compares, without running, the archive members and global symbols of GNU ld's link. A
mutant that links a member for a common definition fails it even while the run is
skipped. As root, the unreadable-input case is now a counted `SKIP` on both tools; that
is the 621/619 difference. Dev container: `slopld-test` PASS (621 checks, 404
relocations, 3 skipped: the GNU-linked runs of `bss-only`,
`archive-common-member-common` and `archive-common-weak-definition`, which only CI
compares); as root, the generated cases give 535 checks and 2 skipped (537 as uid 1000);
`slopld-diff` PASS (68 links, 25 runs identical, `slophello` a counted SKIP).
After the merge of the 14c branch at `edd17e5d` (`c23c8e74`), one suite at a time:
`slopld-test` PASS (621 checks, 404 relocations, the same 3 skipped); `sloparc-test`
PASS (133 checks); `slopld-diff` PASS (68 links, slopld 266,082 relocations exact,
16,850,903 bytes; GNU ld 115,689 exact, 150,393 by content; 25 runs identical,
`slophello` a counted SKIP); `slopld-fuzz` PASS (10,800 links, 3,094 accepted; 3,726
archives, 3,004 accepted; 0 failures; 400 saved links, 8,219 relocations exact);
`slopcc-parse` PASS (306 runs of 274 sources, 62,496 declaration types equal to GCC's);
`slopcc-sema` PASS (306 runs, 6,615 items of the sources and 446 of the cases equal to
GCC's); `decisions-check` PASS.
*Merge with `main` through 14c (2026-12-13, `b9f53971`; 14c at `76338e85`, carrying
`main` at `4ab90c05` through 14a and 14b):* conflicts in the `Makefile` check list, the
`repro-test.sh` "checks:" line (slopld's and sloparc's binaries kept next to main's new
ones; the `compare_pair` lines merged cleanly), the decisions index (main's rows to
D-139, then D-141), ROADMAP item 14 and STATUS, all resolved by keeping both sides.
The build now has 73 C links, five more than before: `malloc-test` in its four builds
and `sandbox-probe`; `libc-test` and `slopsh` (four builds each) link one more input.
`slopld-diff` linked all 73 like GNU ld (same members, input sections and symbols, every
relocation exact); no new relocation type, section or symbol kind was refused. The 28
audited programs linked by `rustc` (`spam`, `sloptls-*`, `malloc-scale-rust`, …) are
not compared: Rust links are out of scope for 14h (README §12, "Not done in 14h").
Dev container, one suite at a time: `slopld-test` PASS (621 checks, 464 relocations
against the model, the same 3 skipped); `sloparc-test` PASS (133 checks; the build's 6
archives, 284 members, identical to `ar rcsD`); `slopld-diff` PASS (73 links; slopld
277,860 relocations exact, 17,379,393 bytes; GNU ld 125,002 exact, 152,858 by content;
25 runs identical, `slophello` a counted SKIP); `slopld-fuzz` PASS (10,800 links, 3,090
accepted; 3,726 archives, 3,004 accepted; 0 failures; 400 saved links, 8,219
relocations exact; a first run was killed by the container with status 137 after the
fuzz phase, while other containers ran; the check alone and a full rerun passed);
`slopcc-parse` PASS (320 runs of 283 sources, 64,603 declaration types equal to GCC's);
`slopcc-sema` PASS (320 runs, 6,841 items of the sources and 446 of the cases equal to
GCC's); `decisions-check` PASS. No C file changed, so no analyzer run.
*Issue #224 fix (2026-12-17, PR #186 review follow-up):* a common symbol that replaced
a weak undefined symbol in a later member of the same archive started another pass in
slopld and linked an earlier archive member that defines the symbol strongly, though
GNU ld starts another pass only when linking a member adds a symbol to its undefs
list. `ld_add_symbols()` now records that condition for each object
(`ld->undefs_grown`, `ldsym.c`) and `ld_scan_next()` starts a queued pass only after
`ld_scan_rescan()`; README §12 and D-141 item 10 state the GNU ld rule. Five regression
cases in `tests/slopcc/ld/symbols.cases` (`archive-common-after-weak`, `-reversed`,
`-no-ref`, `-strong-undef`, `-new-common`) run with `--- run`, so the GNU ld member and
symbol comparison covers them; the main case exited 7 with the old code and 0 with GNU
ld. Evidence, 2026-12-17, this worktree: `slopld-test` PASS (626 checks, 0 skipped; 89
cases, 479 relocations); `sloparc-test` PASS (133 checks);
`slopld-fuzz` PASS (12,000 inputs: 10,800 links, 3,070 accepted, 400 saved; 3,770
archives, 3,033 accepted; 8,895 relocations exact, 462,176 bytes); `slopld-diff` PASS
(73 links, 26 runs identical; slopld 277,869 relocations exact, 17,381,360 bytes; GNU
ld 125,011 exact, 152,858 by content); `decisions-check` PASS; `-fanalyzer` clean on
the three changed C files.
*Thread-local storage (2026-12-19, D-200, D-141 items 36 to 42, Claude Opus 5.5):* after the
merge with `main`, sloplibc uses thread-local storage and slopld refused 73 of the 74 C
links. It now links `.tdata*` and `.tbss*` into a `PT_TLS` segment in the layout
`sloplibc/src/static-tls.c` expects, applies `R_X86_64_TPOFF32` and rewrites
`R_X86_64_GOTTPOFF` (`mov`, `add`) to local-exec; every other thread-local relocation is
refused by name (README §12, "Thread-local storage"). sloparc needed no change. Tests
that asserted the old refusal now assert the new rules: the case `tls` became
`tls-other-section`, `reloc-unsupported` uses `R_X86_64_DTPOFF32`, and the generated
cases `tls`, `sym-tls` and `sym-tls-local` changed. CI's "not in the link corpus" lines
only followed from the refused links. "building the audited binaries failed" was a race:
`slopld-diff` built the audited binaries in a nested make beside the outer `make -j`;
the ELF-audit stamps are now its prerequisites in the `Makefile`, and the test fails if
one is missing. Evidence, dev container (Rosetta): `slopld-test` PASS (818 checks, 3
skipped: GNU-linked programs Rosetta cannot start; 113 cases, 1,583 relocations);
`slopld-diff` PASS (75 links, 74 with a `PT_TLS`, 26 runs identical; slopld 316,146
relocations exact, 18,757,008 bytes; GNU ld 159,443 exact, 156,703 by content);
`slopld-fuzz` PASS (12,000 inputs, 3,074 links and 3,050 archives accepted, 0 failures;
400 saved links, 8,597 relocations exact); `sloparc-test` PASS (133 checks; 6 archives,
328 members); `object-deps-test` (685 files) and `decisions-check` PASS; `-fanalyzer`
clean on `slopcc/ld*.c`. Not run locally: `make check`, `make run-tests`. These numbers
are from the tree after merging 14c at `0a2ea394` (`bc689d2c`; conflicts only in STATUS
and the slopcc decisions, both sides kept), which adds one link, `slopbox-find-race-test`;
no linker change was needed.
*Fix round after the independent review (2026-12-19, Claude Opus 5.5):* `sloparc-test` had
the same race: its nested make could build four of the six archives beside the outer one.
All six are now prerequisites and the test fails by name if one is not, or is not built.
The other nested makes of `tests/slopcc` only list commands (`-pq`, `-n -B`) and change no
file. slopld refuses `R_X86_64_GOTTPOFF` outside code, as GNU ld does (it rewrote data
bytes before); `MIN_LINKS` is 75; D-141 item 42 and README §12 name the three situations
with empty thread-local sections in which GNU ld's output differs, each pinned by a case.
Dev container: `slopld-test` PASS (826 checks, 3 skipped; 117 cases, 1,586 relocations; as
root 824 checks, 5 skipped); `sloparc-test` PASS (133 checks); `slopld-fuzz` PASS (12,000
inputs, 3,014 links and 3,047 archives accepted, 0 failures; 400 saved links, 8,384
relocations exact); `slopld-diff` PASS (75 links, 74 with a `PT_TLS`, 26 runs identical;
slopld 316,153 relocations exact, 18,757,938 bytes); `decisions-check` and
`object-deps-test` PASS; `-fanalyzer` clean on `ldreloc.c`.
*Merge of 14c with assembly input (2026-12-19, `3ca2b7e4` and `723c03d6`; 14c at
`1ff66870`, then `4684e28b`; Claude Opus 5.5):* the only conflict, twice, was the slopcc
row of the component table; it keeps this branch's text with 14c's `.S` note and has the
table's eight columns again. No linker change was needed. Owner decision of 2026-12-19:
`tests/slopcc/linkmap.py` reads the entries of GNU ld's map for members linked for
`-u SYMBOL` (the symbol alone, no referring file), on which it stopped before; `slopld-test`
checks it on a real map. slopld itself refuses `-u`. The other 813 maps of the build tree
read as before. `MIN_RUNS` of `slopcc-diff` is 362. Dev container, one suite at a time:
`slopld-test` PASS (833 checks, 3 skipped; 117 cases, 1,586 relocations; as root 831
checks, 5 skipped); `sloparc-test` PASS (133); `slopld-diff` PASS (75 links, 74 with a
`PT_TLS`, 26 runs identical; slopld 316,253 relocations exact, 18,767,711 bytes; GNU ld
159,495 exact, 156,758 by content); `slopld-fuzz` PASS (12,000 inputs, 3,014 links and
3,047 archives accepted, 0 failures; 400 saved links, 8,384 relocations exact);
`slopcc-test` PASS (422); `slopcc-diff` PASS (362 runs of 322 sources, 3,574,779 tokens, 4
objects); `slopcc-parse` PASS (362 runs, 75,596 declaration types); `slopcc-sema-test`
PASS (812); `slopcc-sema` PASS (362 runs, 8,071 items of the sources and 478 of the
cases); `slopcc-sema-fuzz` PASS (12,000 inputs, 2,000 programs checked by GCC);
`decisions-check` and `object-deps-test` (685 files) PASS.
*Merge of 14c with `main` at `76f6967a` (2026-12-19, `c35a3f5a`; 14c at `ac94fe12`; Claude
Opus 5.5):* conflicts in the slopcc row and the README's run counts, this branch's kept. The
assembly-input decision is now D-214. `main` adds one link, `login-tty-survivor`, and links
`libc-test` with `--wrap=free`; no linker change was needed. `MIN_LINKS` is 76, `MIN_RUNS`
365. Dev container: `slopld-diff` PASS (76 links, 75 with a `PT_TLS`, 26 runs identical;
slopld 321,003 relocations exact, 18,934,786 bytes; GNU ld 163,105 exact, 157,898 by
content); `slopld-test` PASS (833 checks, 3 skipped); `slopcc-test` PASS (422);
`slopcc-diff` PASS (365 runs of 324 sources, 3,609,530 tokens, 4 objects);
`decisions-check` and `object-deps-test` (690 files) PASS.
*Maintainer's review fix (2026-12-19, Claude Opus 5.5):* slopld accepted `_start` as a
label one byte past the last one of the executable segment (`.space 4096` before it: entry
0x402000, segment 0x401000 to 0x401fff). The entry address must now lie in the segment
(D-141 item 43; GNU ld accepts such links). 15 new cases; five of them failed before the
fix. `slopld-fuzz` now also puts `_start` at the end of `.text` and finds the old linker's
fault. 14c at `1fd09fcb` is merged (`763e5b08`, no conflict). Dev container, one suite at a
time: `slopld-test` PASS (848 checks, 3 skipped; 132 cases; as root 846 checks, 5
skipped); `slopld-fuzz` PASS (12,000 inputs, 3,021 links and 2,992 archives accepted, 0
failures; 400 saved links, 7,960 relocations exact); `slopld-diff` PASS (76 links, 75 with
a `PT_TLS`, 26 runs identical; slopld 321,032 relocations exact, 18,936,052 bytes);
`slopcc-sema-test` PASS (836); `slopcc-sema` PASS (365 runs of 324 sources, 8,167 items of
the sources and 479 of the cases); `decisions-check` and `object-deps-test` (690 files)
PASS.
*Merge of `main` with 14a to 14d (2026-12-20, `19ea3acf`; `main` at `3b1759ac`; Claude
Opus 5.5):* conflicts in the `Makefile` (suite rules and the `check` list), `MIN_RUNS`,
the decisions index and entries (D-140, then D-141), ROADMAP item 14, TESTING, the slopcc
README (§10, then §12) and STATUS, all resolved by keeping both sides; no linker or code
generator source changed. `MIN_RUNS` is 374 (from 365), `MIN_LINKS` stays 76. `slopcc`
still has no `-c` and does not call `slopld`. Dev container, one suite at a time:
`slopcc-test` PASS (422 checks); `slopcc-sema` PASS (374 runs of 333 sources, 8,569 items
of the sources and 479 of the cases); `slopcc-codegen-test` PASS (645 checks);
`slopcc-codegen-sources` PASS (374 runs: 98 compiled, 276 refused, 0 failed);
`slopld-test` PASS (848 checks, 3 skipped); `slopld-diff` PASS (76 links, 26 runs
identical; slopld 329,687 relocations exact, 19,286,396 bytes); `slopld-fuzz` PASS (12,000
inputs, 3,021 links and 2,992 archives accepted, 0 failures; 400 saved links, 7,960
relocations exact); `sloparc-test` PASS (133 checks); `decisions-check` and
`object-deps-test` (708 files) PASS. Not run: `slopcc-run-test`, `slopcc-codegen-fuzz`,
`slopcc-diff` and the other suites; CI runs them.
*Merge of `main` with 14e (2026-12-20, `908c66be`; `main` at `69735db1`; Claude Opus
5.5):* the same eight files conflicted and were resolved the same way (D-141, then D-143;
README §12, then §13); no linker or code generator source changed. `MIN_RUNS` is 376,
`MIN_LINKS` stays 76. Dev container, one suite at a time: `slopcc-test` PASS (422 checks);
`slopcc-sema` PASS (376 runs of 335 sources, 8,691 items of the sources and 479 of the
cases); `slopcc-float-consts` PASS (100 units, about 112,000 values); `slopcc-run-test` PASS (22
programs, 352 checks); `slopcc-codegen-test` PASS (561 checks); `slopcc-codegen-sources`
PASS (376 runs: 101 compiled, 275 refused, 0 failed); `slopld-test` PASS (848 checks, 3
skipped); `slopld-diff` PASS (76 links, 26 runs identical; slopld 332,446 relocations
exact, 19,439,700 bytes); `slopld-fuzz` PASS (12,000 inputs, 3,021 links and 2,992 archives
accepted, 0 failures; 400 saved links, 7,960 relocations exact); `sloparc-test` PASS (133 checks); `decisions-check` and `object-deps-test` (712 files)
PASS. Not run: `slopcc-codegen-fuzz`, `slopcc-diff` and the other suites; CI runs them.
*Merge of `main` with 14g (2026-12-20, `c3f1a5f2`; `main` at `08d0a4d1`; Claude Opus 5.5):*
conflicts in the eight files of before, `README.md` and `repro-test.sh` (both tools' object
lists, rules, suites and comparisons kept); README §11 is the assembler's text, then §12.
Both branches had added `slopcc/elf.h`, byte for byte the same file. No source of a tool
changed. `MIN_RUNS` is 388, `MIN_LINKS` 79 (the three `slopas` binaries). slopcc's usage
messages still say that `slopas` (`-c`) and `slopas` and `slopld` (no mode given) "do not exist
yet"; they exist, but slopcc does not run them before 14i, which rewrites the text. Dev
container, one suite at a time: `slopcc-test` PASS (422 checks); `slopcc-sema` PASS (388 runs of 347 sources, 9,265 items
of the sources and 479 of the cases);
`slopcc-codegen-test` PASS (561 checks); `slopcc-codegen-sources` PASS (388 runs: 102
compiled, 286 refused, 0 failed); `slopas-test` PASS (6,612 checks); `slopas-diff` PASS
(699 inputs: 669 `gcc -S` runs, the 4 `.S` files and 26 assemblies of `slopcc -S`, all
the same; 770,860 instructions, 9,629,177 bytes);
`slopld-test` PASS (848 checks, 3 skipped); `slopld-diff` PASS (79 links, 26 runs
identical; slopld 346,172 relocations exact, 19,947,370 bytes); `slopld-fuzz` PASS
(12,000 inputs, 3,021 links and 2,992 archives accepted, 0 failures; 400 saved links, 7,960
relocations exact);
`sloparc-test` PASS (133 checks); `decisions-check` and `object-deps-test` (735 files)
PASS. Not run: `slopas-fuzz`, `slopcc-run-test`, `slopcc-float-consts`,
`slopcc-codegen-fuzz`, `slopcc-diff` and the other suites; CI runs them.


**Stage 8 #14 part 9 (slopcc 14i, D-145, [docs/slopcc/README.md](slopcc/README.md) §15):**
sloplibc and libc-test built by slopcc, slopas, sloparc and slopld alone, on branch
`stage8-14i-slopcc-libc` (from the 14f branch `256f9bc1`, with the 14g branch
`0f16a2dc` and the 14h branch `d81556ce` merged, `fb31b547` and `eee1db01`; conflicts
only in the Makefile's lists, `repro-test.sh` and the docs, both sides kept, and in the
comment of `slopcc/elf.h`, the 14h side taken). `make slopcc-libc` builds `start.o`,
`libsloplibc.a`, `libsloplibc-debug.a`, `libc-test` and `libc-test-debug` in
`build/slop/`: `scripts/slopcc-build.py` runs `scripts/slopcc-libc.mk` with `env -i`
and a `PATH` of `mkdir` and the four tools only, every command make hands to a shell
recorded through `SHELL=scripts/slopcc-record.sh`, then holds each recorded command to
six fixed forms, hashes the sources and tools before and after, and replays the
commands itself into a fresh directory: every file below `build/slop/` must be
byte-identical to the replay's (the owners' rule, D-095 item 24 and batch 8 answer
292.a; what this guarantees and what it does not, D-145 choice 8). Later targets
re-verify the files against `build/slop/.built` (choice 10). A second, parallel build: the GCC build
and every existing target are unchanged (D-145 choice 1, awaiting the owners).
`slopcc-libc-test` runs `scripts/tests/libc-test.sh` (new `LIBC_TEST_SUITES`) on both
slopcc builds, `slopcc-libc-compare` compares every object, archive and program with
the GCC build, `run-test-libc-slopcc` and `run-test-libc-slopcc-debug` boot them in
QEMU (in `make run-tests`), and `slopcc-libc-repro` (`scripts/tests/slopcc-repro-test.sh`,
since `1fca3c53`; at first `repro-test.sh`) compares them across two clean build
directories.
Evidence, 2026-12-13, dev container (x86-64 under Rosetta on the arm64 Mac), one suite
at a time: after the 14g merge `slopas-test` 6,004 checks and `slopas-fuzz` PASS,
`slopas-diff` FAIL on 2 of 597 inputs (below; on the final branch 2 of 626); after the 14h merge `slopld-test` 621
checks, `sloparc-test` 133, `slopld-diff` 76 links and `slopld-fuzz` 12,000 inputs
PASS; first version of `slopcc-libc` PASS; `slopcc-libc-compare` PASS;
`decisions-check` PASS; two builds in different directories byte-identical. libc-test:
under Rosetta the GCC and the slopcc builds both crash (status 139); under
`qemu-x86_64` (image `slopinux-dev:qemu-user`) the slopcc builds fail exactly the GCC
builds' 7 qemu-user checks (four `access`, `finit_module`, `getrlimit`/`setrlimit`,
`close_range`) and no other, with byte-identical output in every run of
`libc-test.sh`, default and debug allocator. Not run locally: `make check`, `make
run-tests` (the two new QEMU suites were built, not booted), `repro-check`, the full
`analyze`; CI runs them. No C file changed, so no analyzer run. Bugs found in 14d–14h
by the build: none. When the branches met, `slopas-diff` began to fail on two run-test
inputs, `longnames` (a 70,008-byte line; slopas's limit is 65,536) and `asm` (`leal
1(%ecx), %eax` from an `__asm__` template; slopas refuses 32-bit addressing): open
design questions A and B of D-145 (decided by the owners on 2026-12-13, below).

*14i review round (2026-12-13, PR #212).* CI on `745bfbd4`: `make run-tests` PASS,
among them `slopcc-libc` and the QEMU boots of both slopcc builds (the debug build in
34 s of its 60 s limit); `make check` and `make check (root)` FAIL only on
`slopas-diff` (A, B), so CI has never run `slopcc-libc-test`, `slopcc-libc-compare` or
the host runs of `libc-test.sh` on the slopcc build. **14i is implemented and not yet
accepted** until a CI run reaches them. The review beat the first check 15 ways (a
foreign compiler run through `sh -c`, `env`, `make`, a `$(shell)`, a hidden record
line, a later overwrite, a stale stamp, …; table in README §15). Test commits first:
`tests/slopcc/slopcc_build_check_test.py` (36 small builds, every attempt of the
review among them; the first check let 16 attacks pass, 15 of the review's 19 and a
stale stamp, and refused an honest build with `as/ld/` in its paths) and `tests/slopcc/libc_compare_test.py` (13 cases; the first
compare missed 5). Then the check was rebuilt (`scripts/slopcc-build.py`,
`scripts/slopcc-libc.mk`, fixed forms read as shell words, hashes, replay with byte
comparison, manifest and `verify`, ELF audit outside; `scripts/slopcc-build.sh` and
`tests/slopcc/slopcc_build_check.py` removed) and the compare extended (contents of
named objects with relocation targets resolved, every slop-only local function and
read-only static accounted for, per-member index order, the equal count only when
equal, FAIL messages instead of tracebacks); D-145 choices 4, 5 and 7 revised and 8-12
added. Then 14f's review round (`032f1840`, constant-size copies up to 16 bytes as
loads and stores, D-144 choice 15) was merged (`1b39a2d8`; conflicts only in the
docs). Evidence after the merge, dev container, one suite at a time, slop build
rebuilt from scratch: `slopcc-build-check-test` PASS (36 cases; with each of 15 checks
of the driver disabled in turn, every mutant noticed), `slopcc-libc` PASS (320
recorded commands: 108 `mkdir`, 102 `slopcc -S`, 2 `slopcc -E -P`, 104 `slopas`, 2
`sloparc`, 2 `slopld`; 214 files replayed and identical; 43 forbidden names probed in
this container, none reachable; 24 s), `slopcc-libc-compare-test` PASS (13 cases),
`slopcc-libc-compare` PASS with the same numbers before and after the merge (104
objects, slopas and GNU `as` structurally equal on all; 454 global symbols, 1,486
undefined, 32 global objects, 99 named objects with the same contents, 130 block-scope
statics; 2 folded statics, 25 clones, 766 functions GCC inlined, 188 unused header
functions; 120 archive members and 794 index entries in the same order per member,
108 linked members and 790 global symbols), `slopas-diff` then FAIL on 2 of 626 (A, B; PASS since their decision, below),
`decisions-check` PASS. Debug-allocator libc-test under `qemu-x86_64`, one run each:
slopcc 71.9 s before the merge and 33.2 s after (GCC `-O0` 14.5 s / 14.4 s, GCC 6.7 s
/ 6.6 s; default builds slopcc 4.5 s, GCC `-O0` 2.6-2.7 s, GCC 2.0 s). The cause was a
`rep movsb` for each 8-byte word in `debug_poison_check` (D-145 O2), not the missing
optimisation the first version of this note blamed.
The round added C test fixtures; at `0f36abe8` they were named `*.c`, and CI's `make
check` (run 49067142670) failed in `analyze` on `tests/slopcc/buildcheck/a.c` (it needs
the test's `-DBC_VALUE`); `slopcc-diff`, `slopcc-parse` and `slopcc-codegen-sources`
would have failed next on all seven ("compiled by no audited binary"). Fixed by naming
them `NAME.c.in` and `s.S.in`, like the run-test corpus: the build-check test now
runs each case in a source tree of its own below `build/` (copies of the driver, the
recorder, the makefiles and the fixtures as `.c` and `.S`), the compare test copies its
fixtures to `.c` below `build/`. Then, dev container: the analyzer's compile line PASS
on every fixture (with the `-D` options its test uses: `a.c.in` with `-DBC_VALUE=3`,
`m1.c.in` plain and with each of its 8 `MUT_` macros), its discovery finds no `*.c`
in the fixture directories; `slopcc-build-check-test` PASS (36), `slopcc-libc-compare-test`
PASS (13), `slopcc-libc` PASS from scratch (214 files replayed), `slopcc-diff` PASS
(343 runs, 306 sources), `slopcc-parse` PASS (347 runs, 310 sources), `slopcc-sema`
PASS (347 runs), `slopcc-codegen-sources` PASS (347 runs).

*Asked from 14j (2026-12-13).* The `slopld` form of `scripts/slopcc-build.py` takes
zero or more `--wrap=NAME` (`NAME` a C identifier) between `-Map=FILE.map` and `-o`,
for links such as `slopsh-fault-test` (D-145 choice 4); tests first: 12 cases in
`slopcc-build-check-test` (a program linked with `--wrap=bc_get` that must exit with 42,
and eleven malformed spellings and positions that must fail; against the old driver the
good one failed and three failed with the wrong message), then the fix. And the slopcc
build's suites now come after every default-build suite (D-145 choice 13): in `make
run-tests` `run-test-libc-slopcc` and `-debug` move from 4th and 5th of 33 to 32nd and
33rd; in `make check` the slopcc part of `repro-check` (54th of 115) moves to a new
target `slopcc-libc-repro` (`scripts/tests/slopcc-repro-test.sh`), last after
`slopcc-libc`, `slopcc-libc-test`, `slopcc-libc-compare`, `slopcc-build-check-test` and
`slopcc-libc-compare-test`. Dev container: analyzer compile line PASS on the new
fixtures `w.c.in` and `wd.c.in`; `slopcc-build-check-test` PASS (48 cases, the wrapped
program exits with 42), `slopcc-libc` PASS (214 files replayed), `slopcc-libc-repro`
PASS (two clean builds byte-identical, 5 min), `make -n run-tests` from an empty
`BUILD` lists the new order. No shellcheck in the container.

*Questions A and B decided (owners, relayed 2026-12-13).* A: "slopas accepts lines of
any length up to its existing input size limit; there is no separate line limit"
(implemented on 14g, `f5bca6d2`). B: "in `__asm__`, slopcc refuses a register narrower
than 64 bits used as an address register, with a clear error; the run test uses a
64-bit operand; slopas gets no 32-bit addressing" (implemented on 14f, `3fa50a55`).
Merged here: `stage8-14f-slopcc-abi` at `ea13db1c` (`8bf65b36`) and
`stage8-14g-slopas` at `c3619285` (`b0c3c971`), no conflicts, no line of either side
lost. From a clean `build/`, one at a time, as `make check` reaches them (dev container,
`build/test` on a tmpfs): `slopas-diff` PASS (626 inputs, 626 objects the same),
`slopas-fuzz` PASS (12,000 inputs), `slopld-diff` first FAIL — it builds every
`.audit-*` target `make -pq` lists, and this branch's pattern rule
`$(BUILD)/.audit-slopb-%` (since the review round) was one, so the audit ran on
`build/slop/bin/%`; fixed with a static pattern rule over the two stamps (`9b89f0f7`),
then PASS (76 links, 25 runs; one GNU-linked run a counted SKIP under Rosetta) —,
`slopld-test` PASS (621), `sloparc-test` PASS (133), `slopld-fuzz` PASS (400 links),
`slopcc-libc` PASS (320 commands, 214 files, 43 names: unchanged), `slopcc-libc-test`
FAIL in `slopinux-dev:latest` as expected (Rosetta crashes every Slopinux binary) and,
in `slopinux-dev:qemu-user` through `qemu-x86_64` wrappers, the same output as the GCC
builds' (the same qemu-user failures only), `slopcc-libc-compare` PASS (every count
unchanged), `slopcc-build-check-test` PASS (48), `slopcc-libc-compare-test` PASS (13);
also `slopcc-diff` and `slopcc-codegen-sources` PASS after the stamp change.
`slopcc-libc-repro` is CI's. (Superseded by the CI run on `c71a9d34`, below.)

*CI on `c71a9d34` and the maintainer's review of it (2026-12-13).* CI run 49093300899
passed all three jobs: `slopas-diff: PASS`; `libc-test: PASS (slopcc, slopcc-debug)`;
`slopcc-libc-compare: PASS` (104 objects equal to GNU as's); `slopcc-libc-compare-test:
PASS (13 cases)`; `slopcc-libc-repro: PASS` (two clean builds of the slopcc build are
byte-identical). The root job's first attempt failed on the flaky 404 test that PR #222
fixes, outside 14i; the rerun passed; the job took 43 minutes. **14i is done on its
branch:** the plan row asks for libc-test passing, default and debug-allocator
builds, built by slopcc's tools alone, on the host and in QEMU, and that run showed
all of it (the host runs above, the QEMU boots in `make run-tests`); nothing of the
row is missing. The component slopcc stays UNIT-TESTED (14j-14n are open). The review
then asked for three changes, each with a regression test committed first:
(1) the comparison treated file-scope statics by name and size only and compared the
contents of data and read-only data only, so `static int x = 7;` against `static int
x;` passed; test `7d8bb0b6` (`bss`, `initialised`, `global-bss` in
`slopcc-libc-compare-test`; against the old comparison `bss` and `initialised` passed
wrongly, `global-bss` already failed through the defined symbol's section kind), fix
`b002531d` (file-scope statics as name → section kind and size; contents over both
sides' names with `.bss` as zero bytes without relocations; `static int bc_zero = 0;`
still compares equal). (2) the build check hashed every file of the tree but `build/`
and `.git`, ignored directories included, so a write into another agent's worktree
failed it; test `30b8b81b` (`ignored-write` failed wrongly; `source-changed`,
`read-outside`, `read-outside-changed` added, the last two because hashing fewer files
must not let a read outside them pass: against the old driver `read-outside` passed),
fix `bcda9582`: the maintainer's option "the source directories" (D-145 choice 4: no
git needed, so a tarball and a container without the main `.git` work; ignored files
the build reads are not left out), hashed and copied, the replay run from that copy so
that any read elsewhere fails. A first attempt that named the files read by the line
markers of `slopcc -E` missed a header with only macros, which leaves no marker; the
copy replaced it. (3) this paragraph's predecessor said `repro-test.sh` compares the
slopcc build (corrected above). Dev container, one at a time: `slopcc-libc-compare-test`
PASS (16), `slopcc-libc-compare` PASS with no new allowance (every count as before but
160 named objects with the same initial contents, 99 before: 61 `.bss` statics added),
`slopcc-build-check-test` PASS (52), `slopcc-libc` PASS (320 commands, 296 files hashed
below the source directories and copied, 214 replayed), `decisions-check` PASS; the
analyzer's compile line PASS on `m1.c.in` (plain and the three new `MUT_` macros) and
`r.c.in`. `run-test-images-test` does not exist on this branch (it comes with 14j), so
it was not run; the Makefile change was exercised by `make slopcc-libc`. Not run
locally: `make check`, `make run-tests`, `repro-check`, `slopcc-libc-repro`, the full
`analyze`; CI runs them. No assembly of the corpus (slopcc's 104 `.s` files of the
build, `start.S`, `syscall.S`) uses a section name as a symbol operand. After the review round 14g's review fixes were merged (`stage8-14g-slopas` at
`903ecfcc`, merge `3463ffda`, no conflicts, no line of either side lost): slopas refuses
a section's name used as a symbol or label (D-142 choice 25) and leaves out undefined
`.weak` symbols nothing refers to; then `slopas-test` PASS (6,106 checks), `slopas-diff`
PASS (626 of 626 objects the same), `slopcc-libc` PASS (320 commands, 214 files, every
file byte-identical to the build before the merge: none of the 104 `.s` files uses
`.weak` or a section name as a symbol), `slopcc-libc-compare` PASS (104 objects equal to
GNU as's, the same counts, 160 named objects), `slopcc-libc-compare-test` PASS (16),
`slopcc-build-check-test` PASS (52), `decisions-check` PASS.

**Stage 8 #14 part 10 (slopcc 14j, D-149, [docs/slopcc/README.md](slopcc/README.md) §17):**
every other C component and the components' C test programs (not all C test programs, as
this entry first said: D-149 choice 15) built by slopcc's tools, on branch
`stage8-14j-slopcc-components` (stacked on 14i, merged with 14i at `8abbcb82`, which
brings the owners' decisions of D-145's questions A and B and the maintainer-review
fixes of 14g and 14i).
Implemented, not accepted. 14i's driver is extended, not duplicated: `make slopcc-libc`
now builds slophello, slopbox, slopsh, slopinit, sloplog, slopcrypto, slopuser, slopnet,
slopgfx and the stage 6, parser and resolver test programs in `build/slop/` (34
programs and `libslopcrypto.a` more; their rules in `scripts/slopcc-libc.mk`, each
program's inputs passed as `SLOPB_LINK_<name>`), every command one of 14i's fixed forms
and every file reproduced by the replay; `slopsh-fault-test` is linked with 14i's
`--wrap` form (the GCC link's four symbols; D-149 open question B, resolved); the ELF
audits and the test-hook check of `slopuser`, `login` and `passwd` run outside the
restricted build (choice 7). `slopcc-libc-compare` compares every component with the GCC
build, GCC `-O2` effects allowed only by name (choice 8). The GCC build and every image
are unchanged. New: `make slopcc-components-test` (every component's host suite in
`build/slop-run/`; not in `make check`, choice 1), five QEMU suites in `make run-tests`
after every default-build suite, like 14i's two (choice 11, checked for all seven by
the new `run-tests-order-test`), `run-test-images-test`, the components in 14i's
`slopcc-libc-repro` (last in `make check`; `repro-check` is the default build's only,
choice 13). Evidence, 2026-12-13, dev container (Rosetta), one suite at a time, after
the merge of `a31fba92`: `slopcc-libc` from scratch PASS (849 commands: 296 `mkdir`, 255
`slopcc -S`, 2 `slopcc -E -P`, 257 `slopas`, 3 `sloparc`, 36 `slopld`; replay: all 589
files identical; 43 forbidden names probed, none on the build's `PATH`);
`slopcc-libc-compare` PASS (257 objects equal to GNU `as`'s; 3 archives; 34 programs,
32 of them components'); `slopcc-build-check-test` PASS (52 cases),
`slopcc-libc-compare-test` PASS (19), `run-test-images-test` PASS (45),
`run-tests-order-test` PASS (all seven slopcc suites after the default build's); `make
-n run-tests` from an empty build directory shows the boots in that order. After the
merge of `c71a9d34`, one at a time with `build/test` on a tmpfs: `decisions-check`,
`slopas-diff` (626 of 626), `slopld-diff` (76 links), `slopcc-libc` from scratch (the
same 849 commands and 589 files), `slopcc-libc-compare` (the same counts),
`slopcc-build-check-test` (52), `slopcc-libc-compare-test` (19), `run-tests-order-test`
and `run-test-images-test` PASS. The merge gave the three account tools' audit stamps
two recipes (14i's static audit rule and 14j's account rule; make warned "overriding
recipe"); fixed by leaving them out of the general rule, and `run-test-images-test` now
fails on any make warning and on an `.audit-*` stamp with `%` (it fails on the tree
before that fix with the six warnings, and on 14i's tree before its static-rule fix
with the `%` stamp; it passes on the head). On the
slopcc build every host suite gives the GCC build's result except `slopsh-test` (three
small-stack tests, open question A; the five `slopsh-fault-test` tests pass) and
`slopcrypto-test` (the constant-time branch audit, choice 4: 128-bit shift expansion,
no inlining, `?:` as branches; no branch on a secret found); `journal-fuzz` passes
since D-144 choice 15 (`journal-fuzz-debug` 38 s of 90 s); the parser and resolver fuzz
tests count different rejected inputs in the two builds (both PASS): their input
generators call `next_random()` twice in one expression whose evaluation order C leaves
unspecified (`tests/slopnet/parser-test.c` line 619, `tests/sloplibc/resolv-test.c`
line 478; a defect of `main`, left to the owners). Times in README §17. CI run
49063165771 on `62e4bd6c` (before the move to 14i's driver): `make run-tests` PASS, the
first run of the five slopcc QEMU suites, all passing; `make check (root)` failed only
on `slopas-diff` (D-145 A and B, decided since; `slopas-diff` passes on this head), after
`run-test-images-test` passed. CI run 49096622584 on `96bae894` passed all three jobs:
`make check` printed `slopas-diff: PASS`, `libc-test: PASS (slopcc, slopcc-debug)`,
`slopcc-libc-compare: PASS`, `slopcc-libc-repro: PASS` and `run-test-images-test: PASS
(45 run-* images, each made by a prerequisite; no make warning, no audit stamp with
%)`, and `make run-tests` passed with the seven slopcc QEMU suites; the maintainer
(ZBager) approved PR #217 at `96bae894` ("merge after its base, #212"). 14j is still
not accepted: its plan row asks for every component suite on the slopcc build, and
`slopsh-test` (its three small-stack tests, open question A) and `slopcrypto-test` (the
constant-time branch audit on the unoptimised slopcc build, choice 4) fail there, and
`slopcc-components-test`, which runs those suites, is in no CI job (choice 1). The merge
of 14i at `8abbcb82` brings the maintainer-review fixes of 14g and 14i into 14j: 14g's
slopas refuses a section's name used as a symbol or label and no longer writes
unreferenced undefined `.weak` symbols; 14i's comparison compares initial contents over
both sides' named objects (`b002531d`); 14i's driver hashes only the source directories
and replays from a copy in `build/slop.src` (`bcda9582`). For the last, 14j adds the 16
directories its recorded commands read to `SLOPB_SOURCE_DIRS` (D-149 choice 10; with
14i's five alone the replay failed with 135 "No such file or directory"). For the
comparison, the 9 `FOLDED_GLOBAL` statics (only in slopcc's objects: `program` in the
three account tools and two test builds, `standard_fd_guard` in both passwd builds,
`rfc5903_p256` and `_p384` in slopcrypto's EC test) are left out of the contents check
and counted apart, the list now carrying each one's section kind and size (D-149
choice 8, the agent's choice awaiting the owners; 8 new negative and positive cases).
Evidence after the merge, dev container, one at a time with `build/test` on a tmpfs:
`slopcc-libc` from scratch PASS (849 commands, 486 files hashed and copied, 589
replayed; all 596 files of `build/slop/` identical to the build before the merge),
`slopcc-libc-compare` PASS (380 named objects with the same initial contents, 9 more
only in slopcc's object), `slopcc-libc-compare-test` PASS (30), `slopcc-build-check-test`
PASS (56), `decisions-check` and `run-test-images-test` PASS. The next CI run is the
first on the merged head.
Not run locally:
`make check`, `make run-tests`, any QEMU boot, `repro-check`, `slopcc-libc-repro`, the
full `analyze`. No C file of a component changed; no bug of 14d-14h found.

**Stage 8 #14 part 11 (slopcc 14k, D-150, [docs/slopcc/README.md](slopcc/README.md) §16):**
on branch `stage8-14k-slopcc-ubsan` (on 14f, and on 14j since part 2): trap-on-undefined-behaviour
instrumentation. `slopcc -S`/`--dump-ir` accept the project's `UBSAN_FLAGS`
(`-fsanitize=undefined,float-cast-overflow -fsanitize-trap=all`) and refuse every other
sanitizer option with a usage error; the checks (signed overflow of `int`, `long` and
`__int128` including `++`, `--`, compound assignment and `MIN / -1`; shifts; division by
zero; float-to-integer overflow including bit-fields; bounds of arrays of known size with
GCC's trailing-array rule; null and misaligned pointers; `_Bool` loads; pointer
wrap-around; `clz`/`ctz` of 0; `__builtin_unreachable`) jump to a per-function `ud2`, as
GCC's `-fsanitize-trap` does. Not implemented, each with its reason in README §16:
`return` and `enum` (GCC checks them in C++ only), `object-size` (needs an optimiser),
`vla-bound` (no VLAs), the `nonnull` attribute checks (slopcc refuses the attributes),
`vptr`. The output without the options is byte for byte the 14f compiler's (321 real
source runs compared). New instruction forms: `ud2` and `jo .LBn` only. Eleven choices of
the agent await the owners (D-150). The owners' acceptance row asked for a `return` case
program; they dropped it on 2026-12-19, because the check cannot be exact in C (D-150). New suites: `slopcc-ubsan-test` (options, 2 IR dumps,
12 case programs with 468 cases, each built by slopcc with and without the flags and by
GCC with them, the oracle), `slopcc-ubsan-fuzz` (cases whose undefined behaviour is
known by construction, slopcc and GCC compared), `slopcc-ubsan-sources` (every real
source with the checks, and the size cost: +26.0% assembly lines, +64.7% `.text`
bytes before the review round, +25.7% and +63.8% after it), `slopcc-ubsan-libc` (libc-test's UBSan build compiled by slopcc, against GCC's
UBSan sloplibc and against one whose C members are slopcc's too, run by `libc-test.sh`
beside GCC's builds). Bug found in 14d and fixed here test first (`48ed30f8`): an
`__int128` index or pointer offset was an internal error. Mutation check: 43 mutants,
41 killed (one after a new case), one equivalent, one showed an unreachable test that
was removed. The UBSan builds of the components by slopcc and their suites came after
14j was merged (next paragraph). Evidence,
2026-12-13, dev container, one suite at a time: `slopcc-ubsan-test` PASS (1,499 checks;
468 cases: 272 traps, 195 runs to completion, 1 SIGSEGV let through; GCC differs on 7
documented cases, 13 cases need libgcc and are not built by GCC); `slopcc-ubsan-fuzz` PASS
(seeds 1 to 9, 24 programs of 48 cases each, 10,368 cases; seed 1: 406 undefined, 746
defined); `slopcc-ubsan-sources` PASS (321 runs); `slopcc-ubsan-libc` under
`qemu-x86_64` (`RUNNER`, the qemu-user image): slopcc's builds fail exactly the checks
GCC's build fails under the emulator (the seven known qemu-user artefacts and the
environment check the wrapper disturbs), except that the all-slopcc debug-allocator
build exceeds `libc-test.sh`'s 60 s per run under the emulator (133 s against GCC's
32 s; run directly its output is GCC's byte for byte), and in one of three such runs it
also failed "getcwd with a short buffer sets ERANGE", not reproduced in three later runs
(see Known issues). After merging the 14f branch at `032f1840` (its review round):
`slopcc-ubsan-test`, `slopcc-ubsan-sources` and `slopcc-ubsan-fuzz` (seed 1) PASS again
with the same counts, the plain output again byte for byte the 14f compiler's on all 321
runs, `slopcc-test` 340, `slopcc-parse-test` 400, `slopcc-sema-test` 688,
`slopcc-codegen-test` 261, `slopcc-run-test` 25 programs (392 checks),
`slopcc-codegen-sources` 321 runs, `slopcc-codegen-fuzz` 10,000 programs (seed 14, the 2
listed GCC `-O2` disagreements), `slopcc-abi-matrix` 795 signatures, all PASS;
`analyze.sh` on every changed C file PASS; `decisions-check` PASS. Not run: `make check`,
`make run-tests`, the full `analyze`; CI runs them.
CI on `e57c6c82` failed `slopcc-ubsan-test`: six case runs exceeded the 30 s limit, and
the suite took 19 min 43 s (about 2 s per trapping run). The cause: the case programs
ran with the CI container's core limit, so every trap went through the kernel's core
dump (the project's shell suites run crashing children under `ulimit -c 0`). Fix
(`f41abdf8`): the case programs make themselves non-dumpable (`prctl(PR_SET_DUMPABLE,
0)`), the harness sets `RLIMIT_CORE` 0 and reports a timeout as such with its time
(`tests/slopcc/childrun.py`); locally, with cores allowed, 300 trapping runs went from
15.4 s to 1.2 s and `slopcc-ubsan-test` from 49 s to 22 s. Review round (2026-12-13; the
independent review of `e57c6c82` found 2 P1, 2 P2, 5 P3), each code fix test first: P1,
a false trap storing a floating value in a signed 1-bit bit-field (the bound was built
by setting a bit of the encoding; now exact arithmetic, and a generated case program of
every float-to-integer bound, 815 cases); P1, the `return` row (the open question
above); P2, the bit-field width test in initializers and compound literals; P2, `&m[N][j]`:
GCC traps the same addresses and only folds differences and comparisons (D-150 choice
9); P3: the `offsetof` idiom not checked, as GCC (choice 10), no wrap test for members
of declared array elements, one range test for a float stored to a bit-field, stale
text, mixed-sign 128-bit cases (the reviewer's M3); 13 mutants of the fixes, all
killed. The `getcwd` failure seen once locally is an artefact of Docker Desktop's bind
mount (explained by the reviewer), as are the four `access` failures; with `build/test`
on a tmpfs neither appears. Evidence after the round, 2026-12-13, dev container, one
suite at a time: `slopcc-ubsan-test` PASS (4,103 checks, 4 IR dumps, 13 case programs
with 1,337 cases: 702 traps, 634 runs to completion, 1 SIGSEGV; GCC differs on 11, 36
need libgcc; 41 s); `slopcc-ubsan-fuzz` PASS seeds 1 to 9 (31 to 46 s each);
`slopcc-ubsan-sources` PASS (321 runs; +25.7% lines, +63.8% `.text`); plain output byte
for byte the 14f compiler's on all 321 runs; `slopcc-ubsan-libc` under `qemu-x86_64` on
a tmpfs PASS (396 checks; the all-slopcc debug-allocator build takes 56 s alone under
the emulator against GCC's 14.7 s, near `libc-test.sh`'s 60 s limit, which one of two
runs exceeded in one mode); `slopcc-test` 340, `slopcc-parse-test` 400,
`slopcc-sema-test` 688, `slopcc-codegen-test` 261, `slopcc-run-test`,
`slopcc-abi-matrix` 795 signatures, `slopcc-codegen-sources` 321 runs, all PASS;
`analyze.sh` on every changed C file PASS; `decisions-check` PASS.

14k, part 2 (D-150 choices 12-20, README §16 "The UBSan builds and suites of the slopcc
build"): the branch merges 14j (`77dfc3b9`). The slopcc build now also makes the UBSan
start file, the three UBSan archives and the 20 C UBSan programs with `UBSAN_FLAGS`
exactly as the GCC build passes them (`slopcc -S` takes the two words directly after
`-S`, `ec8c5afc`, with one passing and eleven failing cases in
`slopcc-build-check-test`); `slopnet-parser-test` and `resolv-test` become UBSan
programs as in the GCC build (replacing D-149 choice 3); the comparison compares every
UBSan object and program. New: `make slopcc-components-ubsan-test` (twelve
`*-ubsan-slopcc` host suites, not in `make check`), `MALLOC_DEBUG_BUILDS` in
`malloc-debug-test.sh`, and four QEMU suites at the end of `make run-tests`
(`run-test-libc-ubsan-slopcc`, `run-test-slopinit-ubsan-slopcc`,
`run-test-login-ubsan-slopcc`, `run-test-stage6-system-ubsan-slopcc`); `slopcc-libc-repro`
covers the UBSan files. Not built: the toolchain's UBSan builds and fuzzers, the three
Rust UBSan programs, `malloc-test-ubsan(-debug)` (choice 14; the owners' decision since
2026-12-19, which names the 14 programs). Evidence, 2026-12-13, dev
container under Rosetta, `build/test` and the run directories on a tmpfs, one suite at a
time, each beside GCC's: `slopcc-build-check-test` PASS (64 cases); `slopcc-libc` PASS
(1,585 commands, 1,092 files replayed, every UBSan program audited; 172 s);
`slopcc-libc-compare` PASS (232 UBSan objects, 6 archives, 56 programs; 57 s);
`slopcc-libc-compare-test` PASS (19); `ubsan-trap`, `malloc-debug`, `sloplog-test`
(56), `slopbox-test` (223), `slopuser-test`, `slopuser-auth-test`, `journal-fuzz`,
`slopgfx-test` (80), `slopnet-test` (157), the parser and resolver unit tests and
fuzzers and `resolv-host` PASS on both builds; `passwd-test` fails the same two checks
on both (the container's closed fds 2 and 12), `slopsh-test` the same two container
checks on both plus, on slopcc's, the three small-stack tests (SIGSEGV, as on 14j's
plain build); `slopcrypto-test`'s vectors pass and its branch audit fails with problems
identical to 14j's plain slopcc build. libc-test's two UBSan modes ran under
`qemu-x86_64` (the qemu-user image): run directly, slopcc's and GCC's builds give
byte-identical output (4 known qemu artefacts each). No check trapped in a slopcc-built
program where GCC's did not, and no undefined behaviour was found in a component.
Time: GCC 223 s, slopcc 1,189 s (`make slopcc-components-ubsan-test` about 19 min,
D-149 choice 1). QEMU: `run-tests-order-test` PASS (42 suites), `run-test-images-test`
PASS (50), and `make -n` from an empty `BUILD` for each of the four new suites; no
boots. Only CI can give libc-test's UBSan modes natively, the four QEMU suites and
`slopcc-libc-repro`.
Review round of part 2 (2026-12-13; the independent review of `e1be90f5` found 0 P1,
2 P2, 2 P3), each fix test first: P2, three UBSan suites of `make check` had no slopcc
target and were listed nowhere: `slopsh-fuzz-ubsan-slopcc`, `userdb-fuzz-ubsan-slopcc`
and `config-fuzz-ubsan-slopcc` added (the latter two run only `libc-test-ubsan`
through the new `USERDB_FUZZ_BINS`/`CONFIG_FUZZ_BINS`, D-150 choice 20); P2, nothing
would have caught an uninstrumented object recorded or linked as a UBSan one: the
driver ties the `-S` forms to `obj/ubsan/` (`bd9471fd`, cases `53f4cbff`), the
comparison checks per object that a UBSan object GCC instruments has a `ud2` in
slopcc's assembly and per program that the same objects are linked (`6ff8d1aa`, cases
`84bfef7a`), and `ubsan-trap` checks `slopnet-parser-test` and `resolv-test`
(`2b492427`); P3, stale text (here, D-149 choice 3, README §16); P3, the QEMU deadlines
rest on indirect evidence (stated as an unverified risk). Also: `slopcc-libc-repro`
requires exactly the Makefile's programs (`50d05393`), and the Rust alternative under
D-150 choice 14. Evidence, 2026-12-13, dev container under Rosetta, a load average of
13 to 15 on the host from other containers: `slopcc-build-check-test` PASS (66 cases;
the two new ones failed before the fix), `slopcc-libc-compare-test` PASS (22; the two
new failing cases passed the comparison before the fix), `slopcc-libc` PASS (5 min 40 s
loaded), `slopcc-libc-compare` PASS (196 UBSan objects with traps in both builds, 36
GCC does not instrument: 28 that only slopcc's build instruments and 8 that neither
does, settled in the merge round below; 478 objects linked; 2 min 15 s loaded), `ubsan-trap-run` and
`ubsan-trap-slopcc` PASS (19.8 s and 22.6 s; on a planted copy with a plain-linked
parser test the old script passed, the new one fails); `userdb-fuzz-ubsan-slopcc` PASS
(8.7 s; GCC's UBSan build alone 5.3 s), `config-fuzz-ubsan-slopcc` PASS (5.6 s; 4.9 s);
`slopsh-fuzz` FAIL on both builds, the 90 s budget exceeded (GCC at input 4,612,
slopcc at 2,619, of 12,288; D-150's second open question); `userdb-fuzz` with all three
builds on the slopcc build FAIL (the plain `libc-test-debug` exceeds its 90 s),
`config-fuzz` with all three PASS (6.5 s). Not run: `make check`, `make run-tests`,
`repro-check`, `slopcc-libc-repro`, the full `analyze`, any boot.
Merge round (2026-12-13): the branch merges 14j at `96bae894` (`a4104eb9`; with it the
owners' decisions of D-145's questions A and B, the static audit-stamp pattern rule,
`run-test-images-test`'s check for make warnings and `%` stamps, the removal of 14i's
first build script and check, and 14j's renumbering to D-149). 14k's record is
renumbered D-146 to D-150 (`d9536876`; PR #214 holds D-146). The UBSan object count is
settled (README §16 "Which UBSan objects carry checks"): of 232, 196 instrumented by
both builds, 28 only by slopcc's, 8 by neither, none only by GCC's. Evidence on the
merged head, dev container under Rosetta, run directories on a tmpfs, one at a time
(load average 3 to 6): `slopcc-libc` PASS (1,585 commands, 1,092 files replayed, as
before: the merge added no source or rule to the slopcc build; 216 s),
`decisions-check`, `run-test-images-test` (50 images, no make warning, no `%` stamp),
`run-tests-order-test` (42 suites) PASS, `slopcc-libc-compare` PASS (64 s),
`slopcc-build-check-test` PASS (66), `slopcc-libc-compare-test` PASS (22),
`ubsan-trap-slopcc` PASS, `slopas-diff` PASS (628 inputs, 628 objects the same),
`slopld-diff` PASS (76 links), `slopcc-ubsan-test` PASS (4,103 checks). Not run:
`make check`, `make run-tests`, `repro-check`, `slopcc-libc-repro`, the full `analyze`,
any boot; CI must still show `make check` with the slopcc targets, the UBSan QEMU
suites and their deadlines, and whether `slopsh-fuzz`'s budget holds there.
CI run 49100100593 on `195c207e` (2026-12-13) passed all three jobs: `make check` with
`slopcc-ubsan-test` (4,103 checks, 702 traps), `slopcc-ubsan-fuzz`,
`slopcc-ubsan-sources` and `slopcc-ubsan-libc` (62 min); `make run-tests` with the four
UBSan QEMU suites of the slopcc build under KVM, far inside their deadlines (libc-test
1 s of 60 s, slopinit 13 s of 120 s, the console login's whole run 109.31 s of 660 s,
the two-boot suite 21.90 s and 62.06 s of 270 s), which answers the risk that those
deadlines rested on indirect evidence. The maintainer approved PR #218 at that head
("merge after its base, #217"). Not answered by CI: the budgets of `slopsh-fuzz` and
`userdb-fuzz` on the slopcc build (D-150's second open question), because the slopcc
build's host suites run in no CI job.
Second merge round (2026-12-13): the branch merges 14j at `b242a074` (`6a3f0ef3`), so
14k carries the maintainer-review fixes of 14g and 14i: slopas refuses a section's
name used as a symbol or label and no longer writes unreferenced undefined `.weak`
symbols; the comparison checks initial contents over both sides' named objects; the
driver hashes only the source directories and replays from a copy of them. Conflicts in
nine files, resolved by keeping both sides (the lost-line check found only the combined
conflict lines missing: 6 of 14k's 5,607 added lines, 5 of 14j's 952). The source
directories need nothing for the UBSan builds: 14j's 21 (484 files hashed and copied)
reproduce all 1,092 files. The stricter comparison passed unchanged: 732 named objects,
16 `FOLDED_GLOBAL` statics counted apart (14j's 9 and 7 in their UBSan twins, whose
entries D-150 choice 18 already copies with the same kind and size). Test cases added:
`folded-ubsan-listed`, `-kind`, `-size` (`2744ebd2`; all three fail with the entries
not copied) and `ubsan-read-outside` (`0d6460c1`: the UBSan path rule with the replay
from the copy). Evidence, dev container, run directories on a tmpfs, one at a time
(load average 1 to 3): `slopcc-libc` PASS (1,585 commands, 1,092 files replayed; 141 s),
and every file of `build/slop/` byte-identical to the build before the merge (1,099
files, `.built` included); `decisions-check`, `run-test-images-test` (50),
`run-tests-order-test` (42) PASS; `slopcc-libc-compare` PASS (57 s);
`slopcc-build-check-test` PASS (71); `slopcc-libc-compare-test` PASS (36);
`ubsan-trap-slopcc` PASS; `slopas-diff` PASS (628 inputs); `slopcc-ubsan-test` PASS
(4,103 checks). Not run: `make check`, `make run-tests`, `repro-check`,
`slopcc-libc-repro`, the full `analyze`, any boot.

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
#81 was open in *Known issues* then; it was resolved by the owners' decision of
2026-12-16 (Option 1, documented in docs/spam/README.md). #79, #80 and #82 were
fixed on `main` and came in when `main` was merged into this branch.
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

**Stage 8 #11 part 1: build sandbox (D-112, 2026-12-07, branch
`stage8-11a-sandbox`, based on PR #110):** a library only, `spam::sandbox::run`
(`spam/src/sandbox{,_spec,_child}.rs`): new user/PID/mount/network/UTS/IPC
namespaces, a fresh read-only tmpfs root after `pivot_root` with only the declared
read-only inputs, one writable build area, a minimal `/dev` and a private `/proc`;
no capabilities, `no_new_privs`, no nested user namespace, the exact environment,
descriptors 0-2 only, a wall-clock limit and optional resource limits; every
process ends with the call; any failed setup step stops before the script runs;
uid/gid 0 refused; no unsandboxed mode. New sloplibc calls: `unshare`,
`slop_clone`, `pivot_root`, `chroot`, `sethostname`, `prctl`, `capget`, `capset`,
`getrlimit`, `setrlimit`, `close_range`, `O_PATH`, `EUSERS`, with Rust
declarations. No `spam build` yet (later parts of #11; D-112 lists the owner's open
questions). Local evidence (arm64 Mac, dev container; host suites in the test VM
under TCG, real Linux 7.3.6-zen kernel): `make -j6 all`, Clippy on `sloplibc`,
`spam-library` and both new test programs, ELF audits of the three new binaries,
and `-fanalyzer` over the new/changed C files (`namespace.c`, `prctl.c`,
`resource.c`, `unistd.c`, `errno.c`, `sandbox-probe.c`, `libc-test-sandbox.c`) PASS.
`make run-test-spam-sandbox` PASS, 91 checks as uid/gid 1000 with the real slopsh,
slopbox and `sandbox-probe`, 12-14 s per boot under TCG (deadline 60 s by D-081).
`make spam-sandbox-run` in the test VM PASS as `slop` (64 checks, real sandbox runs,
0 SKIP, 8 s; 12,000 generated specifications with 4,488 accepted and 12,000 paths,
0 oracle mismatches) and as root (44 checks, the uid-0 refusal, 1 explicit SKIP).
`run-test-libc` and `run-test-libc-ubsan` PASS (the root-only pivot/mount cases).
In the test VM all four `libc-test` builds PASS as uid 1000 and as root when run
directly with the script's environment and stdin (default 1-3 s, UBSan 1-2 s, debug
79-82 s, UBSan-debug 213-216 s). `make libc-test-run` itself reported only the two
debug-allocator builds exceeding its 60 s per-run limit under emulation; the base
branch's `libc-test-debug` takes 86 s in the same VM (this branch's 83 s), so that
limit is exceeded under TCG on the base as well, and CI runs natively.
Three isolated mutants (outside the repository) fail the QEMU suite: no
`CLONE_NEWNET` (2 checks), no capability drop (1), inputs not read-only (5; this
mutant first survived, which led to the user-owned read-only input checks). Not
run locally: `make check`, `make run-tests`, `make repro-check`, the whole
`make analyze`, other components' suites; CI provides them. In the CI container an
ordinary user probably cannot create user namespaces (Docker's seccomp profile), so
the host suite's real runs are expected to SKIP there with the reason; the QEMU
suite is the proof.
First CI run of PR #121 (run 47730106554, head `4db9e2f`): `make run-tests` PASS
under KVM, including `run-test-spam-sandbox` (91 checks, 4 s of 60 s) and both
libc images; both `make check` jobs (`slop`, root) FAIL with only the three
`unshare` libc checks: Docker's seccomp profile refuses `unshare` (EPERM even for
flags 0). Fix (2026-12-07): those three checks are skipped with a named SKIP only
when `unshare(0)` returns EPERM on a host (TESTING.md, D-112). Local evidence: the
new host mode `libc-test slop-sandbox` in the dev container (Docker's filter
active), as uid 1000 and as root, failed the three checks with errno 1 before and
records the skip after; the remaining two failures there are Rosetta's missing
`close_range` (ENOSYS also with seccomp disabled). In the test VM all four builds
PASS as uid 1000 and root with no skip recorded; `run-test-libc` and
`run-test-libc-ubsan` PASS; a mutant whose `unshare` always returns EPERM fails
`run-test-libc` with four FAIL lines and no skip. `spam-sandbox-run` did not run in
that CI run (`make check` stopped at `libc-test-run`); its SKIPs are for the next run.
CI on `1440a94` (2026-12-07): all three jobs PASS; in the container the host suite
reported `PASS (42 checks, 8 skipped)` as `slop` (user namespaces refused, errno 1) and
`PASS (44 checks, 1 skipped)` as root; `libc-test` listed the `unshare` skip.
**PR #121 review round (2026-12-07):** an independent review of `4db9e2f` reproduced
five problems in QEMU; all are fixed or documented as named residuals (D-112, docs/spam/README.md
"Build sandbox"): the script's stdout/stderr are now a pipe of the sandbox (the
caller's descriptor never reaches the script) and only a regular file or pipe open for
writing is accepted as output; the build area must be the caller's mode-0700
directory and every host path follows SPAM's state-path ownership rule; signals are
reset before the script starts and a caller ignoring SIGCHLD is refused (a `Setup`
error now always means the script did not run; post-start failures are `Lost`); an
input that is or contains the build area under another path is refused; ID-map write
refusals map to `UserNamespaces`; Unix sockets in inputs, `/proc/1/cmdline`, the
cgroup path, the session keyring and the missing disk quota are documented residuals.
Local evidence: the new QEMU suite (154 checks) run against the previous library fails
every fix's check (20 FAIL lines; reviewer's directory output, O_PATH and read-only
outputs, reading back the caller's output, 0755 build area, signal state, SIGCHLD,
ownership, overlap, terminal and symlink refusals) and PASSes on the fixed library
(154 checks, 29-30 s under TCG, deadline raised to 120 s by D-081's rule). Host suite
in the test VM: `slop` 78 checks 0 skipped, `slop` with `user.max_user_namespaces=0`
56 checks and 8 SKIPs naming that sysctl, root 52 checks and 1 SKIP. Twelve isolated mutants of the fixed
library (no `nosuid`, no `nodev`, no `no_new_privs`, no `PR_SET_PDEATHSIG`, no
`setsid`, no IPC namespace, writable `/proc/sys`, no securebits, no signal reset, no
relay pipe, no host-path rule, no overlap check) each fail the QEMU suite (TESTING.md
lists which checks).
**Second PR #121 review round (2026-12-07, of `76865f2`):** the output relay, the
limits and the overlap check were reworked (D-112 steps 4, 7, 9): the specification's
resource limits are set in the script's process only, so a file-size limit no longer
cuts the build log and `open_files = 4` works; any write error on the caller's output
(EFBIG, ENOSPC, EPIPE, ...) ends the run at once with the new `Error::Output(errno)`
instead of being dropped; the init runs one `poll` loop that reaps on every round and
writes only after `POLLOUT` (a non-blocking output loses nothing, a stalled one no
longer stops reaping); the relay pipe's `O_NONBLOCK` is set before the fork, so no
setup failure follows the script's start; access mode 3 is refused; the overlap check
also compares each directory's path inside its filesystem from `/proc/self/mountinfo`
(new `sandbox_mounts.rs`, bounded parser), which catches binds of subdirectories, and
refuses overlayfs; the script's status is taken from the init's report even if the
wait for the init fails. Local evidence: the QEMU suite (173 checks) against
`76865f2` (plus an unused `Error::Output` variant) has 11 FAIL lines, one per new
property, and PASSes on the new library (37-39 s under TCG, deadline raised to 180 s by
D-081's rule); the host suite in the test VM: `slop` 127 checks 0 skipped, root 101
checks 1 SKIP (new mountinfo and `conclude` tables). Mutants: 13 new or rerun QEMU
mutants caught and 2 equivalent survivors, 5 host-suite mutants caught (TESTING.md).
Two owner questions were added to D-112 (what happens when the output cannot be
written; whether the log counts against the file-size limit); both were answered as
implemented on 2026-12-07.
**Owner's answers (2026-12-07, relayed by the project member who forwards the owner's
decisions):** every D-112 question is answered and recorded there. Two changed the
library: the script runs as the fixed build ID 7000 (uid and gid) instead of the
caller's IDs, and an input named as the base system's `/bin` (`Spec::base_bin`) is
refused unless it and every entry are root's and not writable by group or others
(`Error::BaseBin` names the first offending entry). Local evidence: the QEMU suite
(205 checks) against the library before each change fails 8 checks for the build ID
and 14 for `/bin`, and PASSes after (40-41 s under TCG; deadline stays 180 s by
D-081's rule); the host suite in the test VM PASSes as `slop` (130 checks) and root
(103 checks, 1 SKIP; 3,848 of 12,000 generated specifications accepted, 0
mismatches). Mutants: the caller's IDs mapped instead of the build ID (8 checks),
the `/bin` check removed (14), any symbolic link target accepted (4): all caught. The
check costs about 0.5 ms per run on a `/bin` like the real image's (43 entries) under
TCG.
**Maintainer review round (2026-12-11, P2):** when the build script exits, the
sandbox's init now kills every remaining process of the namespace with SIGKILL
(as at the time limit), copies only the output the pipe holds at that moment and
returns the script's status (D-112). Before, a background process that kept writing
turned a finished build into `TimedOut`. Local evidence (`make run-test-spam-sandbox`
under TCG): on `61fad68` (tests only) 2 FAIL lines, both `Ok(TimedOut)` instead of
`Ok(Exited(0))` after 13-18 s. Its other two new runs passed by chance, because the
script exited before its background process started; `b0b1108` makes them wait for
it, and that version was not run without the fix. With the fix (`d6ce080`): PASS,
217 checks in 44 s, each drain run 0.13-1.6 s. `clippy-spam-library`, the Clippy
targets of both sandbox suites and `spam-unit-run` (3654 checks) PASS.
Not run locally: `make check`, `make run-tests`, `make repro-check`, the whole
`make analyze` (CI runs them).

**Stage 8 #11 part 2: source archives and patches (D-129, 2026-12-11, branch
`stage8-11b-archives`, stacked on PR #121):** libraries only, no command or flag:
`spam::tar` (ustar, pax and GNU long names, plain or gzip; checked in memory first,
then unpacked into a new 0700 directory by the `.slpkg` extraction code with one fixed
time on every entry), `spam::tar_pax` (pax records) and `spam::patch`/`patch_apply`
(exact-match unified diffs, create/change/delete text files, all or nothing per
patch). The owners' answers 50–55 are recorded in D-129. Every other rule is an
agent's choice awaiting the owners (D-129 T1–T17, P1–P14, each with its alternatives;
recommended changes: accept a `./` prefix, create missing parent directories, clear
set-ID bits instead of refusing, accept non-UTF-8 text without NUL, ignore a leading
patch description, accept `diff -r`'s per-file `diff …` line, create missing
directories for new files, larger entry limits for big sources). CI on `88074dc`: all
three jobs green.

Review fixes (2026-12-12, D-129): the link check that packages, alias trees and
archives share now resolves each link once, in time linear in the targets (a 20 MB
archive inside every limit ran for more than 56 minutes before; it validates in
6.9 s now under emulation), accepting and refusing exactly what it did before
(checked against the previous code in a new `spam-fuzz` family); patch deletions are
staged by moving the file aside, so a directory that forbids a deletion no longer
leaves the patch half applied; the docs now say that refused patches keep
modification times (not access times), name the remaining all-or-nothing gap and the
refused `diff -r` shape; three surviving mutants now fail unit checks. Local evidence
after the fixes (development container, x86_64 under Rosetta): `make -j6 all` and
Clippy on the SPAM library and programs clean; `spam-unit-run` PASS 3,870 checks
(216 new); `spam-package-run` PASS 1,071 checks; `spam-fuzz-run` PASS, 12,000 inputs
in each of 22 families (four new: tar 4,521, pax 6,484, patch 6,071, links 5,442
accepted), about 19 s; `spam-archive-run` PASS 739 checks in 210 cases, 1 SKIP (the
unwritable-directory cases: the shared folder does not enforce directory
permissions), and 743 checks with no SKIP with its scratch directory on the
container's `/tmp`. Mutants are listed in D-129. Not run locally: `make check`, `make
run-tests`, `make repro-check`, the whole `make analyze`, the QEMU
`run-test-spam-unit`, `spam-core-run` (CI runs them). Known gaps: no recipe, fetch or
`spam build` yet; everything is held in memory (up to 320 MiB of archive plus its
decompressed stream); validating or unpacking 4,096 entries is slow under emulation
(about 7 s to validate, 28 s to unpack the worst case) because sloplibc's allocator
walks every heap block on each allocation and free (reported with this review round, not
changed here).

**Stage 8 #11 part 4: build dependencies from repositories (D-139, 2026-12-12,
branch `stage8-11d-build-deps`, stacked on `stage8-11c-build`, with
`stage8-10b-http-repos` merged in):** a recipe's `[dependencies] build` entries
(`NAME` or `NAME@CONSTRAINT`) are resolved under the scope lock from the scope's
repositories through the trust path of `install NAME` (first repository wins,
signed metadata, archive hash, architecture, unavailable repositories stop it),
together with their runtime dependencies; their signed digests fill the cache key's
reserved field; on a miss the archives are fetched, kept in the package cache and
unpacked into `STATE/store/` by install's staging code, and the sandbox shows each
read-only at `/deps/NAME`. No profile is touched (owners' answers 61.a and 62.a).
The refusal of D-133 is gone. Agent's choices C1–C14 await the owners (D-139).
**Unfinished:** `spam install --build NAME` and `install NAME --build`/`--binary`
are not built: D-139 asks the owners how a repository carries a recipe (four
options, recommending a `recipe` entry kind in the targets metadata, which D-091
reserved). Seccomp (D-112) stays unfinished. Local evidence (development container,
x86_64 under Rosetta, `rustc`/Clippy 1.100.1): build and ELF audits of every
program and `make clippy` (22 crates) clean; `spam-unit-run` PASS 5,677 checks
(new cache-key cases checked against independently computed keys); `spam-fuzz`
PASS at 2,000 inputs with seeds 0x5a3 and 0x77d1 (the recipe family now also checks
the cache key over random dependency sets), not at the default 12,000;
`spam-build-run` PASS 2,176 checks (11 as root) with its scratch directory on the container's
`/tmp` (dependencies from local and loopback-HTTP repositories made with the real
publisher commands, every refusal of the trust path, a dangling link never
followed, the scope lock, an injected error and a kill at every checkpoint of a
build with dependencies followed by `check`, `list`, `verify`, `install`,
`autoremove` and a rebuild); three deliberate faults were caught (the root-name
lookup of `install NAME` in a build, a cache key that ignores dependencies, an
existing store object reused without its audit); `run-test-spam-build` PASS 60
checks in 15 s under TCG (a dependency the user packaged, published and signed is
read and run by the script at `/deps/greeter`, and its runtime dependency read at
`/deps/greetlib`, through the real sandbox, which refuses creating, overwriting,
chmod and unlink there and reading SPAM's state; both are in the store and in no
profile); `make decisions-check` PASS. Independent review fix round (2026-12-12):
no P1, one P2 and six P3; fixed with tests first: a build never looks up or shows a
repository package with the name it builds (a dependency that needs it is refused
on every route), the message for a damaged store object no profile uses names it
and says what to do, and a plain dependency listed only as pre-releases says why it
is refused; new tests kill the review's surviving mutants M9 (no install permission
check) and M2 (no SHA-256 comparison) in the build suite; the QEMU suite shows a
second, pulled-in dependency. Known limit: `spam check` does not report a damaged
store object no profile uses (D-139 C5). Four open owner questions in D-139. Not run
locally: `make check`, `make run-tests`, `make repro-check`, the whole `make
analyze`, the other QEMU suites, `spam-core-run` and the host suites of the
repository stack (CI runs them). Known gaps: store objects and cached archives of
build dependencies are never removed (#12; a store cleanup must spare a running
build's objects, D-139 C5); `PATH` inside the build stays `/bin` (C4).
Maintainer review (2026-12-12): one P2, fixed with tests first: another package's
`provides` could stand in for the package being built; now an entry that needs the
recipe's name is no candidate and the name is claimed (D-139 C10). Part 3's review
fixes are merged in (escaped names, the metadata size check, the QEMU network
check). Evidence: `spam-build-run` PASS 2,272 checks as uid 1000 (container; the
root branch not rerun); Clippy of the spam library PASS; the QEMU suite (62 checks)
was not booted locally, CI runs it.

**Stage 8 #11 merged with main (2026-12-12, branch `stage8-11-build`).** Parts 1–4
(`stage8-11d-build-deps`, which holds the three others) merged with `main` (Stage 8
#13's HTTPS work, D-115 to D-120, and D-130). Item 11 now uses main's code paths: build
dependencies are fetched by main's `repo_install::fetch_all`, so `https://`
repositories added with `repo add --ca FILE` work for them (new host-suite case);
TLS warnings go to standard error, but `build --json` has no `tls_warnings` (agent's
choice, owners' question in D-139); `Recipe::parse` uses main's `https`-aware URL
parser and still refuses `https://` sources, now with the real reason (no option
names their CA certificates; owners' question in D-133; test first). Evidence
(container, uid 1000): `make all` and the Clippy targets of the spam library,
sloplibc, spam, spam-build-selftest, spam-build-fixture, spam-fuzz and spam-unit
clean; `spam-unit-run` PASS 6,261 checks; `spam-build-run` PASS 2,278 checks;
`spam-archive-run` PASS 743 checks; `spam-sandbox-run` PASS 108 checks, 8 SKIP
(Docker's seccomp refuses `unshare`); `spam-fuzz` PASS at 2,000 inputs (seed
0x5a3); `spam-https-repo` and `spam-http-repo` suites PASS with their runs of the
installed `slophello` stood in (Rosetta cannot run it); `make decisions-check` PASS.
Not run locally: the root branches, the QEMU suites, `spam-core-run`, `make check`,
`make run-tests` (CI runs them).

**Stage 8 #11 part 3: recipes, `spam build` and `spam package` (D-133, 2026-12-12,
branch `stage8-11c-build`, stacked on `stage8-11b-archives`):** `spam build DIR
--sign-key FILE` checks the recipe (`package.toml` with `[source]`/`[[source]]`,
`[build] script`, `[options]`), verifies every source's SHA-256 (local `sources/`
files and `http://` downloads, before the sandbox), unpacks and patches them into a
fresh private build area, runs the script with the base system's slopsh in the D-112
sandbox with a fixed environment, packs `$DESTDIR` into a signed `.slpkg` marked
`[local-build]`, keeps a build cache (`--no-cache`), writes
`NAME-VERSION-ARCH.slpkg` (`--output`) and can install it (`--install`).
`spam package DIR` signs a prepared `payload/` tree without running anything. The
owners' answers of 2026-12-06 and 55–66 are recorded in D-133; every other rule is
an agent's choice awaiting the owners (D-133 B1–B18, and six open questions).
**Unfinished** at part 3: build dependencies from repositories (a recipe that
declared any was refused; done by part 4, D-139), `spam install --build NAME` (still
unfinished, D-139) and the minimal seccomp filter (D-112). Local evidence (development
container, x86_64 under Rosetta, `rustc`/Clippy 1.100.1): build, ELF audits and
Clippy of the SPAM library and the touched programs (`spam`, `spam-unit`,
`spam-fuzz`, `spam-fault`, `spam-build-fixture`, `spam-build-selftest`) clean;
`spam-unit-run` PASS 3,954 checks (the new `recipe` cases); `spam-fuzz` with
three new families (recipe, option, file name) PASS at 2,000 inputs (seed 0x5a3;
79 recipes, 310 options, 1,205 names accepted) and 3,000 inputs (seed 0x1234), not
at the default 12,000; the new host suite `spam-build-run` PASS 708 checks with its
scratch directory on the container's `/tmp` (on the macOS-shared folder its
install check fails because that folder reports symbolic links as mode 0755, which
Linux never does); the new QEMU suite `run-test-spam-build` PASS 30 checks in 14 s
under TCG (a real build as uid 1000 through the sandbox: patch, option, fixed
environment; the script could not write `/recipe`, `/bin` or `/`, read the key,
connect or become root; byte-identical rebuilds and cache hits; `--install`;
set-user-ID output, `--time-limit 2`, root and `max_user_namespaces=0` refused; no
build directory left); `make decisions-check` PASS. Not run locally: `make check`,
`make run-tests`, `make repro-check`, the whole `make analyze`, the other QEMU
suites, `spam-core-run` and the root branches of the host suite (CI runs them).
Known gaps: the build log is shown after the run, not live (B8); `spam info` does
not show that a package was built locally (B12); leftover build directories and
`.spam-build-*` temporary files of a killed `spam`, and cache entries, are never
removed (#12); a cache hit does not check the script or the patches (B9: an entry
of another build with the same `package.toml` and options, placed under this key,
is used; known limit, open question 1); SPAM's version is not in the cache key
(B9); the output and cache rename can replace a file that appears just before it
(B11); all sources are held in memory at once (B17); `--time-limit` does not cover
downloads (B18). Independent review fix round (2026-12-12): no P1, one P2 (the cache
docs claimed more than the check) and eleven P3; fixed with tests first: plain
messages that name an unusable cache entry and the reason, plain messages for
refused archives, gzip data, patches and a symbolically linked key, and group 0
refused before anything is read; new tests kill the review's surviving mutants M9
(no metadata comparison) and M12 (no changed-key check). Local evidence of the
round: Clippy PASS (18 crates); `spam-unit-run` PASS 3,954; `spam-fuzz` PASS at
2,000 inputs (seed 0x5a3); `spam-build-run` PASS 791 checks as uid 1000 and 11 as
root (container); QEMU `run-test-spam-build` PASS 30 checks in 13 s under TCG;
`make decisions-check` PASS. Maintainer review of PR #171 (2026-12-12): one P2 and two
P3, fixed with tests first (D-133): names from `$DESTDIR`, `payload/`, archives,
patches and recipe keys are shown escaped in messages; metadata over 65,536 bytes
with `[local-build]` is refused before anything runs; the QEMU network probe now
expects ENETUNREACH with the host's loopback up. Evidence: `spam-build-run` PASS
865 checks as uid 1000 (container; the root branch was not rerun); Clippy of the
spam library PASS; `spam-build-initramfs` builds; the QEMU suite (32 checks) was
not booted locally, CI runs it.

**Stage 8 #9 part 1 (D-091, 2026-12-06, PR #109, branch `stage8-9a-repo-metadata`,
now targeting `main`):** library only, no `spam` command and no QEMU path of its own
yet (its unit cases also run inside the `spam-unit` QEMU image). Signed repository
metadata with TUF roles (root/timestamp/snapshot/targets, M-of-N key lists), embedded
signatures over exact document bytes, bootstrap from the repository name and the
SHA-256 of a root file, the update workflow (rotation, fast-forward recovery on key
removal, rollback, equal versions, expiry, clock checks) returning the state to
persist after every call, serialised trusted state with partial progress, package
trust (signed digest/size AND a named publisher key), first-repository-wins
selection with the architecture rule and unavailable repositories, skipped targets
entries of unread kinds, a no-follow local-directory transport and signing for
tooling. Owner decisions, all answered on 2026-12-06, are recorded in D-091; format
and the persisting contract in docs/spam/README.md. **Fixes after the independent security
review and the maintainer review of PR #109 (2026-12-06):** expected repository name
at bootstrap; recovery reset only on key removal and after the final root's expiry
check; equal-version timestamps kept, not adopted; `Update { state, result }` with
`#[must_use]`; selection reports an unavailable repository; every accepted
timestamp and snapshot persisted even when targets fail (review P1, with replay and
reload regressions); hash-based bootstrap, architecture rule, name-only blocking by
unavailable repositories, skipped unread kinds and accepted hard links (owner
answers); `verify_with` hashes an archive once. **Local evidence only** (arm64 Mac;
the owner's rule leaves `make check`/`run-tests` to CI): Clippy PASS for the library,
`spam-unit` and `spam-fuzz`; `spam-unit` 3,301 checks PASS (direct run in the dev
container, and `scripts/tests/spam-unit-test.sh` in the test VM under TCG); `scripts/tests/spam-fuzz-test.sh` (seed 0x5a3, 12000) PASS in the test VM under TCG
with the new 2,400 s limit: 12,000 inputs per role document (accepted root
283, timestamp 308, snapshot 310, targets 466), 12,000 trusted states (1,473
accepted), 12,000 multi-update scenarios (5,529 accepted updates) and 12,000
selections (4,177 found) agreeing with the oracles, and 5,459 single-bit metadata
mutations (including re-signed listings) all refused. Timing under TCG with other
agents' VMs sharing the CPU, same VM job: `spam-unit` 98 s (71 s for the 3,229
checks before; the runner's old 60 s limit was already too short there) and
`spam-fuzz` 992 s (538 s for the families before); under Rosetta 34 s (26 s) and
95 s (198 s). The runner limits are now derived from these measurements:
`spam-unit-test.sh` 300 s, `spam-fuzz-test.sh` 2,400 s (TESTING.md). Isolated mutants
(never committed), each caught: duplicate key counted twice (fuzz scenario 2),
recovery reset on key addition (3 unit checks; fuzz scenario 328), adoption of an
equal-version timestamp (2 unit checks; fuzz scenario 67), the old root-only
progress (6 unit checks including the review's replay; fuzz state fixture), reset
before the expiry check (1 unit check; fuzz scenario 0), bootstrap without the hash
comparison (5 unit checks), snapshot/targets signature checks skipped (9 unit
checks, 48 of 248 re-listed mutations verified). CI must still prove full `make
check` (as user and root) and `make run-tests`. Not tested: walking more than 1,025
roots (the bound is tested at exactly 1,024 and 1,025). **Re-review fixes
(2026-12-07):** targets entries for one name and version must have disjoint
architecture sets with `any` overlapping everything (it compared literal strings,
so `any` next to `x86_64` was accepted); reader and writer refuse the same
documents; `unhex` uses `as_chunks` (Clippy 1.99.1's `chunks_exact_to_as_chunks`;
Clippy 1.99.1 itself was not run, 1.96.0 is clean). Before the fix 10 named unit
checks failed; after it `spam-unit` 3,452 checks (runner in the test VM, 103 s) and
`spam-fuzz` 12,000 per family with the new targets-architecture family (3,759 sets
accepted; runner in the test VM, 1,076 s under TCG) PASS; **Second re-review fix (2026-12-07, P1):** a
new timestamp's snapshot reference and a new snapshot's targets reference must not
go backward from the reference the trusted parent names (TUF 5.4.3.2, 5.5.5), from
the stored child or from the floor; the same version must name the same file. It
compared only with the downloaded child, so a refresh interrupted after accepting
the parent let a replay name the older child. State format unchanged. Before the
fix 12 named unit checks failed (replays after a missing, unreadable, hash- or
signature-failing snapshot or targets file, each after save and reload; same version
naming another file; expired retained parent; root adding a key); the corrected
fuzz oracle failed the unfixed library at scenario 1,314. After: `spam-unit` 3,488
checks (test VM, 100 s) and `spam-fuzz` 12,000 per family (4,645 accepted updates; test VM, 1,025 s) PASS. Mutants: child floor only
fails 12 unit checks and the fuzz oracle (scenario 1,314); no same-file requirement
2 (fuzz 5,644); no parent comparison 12 (fuzz 1,314); the earlier rollback mutants
still fail (root-only progress 30, equal-version adoption 2, reset on key addition
4, reset before expiry 1). **Third re-review fix (2026-12-07, P2):** a
root raising the timestamp or snapshot threshold without removing a key dropped the
stored parent file and the reference it named, so after an interrupted refresh an
older child was accepted again. The references now live in the state (format 1
with a `references` member, always written; a state without it is read with the
references its stored parent files name: owner answer to question 193, 2026-12-11)
and only the recovery reset forgets them. Before the fix 4 named `spam-unit`
checks failed and the fuzz oracle failed seed 0x1234 (scenario 7,565); with the
new generated shape the default seed fails the unfixed library at scenario 0.
Independent review follow-up: derived references are checked on load (2 checks
failed before), a same-version targets reference with another digest or length
(the version-only mutant now fails 2 checks), replays of another file at the named
version after a threshold increase (4 checks; the pre-fix library accepts them),
the fuzz oracle compares the written references. After (local, dev container):
`spam-unit` 4,097 checks and `spam-fuzz` (seed 0x5a3 via the runner) PASS. Mutants:
no load validation of the references fails 8 checks, no reset in `recover` 2.
Open owner questions: none;
D-091 decision 14 (a never-updated unavailable repository blocks every name) is an
agent assumption (confirmed by the owner on 2026-12-07, D-114).

**Stage 8 #9 part 2 (D-114, 2026-12-07, branch `stage8-9b-repo-commands`, stacked on
PR #110 and containing PR #109):** the consumer side of repositories. `spam repo
add NAME DIR --root-sha256 HEX` (bootstrap from the root file with that SHA-256 and
a complete first update before anything is created), `repo list`, `repo remove`,
`repo update [NAME]` and `update` (every resulting trusted state persisted with its
result in one list commit, also after a failure), `search TEXT` (names and
descriptions, any case; unavailable repositories reported as skipped), `info NAME`
for a package that is not installed (the repository's entry), and `install
NAME[@SPEC]` from the scope's repositories with dependencies (discovery by names
over D-091's selection, the resolver over signed entries, only the chosen archives
fetched, each accepted by `check_package`), a per-scope package cache
(`STATE/cache/<SHA-256>.slpkg`, verified before every use), database format 4
recording each package's repository, and targets entries carrying the package
description (an amendment to PR #109's format). The owner's eleven answers are in
D-114; nine open questions there are implemented conservatively. **Local evidence**
(arm64 Mac; builds in the dev container, suites in the test VM under TCG through the
shared lock; `make check`/`run-tests`/`repro-check`/`analyze` left to CI): `make -j6
all` and Clippy (pinned 1.96.0) for `libspam`, `spam`, `spam-unit`, `spam-fuzz`,
`spam-fault`, `spam-core-fixture`, `spam-repo-fixture`, `spam-core-selftest` and
`spam-repo-selftest` PASS; `spam-unit` 3,916 checks PASS (VM, `spam-unit-test.sh`;
3,559 on the merged base before this work); `spam-fuzz-test.sh` (seed 0x5a3, 12,000) PASS in the VM in about 15 min against its 2,400 s limit, with three new families (repository lists 2,480 accepted, result codes 156, repository command lines 219) beside the earlier ones and 5,591 single-bit metadata mutations refused; `spam-core` (with the new
`spam-repo-test.py`) PASS in the VM with 8,080 commands as `slop` and 8,076 as root,
including the new matrices (error and self-SIGKILL at each checkpoint): `repo add` 6,
`repo remove` 5, `repo update` 6, install from a repository 24, each followed by
`check` and a retry; every criterion 9 case through the commands; the scope lock in
both orders; QEMU `run-test-spam-repo` PASS 45 checks (10-11 s under TCG; criterion
7's signed-local-repository half as uid 1000 and the system-scope variant),
`run-test-spam-core` PASS 198 checks and `run-test-spam-unit` PASS 3,916 checks
(141 s under TCG on the busy Mac against its 180 s deadline; see Known issues).
Found while writing the tests and fixed before the tests were committed: a refused
`repo add` left an empty state directory (it now verifies first); the first QEMU
snapshot also counted the console device's timestamps, which the kernel updates. Not run locally:
`make check`, `make run-tests`, `make repro-check`, full `make analyze`, the
runners' clean-build reproducibility of the two new binaries and the new image (CI).

**Stage 8 #9 part 2, review round 1 (PR #124, 2026-12-07; D-114 "Review round 1"):**
a name a repository lists as a package is now satisfied only by a package of that
name, never by another package's `provides` from any repository or installed (open
question A); a missing, foreign, replaced or invalid state file makes its
repository *damaged* (shown by `repo list`, blocks every name after it, skipped by
`search`, reported by `repo update` and `check`, removable), with each state's
SHA-256 recorded in the list (`state_sha256`); the 512-candidate bound counts
installed versions too; every human line escapes control, format and separator
characters and `--json` writes them as `\uXXXX`; no Rust debug text of an error
reaches the user; `repo remove` and the damaged-state message say that re-adding
forgets rollback protection (open question B); `check` reports removed interrupted
writes on their own line and leaves foreign `.tmp-` entries; lockless queries
re-read the list when a named state disappears. New CLI cases in
`scripts/tests/spam-repo-rules-test.py` (inside `spam-core`) failed against the
previous binary and pass now; nine mutants (one per new rule plus manifest, cache
and dependency-selection mutants) are each killed by their case. A committed
format 3 database from the previous release (`tests/spam/data/`) is read and
upgraded through the CLI. **Evidence after the round (2026-12-07, head of the
round):** `make -j6 all` and Clippy clean; `spam-unit` 3,922 checks PASS (VM);
`spam-fuzz-test.sh` seed 0x5a3 × 12,000 PASS (VM, repository lists 2,460 accepted,
result codes 156, command lines 217: the families share one random stream, so the
longer list entries shift the later inputs; 5,591 metadata mutations refused);
`spam-core` PASS with 8,226 commands as `slop` and 8,222 as root (VM); QEMU
`run-test-spam-repo` 45 checks (11 s), `run-test-spam-core` 198 (19 s),
`run-test-spam-unit` 3,922 (148 s against 180 s, see Known issues) PASS. Found
while measuring: trusted-metadata loading is quadratic in the number of targets
entries because of sloplibc's allocator (Known issues).

**Merged PR #109's architecture-overlap fix (2026-12-07, `5ec9dca`):** for one
name and version the targets entries' architecture sets must be disjoint (`any`
overlaps everything), so on one architecture a repository offers at most one entry
per version; discovery, the claimed-name rule and the 512 bound needed no change,
and no fixture published overlapping sets. New CLI case `arch_variants` (three
variants of `hello 1.0.0`, two of its dependency; only the x86_64 archives fetched,
the others deleted from the directory after signing) and a mutant that stops
filtering by architecture, killed. Evidence after the merge: `make -j6 all` and
Clippy (11 SPAM targets) clean; `spam-unit` 3,947 checks PASS (VM); `spam-fuzz`
seed 0x5a3 × 12,000 PASS (VM, targets architecture sets 3,775 accepted); `spam-core`
8,231 commands as `slop` PASS (VM; not rerun as root for the merge); QEMU
`run-test-spam-repo` 45 checks PASS (11 s).

**Round 2 on PR #124 (2026-12-07): merges, maintainer finding P2 and the owners'
answers (D-114 "Round 2"):** merged PR #109 at `4dd05a9` (child references across
interrupted refreshes; no fixture of this branch published a backward reference)
and `stage8-8-profiles` at `f5006b5` (one link budget). Finding P2: discovery now
starts from the chosen version and follows only dependency versions a
requirement admits, so an unavailable dependency of a version that cannot be
chosen no longer blocks an install (exact, series, newest and one level down;
`version_discovery` failed on `6529040`, committed before the fix). The owners
answered D-114's questions 1–9 and A–D; the "current" answers are pinned by named
tests, and three changes are implemented, each pinned by a test committed before
it: a cached archive that fails its check is deleted and fetched again; `repo
remove` keeps a usable trusted state (list format 2, `retained`) and `repo add`
of the same name and root fingerprint resumes from it, so a replayed older
release is refused; superseded trusted states are deleted after each successful
update. New open questions E–I in D-114. Nine new mutants killed. Evidence
(2026-12-07, head of the round): `make -j6 all` and Clippy (11 SPAM targets,
pinned 1.96.0) clean; `spam-unit` 4,009 checks PASS (VM); `spam-fuzz` seed 0x5a3
× 12,000 PASS (VM; repository lists 2,110 accepted, targets architecture sets
3,777); `spam-core` 8,556 commands as `slop` PASS (VM) with the repository
matrices `repo update` 7 and `repo add of a removed repository` 7 checkpoints;
8,552 as root PASS (VM); QEMU `run-test-spam-repo` 45 checks PASS (10 s).

**Round 3 on PR #124 (2026-12-11): merge of `main`, maintainer finding P2 (D-114
"Round 3"):** an exact-version install builds resolver metadata only for the
requested version, so a malformed relation in another version's entry no longer
refuses it; `exact_selection` failed on `ec8ae55`, committed before the fix.
Evidence (Docker x86_64 emulation on the Mac): `make -j6 all` and
`clippy-spam-library` clean; `spam-unit` 4,416 checks PASS; every function of
`spam-repo-rules-test.py` PASS through a local driver; the full `spam-core` suite,
root runs and QEMU suites left to CI.

**Round 4 on PR #124 (2026-12-11): the owners' answers 162–166 and 190 (D-114
"Round 4"; relayed by the project member who forwards the owners' decisions, 2026-12-11):** 162–165 confirm what was built. 166.b: `spam repo remove
--forget NAME` forgets a configured or only remembered repository (`forget` and
the matrix case failed with `unknown option --forget` on `07db15e`, committed
before the change). 190.b: `install NAME` and series requests choose the version
first, so a malformed entry of another version refuses nothing (`version_first`
failed on `2406d54`). The open details are the agent's choices (a)–(j) in D-114
round 4. Evidence (Docker x86_64 emulation): `make -j6 all` and Clippy
(`clippy-spam-library`, `clippy-spam`, `clippy-spam-fuzz`, `clippy-spam-fault`)
clean; `spam-unit` 4,416 checks PASS; `spam-fuzz` seed 0x5a3 × 12,000 PASS
(repository command lines 203 accepted); every function of
`spam-repo-rules-test.py` and the repository matrices (`repo remove --forget of a
removed repository` 6 checkpoints) PASS through a local driver; the full
`spam-core` suite, root runs and QEMU suites left to CI.

**Stage 8 #9 part 3 (D-116, 2026-12-07, branch `stage8-9c-repo-publish`, stacked on
PR #124):** repository publishing. `spam key generate FILE` (kernel randomness,
`FILE` 0600 created exclusively, `FILE.pub`), `spam repo create`, `repo publish`,
`repo sign` and `repo rotate-key` (`spam/src/{date,keyfile,publish,publish_repo,
publish_cli}.rs`). Every command but `create` verifies the directory from the
publisher's `--root-sha256` with the client's rules before signing; releases go
through `DIR/pending/` and are put in place as versioned files, `repository.json`,
then the new root, so clients see the complete old or new release at every step; a
rotated role's files are signed under the old and the new keys; thresholds can be
met by holders who sign separately; expiry dates are always explicit (owner
decisions 1–3; thirteen open questions in D-116 implemented conservatively).
**Local evidence (2026-12-07):** `make -j6 all` (ELF audits including the new
`spam-publish-selftest`) and Clippy on `sloplibc`, `spam-library`, `spam`,
`spam-unit`, `spam-fuzz`, `spam-fault`, `spam-publish-selftest`,
`spam-repo-selftest`, `spam-repo-fixture` clean; test VM as `slop`: `spam-unit`
4,175 checks PASS (253 new) and `spam-core` PASS with 8,425 commands, with the
new matrices publish 7, sign 6, rotate-key 6 and create 7 checkpoints (error and
SIGKILL at each) and no private key in 245 publisher outputs; `spam-fuzz-test.sh`
seed 0x5a3 × 12,000 PASS run in the dev container under Rosetta (171 s; publisher
dates 2,471, private key files 1,910, plans 1,707, publisher command lines 3,428
accepted; 1,960 of 3,000 publisher operations committed without a fault, the rest
recovered from injected failures); QEMU (TCG, dev container) `run-test-spam-publish`
45 checks (14 s and 15 s), `run-test-spam-repo` 45 (10 s), `run-test-spam-unit`
4,175 (145 s of 180 s) PASS. Eleven single-change mutants, each caught by named
cases: key file mode 0640 (unit "key files: modes 0600 and 0644", host `keys`),
`O_EXCL` dropped (unit "an existing FILE without FILE.pub is never overwritten",
host `keys`; it survived the first run, which had no such case), the fingerprint
not checked (unit "a wrong fingerprint is refused", host `usage`), a pending file
signed by nobody extended (unit "hostile: a pending targets file signed by no
targets key"), `repository.json` written before the versioned files (host publish
matrix: `missing:snapshot`), root rotation signed only by the new key (unit flows,
host criterion 9), expiry defaulted (unit flows and thresholds), the targets
version taken from the command line (host `basics`), a threshold reported as met
(unit and host thresholds), a key inside a repository accepted (unit and host key
files), the repository lock not taken (host concurrency). **After merging PR
#109's architecture rule (2026-12-07):** `publish` now decides overlap with the
library's `disjoint_architectures` (build-metadata twins, `any` against everything)
before signing, and refuses an archive listing `any` beside other architectures as
`invalid`; new unit cases (disjoint variants in one and two runs, twins, `any`,
overlap inside one command), a CLI case (`variants`: three disjoint variants of
`hello 3.0.0`, the x86_64 one fetched, installed and run; twins, `any` and a
same-command overlap refused with nothing changed) and variant publishes in the
sequence oracle. Evidence: build and Clippy (11 SPAM targets) clean; test VM as
`slop`: `spam-unit` 4,212 checks PASS, `spam-core` PASS with 8,433 commands (251
publisher commands, no private key in any output; a first VM attempt was killed
by the shared Docker VM's memory limit, the rerun passed); `spam-fuzz` seed 0x5a3
× 12,000 PASS in the container under Rosetta (228 s; targets architecture sets
3,775; 1,864 publisher operations committed, 77 of them architecture variants,
129 publishes refused by the rule as the oracle predicted); QEMU
`run-test-spam-publish` 45 checks PASS in 23 s on the busy Mac, so its deadline is
now 120 s by D-081's rule. **Review round 2 and the owners' answers
(2026-12-07):** the commit step no longer trusts stored pending state: a pending
plan must be the one its root change makes, and every complete release is read with
the client's own update (as an existing and as a fresh client) before anything is
written or put in place, so an edited pending rotation (reproduced for timestamp,
snapshot and targets: it committed a root that made the repository unusable) and a
pending release that expired while waiting are refused with nothing changed
(`expired` names the role); a failed `key generate` write removes its file; signing
seeds live in a fixed-capacity container; a lost timestamp, snapshot or targets key
can be replaced under the root threshold (owners' answer); eleven other answers kept
as built and pinned by tests; a remove-package command is decided but not built.
The new cases failed before the fixes (15 unit checks and the host key-write case).
Evidence: build and Clippy (11 SPAM targets) clean; test VM as `slop`: `spam-unit`
4,270 checks PASS, `spam-core` PASS with 8,440 commands (267 publisher commands, no
private key in any output); `spam-fuzz` seed 0x5a3 × 12,000 PASS in the container
under Rosetta (223 s; 1,773 publisher operations committed, 69 architecture
variants, 116 rule refusals, 75 pending releases tampered with); QEMU
`run-test-spam-publish` 45 checks PASS (15 s). Seven new mutants (plan shape
unchecked, reader check skipped, failed key write kept, seed container growing, a
rotated role's old keys required again, mode bits checked as 070, `repository.json`
changed under a pending release accepted) are each caught by named cases; the
reviewer's two surviving mutants are among them. Not run locally:
`make check`, `make run-tests`, `make repro-check`, `make analyze`, `spam-core` as
root (CI runs them). **Review round 3 (2026-12-07):** the base's round 2 (retained
states, the parent-reference rule) merged without code conflicts; the publisher
commands take their signing inputs as one `Signing` value (and `rotate-key` its key
change as a `KeyChange`) instead of lint suppressions, with no behaviour change; two
interaction cases (TESTING.md) show a lost-key rotation against the parent-reference
rule and interrupted clients, and a removed and re-added repository resuming across
a release, a rotation and a lost-key rotation, each ending in an accepted update or a
clean refusal that later resolves. Evidence: build and Clippy (13 SPAM and sloplibc
targets) clean; test VM as `slop`: `spam-unit` 4,383 checks PASS, `spam-core` PASS
with 8,789 commands (282 publisher commands, no private key in any output);
`spam-fuzz` seed 0x5a3 × 12,000 PASS in the container under Rosetta (233 s; 1,734
publisher operations committed, 76 architecture variants, 130 rule refusals, 99
pending releases tampered with); QEMU `run-test-spam-publish` 45 checks PASS (14 s).
Disabling the client's fast-forward recovery reset makes 7 of the new unit checks
fail. Not run locally: the same four targets as above. **Review round 4
(2026-12-11, the maintainer's P2 and P3):** a pending release that expires after its
publication started (`repository.json` or its root in place; reproduced with a
lost-key rotation stopped at `timestamp-written`, where the live `repository.json`
needs the unpublished root, and at `root-written`) is no longer given up: `repo sign`
puts its signed files in place and fails `expired` naming the roles to renew
(the owners' answer 194.a, relayed by the project member who forwards the owners' decisions, 2026-12-11); an untouched one still is.
Next metadata versions are checked: a role at 2^64−1 that a release must advance
fails `invalid`, a timestamp renewal beside an exhausted targets or snapshot version
works (before, both aborted on an overflow). Tests first, failing before the fixes:
`spam-unit` 36 P2 checks failed and the run aborted at
`publish_repo.rs:516: attempt to add with overflow`; the host case `expired_resume`
failed on the old advice. After: build and Clippy (`spam-library`, `spam`,
`spam-unit`, `spam-fuzz`, `spam-fault`, `spam-publish-selftest`; `keyfile.rs` now
reads hex pairs with `as_chunks`, which Clippy 1.100 requires) clean; `spam-unit`
4,885 checks PASS (dev container); the host cases `keys`, `thresholds`,
`expired_resume` (error and SIGKILL), `lost_key` and `retained` PASS run alone in the
dev container. Not run locally: the whole `spam-core` suite, `spam-fuzz`, QEMU,
`make check`, `make run-tests` (CI runs them). **Round 4 follow-up (2026-12-11, an
independent review):** a given-up release names the versioned files it already
wrote; the suggested renewal covers the closed role set and names its keys; a
root-only release stopped at `root-written` is tested; stale comments and docs
corrected; `expired_resume` gives each variant its own window (32 s in the dev
container). New cases failed first (6 unit checks); after: `spam-unit` 4,921 checks
PASS, Clippy clean, the host cases `expired_resume`, `keys`, `thresholds`,
`lost_key`, `retained` PASS. The reviewer's mutant (`published` without its root
branch, the re-check removed) now fails 5 checks; the re-check alone is defence in
depth that no test reaches (code comment).

**Stage 8 #9 part 4 (D-130, 2026-12-11, branch `stage8-9d-repo-unpublish`, stacked on
`stage8-9c-repo-publish`, PR #126):** the owners answered questions 152–161 (relayed
by the project member who forwards the owners' decisions, 2026-12-11). Built:
`spam repo unpublish DIR NAME[@VERSION] … --reason TEXT [--all-versions]
[--ignore-dependents]` (a release through the publish flow: keys, thresholds,
pending, checkpoints), the signed removal records in targets (`removed`, format
number unchanged), the never-again rule in `repo publish`, `spam repo clean DIR`
(deletes only archives of removed entries), and the client warnings (`update`'s
`disappeared`, `check`'s `unpublished`, `info`'s `removal`/`removed`). Twelve agent's
choices and three open design questions awaited the owners (D-130; fifteen and four
after the review round below). Evidence (dev
container, Rosetta): build and Clippy (`spam-library`, `spam`, `spam-unit`,
`spam-fuzz`, `spam-publish-selftest`, `spam-repo-fixture`, `spam-repo-selftest`)
clean; `spam-unit` 5,116 checks PASS; `spam-fuzz` PASS on the default seed
(targets architecture sets 2,436; publisher operations committed 1,834, of them 113 removals; 134 refused as the oracle predicted; 5,591 single-bit metadata mutations refused); the host suite `spam-unpublish-test.py` PASS run alone (6 checkpoints
with error and SIGKILL, no private key in 68 outputs). After merging the base at
`d808174` (PR #124's `repo remove --forget` and `install::chosen_version`, PR #109's
trusted state): the same build and Clippy targets clean; `spam-unit` 5,184 checks
PASS; `spam-fuzz` PASS (targets architecture sets 2,404; publisher operations
committed 1,823, of them 111 removals; 111 refused as the oracle predicted; 5,591
single-bit mutations refused); the host suite PASS with two new cases (install by
exact version, series and bare name never chooses a removed version and says
not-found without the reason; `repo remove --forget` and `repo add` give no
`disappeared` warning, and `check` reports the removals from the fresh state), no
private key in 70 outputs. Eight single-change mutants
(the never-again rule, a package beside its record, an empty `removed`, one record
per dropped entry, earlier records kept, adding and removing together, the
dependents rule, an operand covered by another) are each caught by named cases; the
earlier-records mutant first survived and a case was added for it. Not run
locally: the whole `spam-core` suite (its publishing suite runs a Slopinux program,
which Rosetta cannot execute: "bss_size overflow"), QEMU suites, `make check`,
`make run-tests` (CI runs them).

**Review round of PR #166 (2026-12-12, D-130):** an independent review found two
P2 and nine P3 points; each was reproduced first (a failing test committed before
its fix). Built: every command that signs or completes a pending release reports
each entry it adds and each removal record it adds, with the reason, whichever
command made it (before, a co-signer completing a removal, or a renewal file
swapped for a removal, saw `unpublished: []`); a pending release whose plan lists
root (a key rotation or a renewal with root) is refused if its targets file
changes entries (choice 14); a repository whose signed removal records name a
package keeps the name, so `install` stops with not-found and the reason and a
later repository's package of that name is not chosen, and `info`/`search` show
the removal (choice 13; search's JSON gains `removed`); `info` shows only the
reasons of the repository that holds the name (choice 15); the dependents rule
counts what a removed entry provides when its other lists do not parse; `--reason`
is 1 to 4,095 bytes (the command line's bound); `repo clean` gets an interruption
matrix. A co-signer adding entries blindly is also a defect of the base branch
(D-116); a targets-only renewal and a publish or unpublish still cannot be told
apart from the plan (open question 4). Measured (Rosetta, `Targets::parse`):
1,000 / 2,000 / 4,000 removal records 1.6 / 6.5 / 23.0 s, package entries 5.0 /
17.6 / 66.4 s, quadratic (sloplibc allocator); a hostile repository within the
limits can stall a client for minutes (reported, not fixed). Evidence (dev
container, Rosetta): Clippy of the seven SPAM targets clean; `spam-unit` 5,227
checks PASS; `spam-fuzz` PASS on the default seed (repository selections found
3,400; publisher operations committed 1,823, 111 removals, 111 refused as the
oracle said, 88 tampered pending releases; 5,591 single-bit mutations refused);
host suites `spam-unpublish-test.py` (unpublish 6 and repo clean 2 checkpoints,
no private key in 102 outputs), `spam-publish-test.py` and `spam-repo-test.py`
PASS with the developer driver standing in for running the installed slophello
payload (Rosetta cannot run it); `make decisions-check` PASS. The reviewer's three
surviving mutants (record architecture, clean's unread guard, `offers()` without
`usable_on`) now each fail a named case. Not run locally: the whole `spam-core`
suite, QEMU suites, `make check`, `make run-tests` (CI runs them).

**Stage 8 #10 part 2 (D-118, 2026-12-07, branch `stage8-10b-http-repos`, stacked on
PR #126 and containing PR #111):** `http://` repositories in the commands. `spam repo
add NAME http://URL --root-sha256 HEX [--mirror URL …]` (mirrors and progress per the
owner's answers of 2026-12-07); metadata over HTTP with the TUF workflow unchanged
(root files and `repository.json` bounded at 64 and 16 KiB, snapshot and targets
fetched with their signed length and SHA-256); install downloads the chosen archives
5 at a time with their signed size and SHA-256 into in-memory files (`memfd_create`,
new in sloplibc), so nothing reaches the disk before verification and a kill leaves
nothing; `repo list`, `search`, `info`, `check` and cached installs use no network;
progress on standard error only on a terminal and without `--json`; list format 2
only for lists with an HTTP repository (`mirrors`, reserved `"ca": null`); network
failures stored as `transport:ROLE:net-…` and named per server in messages.
Fifteen open questions (D-118 A–O) were implemented conservatively (answered on 2026-12-07; see the next paragraph). **Local results
on `693a644` (the branch merged with PR #126 at `61624c2`):** `make -j6 all` (every
ELF audit) and `make clippy` (17 crates) PASS; in the test VM under TCG as uid 1000:
`spam-unit` PASS 4,911 checks (116 s), `spam-http-repo` (`make spam-http-repo-run`'s
runner) PASS 573 commands (63 s), `spam-core` PASS 8,432 commands (427 s);
as root: `spam-unit` 4,911 (108 s), `spam-http-repo` 573 commands (63 s, user scope via `--user`), `spam-core` 8,428 commands (426 s), no SKIP; `spam-fuzz` PASS with every family × 12,000 under Rosetta (214 s; the
HTTP repository transport family ran 500 scenarios, 222 accepted, all equal to the
local-transport oracle); `run-test-spam-http` PASS 39 checks under TCG (12 s on `693a644`;
`run-test-spam-repo` 45 and `run-test-spam-publish` 45 checks PASS too, 12 and 15 s). libc-test with the new `memfd_create` checks: the normal and
UBSan builds PASS in the test VM; the two debug-allocator builds exceeded the runner's
60 s per run under TCG (all four builds include the same checks; CI runs them
natively). Twelve single-change mutants in a scratch copy, each caught by a named
test: the metadata size bound (spam-fuzz HTTP transport, `Huge`; the host suite was
killed for memory), an unverified archive written to the cache (host: an archive
signed by an unnamed key kept out of an existing cache), metadata parsed before its
signatures (unit "signature first", added after the mutant survived every existing
suite), 6 transfers (host parallel peak 6), the `Range` offset unchecked (host
wrong-range case), 64 redirects (host 6 redirects), a download file left in the
working directory (host stray-file check), `search` opening a connection (host: a
request reached the server), the 404 rule removed (unit classes, host), metadata
fetched without its digest (host wrong targets file on a mirror), progress with
`--json` (host pty case), unescaped names in progress (unit). Existing tests changed:
`repo-config-cases` (`http://` accepted; "format 2 refused" became "format 3
refused"; error lists extended), `spam-repo-test.py` usage (`http://` no longer
expected to be refused), the list and command-line fuzz generators (URLs, mirrors).
Not run locally (owner's rule; CI proves them): `make check`, `make check (root)`,
`make run-tests`, `make analyze`, `repro-check`.

**Stage 8 #10 part 2, review of PR #129 and the owners' answers (2026-12-07):**
fixes for the independent review's nine items and the maintainer's two findings,
and the owners' answers to D-118's questions (D-118 decisions 7–13). The download
library (#111's code) never continues a file without a known SHA-256 on another
server, retries a continued file that does not match once from zero on the same
server, starts no job after a failure (`Options::stop_after_failure`) and bounds
each job over all its mirrors (`Options::job_limit_ms`, 3,960 s with 8 mirrors).
`spam`: the next server after a stale or broken copy (passes, D-118's table), the
main URL's 404 for the next root is final, the pinned root looked for on every
server at `repo add`, archives only from the repository's own servers (full URLs
refused; a local repository makes no request), `repo set-mirrors`, one stored form
per URL, no stale 404 detail in messages, each server's own reason. Merged with
#111 at `ecbe6c0` and with #126 at `009845a` (containing #124's round 2): a list
with an HTTP repository is now format 3 on top of #124's format 2 (D-118 question
10), and the merge's resolution fixed `repo add`'s pre-write list check, which
still counted a resumed repository's retained entry (found by the new re-add
test). **Local results on the merged head (`ee7d49c` plus docs):** `make -j6 all`
(every ELF audit) and `make clippy` (17 crates; no `allow(clippy…)` left on the
branch) PASS; test VM under TCG as uid 1000: `spam-unit` 5,159 checks (122 s),
`spam-http` 349 (32 s), `spam-http-repo` 783 commands (159 s), `spam-core` 8,788
commands (408 s); as root: 5,159 (147 s), 349 (32 s), 783 (159 s), 8,784 (416 s),
no SKIP; `spam-fuzz` every family × 12,000 PASS under Rosetta (221 s; the HTTP
repository family ran 750 scenarios, 580 with 2 to 4 servers, 569 accepted, each
equal to the model); QEMU under TCG: `run-test-spam-http` 39 checks (10 s),
`run-test-spam-repo` 45 (10 s), `run-test-spam-publish` 45 (13 s). Before the
merge (`04af37a`): the same VM suites PASS (unit 4,985, library 349, HTTP
repository 766, core 8,432 / 8,428 as root). Each new host-suite group fails on
the merge base `6835d03` and passes after (splice, stop after failure, messages,
next server, next root, pinned root, per-file limit, own servers, set-mirrors);
the 128 MiB group and the "as built" group pass on both (missing coverage and
unchanged behaviour). Mutants: 15 new ones, each killed by a named test (N15 only
after a request-count assertion was added); the reviewer's M04 (no 128 MiB
pre-check) is now killed by `size_bound`; rerun on the merged head, my twelve
mutants of round 0 and the reviewer's other twelve are all killed again (the
reviewer's M12, "a local repository's full URL refused", no longer applies: that
is now the rule). Existing tests changed: five library
checks (resume rules), the host suite's mirror probe, stale-first and parallel
cases, two `http-repo-cases` checks (full URLs, a download never started),
`repo-config-cases`' unknown format (now 4), #124's "format 3 unknown" check.
Out-of-memory under `ulimit -v` was not tested (in-memory file pages do not count).
Intermediate commits `06a04bb`–`c2ac349` do not build alone. Not run locally:
`make check`, `make check (root)`, `make run-tests`, `make analyze`, `repro-check`.
**Follow-up (PR #130's reviewer's remark, 2026-12-07):** the per-file limit did not
cover the root files asked of one server at a time (the pinned root at `repo add`,
the next root's main URL) or a metadata file fetched again in a later pass; tests
first (`root_limits` in `spam-http-repo-servers.py`: before the fix 15.1 s, 13.1 s
and 13.8 s for a 10 s limit, the last ending in `rollback:timestamp`), then
`HttpRepository` keeps the time spent per file over every server and pass (after:
10.0 s each; a mutant dropping the budget is killed). Focused suites on the fix:
`spam-unit` 5,159 and `spam-http-repo` 792 commands as uid 1000 and as root (VM),
`spam-fuzz` × 12,000 PASS (238 s, 750 HTTP scenarios), `run-test-spam-http` 39
checks (11 s), Clippy PASS. D-118's worst cases corrected (one update ≈ 4.4 h
without a rotation, was 38 h).
**Merge of the base into PR #129 (2026-12-11):** `stage8-9c-repo-publish` at
`d808174` (#124's `repo remove --forget` and version-first install, #109's
format 1 trusted state with `references`, #126's docs) merged as `eb51292`;
conflicts in `cli.rs`, `repo_cli.rs`, `repo-list-fuzz.rs` and four docs were
both sides' additions, kept together. Follow-ups: `forget_http()` in
`spam-http-repo-servers.py` (`repo remove --forget` of a configured and of a
remembered HTTP repository: entry, mirrors and every state file of the name gone,
no request, added again fresh), the README's `list.json` shape (it lacked
`mirrors`/`ca` since 175.b), and the "one read past the deadline" case restored:
since 192.b no lookup could hold the loop past the deadline, so the case no longer
reached its scenario; it now uses another file's hashing (32 MiB, 191.a) as the
blocking step. A local mutant that ends the file one pass late (the third round's
bug) fails only that case (3.144 s, with the hashed file at 3.144 s; 3.00 s
without it), and the old case passed against the same mutant. Local (Docker):
`make -j6 all`, Clippy for `spam-library`, `spam-unit`, `spam-fuzz`, `spam`,
`spam-http-test`, `spam-unit` 5,368 checks, `spam-http` 387, `spam-fuzz-run`
with `SPAM_FUZZ_COUNT=3000` and `decisions-check` PASS; every section of
`spam-http-repo-servers.py`, the main suite's `mirrors()`, `parallel()`,
`mixed_order()`, `criterion9_over_http()`, and #124's `forget` and
`version_first` run over HTTP, PASS through the scratch driver. Not run: the rest
of `spam-http-repo`, `make check`, `run-tests`, the VM and QEMU suites.
**The owners' batch 7 on PR #129 (2026-12-11, relayed by the project member who
forwards the owners' decisions):** D-118's open questions answered (decisions
14–19). Confirmed as built: 167.a, 168.a, 169.a, 172.a, 173.a, 176.a, 188.a,
191.a. Built, tests first, each failing before its fix: **192.b** every name lookup
is cut at the earliest limit of the running downloads (`net::Resolver::cap_at`; a
1.5 s file beside another file's lookup at a silent name server ended at 5.83 s,
now 1.50 s with `job-timeout`); **171.b** a full archive URL makes only that
package unavailable (`repo add` used to fail with "names an archive by a full
URL"; now the update succeeds and install is `unsupported` with no request);
**175.b** the list is format 2 only, with `mirrors` and `ca` in every entry
(6 unit checks and the fuzz's "format 3 accepted" failed before); **170.b** an
update fails whenever the main address is down (before: 2 unit checks, the fuzz
model, `root_lookup`'s freeze case, `main_down` and `mirrors()`'s primary-down case
failed). The gaps are built with the strictest reading and recorded in D-118 as
the agent's choices, awaiting the owners: what "down" covers (any failure that is
no answer about the file) and its reach (every metadata file of `repo add` and
the update in a pass that asks the main URL, not archives); what the user sees
for a full-URL package (as a local directory: update silent, `search`/`info`
show it, install `unsupported`); the list reading (#124's format 2 read as no
mirrors, mixed entries refused, format 3 refused as unknown); a lookup started
after the earliest deadline fails at once. 174.b (the per-attempt limits as
user settings) is not built on this branch; D-132 builds it on
`stage8-12d-config` (Stage 8 #12 part 4). Host cases that
stopped the main URL only to reach a mirror now let it answer instead (404, a
junk `repository.json`, a root over its bound). Local (Docker, x86_64 emulation):
`spam-unit` 5,300 checks, `spam-http` 385, `spam-fuzz` × 3,000 (188 HTTP
scenarios), Clippy for `spam-library`, `spam-unit`, `spam-fuzz`, `spam` and
`spam-http-test`, and every section of `spam-http-repo-servers.py` plus the main
suite's `mirrors()`, `parallel()`, `mixed_order()` and `criterion9_over_http()`
(through a scratch driver; `basics()` runs a payload, which emulation cannot) all
PASS. Not run: the rest of `spam-http-repo` (`basics()` and the cases that use its
state), `make check`, `make run-tests`, the VM suites, `spam-fuzz` at its default
count.
**Third review round of PR #129 (2026-12-11, independent review):** tests first,
each failing on its parent: a file whose bytes arrived before its 3 s deadline while
another job's lookup blocked the loop failed with `job-timeout` (4.24 s); after the
fix (one more read of a ready socket past the deadline) it completes. That fix
first kept such a file waiting a further loop pass (5.26 s); now it ends right
after the read (3.22 s). A silent-server case catches a missing deadline in the
`poll` timeout (5.02 s with that mutation, 1.51 s without), timing margins
widened, `--repo-batch`'s ignored options documented, and D-118 now states the
remaining bound (another job's blocking steps; up to 540 s for archives with
defaults), which awaits the owners. Local (Docker): `spam-http` 379 checks and
`spam-unit` 5,254 PASS, `clippy-spam-library` and `clippy-spam-http-test` clean;
not run: `make check`, `make run-tests`, the VM suites.
**Second review round of PR #129 (2026-12-11):** the per-file deadline did not
hold on an always-readable socket, during a lookup (first or after a redirect) or
per archive in a mixed batch (every archive got the largest server count's
limit). Tests first in `spam-http-test.py` (`deadline_cases`; before the fix, for
a 1.5 s limit: 11.01 s ending in `total-timeout`, 6.02 s and 6.02 s ending in
`resolve`; a two-server archive next to a nine-server one ended in
`total-timeout` at 2.00 s), then the scheduler checks the deadline before
readiness, `http::Fetch` carries it into the transfer, and `download::Job` has its
own `limit_ms` (replacing `Options::job_limit_ms`). After: 1.51 s × 3, 1.51 s and
5.01 s (limit 5.0 s) for the nine-server archive. Locally (Docker, x86_64
emulation): `spam-http` 367 checks and `spam-unit` 5,159 PASS, Clippy PASS for the
test program; `clippy-spam-library` fails only on `keyfile.rs`'s `chunks_exact`
under Clippy 1.100 (not this change). Not run locally: `make check`,
`make check (root)`, `make run-tests`, the VM suites, `spam-http-repo`, `spam-fuzz`.

**Stage 8 #12 part 2 (D-134, 2026-12-12, `stage8-12b-upgrade`, stacked on PR
#129):** `spam outdated`, `spam upgrade [NAME]` and optional dependencies shown as
recommendations at install and upgrade, with the owners' answers 6, 7 and 15
(relayed by the project member who forwards the owners' decisions, 2026-12-06).
The base already had `spam update` (= `repo update`, answer 7) and `install
--with-optional`. `outdated` compares each installed name's newest version with
the repository `install` would use, from the metadata of the last update (no
refresh; each repository's update time is shown); `upgrade` installs each newer
version as `install NAME` does and removes the replaced version unless it is
pinned (pinned names are held), protected or still needed; one generation switch.
Nineteen agent's choices, (a)–(s) of D-134, and the independent review's seven
questions await the owners (operands, series, pre-releases, several versions,
reasons, default, pins, "still needed", source repository, metadata age,
unavailable repositories, output, recommendations, confirmation, conflicts, build
metadata, the source repository by configured name, optional selection, a full
upgrade above the package limit). Not built (other parts of #12): history/rollback/clean,
configuration, `doctor`, environments, completion, metapackages; lockfiles and
export/import are #12 part 3 (D-135). (All seven parts are combined on
`stage8-12-management` since 2026-12-12.) Local evidence (Docker,
x86_64 emulation): build and ELF audit of `spam` and `spam-fault`; Clippy for
`spam-library`, `spam`, `spam-unit` and `spam-fuzz` clean; `spam-unit` 5,387
checks PASS (19 new); `spam-fuzz` × 3,000 PASS (command lines with `upgrade`/
`outdated`); `decisions-check` PASS; through a scratch driver (not committed) the
new `spam-upgrade-test.py` PASS, 416 commands, including error and SIGKILL at each
of the upgrade's 24 checkpoints, and `spam-repo-rules-test.py` PASS, 261 commands,
with the new binary. Two mutants caught (`newer` without the not-older check: 5
unit checks and the host case fail; removal ignoring protection: the host case
fails). Not run locally: `make check`, `make run-tests`, the rest of `spam-core`
(its earlier parts and `spam-repo-test.py`'s `basics()`, `spam-versions-test.py`
and `spam-profiles-test.py` stop where they run an installed program, which the
emulation cannot: `rosetta error: bss_size overflow`), `spam-http-repo`, the VM
suites, `spam-fuzz` at its default count (CI pending).
An independent read-only review of this part (2026-12-12) found no P1, three P2
and nine P3; the fix round, each code change behind a test that failed first:
an upgrade counts the 512-candidate limit per name as `install NAME` does (it
refused two names of 257 versions each before); an upgrade above the 256-version
package limit is refused with the limit, the counts and `spam upgrade NAME` (the
limit applies while planning, because the replaced versions are part of the
solved selection; `outdated` says such a full upgrade is refused); "still needed"
is decided by name, so a replaced version another package requires by name is
kept even when a different name provides that version; `outdated` never shows
an available version older than the installed one and says why a newer
pre-release is not taken; the recommendation line is a neutral statement with
`installed`/`not installed`. New host cases pin 1.9.0 → 1.10.0, the pre-release
cases, the first repository dropping or expiring a name, conflicts, a pinned
dependency installed beside its pin and the limits. Evidence (Docker): Clippy for
the four targets clean; `spam-unit` 5,387 checks PASS; `spam-fuzz` × 1,000 PASS;
`decisions-check` PASS; `spam-upgrade-test.py` PASS, 501 commands;
`spam-repo-rules-test.py` PASS, 261 commands; the review's mutants M7 (versions
compared as text) and M2 (the pre-release rule removed) are killed by the host
suite.

**Stage 8 #12 part 3 (D-135, 2026-12-12, `stage8-12c-lock`, stacked on
`stage8-12b-upgrade`):** `spam lock`, `spam unlock`, `spam export FILE` and `spam
import FILE`, with the owners' answers 8 and 9 (relayed by the project member who
forwards the owners' decisions, 2026-12-06). The lockfile is
`STATE/profiles/NAME/lock.json` (format 1, canonical JSON: every installed record's
name, version and archive SHA-256); while it exists every record an operation would
add must be a lock entry, or the operation is refused with `locked` (checked where
install, upgrade and import choose versions, on every plan, before staging and in
`Store::publish`); `unlock` restores the earlier behaviour exactly. The export file
is `# spam export 1` and one `NAME@VERSION` per explicitly installed record; `import`
installs exactly those versions through `install NAME`'s path, all or nothing, into
a profile without packages. Both file formats are new stored formats: they are the
first two questions of D-135 for the owners; nineteen agent's choices, (a)–(s),
and four questions from the independent review await the owners. `import` downloads archives: when this branch meets
`stage8-12d-config` (`cli::downloads()`), `import` goes into that list with
`upgrade`. Local evidence (Docker, x86_64 emulation): build and ELF audit of `spam`
and `spam-fault`; Clippy for `spam-library`, `spam`, `spam-unit` and `spam-fuzz`
clean; `spam-unit` 5,453 checks PASS (66 new); `spam-fuzz` × 3,000 PASS (new
families: lockfiles 210 and export files 285 accepted mutants, all canonical; command
lines with `lock`/`unlock`/`export`/`import`); `decisions-check` PASS; through a
scratch driver (not committed) the new `spam-lock-test.py` PASS, 668 commands,
including error and SIGKILL at each checkpoint of `lock` (4), `unlock` (3) and
`import` (31), and with the new binary `spam-upgrade-test.py` (416 commands) and
`spam-repo-rules-test.py` (261) PASS. Two mutants caught (`Lock::allows` accepting
everything: 6 unit checks and the host suite fail; the lockfile parser without its
canonical-form check: 2 unit checks, the fuzz family and the host suite fail). Not
run locally: `make check`, `make run-tests`, the rest of `spam-core` (it stops where
it runs an installed program under the emulation), `spam-http-repo`, the VM suites,
`spam-fuzz` at its default count (CI pending).
After merging part 2's independent-review fix round (the lock filter and the
package-limit refusal combined in `upgrade::plan`; `held_back` only where no
newer version exists, so `locked` is unchanged): Clippy for the four targets
clean; `spam-unit` 5,453 checks PASS; `spam-lock-test.py` PASS, 668 commands;
`spam-upgrade-test.py` PASS, 501 commands; `spam-repo-rules-test.py` PASS, 261;
`decisions-check` PASS.
An independent read-only review of this part (2026-12-12) found no P1, no P2,
five P3 and three surviving mutants; the fix round, each code change behind a
test that failed first: `import` reads every file `export` can write (the bound
is now the largest export, 65,552 bytes, and `export` writes only what reads
back; it refused 65,552 bytes with "at most 64 KiB" before); a resolver failure
is `locked` only when the same solve with the entries the lock left out succeeds
(a missing dependency was `locked` with "spam unlock removes the lock" before;
now `dependency`, as without the lock); a lockfile in a profile without a
generation is seen by planning, `check` and `unlock` (before: the dry run
succeeded, `unlock` said the file did not exist, `check` passed with a damaged
one); a header-only import into a profile with packages is refused `exists`
(it succeeded before); `import` counts candidates per name as `install NAME`
does (two names with 257 listed versions each were refused before) and explains
the 256-version limit with the numbers (it said only "package limit"). New host
cases kill the three surviving mutants (a lockfile placed while the process is
held after the commit step's check; hostile `.tmp-` entries). Evidence (Docker):
Clippy for the four targets clean; `spam-unit` 5,458 checks PASS;
`spam-fuzz` × 1,000 PASS (lockfiles 72 and export files 92 accepted);
`decisions-check` PASS; `spam-lock-test.py` PASS, 756 commands;
`spam-upgrade-test.py` PASS, 501; `spam-repo-rules-test.py` PASS, 261.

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
**Stage 8 #13 part 3 (D-115, 2026-12-07):** the new Rust library `sloptls/` parses
X.509 certificates in strict DER, validates a TLS server's certificate list against
trust anchors from a PEM file (RFC 5280 §6, step table in [docs/sloptls/README.md](sloptls/README.md)) and
checks the host name (RFC 9525), within the owners' answers of 2026-12-07 (subjectAltName
only; no SHA-1 or RSA under 2,048 bits; name constraints refuse the chain; at most 8
certificates; strict validity; pinned server certificates accepted); the 17 open
questions (D-115 O-1 to O-17) and the review's A–H were first implemented as the
conservative choice; the owners answered them all on 2026-12-07 (fix round 2 below).
Branch `stage8-13c-x509`, stacked on PR #114. API for part 4/5:
`TrustAnchors::from_pem` (returning `LoadedAnchors` since fix round 2), `ServerName::parse`, `verify_server`, `ServerKey::schemes`/
`verify`. Local evidence (x86_64 container under Rosetta; the test binaries run there):
`make -j6 all` builds and ELF-audits `sloptls-test`, `sloptls-test-ubsan` and
`sloptls-fuzz`; Clippy (warnings denied, `undocumented_unsafe_blocks`) clean on the library
and the three programs; `make sloptls-test-run` PASS 839 checks in both builds (normal
and UBSan-trap sloplibc and slopcrypto); `make sloptls-fuzz-run` PASS (seed 0x5115, 12,000 inputs per
family: 3,240 mutated certificates parsed, 11 still signed and all with an unchanged
tbsCertificate, 12,000 chain mutations, 12,000 PEM files, 12,000 hosts plus 24,000 IP
round trips; about 9 s under Rosetta). The 109 generated chains were checked against
`openssl verify` by their generator (84 agree, 25 named exceptions in 19 classes); RFC
5280 C.1–C.3 and RFC 8448's three certificates are in the suite. The author's eleven
single-change mutants each failed the suite; of the independent review's fourteen,
three survived at `cfeef70` (see the fix round below and TESTING.md). Not run locally (owner's
rule): `make check`, `make run-tests`, `make repro-check`, the full `make analyze`; CI
runs them on the pull request.
**CI fix (2026-12-07):** CI's `make check (root)` on `cfeef70` (run 47767101840) failed
`ubsan-trap-run`: `sloptls-test-ubsan` was linked with the plain `start.o` and
`libsloplibc.a` (the `RUST_PROGRAM` macro hard-wired them; only slopcrypto was the UBSan
build), and its 46 own symbols, mangled with the crate name `sloptls_test_ubsan`,
matched the suite's "sanitizer runtime" pattern; no foreign symbol was linked in. The
macro now takes the sloplibc start object, archive and crate name as optional
arguments (every other program's rule is unchanged, checked against `make -pn`), the
variant links the UBSan sloplibc and keeps the crate name `sloptls_test`, and
`ubsan-trap-run` now builds it first. Locally: `make ubsan-trap-run` FAIL before (the
same three problems, report `ubsan-trap-20261207T065811Z-680.txt`) and PASS after on the
rebuilt binary (`ubsan-trap-20261207T065934Z-35.txt`: UBSan start object, sloplibc and
slopcrypto, no plain archive, 0 matching symbols, 501 `ud2`); `make sloptls-test-run`
PASS 839 checks in both builds; Clippy on the four sloptls targets clean; every
`#![no_std]` crate root (15) covered by a Clippy target; `make all` up to date with all
audits; the three sloptls binaries byte-identical across two build directories.
**Review of #123, fix round 1 (2026-12-07, D-115):** the independent review found no
wrong accept, crash or unsound `unsafe`; its findings were wrong refusals, test gaps and
documentation. Fixed: an anchor's refused key is reported at `Anchor` (it was blamed on
the received certificate); RSA keys go through slopcrypto's key checks at validation, so
an even modulus is refused there (`InvalidPublicKey`; it used to pass until
`ServerKey::verify`); dashed lines, `#` comments and other text outside PEM blocks are
ignored as RFC 7468 §2 requires (a separator line refused the whole anchor file).
Added: generated cases for the anchor's role (no basicConstraints, no keyUsage, no
keyCertSign, clientAuth only, unknown critical extension), algorithm identifiers that
differ only in their parameters, anchor key refusals (RSA-1024, P-521, even modulus),
an even-modulus server key, and cases pinning today's behaviour for the review's open
questions B, C, D and G; unit tests for those and for question A (a synthetic bundle);
an oracle in `sloptls-fuzz` for accepted mutated chains (from the generator's record of
real signers, validity and names, 172 accepted mutated chains in the seed-0x5115 run).
The review's questions A–H are in D-115 next to O-1 to O-17; docs/sloptls/README.md §8a tabulates
their practical consequences, including that the container's Mozilla bundle (113 roots)
cannot be loaded as an anchor file because seven roots cannot be parsed (question A).
Local evidence: the new tests run against the library of `a122abc` failed 14 checks
(anchor key positions, the even modulus, PEM text, the RFC 5280 C.1 path) and pass after
the fixes; `make sloptls-test-run` PASS 904 checks in both builds; `make
sloptls-fuzz-run` PASS; `make ubsan-trap-run` PASS; Clippy on the four sloptls targets
clean; the generator's 125 chains: OpenSSL agrees on 94, 31 named exceptions in 21
classes. Mutants at `f4f9e26`: all 16 non-equivalent ones (the author's eleven, the
review's two non-equivalent survivors, three reverting this round's fixes) fail
`sloptls-test`; the review's third survivor (the issuer-name recheck) is equivalent and
is kept as defence in depth.
**Fuzz reports on #123 (2026-12-07):** two `sloptls-fuzz` failures were reported, the
chain oracle at 40,000 inputs on `9faa5c3` (anchor `inter-badsig`) and the x509 oracle
with seed 0x63 on `cfeef70`. Both are oracle false positives; sloptls and slopcrypto are
unchanged. The first: an anchor whose own signature is bad but whose key signed the
chain is accepted, as RFC 5280 6.1.1(d) and docs/sloptls/README.md §5 say (OpenSSL accepts the same
chains with `-partial_chain`, and its own signature fails under `openssl verify`); the
oracle disqualified such anchors. The second: a splice of `leaf-partial-wildcard`
rebuilt `leaf-policies` byte for byte, a genuine certificate of the same issuer; the
oracle expected the original tbsCertificate. Fixed in the fuzz runner (oracles model
the rules: signed by that key, anchor rules; failures print their inputs; near-valid
mutations; per-oracle counts with asserted minimums) and in the generator (each
certificate's signer; cases for anchors and pinned certificates with a bad own
signature, and a bad link into an anchor in the received list, which a mutant showed
only the fuzz oracle caught). Evidence: `make sloptls-test-run` PASS 911 checks in
both builds; `sloptls-fuzz` seed 0x5115 × 12,000 PASS (counts in TESTING.md);
200,000 inputs per family PASS with seeds 0x2026, 0x5115, 0x63, 0xbeef, 0xdead and 1
(accepted-chain oracle about 24,800–25,000 times each); 128 chains, OpenSSL agrees on
97; `make ubsan-trap-run` PASS; Clippy on the four sloptls targets clean (CI at
`454cbf6` failed on a `doc_lazy_continuation` lint in the fuzz runner, fixed in
`9e2501a`). Mutants: 16 of 18 failed `sloptls-test` before the new case, all 17 non-equivalent
ones with it; `sloptls-fuzz` catches 14 of 18.
**Fix round 2 of #123 (2026-12-07, D-115):** the maintainer's review of `a8d6816` (P2:
an iPAddress entry of the wrong length next to a matching dNSName was accepted because
matching skipped it; P3: unique identifiers' unused bits were not checked) and the
owners' answers to every open question. sloptls now checks every subjectAltName
GeneralName form and every BIT STRING's unused bits when parsing (docs/sloptls/README.md §4a), and
implements the answers: O-1 (no extendedKeyUsage accepted), O-6 and B (certificates
after the anchor point ignored; only the 8-entry and 64 KiB input limits still apply to
them), D (the next matching anchor is tried; if all fail, the error of the first whose
key verified), A (anchor-file certificates the parser refuses are skipped and reported
with their line), O-14 (GeneralizedTime before 2050 accepted), O-16 and G (an anchor's
own signature never judged); the others are confirmed as implemented. API changes:
`TrustAnchors::from_pem` returns `LoadedAnchors` (`into_parts()` gives the anchors and
the skipped blocks), `AnchorErrorKind::Certificate` became `NoUsableCertificate`,
`ErrorKind::UnusedCertificates` is gone. The fuzz driver uses its seed as given (it ran
`seed | 1`). Evidence: `make sloptls-test-run` PASS 1,168 checks in both builds; the new
tests run against the library before the round fail 98 checks (P2/P3) and 50 (owners'
answers); 168 generated chains, OpenSSL agrees on 125 (128 and 97 before; five
exception classes are gone because those cases now agree); `make sloptls-fuzz-run` PASS
with every new oracle exercised (counts in TESTING.md); 200,000 inputs per family PASS with seeds 0x5115, 0x2, 0x3, 0x63 and 0x1 (accepted-chain oracle about 48,700–49,000 times each, about 27,000 with ignored certificates, about 2,300–2,400 at a later matching anchor; about 230 s each); `make
ubsan-trap-run` PASS; Clippy on the four sloptls targets clean; 34 mutants, all 33
non-equivalent ones fail `sloptls-test`, `sloptls-fuzz` catches 25; the container's
Mozilla bundle loads 107 of 113 roots, 6 skipped for serial number 0 (docs/sloptls/README.md §7).
**Fix round 3 of #123 (2026-12-11, D-115):** `main` merged; the maintainer's review of
`9da4a66` (2026-12-07). P3 fixed: a PEM block over the certificate size limit had only
its alphabet checked, so bad padding or an incomplete final quartet counted as a skipped
certificate and a bundle with another usable certificate loaded; now its base64 is
checked in full and such a file is refused with `BadBase64`, as with a block of
ordinary size. P2 not built, by decision: an email entry with a quoted local part
holding a space or an `@` (`"john smith"@example.org`) still refuses the certificate
even when its dNSName matches; the maintainer rated this a defect, and the owners
decided to keep refusing such certificates (question 189, answer (c), relayed by the
project member who forwards the owners' decisions, 2026-12-11); a test pins it. The
owners also confirmed two choices as built (same source and date): a malformed dNSName
refuses the whole certificate (question 140 (a)), and when every matching anchor fails,
the error shown is that of the anchor whose key signed the chain (question 141 (a)).
Evidence: the 14 new oversized-block checks failed on the unfixed code in both builds
(`sloptls-test: FAIL (14 of 1198 checks)`); `make sloptls-test-run` PASS 1,206 checks in
both builds; `make sloptls-fuzz-run` PASS (seed 0x5115, 12,000 per family); Clippy on
the four sloptls targets clean; `make decisions-check` PASS; `make check` and `make
run-tests` on CI pending. Public API unchanged.
Next: part 4, the TLS 1.3 record layer and handshake with RFC 8448's traces; then part
5, `https://` repositories in `spam` with `--ca FILE`.

**Stage 8 #13 part 4 (D-117, 2026-12-07):** `sloptls/` now has the TLS 1.3 client: a
sans-I/O `Client` (record layer, key schedule, handshake state machine, KeyUpdate,
tickets ignored, close_notify) for the owners' feature set (TLS 1.3 only; ChaCha20-Poly1305
first, AES-128-GCM; X25519, P-256 through HelloRetryRequest; certificate authentication
through part 3; SNI; ALPN http/1.1). Randomness always from `slop_getrandom`, drawn at
creation (only the test-hooks build can inject bytes); time from the caller. (The
evidence of the first version follows; fix round 1 below supersedes its counts.) Evidence (container `slopinux-dev:issues`,
Rosetta, 2026-12-07; see docs/sloptls/README.md §10 and TESTING.md): `sloptls-test` PASS 1,407 checks
(RFC 8448 §3/§5 key schedule and records, the scripted server's successes and every
fatal path with its alert); `sloptls-trace` PASS 57 checks (both RFC 8448 traces
replayed byte for byte, limits); `sloptls-fuzz` PASS with the default 12,000 inputs at seeds 0x5115, 1,
2, 3, and its TLS families alone (`sloptls-fuzz SEED 40000 tls`: 10,000 handshakes and
2,500 post-handshake inputs) PASS at seeds 0x5115, 1, 2, 3, 0xdead, 0x63;
`sloptls-loopback` against OpenSSL 4.1.1 `s_server`: PASS 12 of 12 scenarios; Clippy
clean on the library, its hooks variant and the five programs; every binary audited.
Mutants (single changes in a scratch copy, not committed), each caught, with the
first failing named check: Finished not compared ("Finished corrupted"; 6 checks, and
the fuzz oracle "connected with changed handshake messages"); CertificateVerify skipped
("CertificateVerify signature wrong"; 12); EncryptedExtensions missing from the
transcript (every handshake; 13, trace 32, fuzz); nonce without the sequence number
("RFC 8448 3: server application data record (sequence 1)"; 3, trace 8); sequence
number not incremented on send (27, trace 5, fuzz) or on receive (28, trace 10, fuzz);
downgrade sentinel ignored ("TLS 1.2 downgrade sentinel"; 4); a plaintext handshake
record accepted after ServerHello ("plaintext handshake after ServerHello"; 5); the
server name not checked in part 3's `check_server_role` ("wrong host name" and part 3's
chain cases; 30, fuzz); no message_hash after a HelloRetryRequest ("RFC 8448 5: server
flight accepted"; 2, trace 15); KeyUpdate not answered ("client answers with
KeyUpdate(update_not_requested)"; 5); ALPN protocol not checked ("ALPN protocol not
offered"; 2); a second HelloRetryRequest accepted (3); the record length limit
unchecked ("plaintext record of 2^14 + 1 bytes"; 6); extensions not offered accepted
("pre_shared_key not offered"; 14). The run found two harness bugs, fixed: a test loop
that spun once the client had failed, and a fuzz mutation that indexed an emptied
message.
Not run locally: `make check`, `make run-tests`, `make repro-check`, the full `make
analyze` (CI). Part 3 finding reported, not changed: with 40,000 inputs `sloptls-fuzz` fails in part
3's families at every seed tried (0x5115, 1, 2, 3, 0xdead, 0x63) on `9faa5c3`: the
accepted-chain oracle finds a chain anchored at `inter-badsig` (or a `leaf` used as an
anchor) accepted with "no explanation"; on `cfeef70`, seed 0x63 failed the x509 oracle
("signature verifies but tbsCertificate changed"). The default 12,000 passes. Open questions
T-1 to T-11 in D-117.
**Part 4 fix round 1 (review of PR #125, 2026-12-07):** each item reproduced first
against the old library (output buffer 98 MB after the review's 6,000 rounds; 31 queued
KeyUpdate answers; `[data][close_notify]` with `receive_eof` before `read` → `Truncated`
and the data wiped; `close()` after ServerHello → close_notify, then Finished, then
Connected; `alert_sent` claiming an alert after `close()`; 32,000 tickets between empty
records accepted; legacy_version 0x0300 with supported_versions refused). Fixed in the
library: the output buffer bounded (`MAX_OUTPUT_BUFFER`) whatever the consume pattern;
KeyUpdate requests answered once before the next data; `receive_eof` processes
everything buffered and authenticated data stays readable after the end of the
transport and after any failure (`delivered()` counts it; T-8's three outcomes are
distinguishable); `close()` during the handshake sends user_canceled and close_notify
and fails with `Canceled`; `Client::new(config)` has no random argument; `TlsError::alert`
and a truthful `Client::alert_sent`; `impl Drop` wipes unread data; only non-empty data
ends a run of post-handshake messages, at most 16 tickets and 64 empty records;
legacy_version ignored with supported_versions (RFC 8446 4.2.1); the client split into
`client/` modules (suites identical before and after). Tests: the scripted server has
its own constants, key schedule and record protection; the scripted-server tests moved
to `sloptls-trace` (hooks build, with a new UBSan twin); new `tls-io-cases.rs` and
`tls-limit-cases.rs`; review mutants m11–m13 covered; a compile probe proves every
test-only item absent from the production library; the TLS fuzz rewritten (12 setups,
classified record mutations, exact data and status oracles, random call order, counts
with minimums). The handshake-message limit is 524,332 bytes; D-117 and docs/sloptls/README.md said
524,336 (arithmetic error, now corrected). Evidence (container, 2026-12-07, after
merging `a8d6816`): `make sloptls-test-run` PASS (`sloptls-test` 986 checks and
`sloptls-trace` 782 checks, each also in its UBSan-trap build; hooks probe PASS with 15
test-only items; symbols PASS); `sloptls-loopback` 12 of 12; Clippy clean on the
library, its hooks variant and all six programs; mutants and fuzz counts in TESTING.md.
**T-3 and T-8 answered (2026-12-07):** a server that does not confirm ALPN is accepted
and reported as `Alpn::NotConfirmed` (the API change part 5 depends on); a transport end
without close_notify stays `Truncated` in the TLS client and the HTTP layer accepts a
response complete by its stated length. Evidence: `make sloptls-test-run` PASS
(`sloptls-test` 986, `sloptls-trace` 821 checks, both builds; probe and symbols PASS);
`sloptls-loopback` 12 of 12 (the server without ALPN now connects); `sloptls-fuzz` with 16
setups PASS; the mutant "any ALPN reply accepted" fails 34 named checks. T-1, T-2, T-4 to
T-7 and T-9 to T-11 remain open.
**Base fix round 2 merged, maintainer's P2s, owners' answers (2026-12-07):** merged
`9da4a66` (anchor files return the skipped certificates; the loopback client prints a
WARNING for each and a 13th loopback scenario checks it). The AES-128-GCM limit of 2^24
records per key now holds for received records too (internal_error, as on the sending
side; confirmed by the owners on 2026-12-11, question 142.a); `seal` reserves the whole record before copying
plaintext and wipes a failed record's span; the handshake reassembly buffer and the
client's Finished are wiped (audit table in docs/sloptls/README.md §10.9). Each fix has a test
committed first that fails without it. The owners answered T-1, T-2, T-4 to T-7 and T-9
to T-11 (questions 109–112): every (a) kept. Evidence: `make sloptls-test-run` PASS
(`sloptls-test` 1,243, `sloptls-trace` 845 checks, both builds; probe with 17 items and
symbols PASS); `sloptls-loopback` 13 of 13; `sloptls-fuzz-run` PASS; `ubsan-trap-run`
PASS; Clippy clean.
**Owners' answers of 2026-12-11 (questions 138, 139, 142, 143; relayed by the project
member who forwards the owners' decisions):** T-3 changed back: a server that completes
its flight without confirming ALPN "http/1.1" is refused with no_application_protocol
(`Reason::NoApplicationProtocol`, as before 2026-12-07); the `Alpn` type stays and a
handshake made by `Client::new` always reports `Alpn::Confirmed(b"http/1.1")`. T-8, the
receive-side AES-GCM limit and the unlimited count of dropped change_cipher_spec records
are confirmed as built. Tests committed first: `sloptls-trace` FAIL 28 of 858 checks
and `sloptls-loopback` FAIL 12 of 13 on the accepting code; after the change (container,
2026-12-11): `make sloptls-test-run` PASS (`sloptls-test` 1,243 and `sloptls-trace` 858
checks, both builds; hooks probe 17 items; symbols PASS), `sloptls-loopback` 13 of 13,
`sloptls-fuzz-run` PASS (12 setups), Clippy clean on the library, its hooks variant and
the four test programs (with rustc 1.100.1 only after allowing
`clippy::chunks_exact_to_as_chunks`, a lint newer than the pinned 1.96 that flags
`anchors.rs` of part 3; not run with 1.96 here). Not run locally: `make check`, the
QEMU suites (CI). **Merged `stage8-13c-x509` at `c5736c6` (2026-12-11):** PR #123's
fix round 3 (an oversized anchor-file block with bad base64 padding now refuses the
file, `BadBase64`; the owners' answers 140, 141 and 189) and `main`. No test or
fixture of this branch relied on the old skipping. Evidence (container, after the
merge): `make sloptls-test-run` PASS (`sloptls-test` 1,281 and `sloptls-trace` 858
checks, both builds; hooks probe 17 items; symbols PASS), `sloptls-loopback` 13 of 13,
`sloptls-fuzz-run` PASS, Clippy clean on the library, its hooks variant and the four
test programs with the project's flags (the `as_chunks` change came with #123),
`decisions-check` PASS.
**Stage 8 #13 part 5 (D-119, 2026-12-07):** `https://` in SPAM's download library
(branch `stage8-13e-https-download`, stacked on PR #125 with PR #111 merged in). New
`spam/src/transport.rs` (`TlsStream` over a non-blocking socket: flush, one `recv` per
step, the client's back-pressure kept, close_notify on drop); `Transfer` runs the TLS
handshake for the URL's host before writing the request, never falls back to plain TCP,
judges the end of a TLS connection in one function (`judge_tls_end`: owners' answer 1,
a TCP close without close_notify accepted only after a response complete by its
framing; an authentication failure after it still fails), sends close_notify after a
complete response and waits at most 2 s; the connect limit covers the handshake;
`download::Options::anchors` (no anchors: `https://` refused before any connection);
https → http refused; a refused certificate stopped the job; mixed mirror lists
refused (the last three conservative, open questions of D-119, answered later). The URL parser takes
`https://` (port 443). Evidence (container `slopinux-dev:issues`, 2026-12-07, final
tree): `make -j6 all` with every ELF audit; Clippy clean on the spam library and the
changed programs; `spam-unit` PASS 3,563 checks; `spam-fuzz` PASS (url 3,972 and HTTP
response 8,571 accepted of 12,000 each); `spam-http-run` PASS 256 checks;
`spam-https-run` PASS (`spam-https-test unit` 36 checks and its UBSan twin; fuzz 400
cases seed 0x5119, 200 valid and 200 hostile of 14 kinds, and 100 cases under UBSan;
loopback 161 checks against `openssl s_server` and Python `ssl`, including a 20 MiB
body); `ubsan-trap-run` PASS; `sloptls-test-run` (986 + 821 checks, both builds),
`sloptls-fuzz-run` and `sloptls-loopback-run` (12 of 12) PASS untouched; 13 mutants all
caught (TESTING.md). `make check`, `make run-tests` and `repro-check` were not run
locally (CI). CI passed on PR #127 at `179476a` (all three jobs). **Fix round 1 after
the independent review (2026-12-07):** when a response completes, the transfer first
reads what the TLS client already holds (a close_notify sent with the last data ends
the connection at once instead of after the 2 s wait); `TlsEnd::Quiet` removed (its
"incomplete" row could not occur); the TLS phases moved to `spam/src/http_tls.rs`
(public items re-exported from `http`, no behaviour change); new tests for multi-hop
downgrades, the redirect count across schemes, no connection without anchors for a
redirect target, the 2 s cap, the transport's back-pressure buffer and a response sent
before the request; D-119 gained the review's cost notes, open question 9 and a note
on D-092's `Range` resume without a hash. Evidence (container, final tree): `spam-unit`
3,561 checks; `spam-http-run` 256; `spam-https-run` PASS (39 transport checks in both
builds, the fixed cases and 400 + 100 fuzz cases, 185 loopback checks);
`sloptls-test-run` PASS; `ubsan-trap-run` PASS; Clippy clean; the review's 8 surviving
or fuzz-only mutants all caught. **Fix round 2 (2026-12-07):** merged the moved bases
(`stage8-13d-tls13` at `a54dca4`: `TrustAnchors::from_pem` returns `LoadedAnchors`,
skipped anchors are shown as warnings by `spam-http-test`; no test expectation of
this branch changed with the new X.509 rules; `stage8-10a-http-client` at `ecbe6c0`:
the checked `Content-Range` and length arithmetic is the code the HTTPS path runs,
and its edge cases now also run over TLS). The maintainer's two P2s fixed with tests
committed first: the connect limit now holds on the ready path (a server keeping the
handshake's socket readable ended at 2.26 s instead of 1.5 s), and a TLS failure wins
over a socket error of the same step (a certificate refusal followed by a reset was
`io:104`). The owners' answers recorded in D-119: a refused certificate (also on a
redirect target) now fails that mirror only. Evidence (container): `spam-unit` 3,576;
`spam-http-run` 299; `spam-https-run` PASS (41 transport checks in both builds,
fixed and 400 + 100 fuzz cases, 246 loopback checks); Clippy clean. **Fix round 3
(2026-12-11):** merged `stage8-13d-tls13` at `62cfb84` (a server that does not
confirm ALPN is refused again, owners' answer 138.a; SPAM's HTTPS tests now expect
the refusal, a mirror failure like every TLS refusal). The maintainer's P2 of
2026-12-07 on `d2617c3` fixed: `download::run` remembers, per job, every `https://`
server (TLS name and port) whose certificate was refused and fails later mirrors and
redirect targets on it before any connection, with the same `tls-certificate`
error; the next file tries it again (144.a). Owners' answer 145.b built: after a
socket error while the request is sent, one bounded `recv` lets the server's alert be
reported instead of `io`. 139.b, 144.a and 146.a confirmed (relayed by the project
member who forwards the owners' decisions, 2026-12-11). Tests committed first and
failing before each change (TESTING.md). Evidence (container, 2026-12-11):
`spam-unit` 3,710; `spam-http-run` 299; `spam-fuzz-run` PASS; `spam-https-run` PASS
(42 transport checks in both builds, the fixed and seam cases and 400 + 100 fuzz
cases, 266 loopback checks; fuzz also at seeds 0x77, 0xdead and 0x1234); Clippy clean
on the spam library, `spam`, `spam-unit`, `spam-fuzz`, `spam-http-test`,
`spam-https-test` and the sloptls targets (with rustc 1.100.1, allowing only
`clippy::chunks_exact_to_as_chunks`, a lint newer than the pinned 1.96 that flags
sloptls's `anchors.rs`); `decisions-check` PASS. Not run locally: `make check`, the
QEMU suites, `repro-check` (CI). After merging `stage8-13d-tls13` at `6976f0e` (with
PR #123 at `c5736c6` and `main`; no test or fixture here relied on the skipping of
oversized anchor blocks that #123 changed): `sloptls-test-run` PASS (1,281 and 858
checks, both builds), `spam-unit` 3,710, `spam-http-run` 299, `spam-https-run` PASS
(42 + 42, fuzz 400 + 100, 266 loopback checks), Clippy clean on the spam and sloptls
targets with the project's flags, `decisions-check` PASS. Next: part 6,
`https://` repositories in the `spam repo` commands with `--ca FILE` (D-120;
docs/spam/README.md "For part 6").

**Stage 8 #13 part 6 — `https://` repositories in the `spam` commands (D-120,
2026-12-07, branch `stage8-13f-https-repos`, base PR #129's `stage8-10b-http-repos` at
`3246047`, PR #127's `stage8-13e-https-download` at `d2617c3` merged in).** `spam repo
add NAME https://… --root-sha256 HEX --ca FILE [--mirror https://…]`: the CA file is
read under `--key`'s path rules, parsed by sloptls (skipped certificates are warnings
`FILE:LINE: certificate skipped: REASON`), the first update runs over TLS, and the
file's bytes are stored as `STATE/repositories/c-<32 hex>.pem`, named with its SHA-256
by the list's `ca` field (no format change; format 2 since #129's answer 175.b). Every later
update and install uses the stored copy (parsed once per repository and command,
shared by its connections); read-only commands and cached installs only check its
SHA-256. A missing or changed copy makes the repository damaged (blocks, never
"unverified"); `repo remove` keeps the state and deletes the copy; `check` and the next
successful update remove a copy no list names. Each `https://` repository's archives
are downloaded in a run of their own with its CA. TLS failures are stored as
`net-tls-*` codes; a server whose certificate was refused while another served is a
warning. Owners' answers implemented: no CA → no connection, mixed schemes refused
(also at `set-mirrors`), https → http refused on every hop, a refused certificate fails
that mirror only, `--ca` stored for the repository. Ten choices are open questions
(D-120 A–K; answered 2026-12-11, below). Evidence (2026-12-07): container: `spam-unit` 5,377, `spam-fuzz` PASS,
`spam-http-run` 349, `spam-https-run` 246, `sloptls-test-run`, `sloptls-fuzz-run`,
`sloptls-loopback-run` (12 of 12) and `ubsan-trap-run` PASS, Clippy clean (28
crates); test VM as `slop`: `spam-https-repo-run` 520 commands, `spam-http-repo-run`
783, `spam-core-run` 8,788; QEMU under TCG: `run-test-spam-https` 41 checks (12 s) and
`run-test-spam-http` PASS; the spam-https image rebuilt byte-identical; 17 of 17
mutants killed (TESTING.md). `spam` grows from 1,301,088 bytes (PR #129's head) to
1,486,400 (it now links sloptls's TLS and X.509 code); every binary passes the ELF
audit. Not run locally: `make check`, `make run-tests`, `make repro-check`, the full
`make analyze`, the host suites as root (CI).
Fix round 1 of PR #130 (independent review, 2026-12-07): an `https://` host must be
one TLS can check a certificate for (`1.2.3.4.5`, `127.000.000.001`, `0x7f.0.0.1` were
stored and then failed every fetch; now a usage error naming the host, also in a stored
list); a refused server is warned about once per server and reason per command (it was
once per file); new checks for no second `https://` repository's run after a failed
archive and the fault matrix of the re-add of a removed `https://` repository (8
checkpoints); the stored code of a refused certificate followed by an unreachable
mirror is pinned as today and put to the owners (D-120 K, *Known issues*). Evidence:
container: `spam-unit` 5,454, `spam-fuzz` PASS, `spam-http-run` 349, `spam-https-run`
246, Clippy clean; test VM as `slop`: `spam-https-repo-run` 610 commands (with the
three fault matrices), `spam-http-repo-run` 783, `spam-core-run` 8,788; QEMU under
TCG: `run-test-spam-https` 41 checks and `run-test-spam-http` PASS; mutants M18–M20
killed (TESTING.md). Then PR #129's head `19cef90` merged in (one limit per metadata
file over every server and pass): `spam` makes one `HttpRepository` per `repo add` and
per repository in each update, never reused across updates, so no update inherits time
spent by another; the host section `root_limits` runs #129's three cases over
`https://` (pinned root at `repo add`, next root, timestamp over passes; 16.0, 16.0 and
16.2 s against 16 s with each attempt's TLS handshake; M21 killed). After the merge:
container: `spam-unit` 5,454, `spam-fuzz` PASS, `spam-http-run` 349, `spam-https-run`
246, Clippy clean (28 crates); test VM as `slop`: `spam-https-repo-run` 619 commands,
`spam-http-repo-run` 792, `spam-core-run` 8,788; QEMU under TCG: `run-test-spam-https`
41 checks (13 s, deadline 60 s) and `run-test-spam-http` PASS.
The owners' answers of 2026-12-11 to D-120 A–K (questions 177–187) and the merge of PR
#129's head `3633e08` (2026-12-11): `spam repo set-ca NAME FILE` (178.b) replaces an
`https://` repository's CA copy in one list commit with no connection and nothing else
changed; `install --json` carries `tls_warnings` (184.b); a refused certificate
outranks every other network failure in the stored code, a 404 still first (187.a,
`repo_http::ranked` in `classify` and `combine`); A, C–G, I and J confirmed as built.
The merge brought 170.b (a main URL whose certificate is refused is down: metadata
fetches end there), format 2 lists only (175.b), `repo remove --forget` (which now
says that it deletes the CA copy) and the per-job deadline, which every TLS step
obeys; a complete TLS response waiting only for close_notify was failed at that
deadline, fixed (`Transfer::awaiting_close`). The agent's choices for the answers are
D-120 L–R. Evidence (container, 2026-12-11): `spam-unit` 5,708, `SPAM_FUZZ_COUNT=3000`
`spam-fuzz` PASS, `spam-http-run` 387, `spam-https-run` 258 (with
`deadline_cases`), Clippy clean for every touched crate, `decisions-check` PASS; the
host suites with installed programs' runs stubbed (Rosetta cannot run them):
`spam-https-repo-run` every section PASS (run section by section, among them
`faults` 369 commands, `three_transports` 165, `set_ca` 45, `certificate_precedence`
33) and `spam-http-repo-run` PASS (827 commands); `spam-https-run` also had one failure
in `deadline_cases` from a test-server race (a closed `RawTls` server answering a later
one's connection), fixed in the fixture and rerun (the same fix is on PR #127 as
`763fe93`, merged back in); mutants M22–M24
(TESTING.md). Not run: the test VM, QEMU, `make check`, `make run-tests`,
`repro-check`, the full `make analyze`, the host suites as root (CI).
Then PR #127's head `a1713a9` merged in (2026-12-11; with it PR #125 `6976f0e`, PR
#123 `c5736c6` and `main`): the refused servers of a download job travel in
`http::Fetch::refused`; the HTTPS repository and QEMU HTTPS test servers confirm ALPN
`http/1.1` (138.a; without it every handshake there was refused), and `repo add`
against a server that does not is refused; a CA file whose oversized PEM block has a
broken final quartet is refused at `repo add --ca` and `repo set-ca` (mutant without
#123's check: both accepted it); two mirrors on one refused server get one
connection per file and one warning (the pinned root lookup, one server per run,
asks it once more: D-120 S); an alert after a reset while sending and a missing ALPN
confirmation are `net-tls-other` and outranked by a refused certificate. Evidence
(container, 2026-12-11): `spam-unit` 5,714, `spam-http-run` 387, `spam-https-run`
278, `sloptls-test-run` PASS (1,281 checks and 858 trace checks, each also under
UBSan), Clippy clean for the spam library, `spam`, `spam-unit`, `spam-http-test`,
`spam-https-test`, `spam-fuzz` and `spam-fault`, `decisions-check` PASS; host
`spam-https-repo-run` with installed programs stubbed, every one of its 16 sections
PASS run one by one (`faults` 369 commands, `three_transports` 165, `damaged_ca` 53,
`refusals` 50, `mirror_moves` 49, `set_ca` 48; `root_limits` 18.0, 18.0 and 16.2 s).
Not run locally: the test VM, QEMU, `make check`, `make run-tests`, `repro-check`,
the full `make analyze`. CI at `82fd2f4` (run 48898077672): `make check`, `make check
(root)` and `make run-tests` succeeded, with `spam-https-repo` 756 commands as `slop`
and 755 as root, `spam-https` 278 checks, and the QEMU `spam-https` boot PASS with its
server confirming ALPN.
**Latest completed stage:** 6 — System management. Items #1–#9 are implemented and tested,
including the real ext4 root image and the two-boot integration suite, and acceptance
criteria 1–9 are met with the evidence below. Criterion 8's UBSan trap builds now exist for
`libc-test`, `slopcrypto`, `slopinit`, `slopctl`, `slopbox`, `slopuser`, `passwd`, `login`,
slopsh and `sloplogd`; they pass the ELF audit, the host suites and the UBSan QEMU images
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
pull requests; #81 was later resolved by the owners' decision of 2026-12-16
(Option 1, documented in docs/spam/README.md).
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
test, the slopbox (208 checks in the regular and UBSan builds) and
slopsh host suites (160 tests each on the regular and UBSan builds), the slopuser/account,
hash/lock and scratch-root `passwd` suites (regular and UBSan builds), the 55-check
login initramfs check, and the slopsh lexer/parser corpus (12,288 inputs, 12,122
distinct, no crash, trap or timeout)). Reports are under `build/reports/`.
**Boots:** `make run-tests KERNEL=/usr/lib/modules/7.3.6-zen1-2-zen/vmlinuz TIMEOUT=180`
PASS 2026-12-05 — all fifteen QEMU suites: slophello, libc-test, libc-test-ubsan, the
five slopinit images (normal poweroff, `slopctl reboot`, SIGTERM poweroff, SIGINT
reboot, no journal daemon), the interactive slopsh image (49 checks), the console-login
image (35 checks), the Stage 6 #1 ext4 disk probe, the Stage 6 #9 two-boot root
integration (33 checks), and the three UBSan images: `run-test-slopinit-ubsan` (144
selftest checks), `run-test-login-ubsan` (35 checks; booted the normal login image,
see the 2026-12-06 correction under D-056) and `run-test-stage6-system-ubsan`
(33 checks, two boots). Every suite prints on `ttyS0`, ends the VM through `reboot(2)`
or the requested reboot, and has no `Kernel panic`. The slopinit suite exercises mounts,
console, environment, service ordering, restart, stop timeout, `slopctl`, enable/disable,
notify readiness and timeout, reload, required-unit failure, `enable --now`, per-service
identity and environment, the journal, orphan reaping, slopbox smoke, slopsh `-c`, kernel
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
regular and UBSan-trap builds, slopbox 208 checks (regular and UBSan), slopsh 160 tests,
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
slopbox (208 checks), slopuser, scratch-root passwd and sloplogd (47 checks) suites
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

**Stage 8 #12 part 4 (D-132, 2026-12-12, branch `stage8-12d-config`, stacked on
`stage8-10b-http-repos`, PR #129):** configuration files and `spam config`. The
owners' answers built: item 12's answer 12 (`/etc/spam/config.toml` and
`~/.config/spam/config.toml`, `spam config`, `spam config set KEY VALUE`) and
174.b (the three per-attempt download limits are settings: `[download]`
`connect_timeout_ms`, `idle_timeout_ms`, `attempt_timeout_ms`, 1 ms to 24 h).
Every command that may download (`repo add`, `repo update`, `update`, `install
NAME`) reads the files first and uses the values they set; a file that cannot be
used refuses those commands with `FILE:LINE`. Twenty gaps are built with the
most conservative reading and listed in D-132 as the agent's choices, awaiting
the owners, among them the per-file limit derived from the settings (169.a says it
has no option). Local (Docker, x86_64 emulation, 2026-12-12): `spam-unit` 5,580
checks PASS (212 new); `spam-fuzz` × 3,000 PASS (configuration files 1,975 and
`config` command lines 782 accepted); `make spam-config-run` PASS, 97 commands as
uid 1000 and 99 as container root; `configured_limits()` of the HTTP host suite
PASS as uid 1000 and as container root through a scratch driver (23 commands;
the rest of `spam-http-repo-run` not run here); Clippy for `spam-library`, `spam`,
`spam-unit`, `spam-fault` and `spam-fuzz`; ELF audits of `spam` and
`spam-fault`; `make decisions-check`. Two mutants (the last problem
reported instead of the first; no rewrite of a dotted key) were each caught by the
fuzz family and the unit cases. Not run locally: `make check`, `make run-tests`,
the QEMU suites, the rest of the host suites. CI on PR #168, head `084ebb1`:
`make check`, `make check (root)` and `make run-tests` PASS. **Independent review
round (2026-12-12, no P1/P2; D-132 "Independent review"):** `config set` refuses a
result over 64 KiB; problem lines found without rescanning the file (keys shape
11.71 s → 5.82 s, headers 7.05 s → 2.99 s, dotted keys 3.72 s → 3.62 s under
emulation, output byte-identical); `spam config` output lines escaped whole (a
line break in `HOME`); `cli::reads_configuration` with a unit check of every
command line; docs and four new owners' questions (17–20). Local after it
(Docker, x86_64 emulation, Clippy of rustc 1.100.1, the container's only
toolchain): Clippy for the five SPAM targets clean; `spam-unit` 5,639 checks PASS;
`spam-fuzz` × 3,000 PASS; `spam-config-run` (state on the container's own
storage) 105 commands as uid 1000 and 106 as container root PASS; the reviewer's
mutant that resets the limits for `install` after `apply` passes `spam-unit` and
`spam-config-run` and fails `configured_limits()`. CI on the new head not yet
seen (the CI package mirror was failing). Base-branch message inaccuracy (one
server: an attempt cut reported as the overall per-file limit) recorded in D-132,
not changed here. **Maintainer's review (P2, 2026-12-12):** a directory on the path that spam
does not trust (a symlinked or group-writable `~/.config`, a dangling link, the
same for the system file's parent) refused every downloading command although no
configuration file existed. Now it sets nothing when nothing exists where the
`spam` directory would be below it (an `lstat` through it; only `ENOENT` counts)
and still refuses, with the ancestor reason, when anything is there; `config
set` unchanged (never writes below it); recorded under D-132 question 8. Local
(Docker, x86_64 emulation, uid 1000): the eleven new `spam-config-run` cases
failed 5 of 11 before the fix (`install hello` refused with the ancestor error
in each "nothing set" case) and pass after it (`spam-config-run` PASS, 186
commands); mutants: the fix reverted fails the five "nothing set" cases, every
untrusted ancestor treated as missing fails the six "refused" cases (and the
older "symbolic link in the path" case); `spam-unit` 5,639 checks PASS; Clippy
for `spam-library`, `spam`, `spam-fault` and `spam-unit` clean; `make
decisions-check`. No CI: the PR conflicts with its base.

**Review #284 (2026-12-17)** — slopgfx: restore tty1 on Ctrl-Z and verify F2 recovery. Reproduced stopped session; slopgfx-test-run PASS (93), KVM run-test-gfx PASS (48).

**Review #285 (2026-12-17)** — slopgfx: reset client signal masks and allow extra kernel seals. Reproduced ignored TERM; KVM graphics PASS (59), graphics host PASS (102), libc PASS in four builds.

**#315 review (2026-12-18).** Raw Wayland tests now distinguish header and
request rejection from adapter failure. Removing the header, alignment, pool,
buffer, fd or stride checks individually failed the suite. Both host suites
passed 152 checks on this base; the optional client also passed with and
without NDEBUG. D-185 remains assigned to this older graphics PR.
**Review #279 (2026-12-17)** — spam: retry orphan cleanup with no repositories and exercise the real parser. Regression caught retained CA and local removal of cache profile guard. Unit (7453), full fuzz and library Clippy PASS.

**Review #276 (2026-12-17)** — slopuser: recheck expiry under lock and renew the last-change day. Reproduced three failures; passwd normal and UBSan, auth, KVM login (49) PASS.

**Review #275 (2026-12-17)** — build: restore permissions on interrupted analyze tests. analyze-test PASS including unreadable directories.

**Review #270 (2026-12-17)** — docs: correct console home ownership and login PATH. run-test-login PASS (49).

**Review #267 (2026-12-17)** — spam: retain configured redirect sources in errors only. Verified target-only warnings and both endpoints on failure; HTTPS and unit suites PASS.

**Review #266 (2026-12-17)** — spam: escape entry names and identify damaged objects and aliases. Reproduced forged output line. Core (11603 commands), build (2360 checks) and library Clippy PASS.

**Review #265 (2026-12-17)** — spam: describe CA progress cleanup as a safeguard. HTTPS suite PASS (760 commands) on retry after a transient future-certificate counter mismatch.

**Review #264 (2026-12-17)** — spam: avoid single-name upgrade advice for a single outdated root. Reproduced over-limit upgrade; unit (7450) and HTTP suite (866) PASS including refusal before archive requests.

**Review #262 (2026-12-17)** — docs: correct SPAM cache locking, retention and allocator notes. spam-unit-run PASS (7446).

**Review #260 (2026-12-17)** — spam: distinguish empty PATH policy from slopsh. spam-unit-run PASS (7446).

**Review #259 (2026-12-17)** — slopsh: expect only the byte count from wc -c. Reproduced the old expectation failure; normal and UBSan slopsh suites PASS (183 each).

**Review #258 (2026-12-17)** — build: include slopfetch and both UBSan shells in repro report. repro-check PASS (two byte-identical builds).

**Review #256 (2026-12-17)** — slopbox: check the backslash write for unknown escapes. Normal and UBSan slopbox suites PASS (229 each).

**Review #256 (2026-12-17)** — tests: catch failed printf flush at an unknown escape. Pre-fix exit 2 with usage instead of write error; normal and UBSan slopbox PASS (230 each).

**Review #213 (2026-12-17)** — docs: fix live repository publication order and version inventory. Tested Bash block outside REPO: public files copied, lock excluded, forced extraction failure kept the previous index.

**Review #214 (2026-12-17)** — docs: clarify signing key formats and role rotation. spam-build-run PASS (2391 checks, root-only case skipped).

**Review #215 (2026-12-17)** — docs: reconcile archive location notes with main. decisions-check PASS.
**Review #274 (2026-12-17)** — slopinit: compare and apply group membership snapshots on reload; sort supplementary gids and keep a running valid snapshot when a failed non-E2BIG lookup would otherwise restart it. Host PASS (208), KVM slopinit PASS (183); earlier review fix host PASS (193) and KVM normal/UBSan including revoked membership.

**#289 (2026-12-17)** — Rust discovery now fails on search and read errors.
`analyze-test` reproduced both failures before the fix and passed afterwards.
After merging `origin/main`, `make analyze-test`, `make analyze` (257 C sources,
30 Rust roots; Clippy 34 targets) and `make decisions-check` PASS.

**#288 (2026-12-17)** — slopbox checks stdout at dispatch completion and
reports write failures once, including unterminated output and help. Normal
and UBSan slopbox (239 each), slopsh (183) and QEMU slopinit passed.

**Review #277 (2026-12-17)** — sloplog: integrate reload identity snapshots from #274. Partial headers and missing visible uid/gid reproduced; sloplog normal and UBSan PASS (69), combined KVM slopinit, host slopinit, logfwd (8) and sloplog PASS.

**Review #277 follow-up (2026-12-17)** — `sloplog` now shows `uid=`/`gid=` for a managed record when `uid != 0 || gid != 0`, covering a root uid with a non-root gid. The new check `a root managed sender with a non-root gid is visible in sloplog` failed before the fix; after it `make sloplog-test` and `make sloplog-test-ubsan` PASS 70 checks each, `make logfwd-test-run` PASS 8, KVM `run-test-slopinit` PASS, and `make decisions-check` PASS.

**#287 (2026-12-17)** — PID 1 limits each service name to 16 KiB in the
64 KiB FIFO, giving 80/80 quiet root records in the host flood regression in
both orders (0/80 before the fairness fix). Review #294 found that a normal
single-service burst over 16 KiB was dropped while `sloplogd` was live
(133/200 and 133/400 lines), an outdated selftest comment and an unnamed loss
note. Fixed: when a frame does not fit, one non-blocking `logfwd_flush()` runs
and the budget is looked up again before dropping; loss notes now name the
services whose records were lost (a bounded list plus `other` when the table is
full); the selftest comment is updated. Review fixes 2026-12-18: close both test
pipe ends on late failures, which makes `make analyze` pass; offline bursts no
longer reconnect once per dropped record (the new offline regression observed
16,003 attempts before the fix and one after; an explicit flush still retries).
The persistent-journal test now expects the named loss note. After merging the updated #277 base,
host results: `make sloplog-test` and `make sloplog-test-ubsan` PASS 82 checks
each (flood-first and quiet-first 80/80 quiet records with `noisy` in the drop
note; `supervise_read` 200/200 and `supervise_close_output` 400/400 lines with
no loss note; #277's root-uid/non-root-gid display check also passes),
`make logfwd-test-run` PASS 8 checks (partial drop note names `partial`),
`make slopinit-test-run` PASS, `make decisions-check` PASS. QEMU
(KVM, kernel `7.3.7-zen1-1-zen`): `run-test-slopinit` and
`run-test-slopinit-nolog` PASS. Multiple simultaneous floods can still fill
the 64 KiB FIFO.

**#290 (2026-12-17)** — undo a newly created home on failed chown, accept
`wc --`, report failed profile enumeration, explain oversized imports and
include `--ca FILE` in HTTPS recovery advice. Stage 8 items 11–12 are merged.
slopbox normal and UBSan (229 each), SPAM unit (7447), HTTP (864 commands),
QEMU spam-repo and Stage 6 system (54) passed. Review follow-up: the generic
damaged-state message (`Error::State`) now also names
`--ca FILE for an https:// repository`; SPAM unit (7448), core (11,603
commands), clippy for the spam library and CLI, and `decisions-check` passed.

**#294 review fixes (2026-12-18).** `logfwd-test.c` closes both pipe ends on every
failure path; `make analyze` passes (259 C sources, 30 Rust crates). A burst while
`sloplogd` is down now makes at most one connection attempt before dropping, with a
new offline regression showing 16,003 attempts before and 1 afterward; an explicit
flush still retries once. `test_persistent_journal` now matches the named loss note.
PASS: `logfwd-test-run` (9), `sloplog-test` and `sloplog-test-ubsan` (82 each),
`slopinit-test-run`, all six slopinit QEMU targets including reboot/SIGTERM/SIGINT/
nolog/UBSan, `decisions-check`, `object-deps-test`.


**#310 review (2026-12-18).** A queued abandoned wait broke inspect and press
before the fix. Both host suites now pass 145 checks with the real `slopui`
client. Graphics analysis (21 sources), dependency and decision checks and
`run-test-gfx` (103) passed. D-181 details overlapping calls and child lifetime.

**#311 review (2026-12-18).** The timed workload uses retained images. Idle
wakeups, repaints and stalled-client measurements remain open in G7. Esc/F2
cancel the benchmark, and release of the VT no longer reports success. The new
QEMU assertions failed before the change; 108 now pass. Host suites: 147 each;
analysis (22 sources), decision and dependency checks passed.

**SPAM private modes and POSIX access ACLs (#216, 2026-12-20).** The publisher
accepted mode 04600 and masked ACLs before this fix. Signing keys now require
0600 or 0400, managed private directories 0700 and the scope lock 0600.
Added sloplibc `fgetxattr` and descriptor-based checks, including inherited
ACLs before writing generated keys. Local PASS: `libc-test-run`, `spam-unit-run`
(7,460 checks), `spam-build-run` (2,401 checks), QEMU `run-test-spam-core`
and `run-test-spam-publish`. On an ACL-capable filesystem verified acceptance
of 0400 and rejection of 04600, masked access ACLs and inherited extended
ACLs with no key left behind.
CI follow-up (#427, 2026-12-21): explicitly select `--user` for the
private state mode and ACL tests. Reproduced the system-scope diagnostic
as namespace uid 0 and verified both private refusals there after the fix.
Non-root `spam-core-run` PASS (11,664 commands); `decisions-check` PASS.

**Review #427 (2026-12-22).** Reproduced `mark-dependency` switching to
a generation with an inherited access ACL. Exclusive directory creation
now checks the opened descriptor before populating generations, profiles,
store objects and alias trees. Tests confirm `current` and `list` stay
unchanged on rejection, retry works and `check` rejects a masked alias ACL.
PASS: `spam-core-run` (11,677 commands), `spam-unit-run` (7,460),
`spam-build-run` (2,401), `libc-test-run`, `decisions-check`, full KVM
`run-tests`. `make check` stopped at `slopcc-libc-repro`: both nested
builds hit `/bin/sh: Argument list too long` at Makefile:3938 with the
absolute build path under `build/review-batch-427` (137,300 characters
in the expanded command). After integrating c3479024 in `build/a7`,
`slopcc-libc-repro` passed both clean builds. A server restart interrupted
`make check` before completion; `run-tests` had not started on this merge.

**Review #427 follow-up (2026-12-22).** Both first-write regressions
left rejected entries on 707b1b6bd. SPAM now removes rejected new state
directories and checks the default ACL before creating a missing `.lock`.
Targeted non-root tests passed for both retries, reuse of an existing
lock and a mode-only default ACL. SPAM ELF audit and `decisions-check`
passed. Full host and QEMU suites are left to draft PR CI.

**SPAM recipe targets (2026-12-20, D-139 option a, proposal).** The signed
targets reader and writer support versioned recipe references. Repository
`info` exposes the matching reference. Existing publisher operations must
preserve the recipe list. Local PASS: `spam-unit-run` (7,477), repository
selection in `spam-repo-test.py`, `run-test-spam-repo`, `run-test-spam-publish`,
`decisions-check`. On one signed test repository both the older client
from #426 and this branch installed and verified the paired binary; only
the new client returned the recipe. No recipe archive publication or build
by repository name yet.

**SPAM recipe archives (2026-12-20, D-139 proposal, stacked on #429).**
`spam package DIR --recipe --sign-key FILE` produces a signed `.slrecipe`.
The library verifies it against a recipe target. Local PASS: `spam-unit-run`
(7,501), `spam-build-run` (2,408, ordinary user), QEMU `run-test-spam-build`
(62 existing regression checks), `clippy-spam-library`, `clippy-spam-unit`,
`decisions-check`. Also checked a CLI archive's frames in Python and its
signature with OpenSSL. Full check and run-tests left to CI. Repository
publication, fetching and building by name remain open.

**#429 review (2026-12-22).** `install` and `info` explain the missing binary
and lack of source installation for recognized recipes. The selection regression
failed on 30739b28 and passed after the fix, including the future-format case.
`recipe_preservation` passed: signed additions, replacements and removals left
the repository unchanged and installable; the unchanged renewal committed.
Focused host checks only (Rust opt-level 0 for SPAM); full CI pending.
Keep recipe entries out of the live catalog until the website supports them.

**SPAM paired publication (2026-12-20, D-139 proposal, stacked on #431).**
`repo publish` accepts `.slrecipe` for an existing or simultaneously
published binary. `repo sign` rechecks pending additions; `repo unpublish`
withdraws paired references. Local PASS: 7,502 unit checks, QEMU
`run-test-spam-publish` (45 existing checks), `paired_recipes` (24 publisher
commands including SIGKILL after each archive write), `clippy-spam-library`,
`clippy-spam-unit`, `decisions-check`. No production changes. Client
fetch/build by name, recipe archive cleanup and catalog support remain open.

**SPAM recipe downloads (2026-12-20, D-139 proposal, #432 plus #428).**
`spam fetch-recipe NAME[@VERSION] [--output DIR]` verifies the paired
archive before writing it exclusively. No extraction or execution.
Local PASS: `spam-unit-run` (7,533), `spam-build-run` (2,443, non-root,
HTTP and TLS), local `paired_recipes` integration, `run-test-spam-repo`
(61 existing QEMU checks), `clippy-spam-library`, `clippy-spam-unit`,
`decisions-check`. `install --build` and web catalog support remain open.

**SPAM named builds (2026-12-20, D-139, stacked on #433).** `build NAME`
and `install --build NAME` verify a signed repository recipe and require
`--sign-key FILE`; `install --binary NAME` explicitly selects a repository
binary. Local directories now need a path such as `./hello`. Local PASS:
`spam-unit-run` (7,538), `spam-build-run` (2,488 non-root), QEMU
`run-test-spam-build` (72, including a named build and switching modes)
and `run-test-spam-core` (218), Clippy for spam-library, spam-unit and
spam-build-selftest, `decisions-check`. Production publication of recipe
archives and catalog integration remain separate.

**SPAM review #433 (2026-12-22).** Recipe downloads try all configured
servers even after connection or certificate failure. Metadata keeps
170.b. Output requires `O_TMPFILE` and `/proc/self/fd` for exclusive
publication after sync. Baseline: both mirror cases failed and SIGXFSZ
left 210 of 420 bytes at the final name. After merging #432 at `384d621d`,
focused non-root `paired_recipes` and `https_dependencies` (56 checks)
passed, including a timestamp reset with no mirror request, both archive
fallbacks and a successful retry after interruption. Targeted ELF audits,
`decisions-check` and `git diff --check` passed. Final SPAM rebuild used
opt-level 0 for speed. Full suites and QEMU left to CI by owner request.

**SPAM review #432 (2026-12-22).** Two targets signers exercise six
refusals for changed recipe references on targets renewal, root renewal
and unpublish. Corrected releases commit. Local PASS: focused runner
(`recipe_cases` and `pending_recipes`, 129 checks twice), ELF audit,
`clippy-spam-unit`, `decisions-check`. The standard `spam-unit-run` hit
the local 12-second cap (exit 124); full verification remains with CI.
After merging #431 (`ffb60ecf`), `recipe_preservation` failed on the
old generic refusal message. The focused host test passed with separate
expectations for an unpaired addition and edits to existing recipes
(SPAM opt-level 0); `decisions-check` passed.

**#431 publish test (2026-12-22).** Job 157250610652 failed before the
concurrent publishers started: the recipe suite reset `publish/repo`, deleting
the pinned root. The new repository snapshot assertion failed before giving
the recipe suite its own scratch directory. The focused host run then passed
through both concurrency checkpoints (55 client commands). Full suites left to CI.

**SPAM review #434 (2026-12-22).** Merged #433 at `8e0252f0`, keeping
exclusive publication through `publish_private`. The new HTTP-only named
build test without `--ca` detected one connection to the second port when
the `named` guard was disabled. With the guard restored, all 14 focused
checks passed, including same-origin package contents. Both targeted ELF
audits (Rust opt-level 0) and `decisions-check` passed. Full suites and
QEMU left to CI by owner request.

## In progress

| Agent / model | Since | Task |
|---|---|---|


## Components

States: PLANNED → IMPLEMENTED → COMPILED → UNIT-TESTED → INTEGRATION-TESTED → SYSTEM-TESTED → STABLE

| Component | State | Implemented | Missing | Builds | Tests | Known problems | Next task |
|---|---|---|---|---|---|---|---|
| SlopBoot | SYSTEM-TESTED | UEFI x86-64 kernel loader, LoadFile2 initramfs and menu | physical hardware validation | `make slopboot` | PE audit, firmware error cases, installer, disk and Live boots PASS | unsigned; trusted ESP required | review before release |
| Slopinux Live | SYSTEM-TESTED | RAM-only tty1 shell and graphical terminal (D-229, D-231) | hardware validation | `live-iso` | `run-test-live`: five KVM boots PASS | unauthenticated local root, UEFI only | physical console compatibility |
| Stage 10 media | SYSTEM-TESTED | UEFI disk, installer ISO and first-boot accounts (D-228) | stable release | `image`, `iso` | `stage10-test`, `run-test-stage10` PASS 2026-12-21 | QEMU only, fixed empty virtio disk, private ttyS0 required; no Secure Boot or hardware validation | release input and redistribution review |
| build system | UNIT-TESTED | `Makefile` (`all`, `object-deps-test`, `check`, `check-env`, `slophello-test`, `libc-test-run`, `libc-test-debug`, `malloc-debug`, `malloc-debug-run`, `libc-test-ubsan`, `libc-test-ubsan-debug`, `malloc-debug-ubsan`, `ubsan-trap`, `ubsan-trap-run`, `ubsan-components`, `slopinit-ubsan`, `slopctl-ubsan`, `sloplogd-ubsan`, `slopbox-ubsan`, `slopuser-ubsan`, `slopuser-test-ubsan`, `login-ubsan`, `passwd-ubsan`, `passwd-test-ubsan`, `libc-test-ubsan-initramfs`, `run-test-libc-ubsan`, `run-qemu-test`, `math-consts-check`, `analyze`, `analyze-test`, `mkcpio-test`, `initramfs-deps-test`, `hostcaps-test`, `slopinit`, `slopctl`, `sloplogd`, `sloplog`, `journal-test`, `ratelimit-test`, `journal-fuzz`, `journal-fuzz-run`, `slopinit-test`, `slopinit-selftest`, `slopinit-test-service`, `logfwd-test`, `logfwd-test-run`, `slopbox`, `slopbox-test`, `slopbox-guard-test`, `slopbox-ps-race-test`, `slopbox-find-race-test`, `run-test-slopbox-find-race`, `slopcc`, `slopcc-test`, `slopcc-diff`, `slopcc-fuzz`, `slopcc-parse-test`, `slopcc-parse`, `slopcc-parse-fuzz`, `slopgfx`, `slopgfx-ubsan`, `slopgfx-test-run`, `slopgfx-test-ubsan-run`, `slopsh`, `slopsh-test`, `slopsh-bench`, `userdb-fuzz`, `config-fuzz`, `slopcrypto-test`, `slopcrypto-test-ubsan`, `slopcrypto-test-run`, `slopuser`, `slopuser-test`, `slopuser-test-run`, `getty`, `login`, `passwd`, `passwd-test`, `slopuser-auth-test`, `slopuser-auth-test-run`, `passwd-test-run`, `login-initramfs[-test]`, `login-survivor-initramfs`, `login-tty-survivor`, `vga-initramfs`, `vga-login-initramfs[-test]`, `gfx-initramfs`, `slopinit-initramfs[-test]`, `slopinit-reboot/sigterm/sigint-initramfs`, `slopinit-nolog-initramfs`, `slopsh-initramfs`, `slopinit-test-run`, `sloplog-test`, `sloplog-test-ubsan`, `slopbox-test-ubsan`, `slopuser-test-ubsan-run`, `passwd-test-ubsan-run`, `stage6-disk-test`, `stage6-disk-image`, `run-test-stage6-disk`, `stage6-journal-record`, `stage6-crash-writer`, `run-test-stage6-crash`, `stage6-root-image`, `stage6-root-image-ubsan`, `slopinit-ubsan-initramfs`, `login-ubsan-initramfs`, `run-test-stage6-system`, `run-test-slopinit-ubsan`, `run-test-login-ubsan`, `run-test-stage6-system-ubsan`, `initramfs`, `libc-test-initramfs`, `run`, `run-vga`, `run-vga-login`, `run-gfx`, `run-login`, `run-login-ubsan`, `run-login-survivor`, `console-image-test`, `run-slophello`, `run-slopsh`, `run-test`, `run-test-libc`, `run-test-slopinit[-reboot\|-sigterm\|-sigint\|-nolog]`, `run-test-slopsh`, `run-test-vga`, `run-test-vga-shell`, `run-test-gfx`, `run-test-login`, `run-test-login-termios`, `run-tests`, `repro-check`, `clean`; Stage 9: `slopnet`, `slopnet-test`, `slopnet-parser-test`, `slopnet-unit`, `slopnet-fuzz`, `slopnet-initramfs`, `slopnet-dhcp-initramfs`, `run-test-slopnet`, `run-test-slopnet-dhcp`), `scripts/kernel-module.py` (D-071), `scripts/qemu-accel.sh` (KVM or TCG per boot, D-081), `scripts/check-env.sh`, `scripts/build-step.sh` logging, per-suite reports | image/ISO targets (Stage 10) | n/a | ok 2026-12-05 (`make check`; both Stage 6 disk images, ten initramfs archives, every UBSan component binary and every test binary compared and reproduced; the journal fuzz corpus passes in three builds; three UBSan QEMU suites PASS; missing-tool paths exit 1); 2026-12-10: `slopinit-test-run` 162 checks, `slopgfx-test-run` 71 checks (normal and UBSan), `run-qemu-test` 29 cases, `console-image-test` 6 cases, `vga-login-initramfs-test` 57 checks, `run-test-vga` 11 checks, `run-test-vga-shell` 8 checks and `run-test-gfx` 38 checks PASS; 2026-12-16: `run-qemu-test` 30 cases PASS (unexpected-pattern check), `slopinit-test-run` PASS; D-191 per-build limits verified on main | kernel default is Arch `linux-zen` specific (`KERNEL=` elsewhere, D-010) | keep audit coverage |
| Stage 6 root image | SYSTEM-TESTED | `scripts/make-stage6-root-image.sh`, `scripts/make-disk-image.sh --tree`, `config/slop/services-stage6`, `config/slop/stage6-overlay`, `tests/stage6/journal-record.c`, `tests/stage6/crash-writer.c`; 256 MiB ext4 with the ext4 journal and `errors=remount-ro` (D-080) on virtio with slopinit, slopuser, getty/login, sloplogd, slopbox/slopsh, alice/root fixtures and a per-user service | larger root, independent review, a Slopinux `fsck` (none: the kernel's journal replay is the only repair, D-080) | ok 2026-12-05 (ELF audits; fixed UUID/hash seed and `SOURCE_DATE_EPOCH=0`; reproducible); journaled image and `stage6-crash-writer` ok 2026-12-06 in the dev container (ELF audit 7/7, two image builds identical) | `run-test-stage6-system` 33 checks PASS 2026-12-05 across two boots, and the same suite PASS with the UBSan image; `repro-check` compares the normal image byte for byte; `run-test-stage6-crash` (D-080) 93 checks PASS 2026-12-06 in the dev container under TCG: three SIGKILLs mid-write, every next boot replayed the journal and kept every acknowledged record (96, 1,792 and 5,680); on x86_64 with KVM (CI runs 47644461746 and 47646208347, 2026-12-06) the crash suite (93), the 36-check two-boot suite and its UBSan build PASS | fixture passwords/salts are public test data; the image is a test system, not a deployment recipe | Stage 7; an independent review of the setuid tools |
| ELF audit | UNIT-TESTED | `scripts/elf-audit.py` (seven checks of ARCHITECTURE.md §4.1; check 7 and `--rust-sysroot` added by Stage 8 #1, D-065), wired into `make`; audits slophello, libc-test, libc-test-debug, libc-test-ubsan, libc-test-ubsan-debug, malloc-debug, malloc-debug-ubsan, ubsan-trap, slopinit, slopctl, sloplogd, sloplog, journal-test, slopbox, slopbox-guard-test, slopbox-ps-race-test, slopgfx, slopgfx-ubsan, slopgfx-test, slopgfx-test-ubsan, slopsh, slopsh-fault-test, slopuser, slopuser-test, getty, login, login-tty-survivor, passwd, passwd-test, slopuser-auth-test, slopcrypto-test, slopcrypto-test-ubsan, logfwd-test, slopinit-test, slopinit-selftest, slopinit-test-service, slopnet, slopnet-parser-test, resolv-test, stage6-disk-test, stage6-journal-record, stage6-crash-writer, journal-fuzz, journal-fuzz-debug, journal-fuzz-ubsan, slopinit-ubsan, slopctl-ubsan, sloplogd-ubsan, slopbox-ubsan, slopuser-ubsan, slopuser-test-ubsan, login-ubsan, passwd-ubsan, passwd-test-ubsan, rust-test, spam, spam-unit, spam-fuzz, spam-codec, spam-package, spam-core-fixture, spam-fault, spam-core-selftest, the C probe and the Rust probe; self-tests in `scripts/tests/` | — | n/a | ok 2026-12-05 (51 audit runs plus parser unit tests, including the Rust cases (std linked dynamically and statically, runtime rlib placement, look-alike/symlink/fake-sysroot paths) and check 7 (foreign, unlisted and file-local helpers, two-line map entries, a probe without `memcpy` must not link); including the two Stage 6 test binaries; dynamic, static-CRT/libgcc, missing/unreadable/no-LOAD map, dotted/double-slash, unrecognised/malformed LOAD, relocation and hex-size cases rejected) | linker scripts are outside the map check | audit every new binary |
| sloplibc | UNIT-TESTED | x86_64 `_start` (argc/argv/envp), C startup (environ, auxv, `main(argc, argv, envp)`), raw syscall entry and range check, `write`, `getpid` (`pid_t`), `_exit`, `slop_reboot`, `brk`; `access`; process control (`fork` `execve` `waitpid` `wait4` `dup2` `pipe` `pipe2` `setsid` `setpgid` `getpgrp`), signals (`sigemptyset` `sigfillset` `sigaddset` `sigdelset` `sigismember` `sigprocmask` `signalfd` `kill`, `sigaction` `sigaltstack` `raise`, D-165), terminals (`tcgetattr` `tcsetattr` `tcflow` `tcgetpgrp` `tcsetpgrp`, complete termios flag and `c_cc` constants), `times`; filesystem (`chdir` `getcwd` `mkdir` `rmdir` `mknod` `chmod` `chown` `rename` `link` `symlink` `readlink` `utimensat` `umask` `sync` `mount` `umount2` `statfs` `fstatfs` `ftruncate`), `getuid`/`getgid`/`geteuid`/`getegid`, the `setuid`/`setgid`/`setreuid`/`setregid`/`setresuid`/`setresgid` family with `seteuid`/`setegid`, `getgroups`/`setgroups`/`initgroups`, `ioctl`/`isatty` (`sys/ioctl.h`, Stage 6 #2b), `uname`, `klogctl`, Unix sockets and `poll`, `setsockopt`/`getsockopt`/`recvmsg` with `SO_PASSCRED`, `SO_PEERCRED`, `SCM_CREDENTIALS` and `struct ucred` (Stage 6 #7/#8), `opendir`/`readdir`/`closedir`; user/group/shadow database (`getpwnam` `getpwuid` `getgrnam` `getgrgid` `getspnam`, bounded `/etc/passwd` `/etc/group` `/etc/shadow` parsers, headers `pwd.h` `grp.h` `shadow.h`, Stage 6 #2a, parser limits D-047); shared `key = value` configuration parser (`slopconfig.h`, bounded file/line, `file:line` diagnostics, Stage 6 #6, D-049); file wrappers (`open` `read` `close` `lseek` `unlink` `stat` `fstat` `lstat`); stdio streams and the printf family (integers, strings, pointers, exact floating point; D-015) with flush after `main`; environment (`getenv` `setenv` `unsetenv`), `exit`/`atexit`/`abort`, exact maths basics and integer arithmetic, transcendental maths in `float`/`double`/`long double` with error below 1 ulp (`exp exp2 expm1 log log2 log10 log1p pow sin cos tan asin acos atan atan2 sinh cosh tanh hypot cbrt` and the exact helpers `frexp ldexp scalbn modf`; D-018), `<time.h>` with time zones (POSIX TZ strings and TZif files; D-016); `memcpy`/`memmove`/`memset`/`memcmp`/`bcmp`/`memchr`; string functions (`strlen` `strcpy` `strncpy` `strcmp` `strncmp` `strcat` `strchr` `strrchr` `strstr` `strtok` `strtok_r` `strdup` `strerror`); `<ctype.h>` (C locale, D-014); `malloc`/`calloc`/`realloc`/`free` (`malloc.c`: brk, boundary tags and segregated free lists, a constant bound on every call, immediate coalescing, realloc headroom, boundary-tag and free-list checks that end the process on corruption or `realloc` of freed memory; D-121) with an opt-in debug mode (canaries from the requested size, poison, double-free/realloc-freed detection); `errno` with the values these functions report; `stddef`/`stdarg`/`errno`/`stdlib`/`string`/`ctype`/`stdio`/`fcntl`/`unistd`/`math`/`time`/`signal`/`poll`/`dirent`/`sys/types`/`sys/stat`/`sys/reboot`/`sys/wait`/`sys/signalfd`/`sys/socket`/`sys/un`/`sys/mount`/`sys/utsname`/`sys/statfs`/`sys/klog`/`sys/ioctl` headers; for SPAM's build sandbox (D-112) `unshare`, `slop_clone` (fork into new namespaces), `pivot_root`, `chroot`, `sethostname`, `prctl`, `capget`/`capset`, `getrlimit`/`setrlimit`, `close_range`, `O_PATH`, `EUSERS` (`sched.h`, `sys/prctl.h`, `sys/capability.h`, `sys/resource.h`) | other C17 maths functions (`erf`, `tgamma`, `asinh`, `fma`, …) and `float`/`long double` variants of the D-016 basics (outside the agreed scope, D-018); `mount`/`umount2` are exercised by slopinit and slopbox in QEMU | ok 2026-12-05 | `libc-test` checks startup/envp/auxv, syscalls, memory functions, string functions, ctype (every value from EOF to 255 against reference lists), file wrappers, user/group/shadow parsers (valid, missing, malformed, over-long, embedded NUL, members and shadow fields; all four host builds and the default/UBSan builds in QEMU), identity syscalls (every set*id family, getresuid/getresgid, forked setuid/setgroups/initgroups, fail-closed initgroups on a missing/untrusted group file, group-list bounds, PTY isatty/TIOCGWINSZ/TIOCSWINSZ/TIOCSCTTY and non-terminal ioctl errors), `ftruncate`, `getsockopt(SO_PEERCRED)`, the shared parser's syntax/limit/diagnostic/callback tests and a 10,000-input configuration fuzz corpus in the debug, UBSan and default builds, a 10,000-file identity-database fuzz corpus in the same three builds, printf formatting (10,561 generated floating-point cases), stdio streams, environment, maths (5,282 generated cases for the D-016 basics; 16,962 for the D-018 functions in all three types), time (gmtime, strftime including the #143 LONG_MIN `%z` regression, localtime and mktime against 24 zones, hostile and fuzzed TZif files) and the heap (split adjacency, odd-size alignment, forced realloc move and shrink, zeroing, ENOMEM including PTRDIFF_MAX and a low RLIMIT_AS, coalescing) on the host and in QEMU; `libc-test-debug` runs the same suite against the debug allocator; `libc-test-ubsan` and `libc-test-ubsan-debug` run it with sloplibc and the tests built with UBSan traps (D-017; default allocator on the host and in QEMU, debug allocator on the host), with no trap hit; `ubsan-trap` proves eight kinds of undefined behaviour trap with SIGILL, plus an overflow inside sloplibc's `abs` (nine probes); `malloc-debug` proves canary overflow (including alignment slack), double free, write-after-free and realloc-after-free detection; `make analyze` covers all C sources and both allocator builds | default build has no canaries (debug mode is opt-in); native pthread lifecycle and TLS (D-154–D-164); raw environ access and direct zone globals still need caller synchronization; blocking read EINTR tested; not all retry paths covered; the error tests' deliberate fd misuse is exempt from three `-fanalyzer` fd checks (`DELIBERATE_FD_MISUSE_BEGIN/END` in `libc-test-file.c`), and the allocator's heap-overflow probes (`malloc-test-probe.c`) from `-Wanalyzer-out-of-bounds` and `-Wanalyzer-malloc-leak`; the D-018 maths functions take about 0.6–1.4 µs per call | add helpers as later components need them |
| sloplibc Rust interface (`sloplibc/rust/`) | SYSTEM-TESTED | crate `sloplibc` (D-065): hand-written C declarations (`ffi`), global allocator over `malloc`/`realloc`/`free` with over-aligned blocks, panic handler (one line, SIGABRT), aborting `rust_eh_personality`/`_Unwind_Resume`, `write_all`, `outln!`/`errln!` returning `Result<(), Errno>`, byte-string `args`, `entry!` | further socket/build declarations as later items need them; #4 added extraction/crypto, #5 stat/dirent, directory, process and identity FFI | ok 2026-12-05 (`rust-test` and the Rust probe pass the ELF audit with `--rust-sysroot`, 7/7 checks) | `rust-test-run` (8 cases: checks, raw-byte arguments, panic/overflow/out-of-memory abort lines at exact source positions, closed stdout exit 1, usage, no host paths), `run-test-rust` as PID 1 in QEMU, Clippy with `undocumented_unsafe_blocks`, `repro-check` | allocation failure in infallible APIs is a panic (abort), by design (D-065) | Stage 8 #2 onward |
| Native Rust toolchain package (`rust`, optional D-167/D-169/D-227) | SYSTEM-TESTED | `rust-port/compiler.py` builds static-Cranelift native `rustc 1.100.1` + `rust-slopld` from the checked `rustc-1.100.1-src.tar.xz`; `rust-port/rust-slopld.rs` original static ELF linker; `scripts/rust-package-audit.py`; `tests/rust/native-init.c` + `native-hello.rs`; `make rust-native-package`/`run-test-rust-native`; package uses deterministic test key | proc macros, Cargo, self-hosting, unwinding, guest inline assembly, production signing/licence release | host linker, bootstrap and policy fixtures in `make check` | KVM `run-test-rust-native` PASS 10 checks; see #286 above | 2 GiB guest needed for SPAM install; metadata compression patch; test-key only | R7/later: proc macros, Cargo, self-hosting, release key/licence inventory |
| slophello | SYSTEM-TESTED | banner, `--fail` exit variant, PID 1 power-off | — | ok 2026-12-02 | host exact-output/exit test ok; `make run-test` PASS 2026-12-02 | Stage 1 fixture only | replaced by slopinit in Stage 3 |
| slopfetch | UNIT-TESTED | C17 system-information tool: original logo, OS/Host/Kernel/Uptime/Packages/Shell/User/Memory/CPU/Disk/Terminal, color and flags; `SLOPFETCH_OS_RELEASE` test seam and trim-before-unquote os-release parsing | no committed QEMU suite (the live-repo QEMU install is ad hoc); no GPU/resolution/JSON; package count is store objects including unreferenced/build-dependency objects (D-148 owner question) | ok 2026-12-13 (ELF audit) | host `slopfetch-test` 47 checks (PTY color, `NO_COLOR` empty/non-empty, os-release trimming/empty fallback, negative store names, non-ASCII sanitization); `make analyze` PASS; host and ad hoc QEMU live-repo installs PASS (root and alice) | `/proc`/`statfs` Linux only; values are those of the running host; the published 0.1.2 archive was built outside the tree | owner answer on the Packages field; add a committed QEMU suite if the owners want one |
| slopinit | SYSTEM-TESTED | PID 1 mounts `/proc` `/sys` `/dev` `/run` `/tmp`, opens `/dev/console` for fds 0–2, sets `PATH`/`HOME`/`USER`/`SHELL`/`TERM`/`PWD`, blocks signals and reads them through `signalfd`, reaps children and orphans, with the word `slop.rescue` on the kernel command line runs a root slopsh on the console before any unit or account file is read and ends whatever it left running when it exits (D-077), names the `FILE:LINE` of a damaged account database when a unit's user or group cannot be resolved (D-077), loads units through sloplibc's shared parser from available/ and enabled/ symlinks (D-049), orders `after`/`requires`, starts `simple`/`oneshot`/`notify` units, restarts per policy with backoff, enforces `start_timeout` (oneshot default 30 s, 0 disables) and `ready_timeout` (notify default 30 s, 1–3600 s; a missed deadline is final, D-052, D-061), abandons a start wait when SIGTERM/SIGINT is pending (D-061), drains every service while waiting, stops process groups with SIGTERM then SIGKILL after `stop_timeout`, forwards stdout/stderr to sloplogd through a non-blocking queue (16 KiB per service, 64 KiB total; flush before dropping and name affected services in the loss note) (non-root units carry their resolved uid/gid, D-171), serves `/run/slop/control.sock` (`slopctl list/status/start/stop/restart/enable/disable/poweroff/reboot/reload/--now`), hands `console = interactive` units the selected tty as stdin/stdout/stderr and controlling terminal (the active console, or an explicit `tty = ttyN|ttySN`, D-025/D-124), resolves per-unit `user`/`group` names through `getpwnam`/`getgrnam` at load, sets the child's `HOME`/`USER`/`LOGNAME`/`SHELL` from the passwd entry and drops identity with `setgroups` from the load-time sorted supplementary group snapshot, `setgid`, `setuid` before `exec` (Stage 6 #4, D-050/D-052), compares the unit `user`/`group`, resolved uid/gid/home/shell and group snapshot in reload definitions (keeping a running valid snapshot when a fresh non-E2BIG lookup fails), stops a running dependent when its required unit fails after boot (D-052), and powers off/reboots on command or SIGTERM/SIGINT; at shutdown stops services, unmounts `/run`, `/sys`, `/proc` and `/tmp` normally, detaches `/dev` lazily with `MNT_DETACH` while PID 1 keeps the console descriptors (D-172) | socket activation, targets, cgroups | ok 2026-12-05 (ELF audit) | `slopinit-test` 208 host checks (console/user/group parsing, resolution, missing accounts, duplicate keys, invalid names, `type = notify`, `ready_timeout`, the `tty` key for `tty1`..`tty63`/`ttyS0`..`ttyS3` including invalid and duplicate values, definition equality including identity and sorted supplementary groups, the reload group-snapshot reconciliation and E2BIG/changed-user/gid/stopped failures, the reload plan, the required-unit depth limit and its dependent cascade, `slop_write_all` under short writes); `logfwd-test` 10 checks; QEMU `run-test-vga` PASS 11 checks 2026-12-10 (dual-console image: serial root login, `tty1` login prompt in `/dev/vcs1`, alice login/`id`/`slopbox echo` through QMP `send-key`, screenshot, clean poweroff; D-123/D-124); QEMU `run-test-slopinit` (poweroff) PASS 2026-12-17 (183 selftest checks including identity reload, sorted/reordered groups, a malformed unrelated group line keeping the pid and logged reason, and restart with the kept snapshot); `run-test-slopinit`, `-reboot`, `-sigterm`, `-sigint`, `-nolog` and `run-test-slopsh` PASS 2026-12-05, including start times out, busy-output drain, restart cancellation, slopbox smoke, `sloplog -f`, notify readiness/timeout, cross-session rejection, reload, required-unit failure, `enable --now`, the 0600 readiness socket, and service identity/environment checks; `run-test-slopinit-ubsan` PASS 2026-12-05 (144 selftest checks); the Stage 6 #9 ext4 image runs logger, getty and a per-user service PASS 2026-12-05; 2026-12-16: `run-test-slopinit`, `-reboot`, `-sigterm`, `-sigint` and `-nolog` PASS under KVM with `UNEXPECTED_PATTERN="slopinit: umount "` and 0 unexpected lines; 2026-12-17: all six slopinit QEMU targets PASS under KVM including the sloplogd mid-run outage queue flush and dropped-bytes checks (#163); reports in `build/reports/` | root-only control/journal sockets; no cgroups | Stage 7 |
| slopgfx (display workstream) | INTEGRATION-TESTED | `info`, `mode`, `clear`, `image`, `text`, `demo` (D-123–D-128), PPM/BMP/PNG fit, zoom, image alpha and interactive `view` (D-204–D-207); `desktop` on tty1 with evdev, supervised VT, Counter, Palette, Bars, slopsh terminal, paired buffers, focus, damage, bounded close, resize, maximise, `slopui`, `bench`, optional KMS flips, dynamic launch, taskbar and minimisation (D-173–D-186, D-199); terminal reflow, Polish UTF-8, Latin-1, arrows, boxes, blocks and accent composition (D-201–D-203); shared buttons, scriptable Counter and text fields, keyboard traversal, cross-window clipboard, read-only SlopFiles, SlopPad notes, icons, alpine wallpaper and optional graphical login (D-208–D-213, D-215–D-218) | public application protocol | normal and UBSan ELF audits: #349 and #360 (2026-12-22), #350, #351 and #359 (2026-12-19) | #368 before merging #360 at `f5f9fcac`: 300 checks plus 10 directory checks per host build. #360 after merging #359 at `b17c8fe5`: 299 checks plus 10 directory checks per host build. #359 at `e2374d89`: 280 normal host checks; earlier 267 checks per build and 208 QEMU graphics checks. #357 before merging #356 at `08d3ccc9`: 272 normal host checks. #356 before merging #355: 255 checks per host build and 201 graphics checks on KVM and TCG. #354 after merging #352 at `ab5218ec`: 257 checks, 84 decoder fixtures, 500 zlib comparisons and 500 short-buffer rejections per host build, QEMU pending. #352 after merging #351 at `516e4945`: 251 checks per host build. Before merging #350 at `33f834e1` into #351: #351 passed 230 host checks per build and 176 graphics QEMU checks. Before merging #349 into #350: #349 passed 220 host checks per build (165 graphics QEMU checks before #348 integration); #350 passed 221 host checks per build and 172 graphics QEMU checks; Linux-only Wayland, XCB and local companion experiments (D-185) | six concurrent clients, single active CRTC matching fbdev, XRGB8888 desktop, single-cell glyphs, trusted scripts, killing supervisor may leave graphics mode | settings |
| sloplog | SYSTEM-TESTED | `sloplogd`: checksummed append-only journal in `/var/log/slop/` with `fsync`, truncated-tail recovery, rotation (`max_file_size` 1 MiB, `keep_files` 4), sequence continuation, up to four root-only ingest clients (a fifth is refused and counted) and the query socket (0600), `/dev/log` datagram socket root:root 0666 with `SO_PASSCRED`/`SCM_CREDENTIALS`, sanitized idents, 4 KiB datagram limit, per-uid token bucket (100/s, burst 200) whose 64-slot table reclaims or evicts slots instead of refusing a new uid (D-078), spoof/oversize/rate/credential counters, root-owned config through the shared parser (D-053), missing journal parents created 0755 and the journal directory 0700; `sloplog`: `-u`, `-i`, `-n`, `-f`, cursor queries; `login` failure records use the fixed service name `login` (D-048) | kernel log capture, structured priorities, independent review | ok 2026-12-05 (ELF audit) | host `sloplog-test` 82 checks in the regular and UBSan builds, plus the rate-limiter unit test `ratelimit-test` in both builds (more than 64 uids, slot reclaim and LRU eviction, steady-sender refill; #69, D-078) (filters, tail, follow, malformed records, a second ingest writer not displacing PID 1, restart, truncated tail, rotation, `/dev/log` credentials/ident/spoofing/oversize/rate, write-failure accounting, config diagnostics, no daemon) plus `journal-test` (record format, CRC32C, recovery, rotation, injected `ENOSPC`/`EIO`); QEMU journal checks in `run-test-slopinit` (including the mid-run `sloplogd` outage queue flush and dropped-bytes note, #163); the Stage 6 #9 suite returns a boot-1 record after reboot | query responses block the daemon while being written; no kernel log capture; a `/var` or `/var/log` created 0700 by an older daemon is not repaired by sloplogd | Stage 7 (kernel log capture, priorities) |
| slopbox | INTEGRATION-TESTED | multi-call `slopbox` dispatcher; `ls mkdir rmdir rm cp mv ln readlink stat touch chmod chown echo cat head tail wc printf uname env date id whoami find grep sort ps kill df mount umount dmesg insmod sleep strings xxd hexdump base64 tee cut seq uniq` (`insmod` and `sleep` added in Stage 9, D-071/D-072; data/pipeline applets D-198); per-command applet help flags (D-190); command symlinks in the image; libc `getcwd`/`rename`/`link`/`chown`/`getuid`/`getgid`/`uname`/`utimensat`/`strrchr`/`strerror`/`statfs`/`fstatfs`/`klogctl`; passwd/group-backed `id`/`whoami` (Stage 6 #5b) | recursive `cp`, symbolic `chmod`, regex `grep`, `kill` process groups, `mount` fstab/listing, richer `ps` options, extra formats and options listed in D-198 | ok 2026-12-05 (ELF audit) | host `slopbox-test` 405 checks in the regular and UBSan builds (2026-12-19; 258 on 2026-12-17, 227 on 2026-12-16, 208 on 2026-12-05) plus `slopbox-guard-test` (18 path cases) plus `slopbox-ps-race-test` (deterministic ps exit race, 7 checks) plus `slopbox-find-race-test` (swapped-directory symlink race, issue #134), including the PR #16 regressions, the issue #26 regression (empty and all-hidden `ls` directories succeed silently; `ls -a` shows the hidden entry; a missing path still reports its real error), the issue #160 PTY regression (`cat` passes each line before end of input; binary stdin, `cat -` and write error), the issue #313 regressions (`df -h` without a path uses the human-readable header; `echo -h` / `echo --help` print their text through `slopbox` and a symlink; other applets keep `-h`/`--help` usage, `df --help` stays), the D-198 format/option/binary/error and write-failure checks for `strings`, `xxd`, `hexdump`, `base64`, `tee`, `cut`, `seq` and `uniq`, the issue #134 `find` symlink-operand checks and success/error paths for every new command; QEMU slopinit selftest runs `find`, `grep`, `sort -n`, `ps`, `kill -0`, `df`, a real tmpfs `mount`/`umount` pair and `dmesg`, `run-test-slopbox-find-race` runs the issue #134 helper as PID 1, plus the earlier command smoke checks; the login suite resolves `uid=1000(alice)` and `whoami` -> `alice` | `grep` is fixed-string; a pattern with BRE metacharacters needs `-F`; `sort -n` compares a decimal numeric prefix (no exponent); `ps` prints the kernel `comm`; `df` uses the path as the filesystem name; `dmesg` needs CAP_SYSLOG; `mount`/`umount` host tests cover usage only (QEMU mounts tmpfs); the new applets' narrow subsets and limits are in D-198 | Stage 7 for the remaining subsets |

| sloplog | SYSTEM-TESTED | `sloplogd`: checksummed append-only journal in `/var/log/slop/` with `fsync`, truncated-tail recovery, rotation (`max_file_size` 1 MiB, `keep_files` 4), sequence continuation, up to four root-only ingest clients (a fifth is refused and counted) and the query socket (0600), `/dev/log` datagram socket root:root 0666 with `SO_PASSCRED`/`SCM_CREDENTIALS`, sanitized idents, 4 KiB datagram limit, per-uid token bucket (100/s, burst 200) whose 64-slot table reclaims or evicts slots instead of refusing a new uid (D-078), spoof/oversize/rate/credential counters, root-owned config through the shared parser (D-053), missing journal parents created 0755 and the journal directory 0700; `sloplog`: `-u`, `-i`, `-n`, `-f`, cursor queries; `login` failure records use the fixed service name `login` (D-048) | kernel log capture, structured priorities, independent review | ok 2026-12-05 (ELF audit) | host `sloplog-test` 82 checks in the regular and UBSan builds, plus the rate-limiter unit test `ratelimit-test` in both builds (more than 64 uids, slot reclaim and LRU eviction, steady-sender refill; #69, D-078) (filters, tail, follow, malformed records, a second ingest writer not displacing PID 1, restart, truncated tail, rotation, `/dev/log` credentials/ident/spoofing/oversize/rate, write-failure accounting, config diagnostics, no daemon) plus `journal-test` (record format, CRC32C, recovery, rotation, injected `ENOSPC`/`EIO`); QEMU journal checks in `run-test-slopinit`; the Stage 6 #9 suite returns a boot-1 record after reboot | query responses block the daemon while being written; no kernel log capture; a `/var` or `/var/log` created 0700 by an older daemon is not repaired by sloplogd | Stage 7 (kernel log capture, priorities) |
| slopsh | SYSTEM-TESTED (implemented subset) | shared script/prompt parser, quoting and parameters, local/exported variables, command lists, PATH lookup, foreground execution, kernel shebang, language version marker, concurrent text pipes, ordered file and fd redirections, `&&`/`\|\|`, `$(...)` command substitution, pathname expansion (`*` `?` `[...]`, classes), commands spanning lines with a `> ` continuation prompt (Stage 5 #4, D-027), `if`/`while`/`until`/`for`/`case`, `!`, subshells, `{ ...; }`, functions with `return` and `local`, `break`/`continue`, `cd`, here-documents (Stage 5 #5, D-028), `true`, `false`, `test` and `[` (Stage 5 #12, D-029), background lists and `$!`, `wait`, `trap` (EXIT and signals), job control with `jobs`, `fg`, `bg`, Ctrl-C and Ctrl-Z (Stage 5 #6, D-030), `"$@"`/`$*` (Stage 5 #7, D-031); prefix assignments (`x=1 cmd`), `readonly`, `exec` and `command` with `-p`/`-v`/`-V` (Stage 5 #13 PR 1, D-034), `set --` and the variable listing, `shift`, `eval`, `.` and `times` (PR 2, D-035), the `set` options `-abCefhmnuvx`, `-o` names with `ignoreeof`, `nolog`, `pipefail`, `set -o`/`+o` listings, `$-`, `>|` and the same options at invocation (PR 3, D-036), the `${...}` operators `:-` `-` `:=` `=` `:?` `?` `:+` `+` `%` `%%` `#` `##` and `${#x}`, tilde expansion with `~NAME` from `/etc/passwd` (PR 4, D-037), arithmetic `$((...))` on signed 64-bit integers with overflow errors (PR 5, D-038), `read` (`-r`, `-d`), `umask` (octal, symbolic, `-S`), `getopts` and `OPTIND` (PR 6, D-039), and `logout [STATUS]` as an extension synonym for `exit` (Stage 6 #5b, D-048); the interactive prompt from `~/.slopsh.conf` (D-101): left and right templates, `{user}` `{cwd}` `{mark}` `{status}` `{duration}`, status/duration hiding and colours; POSIX table and deviations in docs/slopsh/README.md | rest of Phase 2 and Phase 5 (Stage 5), Phases 3, 4 and 6 (Stage 11); see [docs/slopsh/README.md](slopsh/README.md) and [ROADMAP.md](ROADMAP.md#stage-5--slopsh) | ok 2026-12-07 (ELF audit, reproducibility) | 171 host tests (with the regression tests for the findings of three rounds of 2026-12-04 reviews of #31–#36; third round: `command exec` keeping prefix assignments temporary, a backslash-newline inside a tilde-prefix, Ctrl-C in `read` after a backslash on a byte-at-a-time terminal; second round: comment-only `.` files, a loop condition's status when it unwinds (also `while return 3`), `set -x` lines written with one write (a stress test of 200 traced pipeline stages), tilde expansion across a backslash-newline, `$(($x))` with the lowest 64-bit value, `read` escapes of newline and NUL; first round: `exec` redirections all or nothing, `$?` at the start of a `.` file, `set -e` on a compound command's own redirection, a 100-level budget for nested `${...}`/`$((...))` that ended a stack overflow, tilde only after the first `=`, the lowest 64-bit value in arithmetic variables, `read`'s terminator, `getopts` resets) including `read` (splitting, escapes, continuation, end of file, byte-by-byte input, Ctrl-C at the prompt), `umask` (octal, symbolic, `-S`, a new file's mode), `getopts` (grouped options, arguments, silent mode, `OPTIND` reset) with their errors, the prompt-configuration PTY cases (the shipped root example, left/right status and duration, hiding zero, the 1 s threshold, `NO_COLOR`, invalid settings, a narrow terminal, a long UTF-8 directory and quoted `#`), and the criterion-10 script `posix.sl`, which the QEMU self-test also runs through its `#!` line in all five slopinit images; arithmetic (every operator and base, variables, assignment operators, short-circuiting, nested expansions, 26 error cases including overflow, division by zero, shifts and nesting, `set -u`, in loops, here-documents, `case` and operator words; also run once on a UBSan-trap build of slopsh with no trap); also every `${...}` operator with and without `:` (only the needed word expanded, words with blanks, quotes, newlines and `}`), assignments and errors through them (readonly, positional, interactive recovery), lengths and pattern removal (bytes, quoted and expanded pattern parts), `set -u` with operators, operator syntax errors, operators in here-documents and `case`, tilde expansion (assignments, quoting, `HOME` unset, `~NAME`); also every `set` option (the `-e` exemptions, `-u` errors in each kind of word, `-x` trace format and `PS4`, `-C` with `>|` and devices, `-a`, `pipefail`, `-v` and `-n` scripts), the option listings read back, `$-`, invocation options and their errors, a shebang option, and on a pseudo-terminal `set +m`/`-m`, `set -b`, `ignoreeof`, `-n`, `-u` and `-e`; also `set` operands and the listing read back, `shift`, `eval` (joining, `break` and `exit` through it, syntax errors ending a script), `.` (PATH search, `return`, nesting, syntax errors with file positions, unreadable and missing files), `times` format, `eval`/`.` nesting under a 1 MiB stack and interactive recovery from their syntax errors, prefix assignments for programs, functions, regular and special builtins and with no command name, readonly variables (listing read back, every refusal, assignment errors ending a script, interactive recovery), `exec` with and without a command (126/127, kept descriptors, failed exec restoring descriptors and the signal mask on a pseudo-terminal), `command` and its `-v`/`-V`/`-p` errors, and malformed pipe/redirection input, injected close/restore failures, and success and error paths for globbing, substitution, `&&`/`\|\|`, multiline input, every compound command, functions, `local`, `cd`, here-documents and every `test`/`[` operator and usage error, background lists, `wait`, `jobs`, traps (EXIT, ignore, reset, listing, errors, `trap '' CHLD`, a CHLD action with a command, a job ending during a CHLD action), the 1,024-job limit and, on a pseudo-terminal, Ctrl-C, Ctrl-Z, `fg`, `bg`, job specs and terminal modes, plus nesting limits and deep recursion through nested bodies under a 1 MiB stack; all five slopinit QEMU suites run slopsh and slopbox together, including a two-line glob/substitution/`&&` command and a multi-line function with `local`, `cd`, `for`, `case`, a subshell and a here-document, and `test` device, directory and root permission checks; `run-test-slopsh` types into an interactive prompt on the QEMU console, including a two-line command, Ctrl-C at the prompt and on `cat`, an INT trap, `cat &`, `jobs`, `fg` and Ctrl-Z | 256 words and redirections per simple command; user fds 0–9; no backquotes (full list in docs/slopsh/README.md, "Deviations from POSIX"); `set -o vi` waits for the line editor, `-h` and `nolog` have no effect, `PS4` is not expanded, and `set -u` errors in a program's own redirections fail only that command (D-036); `export` of an unset readonly name is an error (D-034); `.` takes one operand (D-035); physical `cd` only; no `kill` builtin or job listing in subshells (D-030); no field splitting (by design, D-027) or structured pipes; `test` takes at most four arguments (no `-a`/`-o`) and checks `-r`/`-w`/`-x` with the real IDs (D-029) | Stage 7 (bugs and known issues, D-032) |
| slopsh editor (Stage 5 #8/#9, prompt D-101) | SYSTEM-TESTED | inline and multiline editing, searchable session history and private bounded snapshots, `PATH` and file completion, `TERM=dumb` fallback (D-040); Tab on an argument of `spam`, when it is the first command on the line, asks `spam completion` (own session without a terminal, 1 s, 64 KiB, hostile output filtered; D-137); lexical highlighting, explicit history-suggestion acceptance and `$HOME/.slopsh.conf` (D-042); UTF-8 letters shown and edited whole, NUL keystrokes ignored, only the visible suggestion accepted, unusable config reported (D-044); the same config now sets the left/right prompt, status and duration rules and colours (D-101), with SGR sequences and UTF-8 names measured in cells | — | ok 2026-12-07 (`make slopsh-test` 171 tests and its UBSan build; ELF audit; `build/bin/slopsh` byte-identical across two clean builds) | PTY editor cases in both host suites; new cases cover the shipped root example, left/right status and duration, `nonzero`/`always`/`never`, the 1 s threshold, `NO_COLOR`, invalid and untrusted config, a narrow terminal, a long UTF-8 directory and a quoted `#`; serial history recall, multiline and job-control checks in QEMU (`run-test-slopsh` PASS 49 checks) | only narrow Latin/Greek/Cyrillic/currency UTF-8 is shown as text (others `\xNN`); prompt values are limited to the real width and 200/120 cells and 2,048/1,024 bytes; the right prompt is hidden on a narrow terminal; no `PS1`/`PS2` or startup scripts (D-101); literal-word completion and lexical colouring; see [editing reference](slopsh/README.md#interactive-editing-and-history) | Stage 5 #11 |
| slopsh UBSan and lexer/parser suite (Stage 5 #10) | UNIT-TESTED | `slopsh-ubsan`, `slopsh-test-ubsan`, `slopsh-fuzz` (D-041) | — | ok 2026-12-04 (ELF audits) | 149 host tests including instrumented fault injection; 12,288 generated syntax-only inputs (12,122 distinct, seed `0x5a10`) in 5.08 s, plus line/word limits and NUL checks; scratch checks confirmed the runner rejects SIGILL, SIGSEGV and expiry of the per-input timeout | — | keep both test targets in `make check` |
| SPAM (`spam`) | SYSTEM-TESTED (local subset; #7 and #8 by targeted local suites, full CI pending) | library/CLI (D-064, D-067, D-096, D-097, D-089, D-090, D-091, D-092, D-093), signed packages, gzip, local dependency transactions, atomic generations, reasons/protection, deps/rdeps/graph, autoremove, ownership and verification, several versions per name with aliases, use/current/versions, pin/unpin, user and system scopes, named profiles (`profile list/create/remove`, `--profile`), `~/.local/bin` links, system profile on the login `PATH`; repository metadata library (D-091); repository commands (D-114): `repo add/list/remove/update`, `update`, `search`, `info` of packages not installed, `install NAME` from signed local repositories with dependencies, per-scope package cache, database format 4; publishing (D-116): `key generate`, `repo create/publish/sign/rotate-key`; HTTP/1.1 download library (D-092) with `https://` over sloptls TLS 1.3 (D-119); HTTP repositories (D-118): `http://` URLs, `--mirror`, 5 parallel archive downloads, progress on a terminal; HTTPS repositories (D-120): `https://` URLs with `repo add … --ca FILE` stored per repository, TLS 1.3 through sloptls; removing packages (D-130): `repo unpublish/clean`, removal records, client warnings; `history`/`transaction list`, `rollback [ID]` and `clean` (#12 part 1, D-131); updates (D-134): `outdated`, `upgrade [NAME]`, optional dependencies shown as recommendations; lockfiles and export/import (D-135): `lock`, `unlock`, `export FILE`, `import FILE`; `doctor` and `env shell` (D-136); completion and metapackages (D-137, #12 part 6): `spam completion WORD...` (commands, options, installed/profile/repository names read without the lock), metapackages (packages with no files) tested on every path; configuration files (D-132, #12 part 4): `spam config`, `spam config set`, the per-attempt download limits as settings; #11 part 1: the isolated build sandbox library `spam::sandbox` (D-112); #11 part 2: source archives and patches (D-129); #11 part 3: recipes, `spam build`, `spam package`, build cache, `--install` (D-133); private build-cache cleanup (D-138); #11 part 4: build dependencies from repositories into the store, shown at `/deps/NAME` (D-139); mandatory script seccomp filter (D-112, #437) | #11 `install --build NAME` (owners' question in D-139), `https://` recipe sources (D-133); #14; named groups (postponed, D-137) | ok 2026-12-06 (#6: audits, Clippy, clean-build reproducibility; #7: build and Clippy of the SPAM crates locally) | #12 part 1 (local, 2026-12-12, D-131): unit 3,689; nineteen fuzz families × 12,000 PASS; history suite 494 commands with rollback/clean fault matrices; full core suite and QEMU on CI. #8 merged with #7's alias trees (test VM, 2026-12-07): unit 3,230 and core 7,440 commands as `slop` and as root; sixteen fuzz families × 12,000 PASS (binaries; runners over their emulated limits); core QEMU 198 checks PASS. Before the merge, #8 with the PR #110 review fixes: unit 3,197 and core 4,456 commands as `slop` and as root (no SKIPs); fifteen fuzz families × 12,000 PASS; core QEMU 171 checks PASS. Earlier, #8 local on the tree merged with #106 `4cf2e8e` (contains `main`): unit 3,166 (as `slop` and as root); fifteen fuzz families × 12,000 PASS; core 3,506 commands as `slop`, 3,084 as root with two explicit SKIPs; core QEMU 112 checks PASS (system scope as root, uid 1000 through the login `PATH`). #7 local: unit 3,040; core 2,485 commands; core QEMU 60 checks PASS. #6: codec 1,113; extraction 1,071; all 20 QEMU suites PASS. #9 part 1 (UNIT-TESTED) locally after the review fixes: unit 3,301, repository families × 12,000 (role documents, state, multi-update workflow, selection) and 5,459 metadata mutations (CI pending). #9 part 2 (test VM, 2026-12-07): unit 3,916; all fuzz families × 12,000 PASS (runner); core 8,080 commands as `slop`, 8,076 as root (new matrices: repo add 6, remove 5, update 6, install from a repository 24); QEMU `run-test-spam-repo` 45, `run-test-spam-core` 198, `run-test-spam-unit` 3,916 PASS; after review round 1: unit 3,922, fuzz PASS, core 8,226 as `slop` and 8,222 as root, QEMU repo 45, core 198, unit 3,922 PASS, nine mutants killed (CI pending). #9 part 3 (2026-12-07): unit 4,175 and core 8,425 commands as `slop` (VM); fuzz × 12,000 PASS (Rosetta); QEMU `run-test-spam-publish` 45, repo 45, unit 4,175 PASS; eleven mutants killed (CI pending). #9 part 4 (2026-12-11, dev container, merged with the base at `d808174`): unit 5,184, fuzz PASS, host unpublish suite PASS, eight mutants killed; review round (2026-12-12): unit 5,227, fuzz PASS, host unpublish, publish and repo suites PASS (payload stood in), three more mutants killed (CI pending). HTTP (#10 part 1, local test VM): unit 3,380 in total on its branch, URL/HTTP-response fuzz families, loopback suite 256 checks as uid 1000 and root PASS. #10 part 2 (test VM, 2026-12-07): unit 4,911, HTTP repository suite 573 commands, core 8,432 as `slop`; fuzz × 12,000 PASS (Rosetta); QEMU `run-test-spam-http` 39 PASS; twelve mutants killed (CI pending); after review round 1, the owners' answers and the merge with #126 `009845a`: unit 5,159, HTTP repository 783 commands, core 8,788 as `slop` and 8,784 as root, library 349, fuzz × 12,000 PASS (750 HTTP scenarios), QEMU http 39, repo 45, publish 45 PASS (CI pending). HTTPS (#13 part 5, container 2026-12-07, after fix round 1): unit 3,561, `spam-https-run` PASS (39 transport checks, fixed and 400 + 100 fuzz cases, 185 loopback checks), 13 + 8 mutants caught; CI PASS at `179476a` before fix round 1. #13 part 6 (D-120, 2026-12-07): container: unit 5,377, fuzz × 12,000 PASS (the list family with `ca` values), `spam-https-run` 246, sloptls suites PASS; test VM as `slop`: HTTPS repository suite 520 commands (with the add/remove fault matrices and criterion 9 over three transports); QEMU `run-test-spam-https` 41 checks PASS under TCG (12 s); core 8,788 commands and HTTP repository 783 as `slop` (test VM) after the merges; 17 of 17 D-120 mutants killed (CI pending); after the owners' answers of 2026-12-11 and the merge of #129 `3633e08` (container): unit 5,708, fuzz × 3,000 PASS, `spam-https-run` 258, HTTPS repository suite every section PASS with installed programs stubbed, mutants M22–M24. #12 part 2 (Docker, 2026-12-12): unit 5,387, upgrade host suite 416 commands (24-checkpoint matrix), repository rules 261 commands, fuzz × 3,000 PASS; two mutants killed; after the independent review's fix round: unit 5,387, upgrade host suite 501 commands, repository rules 261, fuzz × 1,000 PASS, review mutants M2 and M7 killed by the host suite (CI pending). #12 part 3 (Docker, 2026-12-12): unit 5,453, lock host suite 668 commands (lock 4, unlock 3, import 31 checkpoints), upgrade 416 and repository rules 261 commands, fuzz × 3,000 PASS (lockfile and export-file families); two mutants killed; after merging part 2's review fix round: unit 5,453, lock 668, upgrade 501 and repository rules 261 commands PASS; after part 3's independent review fix round: unit 5,458, lock 756, upgrade 501, repository rules 261, fuzz × 1,000 PASS, the review's three surviving mutants killed by the host suite (CI pending).; #12 part 5 (D-136, 2026-12-12, container under Rosetta): unit 5,416, the doctor suite 188 commands (187 as root) with its 9-checkpoint `--fix` matrix, core QEMU 202 PASS (CI pending); #12 combined (`stage8-12-management`, container, 2026-12-12): unit 7,098, fuzz × 1,000 PASS, config 186, history 560, upgrade 501, lock 774, repository rules 261, doctor 237, completion 29, metapackages 73, cache clean 265, unpublish 139, HTTP repository servers 287, HTTPS repository 756 (installed programs stubbed) commands PASS (CI pending); #11 part 1 (2026-12-07, local, with the owner's answers): `run-test-spam-sandbox` 205 checks PASS (uid 1000 running as the build ID 7000, real slopsh/slopbox; 8 fail without the build ID, 14 without the base `/bin` rule, 11 against the library before the second review, 20 of the earlier ones against the first); `spam-sandbox-run` in the test VM 130 checks as `slop` (real runs), 103 as root (uid-0 refusal, 1 SKIP); earlier 56 with 8 named SKIPs with user namespaces off; all non-equivalent mutants caught (TESTING.md). #11 part 2 (D-129, source archives and patches, with the review fixes): unit 3,870, package 1,071, 22 fuzz families × 12,000 and `spam-archive` 739 checks (743 with permissions enforced) PASS locally; CI green on `88074dc` before the fixes. #11 part 3 (D-133, local): unit 3,954, three new fuzz families at 2,000/3,000 inputs, `spam-build-run` 708 checks, QEMU `run-test-spam-build` 30 checks PASS; #11 part 4 (D-139, local): unit 5,677, `spam-build-run` 2,176 checks, QEMU `run-test-spam-build` 60 checks PASS | bounded in-memory parsing/search; D-134's agent's choices (a)–(s) and the review's seven questions await the owners; a full upgrade above 256 package versions is refused (`spam upgrade NAME` one at a time); upgrade planning time grows about 7× when the names double; D-135's two file formats, agent's choices (a)–(s) and the review's four questions await the owners; `import` does not restore pins, defaults, protection or `--with-optional`; `check` reads only the selected profile's lockfile; D-120's questions answered 2026-12-11 (eight of the agent's choices, L–S, await the owners); D-118's questions answered 2026-12-11 (four of the agent's readings await confirmation; 174.b's limit settings built by D-132 (#12 part 4), twenty agent's choices awaiting the owners); nine D-114 open questions and review round 1's A–D and thirteen D-116 open questions implemented conservatively; metadata load was quadratic in targets entries and removal records (sloplibc's old allocator; measured before D-121: 4,000 records 23 s under Rosetta; not re-measured since, D-130); superseded repository state files are deleted after each successful update (D-114 round 2), and retained states of removed repositories stay until resumed, forgotten or dropped (D-114, answers 164 and 166.b); cached archives stay until `spam cache clean` (D-138), which also removes cached builds and interrupted cache writes; store objects, generations no history lists (abandoned, or made before D-131), removed profiles and interrupted profile creations are retained (`spam clean` removes only old listed states; the rest awaits the owners' answers to D-131); directories above 32,768 entries are refused (the error names the directory and the limit; only the read-only profile listing adds `nothing was changed`, #176) | #11 and #12 (docs/spam/HANDOFF.md) |

| SPAM (`spam`) | SYSTEM-TESTED (local subset; #7 and #8 by targeted local suites, full CI pending) | library/CLI (D-064, D-067, D-096, D-097, D-089, D-090, D-091, D-092, D-093), signed packages, gzip, local dependency transactions, atomic generations, reasons/protection, deps/rdeps/graph, autoremove, ownership and verification, several versions per name with aliases, use/current/versions, pin/unpin, user and system scopes, named profiles (`profile list/create/remove`, `--profile`), `~/.local/bin` links, system profile on the login `PATH`; repository metadata library (D-091); repository commands (D-114): `repo add/list/remove/update`, `update`, `search`, `info` of packages not installed, `install NAME` from signed local repositories with dependencies, per-scope package cache, database format 4; publishing (D-116): `key generate`, `repo create/publish/sign/rotate-key`; HTTP/1.1 download library (D-092) with `https://` over sloptls TLS 1.3 (D-119); HTTP repositories (D-118): `http://` URLs, `--mirror`, 5 parallel archive downloads, progress on a terminal; HTTPS repositories (D-120): `https://` URLs with `repo add … --ca FILE` stored per repository, TLS 1.3 through sloptls; removing packages (D-130): `repo unpublish/clean`, removal records, client warnings; `history`/`transaction list`, `rollback [ID]` and `clean` (#12 part 1, D-131); updates (D-134): `outdated`, `upgrade [NAME]`, optional dependencies shown as recommendations; lockfiles and export/import (D-135): `lock`, `unlock`, `export FILE`, `import FILE`; `doctor` and `env shell` (D-136); completion and metapackages (D-137, #12 part 6): `spam completion WORD...` (commands, options, installed/profile/repository names read without the lock), metapackages (packages with no files) tested on every path; configuration files (D-132, #12 part 4): `spam config`, `spam config set`, the per-attempt download limits as settings; #11 part 1: the isolated build sandbox library `spam::sandbox` (D-112); #11 part 2: source archives and patches (D-129); #11 part 3: recipes, `spam build`, `spam package`, build cache, `--install` (D-133); private build-cache cleanup (D-138); #11 part 4: build dependencies from repositories into the store, shown at `/deps/NAME` (D-139); mandatory script seccomp filter (D-112, #437) | #11 `install --build NAME` (owners' question in D-139), `https://` recipe sources (D-133); #14; named groups (postponed, D-137) | ok 2026-12-06 (#6: audits, Clippy, clean-build reproducibility; #7: build and Clippy of the SPAM crates locally) | #12 part 1 (local, 2026-12-12, D-131): unit 3,689; nineteen fuzz families × 12,000 PASS; history suite 494 commands with rollback/clean fault matrices; full core suite and QEMU on CI. #8 merged with #7's alias trees (test VM, 2026-12-07): unit 3,230 and core 7,440 commands as `slop` and as root; sixteen fuzz families × 12,000 PASS (binaries; runners over their emulated limits); core QEMU 198 checks PASS. Before the merge, #8 with the PR #110 review fixes: unit 3,197 and core 4,456 commands as `slop` and as root (no SKIPs); fifteen fuzz families × 12,000 PASS; core QEMU 171 checks PASS. Earlier, #8 local on the tree merged with #106 `4cf2e8e` (contains `main`): unit 3,166 (as `slop` and as root); fifteen fuzz families × 12,000 PASS; core 3,506 commands as `slop`, 3,084 as root with two explicit SKIPs; core QEMU 112 checks PASS (system scope as root, uid 1000 through the login `PATH`). #7 local: unit 3,040; core 2,485 commands; core QEMU 60 checks PASS. #6: codec 1,113; extraction 1,071; all 20 QEMU suites PASS. #9 part 1 (UNIT-TESTED) locally after the review fixes: unit 3,301, repository families × 12,000 (role documents, state, multi-update workflow, selection) and 5,459 metadata mutations (CI pending). #9 part 2 (test VM, 2026-12-07): unit 3,916; all fuzz families × 12,000 PASS (runner); core 8,080 commands as `slop`, 8,076 as root (new matrices: repo add 6, remove 5, update 6, install from a repository 24); QEMU `run-test-spam-repo` 45, `run-test-spam-core` 198, `run-test-spam-unit` 3,916 PASS; after review round 1: unit 3,922, fuzz PASS, core 8,226 as `slop` and 8,222 as root, QEMU repo 45, core 198, unit 3,922 PASS, nine mutants killed (CI pending). #9 part 3 (2026-12-07): unit 4,175 and core 8,425 commands as `slop` (VM); fuzz × 12,000 PASS (Rosetta); QEMU `run-test-spam-publish` 45, repo 45, unit 4,175 PASS; eleven mutants killed (CI pending). #9 part 4 (2026-12-11, dev container, merged with the base at `d808174`): unit 5,184, fuzz PASS, host unpublish suite PASS, eight mutants killed; review round (2026-12-12): unit 5,227, fuzz PASS, host unpublish, publish and repo suites PASS (payload stood in), three more mutants killed (CI pending). HTTP (#10 part 1, local test VM): unit 3,380 in total on its branch, URL/HTTP-response fuzz families, loopback suite 256 checks as uid 1000 and root PASS. #10 part 2 (test VM, 2026-12-07): unit 4,911, HTTP repository suite 573 commands, core 8,432 as `slop`; fuzz × 12,000 PASS (Rosetta); QEMU `run-test-spam-http` 39 PASS; twelve mutants killed (CI pending); after review round 1, the owners' answers and the merge with #126 `009845a`: unit 5,159, HTTP repository 783 commands, core 8,788 as `slop` and 8,784 as root, library 349, fuzz × 12,000 PASS (750 HTTP scenarios), QEMU http 39, repo 45, publish 45 PASS (CI pending). HTTPS (#13 part 5, container 2026-12-07, after fix round 1): unit 3,561, `spam-https-run` PASS (39 transport checks, fixed and 400 + 100 fuzz cases, 185 loopback checks), 13 + 8 mutants caught; CI PASS at `179476a` before fix round 1. #13 part 6 (D-120, 2026-12-07): container: unit 5,377, fuzz × 12,000 PASS (the list family with `ca` values), `spam-https-run` 246, sloptls suites PASS; test VM as `slop`: HTTPS repository suite 520 commands (with the add/remove fault matrices and criterion 9 over three transports); QEMU `run-test-spam-https` 41 checks PASS under TCG (12 s); core 8,788 commands and HTTP repository 783 as `slop` (test VM) after the merges; 17 of 17 D-120 mutants killed (CI pending); after the owners' answers of 2026-12-11 and the merge of #129 `3633e08` (container): unit 5,708, fuzz × 3,000 PASS, `spam-https-run` 258, HTTPS repository suite every section PASS with installed programs stubbed, mutants M22–M24. #12 part 2 (Docker, 2026-12-12): unit 5,387, upgrade host suite 416 commands (24-checkpoint matrix), repository rules 261 commands, fuzz × 3,000 PASS; two mutants killed; after the independent review's fix round: unit 5,387, upgrade host suite 501 commands, repository rules 261, fuzz × 1,000 PASS, review mutants M2 and M7 killed by the host suite (CI pending). #12 part 3 (Docker, 2026-12-12): unit 5,453, lock host suite 668 commands (lock 4, unlock 3, import 31 checkpoints), upgrade 416 and repository rules 261 commands, fuzz × 3,000 PASS (lockfile and export-file families); two mutants killed; after merging part 2's review fix round: unit 5,453, lock 668, upgrade 501 and repository rules 261 commands PASS; after part 3's independent review fix round: unit 5,458, lock 756, upgrade 501, repository rules 261, fuzz × 1,000 PASS, the review's three surviving mutants killed by the host suite (CI pending).; #12 part 5 (D-136, 2026-12-12, container under Rosetta): unit 5,416, the doctor suite 188 commands (187 as root) with its 9-checkpoint `--fix` matrix, core QEMU 202 PASS (CI pending); #12 combined (`stage8-12-management`, container, 2026-12-12): unit 7,098, fuzz × 1,000 PASS, config 186, history 560, upgrade 501, lock 774, repository rules 261, doctor 237, completion 29, metapackages 73, cache clean 265, unpublish 139, HTTP repository servers 287, HTTPS repository 756 (installed programs stubbed) commands PASS (CI pending); #11 part 1 (2026-12-07, local, with the owner's answers): `run-test-spam-sandbox` 205 checks PASS (uid 1000 running as the build ID 7000, real slopsh/slopbox; 8 fail without the build ID, 14 without the base `/bin` rule, 11 against the library before the second review, 20 of the earlier ones against the first); `spam-sandbox-run` in the test VM 130 checks as `slop` (real runs), 103 as root (uid-0 refusal, 1 SKIP); earlier 56 with 8 named SKIPs with user namespaces off; all non-equivalent mutants caught (TESTING.md). #11 part 2 (D-129, source archives and patches, with the review fixes): unit 3,870, package 1,071, 22 fuzz families × 12,000 and `spam-archive` 739 checks (743 with permissions enforced) PASS locally; CI green on `88074dc` before the fixes. #11 part 3 (D-133, local): unit 3,954, three new fuzz families at 2,000/3,000 inputs, `spam-build-run` 708 checks, QEMU `run-test-spam-build` 30 checks PASS; #11 part 4 (D-139, local): unit 5,677, `spam-build-run` 2,176 checks, QEMU `run-test-spam-build` 60 checks PASS | bounded in-memory parsing/search; D-134's agent's choices (a)–(s) and the review's seven questions await the owners; a full upgrade above 256 package versions is refused (`spam upgrade NAME` suggested only when several names are outdated); upgrade planning time grows about 7× when the names double; D-135's two file formats, agent's choices (a)–(s) and the review's four questions await the owners; `import` does not restore pins, defaults, protection or `--with-optional`; `check` reads only the selected profile's lockfile; D-120's questions answered 2026-12-11 (eight of the agent's choices, L–S, await the owners); D-118's questions answered 2026-12-11 (four of the agent's readings await confirmation; 174.b's limit settings built by D-132 (#12 part 4), twenty agent's choices awaiting the owners); nine D-114 open questions and review round 1's A–D and thirteen D-116 open questions implemented conservatively; metadata load was quadratic in targets entries and removal records (sloplibc's old allocator; measured before D-121: 4,000 records 23 s under Rosetta; not re-measured since, D-130); superseded repository state files are deleted after each successful update (D-114 round 2), and retained states of removed repositories stay until resumed, forgotten or dropped (D-114, answers 164 and 166.b); cached archives stay until `spam cache clean` (D-138), which also removes cached builds and interrupted cache writes; store objects, generations no history lists (abandoned, or made before D-131), removed profiles and interrupted profile creations are retained (`spam clean` removes only old listed states; the rest awaits the owners' answers to D-131); profile listing fails above 32,768 directory entries | #11 and #12 (docs/spam/HANDOFF.md) |
| slopcrypto | UNIT-TESTED | SHA-256, HMAC-SHA256, PBKDF2-HMAC-SHA256, `getrandom`, constant-time comparison (Stage 6 #5a), public streaming SHA-256 (D-096); SHA-512 and Ed25519 key derivation, signing and strict verification (Stage 8 #2, D-066: cofactorless, rejects S >= L, non-canonical encodings and small-order keys and R); TLS 1.3 primitives (Stage 8 #13 part 1, D-094): SHA-384, HKDF-SHA256, ChaCha20-Poly1305 and AES-128-GCM seal/open (tag checked before decryption, zeroed output on failure), X25519 refusing all-zero secrets (EBADMSG); public-key primitives (Stage 8 #13 part 2, D-110): P-256 key pairs and ECDH (EBADMSG for bad peer keys, zeroed output), ECDSA P-256/SHA-256 and P-384/SHA-384 verification, RSA PKCS#1 v1.5 and PSS verification (2,048–4,096 bits, e = 65537) on a bounded Montgomery bignum; `slopcrypto-test` and its UBSan-trap build pass the ELF audit | P-384 ECDH, signing, RSA outside the D-110 policy (by design) | ok 2026-12-06 (ELF audits) | `slopcrypto-test` vectors: FIPS 180-4 SHA-256 (empty, abc, two-block, one-million-a), RFC 4231 HMAC cases 1-4/6 with the official case 4 message, RFC 7914 §11 PBKDF2-HMAC-SHA256 (c=1 and c=80000, dkLen=64), hashlib-computed PBKDF2 c=1/2/4096 and empty-salt, 40-byte and embedded-NUL outputs, error paths, getrandom and constant-time compare; FIPS 180-4 SHA-512 examples and padding boundaries; RFC 8032 §7.1 Ed25519 vectors (TEST 1, 2, 3, 1024, SHA(abc)), 64 OpenSSL cross-check vectors and the rejection cases of D-066; streaming SHA-512 in 1-, 63-, 127-, 129- and 1000-byte chunks; the curve constants against their definitions; signing into an overlapping buffer; the abort on an over-long reduction input; a disassembly check that the field select is branch-free and the scalar multiplication branches only on its loop; normal and UBSan-trap builds (0.16 s / 0.28 s); `make analyze` clean; report in `build/reports/slopcrypto-*.txt`; TLS primitives (D-094): the published vectors of FIPS 180-4, RFC 5869, RFC 8439, FIPS 197, the GCM specification and RFC 7748 (5.2 to 1,000 iterations, 6.1), OpenSSL/hashlib cross-checks (`tls-cases.h`, HKDF from OpenSSL's own HKDF), AEAD single-bit rejections, small-order X25519 values, streaming/round-trip/limit/overlap checks, untouched buffers after EINVAL, branch and call checks of 25 functions (ladder, scalar multiplication, field functions, S-box and helpers, AES encryption, GHASH, Poly1305 final, D-094); informational AEAD throughput lines; public-key primitives (D-110): RFC 5903 8.1/8.2 and RFC 6979 A.2.5/A.2.6 vectors, OpenSSL and exact-integer-model cross-checks (`pubkey-cases.h`) with the failure reason of every negative case, single-bit changes of signatures, messages and keys, the group law, and the ECDH path in the branch table; local VM run only so far, `make check` in CI | not independently reviewed; PBKDF2 reuses the HMAC key state (D-060: 600,000 iterations 0.23 s on the host) and `slop_wipe` clears key material; Ed25519 and TLS-primitive timing independence is by construction (no secret-dependent branch or index) and branch-checked in the disassembly for the listed functions only, not measured (D-094 "Not guaranteed"); table-free AES-128-GCM is slow (about 6 MB/s, D-094); the P-256 ECDH path is constant time by construction only (D-110), ECDSA/RSA verification are not constant time (public data); the generic limb loops are slow (about 8 ms per P-384 verification under TCG) | `sloptls/` (Stage 8 #13 part 3) |
| sloptls | UNIT-TESTED | Stage 8 #13 part 3 (D-115): strict DER reader; X.509 parser (RFC 5280 §4.1, profile checks); signature algorithms RSA PKCS#1 v1.5/PSS (SHA-256/384/512), ECDSA P-256/SHA-256 and P-384/SHA-384, Ed25519 through slopcrypto; key policy of D-110; path building in the server's order and RFC 5280 §6 validation (no revocation, name constraints and policy extensions refused); host names (RFC 9525, subjectAltName only, IPv4/IPv6); PEM trust-anchor files (unparseable certificates skipped with warnings); `ServerKey` for CertificateVerify; limits in `limits.rs`; Stage 8 #13 part 4 (D-117): TLS 1.3 client, sans-I/O `Client`: record layer (RFC 8446 §5), key schedule (§7), handshake state machine with HelloRetryRequest, CertificateRequest (empty Certificate), KeyUpdate, ignored tickets, close_notify; X25519/P-256, ChaCha20-Poly1305/AES-128-GCM, SNI, ALPN http/1.1 (a server that does not confirm it is refused, T-3 as answered 2026-12-11); every failure with its RFC alert; bounded buffers; data kept across EOF and failures, call-order independent; test-hooks build for the RFC 8448 replays and the scripted-server tests | `spam` integration and the QEMU HTTPS test (part 5); D-115 answers implemented in fix round 2; email entries with a quoted local part holding a space or `@` refuse the certificate by the owners' decision (question 189, 2026-12-11); D-117 questions all answered 2026-12-07, T-3 again and T-7/T-8/receive limit confirmed 2026-12-11 | ok 2026-12-11 (container build, ELF audits, Clippy on 6 targets) | `sloptls-test` 1,281 checks (part 3, codec, key schedule, records; 2026-12-11, after merging PR #123's fix round 3) and `sloptls-trace` 858 checks (RFC 8448 §3/§5 replayed byte for byte; scripted server: successes, every fatal path, buffers, call order, close, every limit at its boundary), each in normal and UBSan-trap builds; hooks compile probe; `sloptls-fuzz` 5 families incl. TLS over 12 setups (part 3: signature, accepted-chain and anchor-file oracles, counted, with minimums; 200,000 × 5 seeds PASS); 168 OpenSSL-checked chains (125 agree), RFC 5280/8448 certificates; OpenSSL `s_server` loopback 13 of 13 scenarios; mutants (D-115, D-117 fix round 1: 32 of 32 caught); `make check` on CI pending | — | part 5: `https://` in `spam` |
| slopnet | SYSTEM-TESTED | `slopnet link`/`addr`/`route` over rtnetlink (IPv4 and IPv6), `up` (boot configuration from `/etc/slop/slopnet/IFACE.conf`, D-072), `ping` (ICMP/ICMPv6, ping or raw socket), `connect` (TCP over every address, sloplibc `slop_tcp_connect`), `lookup` (sloplibc `slop_resolve`: `/etc/hosts`, then DNS A/AAAA over UDP with retries and TCP fallback, D-073, D-074), `check`, `dhcp` (DHCPv4 client: select, request, renew, rebind, expiry, NAK, stop/exit cleanup removes its route, address and resolver and restores configured nameservers; D-073, D-187); bounds-checked cursor parsers for netlink and DHCP (the cursor and the DNS parser are in sloplibc, D-069, D-074); interface files parsed by the shared configuration parser (D-049); `network` and `dhcp` units in the test images; reference in [docs/slopnet/README.md](slopnet/README.md) | IPv6 autoconfiguration of our own, DHCPv6, search domains, EDNS, DNSSEC, DHCP INIT-REBOOT/DECLINE/relays, firewall, network-listening services (out of Stage 9 scope) | ok 2026-12-17 (ELF audit; `analyze` PASS) | 2026-12-05 after merging `main` (Stage 8 #1), emulated setup of D-070: `slopnet-test` 136 host checks (every subcommand's success, usage-error and failure paths, the `lookup` command line against a scripted DNS server, the shared parser's limits); `slopnet-unit` 85 hand-made netlink/DHCP cases including the DHCP client on a simulated clock, with UBSan traps; `slopnet-fuzz` 12,000 inputs per parser (24,000 checks; 6,562 netlink and 3,862 DHCP inputs rejected, no trap or timeout); the resolver's own suites `resolv-unit` (115 checks), `resolv-fuzz` (12,000 DNS replies, 4,367 malformed) and `resolv-host-test` (72 checks, as an ordinary user); QEMU `run-test-slopnet` 59 guest checks and `run-test-slopnet-dhcp` 28, each including 9 run as `sloptest` (uid 1000): DNS and `/etc/hosts` lookups, two TCP connections, and a refused `addr add`; the host side saw 6 and 4 TCP connections and 13 DNS queries over UDP and TCP; both PASS; 2026-12-05 after the fixes for #84–#88 (D-084): `slopnet-test` 150 checks (with the `resolv.conf` writer cases and the capability guard), `hostcaps-test` 164, `run-test-slopnet` 84 and `run-test-slopnet-dhcp` 47 guest checks (with the `resolv.conf` owner and umask checks), all PASS; 2026-12-06 after #95/#96 (D-086): `slopnet-unit` 94 checks PASS (9 new: the directory the writer syncs) and `slopnet-test`'s writer cases alone 16 PASS (2 new: a name without a directory; a failed directory sync is reported with the new file in place), the QEMU stub moved to `/run/stub/resolve` (not run locally; CI); 2026-12-17 issue #138 (D-187): `slopnet-test` 162 checks, `slopnet-unit` 94 checks and `slopnet-fuzz` 24,000 checks PASS, `run-test-slopnet-dhcp` PASS including stopping `dhcp` and restoring the configured nameserver, `run-test-slopnet` PASS, under KVM with kernel 7.3.7-zen1-1-zen | the network images need the booting kernel's modules (D-071); SIGKILL or a crash leaves DHCP lease state behind (D-187) | Stage 10 |
| slopcc | UNIT-TESTED (preprocessor, parser, semantic analysis, integer, pointer and floating-point code generation, the rest of the ABI, optimiser; assembler, linker and archiver) | `slopcc -E [-P] [-I] [-D] [-U] [-o]`: C17 translation phases 1-4 (trigraphs, splices, all pp-tokens, every directive, macros with `#`/`##`/variadics and hide sets, `#if` in intmax/uintmax with overflow checks, `#include` search and guard detection, `#line`, `_Pragma`), the predefined macros Slopinux's headers use, explicit limits and a 256 MiB arena, `-E` output that reads back as the same tokens (D-095); `slopcc --dump-tree`: the C17 parser (phases 5-7, declarations, declarators, typedef and tag scopes, statements, expressions, initializers, constants and string literals) and the GCC syntax the sources use, the thread features the sources use (`_Thread_local`, `_Atomic`, `__atomic_*`, file-scope `__asm__`, D-200), typed declarations, a syntax tree with resolved names, explicit limits (D-111, [docs/slopcc/README.md](slopcc/README.md) §5); `slopcc -fsyntax-only` and `--dump-types`: semantic analysis — expression types with explicit conversion nodes, exact 128-bit integer constant expressions, SysV/GCC struct, union, bit-field and enum layout, linkage, composite types, tentative definitions, flattened initializers, the constraints of C17 6.5-6.9, functions without a prototype as the C17 text reads and the owner-decided differences from GCC (D-113, docs/slopcc/README.md §9), the types of atomic objects, the `__atomic_*` builtins, the thread pointer and a trap (D-200); `slopcc -S` and `--dump-ir`: code generation for integer and pointer code (14d, D-140, docs/slopcc/README.md §10) — a three-address IR and x86-64 AT&T assembly for GNU `as`, static non-PIE, the SysV calling convention for scalars, bit-fields, structures in memory (`rep movsb`, no `memcpy`), every statement and static initializer, `.note.GNU-stack`, thread-local objects (local-exec) and reads and `=` of atomic integers (D-200); floating point (14e, D-143, docs/slopcc/README.md §13) — `float`/`double` in SSE2, `long double` on the x87, every operator and conversion, the SysV floating calling convention, floating static initializers, the floating builtins, floating constant expressions computed exactly (bit-identical to GCC), `__STDC_NO_COMPLEX__`; the rest of the ABI (14f, D-144, docs/slopcc/README.md §14) — variadic definitions and calls, structures and unions passed and returned by value (System V classification, the hidden result pointer), `__int128` everywhere with inline division and floating conversions, the integer builtins (`clz`, `ctz`, `bswap`, the overflow builtins, `memcpy`, `unreachable`, `va_*`) and the `__asm__` subset of the sources, the `__atomic_*` builtins, the thread pointer, a trap and `__asm__` outside a function (D-200); every real source compiles; `slopas` (14g, D-142, docs/slopcc/README.md §11): GNU `as` AT&T x86-64 subset, with thread-local storage and `lock`ed atomics, to ELF64 objects equal to GNU `as`'s, refusing the rest with `FILE:LINE`; `slopld` and `sloparc` (14h, D-141, docs/slopcc/README.md §12): static linking of the build's objects and archives (seven relocation types with overflow checks, thread-local storage with a `PT_TLS` segment, GNU ld's archive rule, weak and common symbols, `--wrap`, the audit's link map, three page-aligned segments) and deterministic `rcs` archives, everything outside the surveyed build refused by name; the slopcc build of sloplibc (14i, D-145, docs/slopcc/README.md §15): `start.o`, `libsloplibc.a` (default and debug allocator) and libc-test built by slopcc, slopas, sloparc and slopld alone in `build/slop/`, with a `PATH` of `mkdir` and those four only, every recorded command held to six fixed forms and every output reproduced byte for byte by a replay from a copy of the source directories alone (merged, PR #212: CI on `c71a9d34` passed libc-test of both slopcc builds on the host and in QEMU, `slopcc-libc-compare` and `slopcc-libc-repro`); `slopcc -c` running the `slopas` of slopcc's own directory (D-145 choice 2); every other C component and the components' C test programs in the same build, their host suites in the CI job `make slopcc-components-test` (14j, D-149, docs/slopcc/README.md §17, which names what GCC alone builds); trap-on-undefined-behaviour instrumentation (14k, D-150, docs/slopcc/README.md §16) — `UBSAN_FLAGS` accepted, every other sanitizer option refused, GCC's `-fsanitize=undefined` checks for C except `return`, `enum`, `object-size`, `vla-bound`, the `nonnull` attributes and `vptr` (reasons in §16), and `float-cast-overflow`, each failing check a `ud2`; the UBSan builds of sloplibc and every C component in the slopcc build, with their host and QEMU suites (D-150 choices 12-20; implemented, not yet accepted); the SPAM packages `slopcc-bootstrap` and `slopcc`, the second built from source by `spam build` inside Slopinux (14n, D-219, docs/slopcc/README.md §20); basic optimisation (14l, D-151, docs/slopcc/README.md §18) — `-O1`/`-O` (off by default; other levels refused, `--opt-passes` for single transformations): constant folding and propagation, dead-code elimination, register allocation (scalar locals promoted, linear scan over `%r8`–`%r10`, `%rbx`, `%r12`–`%r15`), volatile accesses and 14k's traps kept; atomic and thread-local accesses left as they are; the stage-2 compiler built with `-O1` executes 2.990 times fewer instructions on criterion 12.6's workload and its `.text` is 63.9% smaller (thresholds 2× and 25%: met) | structures aligned to more than 16 bytes by value, the overflow builtins with `__int128` operands, `__asm__` beyond the sources' subset (14f, D-144) — refused as not supported yet; linking through slopcc (`slopld` does it); 14m; a NaN with a payload (`__builtin_nan("1")`, not supported yet, 14e); in 14c: format strings at call sites, `aligned` on typedefs/functions/parameters and `packed`/`aligned` on enums and bit-fields (not supported yet); refused by design (strictness, D-095, docs/slopcc/README.md §5, §9): every pragma but `GCC diagnostic` push, pop and ignored (and `#pragma once`), universal character names and `$` in identifiers (in a `.S` file `$` before a name or number is accepted, D-214), wide/multi-character constants in `#if`, implicit `int`, `_Complex`, VLAs, `[*]`, the GCC laxities of docs/slopcc/README.md §9; not supported yet (no source uses them): `asm goto`, asm labels; `_Atomic(type)`, atomic pointers, operands on a file-scope `__asm__` and every other `__atomic_*` name are refused, and of `_Atomic` only reads, `=` and initialization of integers of at most 8 bytes are accepted (D-200); automatic objects aligned above 16 (14d, D-140) | ok 2026-12-12 (`make -j12 slopcc` in the x86-64 container, ELF audits of `slopcc`, `slopcc-ubsan`, `slopcc-pp-fuzz`, `slopcc-parse-fuzz`, `slopcc-sema-fuzz`; `slopld`, `slopld-ubsan`, `sloparc`, `sloparc-ubsan`, `slopld-fuzz`; the run-test programs built by slopcc pass the ELF audit); `slopas`, `slopas-ubsan` and `slopas-fuzz` 2026-12-19<br>ok 2026-12-13 on `745bfbd4` `make slopcc-libc` (first version of the check) and the QEMU boots of both slopcc builds; `make check` not past `slopas-diff` | local 2026-12-20 in the dev container after the merge of 14f with `main` (14a to 14e, 14g and 14h): `slopld-diff` 79 links, `slopld-test` 848 checks, `sloparc-test` 133 checks, `slopas-diff` 716 inputs the same as GNU `as`, `slopcc-diff` 392 runs, `slopcc-codegen-sources` 392 runs (all compiled), `slopcc-run-test` 31 programs, 490 checks, `slopcc-abi-matrix` 1,595 signatures, all PASS; `slopcc-libc-math` links and crashes under Rosetta like the plain GCC libc-test<br>local 2026-12-20 in the dev container after the merge of 14f with `main` (14a to 14e and 14g): `slopas-diff` 687 inputs the same as GNU `as`, `slopas-test` 6,612 checks, `slopcc-test` 422 checks, `slopcc-sema` 377 runs, `slopcc-sema-test` 852 checks, `slopcc-codegen-test` 583 checks, `slopcc-codegen-sources` 377 runs (all compiled), `slopcc-run-test` 31 programs, 490 checks, `slopcc-abi-matrix` 1,595 signatures, `slopcc-float-consts`, all PASS; `slopcc-libc-math` links and crashes under Rosetta like the plain GCC libc-test<br>local 2026-12-20 in the dev container after the merge of 14g with `main` (14a to 14e): `slopas-test` 6,612 checks, `slopas-diff` 670 inputs the same as GNU `as`, `slopas-fuzz` 10,000 programs and 12,000 inputs, `slopcc-test` 422 checks, `slopcc-sema` 373 runs, `slopcc-codegen-test` 561 checks, `slopcc-codegen-sources` 373 runs (102 compiled, 271 refused by reason, 0 failed), `slopcc-run-test` 22 programs, 352 checks, `slopcc-float-consts`, `slopcc-codegen-fuzz`, all PASS<br>local 2026-12-19 in the dev container on the 14j branch: the suites of its dated entry at the top<br>local 2026-12-19 in the dev container on the 14i branch with the thread library: the suites of the dated entry at the top, all PASS<br>local 2026-12-19 in the dev container on the 14f branch with the thread features (D-200): `slopcc-run-test` 30 programs (475 checks), `slopcc-codegen-test` 369 checks, `slopcc-abi-matrix` 795 signatures, `slopcc-codegen-sources` 362 runs (all compiled), `slopcc-sema-test` 804 checks, `slopcc-codegen-fuzz` 1,500 programs (seed 21), all PASS<br>CI 2026-12-13 on 14k's `195c207e` (run 49100100593): all three jobs passed, `slopcc-ubsan-test` (4,103 checks), `slopcc-ubsan-libc`, the four UBSan QEMU suites of the slopcc build under KVM far inside their deadlines<br>CI 2026-12-13 on 14j's `96bae894` (run 49096622584): all three jobs passed, `slopcc-libc-compare` and `slopcc-libc-repro` with every component, the seven slopcc QEMU suites in `make run-tests`<br>CI 2026-12-13 on `c71a9d34` (run 49093300899): all three jobs passed, `slopas-diff`, `libc-test: PASS (slopcc, slopcc-debug)`, `slopcc-libc-compare` (104 objects), `slopcc-libc-compare-test` (13), `slopcc-libc-repro` among them<br>local 2026-12-13 on the 14i branch after the maintainer's review of `c71a9d34`: `slopcc-libc-compare-test` 16, `slopcc-libc-compare` PASS (160 named objects compared, no new allowance), `slopcc-build-check-test` 52, `slopcc-libc` PASS (296 files hashed and copied), `decisions-check` PASS<br>local 2026-12-13 on the 14i branch with D-145 A and B merged, from a clean build: `slopas-diff` PASS (626 of 626), `slopas-fuzz`, `slopld-diff` (after the stamp-rule fix), `slopld-test`, `sloparc-test`, `slopld-fuzz`, `slopcc-libc`, `slopcc-libc-compare`, `slopcc-build-check-test` 48, `slopcc-libc-compare-test` 13 PASS; `slopcc-libc-test` under `qemu-x86_64` the same as the GCC builds<br>local 2026-12-13 in the dev container on the 14i branch after its review round and the 14f merge: `slopcc-build-check-test` 36 cases (48 since the `--wrap` form), `slopcc-libc` PASS (320 commands, 214 files replayed), `slopcc-libc-repro` PASS, `slopcc-libc-compare-test` 13 cases, `slopcc-libc-compare` PASS (104 objects), libc-test of both slopcc builds under `qemu-x86_64` identical to the GCC builds (the same 7 qemu-user failures); after merging 14g and 14h `slopas-test` 6,004, `slopas-fuzz`, `slopld-test` 621, `sloparc-test` 133, `slopld-diff` 76 links, `slopld-fuzz` 12,000 PASS, `slopas-diff` then FAIL on 2 of 626 inputs (D-145 A, B, since decided)<br>local 2026-12-13 in the dev container on the 14f branch after the review round: `slopcc-run-test` 25 programs (392 checks; also under `qemu-x86_64`), `slopcc-codegen-test` 261 checks, `slopcc-sema-test` 688, `slopcc-abi-matrix` 795 signatures (1,590 calls, 4 builds; also under `qemu-x86_64`), `slopcc-codegen-sources` 320 runs (all compiled), `slopcc-codegen-fuzz` 10,000 programs (seed 14), all PASS<br>local 2026-12-13 in the dev container on the 14h branch after merging the 14c branch with `main` (`b9f53971`): `slopld-test` 621 checks (3 counted SKIPs), `slopld-diff` 73 links, `sloparc-test` 133 checks, `slopld-fuzz` 12,000 inputs, `slopcc-parse` and `slopcc-sema` 320 runs of 283 sources, `decisions-check`, all PASS<br>local 2026-12-13 in the dev container on the 14f branch after merging the 14e branch (`c3b0099d`): `slopcc-run-test` 25 programs (392 checks), `slopcc-codegen-test` 243 checks, `slopcc-abi-matrix` 763 signatures (1,526 calls, 4 builds), `slopcc-codegen-fuzz` 2,000 programs (seed 14), `slopcc-codegen-sources` 320 runs (320 compiled, 0 refused, 0 failed), `slopcc-float-consts` 100 units, `slopcc-test` 340, `slopcc-parse-test` 400, `slopcc-sema-test` 684, all PASS; `slopcc-libc-math` fails under Rosetta like the plain GCC libc-test, its three builds identical under `qemu-x86_64`<br>local 2026-12-13 in the dev container on the 14e branch after its second round and the merge of the 14d branch with `main` (`265eadb1`): `slopcc-float-consts` 100 units (about 112,000 values), `slopcc-run-test` 20 programs (316 checks), `slopcc-codegen-test` 329 checks, `slopcc-codegen-fuzz` 10,000 programs (seed 14; the 2 listed Rosetta-only `-O2` disagreements) and 2,000 (seed 7), `slopcc-codegen-sources` 316 runs (92 compiled, 224 refused, 0 failed), `slopcc-test` 340, `slopcc-parse-test` 400, `slopcc-sema-test` 684, `slopcc-sema` 316 runs, `slopcc-sema-diff`, `slopcc-sema-fuzz` 12,000 inputs with a GCC check of 2,000, all PASS; local 2026-12-12 in the dev container on the 14d branch after the merge of the final 14c branch: `slopcc-run-test` 16 programs (247 checks), `slopcc-codegen-test` 405 checks, `slopcc-codegen-fuzz` 10,000 programs (and earlier 50,000 with seed 15), `slopcc-codegen-sources` 314 runs (89 compiled, 225 refused by reason, 0 failed), `slopcc-test` 340, `slopcc-parse-test` 400, `slopcc-sema-test` 672 checks, all PASS (at `0db4e199`, after the merge with `main` through 14c; `analyze.sh` over slopcc PASS at `3f436aa5`)<br>local 2026-12-13 in the dev container on the 14c branch after merging the 14b branch with `main` (`82e46a97`): `slopcc-test` 340 checks, `slopcc-parse-test` 400 checks, `slopcc-parse` 305 runs (60,907 types checked by GCC), `slopcc-sema-test` 672 checks, `slopcc-sema` 305 runs (6,409 items checked by GCC, 194 wrong and 29 valid programs), `slopcc-sema-diff`, `slopcc-sema-fuzz` 12,000 inputs, all PASS<br>local 2026-12-13 in the `slopinux-dev:latest` container on the 14b branch after merging `main` through the 14a branch: `slopcc-test` 340 checks, `slopcc-diff` 286 runs, `slopcc-fuzz` 12,000 inputs, `slopcc-parse-test` 400 checks, `slopcc-parse` 290 runs (50,715 types checked by GCC), `slopcc-parse-fuzz` 12,000 inputs, all PASS<br>local 2026-12-12 in the `slopinux-dev:latest` container on the 14b branch after its `for` static-assertion fix and the second merge of the updated 14a branch: `slopcc-test` 340 checks, `slopcc-diff` 272 runs, `slopcc-fuzz` 12,000 inputs, `slopcc-parse-test` 398 checks, `slopcc-parse` 276 runs (48,620 types checked by GCC), `slopcc-parse-fuzz` 12,000 inputs, all PASS; local 2026-12-12 in the dev container on the 14c branch after its third review round and the merge of the final 14b branch (`738e4bd0`): `slopcc-test` 340 checks, `slopcc-diff` 287 runs, `slopcc-fuzz` 12,000 inputs, `slopcc-parse-test` 398 checks, `slopcc-parse` 291 runs (58,769 types checked by GCC), `slopcc-parse-fuzz` 12,000 inputs, `slopcc-sema-test` 658 checks, `slopcc-sema` 291 runs (6,139 items checked by GCC, 190 wrong and 29 valid programs), `slopcc-sema-diff`, `slopcc-sema-fuzz` 12,000 inputs with a GCC check of 2,000, all PASS; local 2026-12-12 in the dev container on the 14c branch after the merge of the earlier 14b head and the `for` static-assertion and floating-range fixes: `slopcc-test` 330 checks, `slopcc-diff` 287 runs, `slopcc-fuzz` 12,000 inputs, `slopcc-parse-test` 398 checks, `slopcc-parse` 291 runs (58,728 types checked by GCC), `slopcc-parse-fuzz` 12,000 inputs, `slopcc-sema-test` 618 checks, `slopcc-sema` 291 runs (6,138 items checked by GCC, 183 wrong and 25 valid programs), `slopcc-sema-diff`, `slopcc-sema-fuzz` 12,000 inputs with a GCC check of 2,000, all PASS; local 2026-12-12 in the dev container after 14c's second review round: `slopcc-sema-test` 590 checks, `slopcc-sema` 281 runs (5,964 items checked by GCC, 178 wrong and 22 valid programs), `slopcc-sema-diff`, `slopcc-sema-fuzz` 12,000 inputs with a GCC check of 2,000, `slopcc-parse-fuzz` 12,000 inputs, all PASS; local 2026-12-07 in the dev container after the owner's answers: `slopcc-test` 306 checks, `slopcc-diff` 266 runs identical to `gcc -E`, `slopcc-fuzz` 12,000 inputs, `slopcc-parse-test` 388 checks, `slopcc-parse` 270 runs (55,628 types checked by GCC), `slopcc-parse-fuzz` 12,000 inputs, `slopcc-sema-test` 546 checks, `slopcc-sema` 270 runs (5,718 items checked by GCC), `slopcc-sema-diff`, `slopcc-sema-fuzz` 12,000 inputs with a GCC check of 2,000, all PASS; CI passed at `a5b3b91` | choices of the 2026-12-12 review rounds await the owners (docs/slopcc/README.md §8), among them the 43 of 14h (D-141; 13 added in its fix round, 7 with thread-local storage, 1 after the maintainer's review): `\?` in `-E` literals where a splice leaves a trigraph (spelled unlike `gcc -E`), a `##` result `__VA_ARGS__` refused and `__VA_ARGS__` in `#error` text not diagnosed (D-095), a `for` static assertion kept as `N_STATIC_ASSERT` (D-111), a conditional operator in an address constant refused (`static int *p = 1 ? a : 0;`, GCC accepts), and whether `_Generic(1, int: (void *)0)` is a null pointer constant (slopcc: no, GCC: yes) (D-113); the 25 choices of 14d (D-140); the choices of 14e (D-143), among them the owners' open point that floating constants out of range (`1e400`, `1e39f`) are accepted as infinities; the 41 choices of 14g (D-142); the 28 choices of 14f (D-144, eight added in the review round, six for the thread features); the choices of 14i (D-145; six added or rewritten after its review; choice 2 decided by the owners on 2026-12-19, seven details of `slopcc -c` open); its questions A and B were decided by the owners on 2026-12-13; the choices of 14j and its open questions (D-149); the choices of 14k (D-150); the choices of 14l (D-151); the choices of 14m (D-152); the 13 choices of 14n (D-219) | 14m's acceptance (stage 2 passing every slopcc test) and 14n's; a key holder publishes 14n's packages (docs/spam/LIVE-REPO.md) |
| slopuser | SYSTEM-TESTED | `slopuser` add/del users and groups, lock/unlock, PBKDF2 password set (prompted and hashed before the lock), `check` (every problem as `FILE:LINE: REASON`, D-077) and `repair`; every new file validated with the readers' parser before it is published (D-077); atomic `fsync`+rename writes under `flock` with a 10 s waiter limit and deferred termination signals; multi-file edits committed through an intent record and finished by the next locked edit, stale temporary files removed (D-083); successful `slopuser passwd` resets the target `/etc/.slopuser.attempts` record and malformed attempt state refuses the change (D-194); duplicate UID/GID and primary-group protections; passwords and hashes wiped (D-082); test binary with `--root` and fault hooks that the audit of the installed binary rejects (D-083) | a real disk-full run | ok 2026-12-05 (ELF audits) | `slopuser-test` host suite in the regular and UBSan-trap test builds: users, groups, password hash, lock/unlock, duplicate names/UIDs/GIDs and a second uid/gid 0, root/primary-gid/group-gid-0 deletion refusal, held-`flock` contention, modes, read-only `/etc`, exact 4 KiB line and rejection above it, injected-`ENOSPC` add and delete that change nothing, `add`/`del` killed at every staging and rename step, a failed directory fsync before and after the commit point, lock wait limit, missing-user `passwd`/lock/unlock, attempt-record reset and malformed-state refusal, exact production non-root diagnostic and the usage text's exit status 143; `libc-test` also covers the 4 KiB parser boundary and 256/257-group lists; the Stage 6 #9 boot-1 root session creates bob (uid 1001) and sets his password on ext4; reports in `build/reports/` | a home directory created by an `add` killed before its commit stays; a committed change interrupted by a kill or a failed fsync stays pending (consistent, `check` exits 1) until the next locked edit (D-083); `ENOSPC` and fsync failures are injected, not a full or failing disk; test build only for `--root` | Stage 7 for the real disk-full case |
| getty/login | SYSTEM-TESTED (RAM initramfs and ext4 root) | `getty` prompt on `ttyS0` and, in the VGA image, on `tty1` (D-124), complete terminal baseline reset before every prompt (`reset_terminal`, `TCOON` and IXON-off `TCSANOW` under N_TTY before `TCSAFLUSH`, D-195), `login` strict PBKDF2 verification with constant-time compare, unknown/locked/malformed failures with dummy work and a two-second delay, expired/inactive refusal after a correct password via the shared rule (D-170), root-only `login` journal records, fresh `HOME`/`SHELL`/`USER`/`LOGNAME`/`PATH`/`TERM`/`PWD` (`PATH` = `~/.local/bin`, the system SPAM profile's bin, `/bin`; D-093), `setgroups`/`setgid`/`setuid`, home chdir, controlling-terminal shell exec, getty restart after logout (D-048); the ext4 root image boots the same getty/login and requires credentials before any shell | successful-session journal records, the rest of the password-aging policy (#116), independent review | ok 2026-12-05 (ELF audits; getty and login re-audited 2026-12-17) | `slopuser-auth-test` 158 checks (including the D-194 attempt policy, Ctrl-S with and without N_NULL, CR and CRLF regressions, 13 aging-rule boundary cases and the 14 login `PATH` checks, D-093); `run-test-login-termios` 37 QEMU checks (2026-12-19, issue #135: Ctrl-S, Ctrl-C at `Password:`, ECHO, `no-icrnl`, `verase-a`, `iuclc`, `tcooff`, complete baseline after all fields changed, `no-cread`, clean poweroff; before the fix 11 of 19 failed); `run-test-login` 74 QEMU checks including the D-194 console exemption (2026-12-17, 2026-12-16, 2026-12-05: unknown/wrong/locked, timing, no echo, environment, passwd-backed `id`/`whoami`, `pwd`, `/dev/ttyS0`, setuid `passwd`, password change, logout, root login, `sloplog -u login`, clean poweroff), and `run-test-login-ubsan` repeats them with the UBSan login/passwd/shell (2026-12-17 PASS 51; it booted the normal image until 2026-12-06, D-056 correction; first run of the UBSan image with this branch's tools: see the top of this file); `run-test-stage6-system` 46 checks on ext4: login prompt before any shell, a typed command is refused, bob (created in boot 1) and alice both log in, `id`/`whoami`, and root-only journal queries after reboot; `run-test-vga` 11 checks on the dual-console image (2026-12-10): serial root login, VGA tty1 prompt in `/dev/vcs1`, alice login and command on tty1 through QMP keys, screenshot, clean poweroff (D-123/D-124) | test accounts/salts are public test data; no `su`, PAM or session accounting; a Ctrl-S blocking the previous session from exiting or a leftover tty descriptor (#117) is outside this reset | Stage 7; independent review |
| passwd | SYSTEM-TESTED (RAM initramfs and ext4 root) | only setuid-root binary, mode 4755; real-uid target selection, old-password re-authentication for non-root, root any-account changes, locked refusal, expired/inactive refusal after old-password verification (D-170), safe `/etc`/passwd/shadow metadata checks, whole-database validation, `flock`, random-suffix temp with checked `fchown`/`fchmod`, `fsync`+rename+directory `fsync`, privilege drop and ID verification after a successful write, no external commands (D-048, D-057); every password read before the lock, account and stored hash re-checked under it, 10 s waiter limit, two-second delay after a wrong old password (friction, not the limit), shared per-account failure policy with cooldown reset on successful authentication/password change and 15-minute expiry (D-194), stale temporary files removed by the next edit, passwords and hashes wiped (D-082, D-083); installed 4755 in the Stage 6 #9 ext4 image | root can still stop a transaction (D-196); no password-quality/length policy | ok 2026-12-05 (ELF audit) | `passwd-test` scratch-root suite (regular and UBSan-trap test builds): setuid refusal, wrong/correct old password, cross-user refusal, root change, locked account, expired/inactive accounts (wrong old password stays authentication failure with no state leak, correct old password refused with the exact reason and unchanged hash/mode/no temporary file, root can still reset), symlink/hard-link/writable/unreadable/corrupt shadow, mode 0600/no temp file, injected `setgroups`/`setgid`/`setuid` failures, no lock while prompting, lock wait limit, stored hash re-checked under the lock, the 2 s delay, blocked changed-hash and attempt-reset diagnostics, six parallel wrong attempts bounded to one recorded failure after count 4, cooldown bypass refusal, 30/60 s expiry, 15-minute reset, success/root reset, and symlink/malformed/mode/hard-link/oversize/lock/root-state tampering; `run-test-login` and `run-test-login-ubsan` exercise the real 4755 path and password change and assert root:root 0600 shadow afterwards (`run-test-login-ubsan` booted the normal image until 2026-12-06, D-056 correction); `run-test-stage6-system` has bob change his own password on ext4 and asserts the same | test build relaxes the root-owner checks for its scratch files (D-051 integration note); production successful drop is checked by `auth_check_privileges`; closed fds 0–2 are filled with `/dev/null` first (D-059); attributed partial independent review D-059; a full review is required before calling it production-ready (D-048) | Stage 7 for the residuals |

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
| `tcgetattr` `tcsetattr` `tcflow` `tcgetpgrp` `tcsetpgrp` (`termios.h`, kernel `struct termios`) | implemented (D-030, D-195) | `libc-test-process.c`: ENOTTY on a pipe and EBADF on the host and in QEMU; `tcflow` ENOTTY on a pipe, EBADF on fd -1 and EINVAL for an unknown action; on a host pseudo-terminal as the controlling terminal of a new session (host-only: the QEMU test image has no devpts): attributes read, changed with TCSANOW, restored with TCSADRAIN/TCSAFLUSH, `TCOOFF`/`TCOON`, EINVAL for a bad action, foreground group handed to another group and taken back with SIGTTOU blocked, EPERM for a group in another session; layout checked by `_Static_assert`; `login-termios-test.py` checks `TCOON` restarting stopped serial output in QEMU |
| `sigaction` `sigaltstack` `raise` | native subset (D-165) | `libc-test-signal.c`, `libc-test-thread.c`: dispositions, masks, EINTR/restart, handler return, fault address, alternate stack and worker bounds |
| Unix I/O, paths, lookup (D-166) | integration-tested | `libc-test-file.c`, `libc-test-process.c`, `libc-test-inet.c`, `tests/rust/abi.rs`: partial transfers, 64-bit offsets, PATH exec, realpath, address lists and ABI |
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
| `malloc` `calloc` `realloc` `free` | implemented (D-121: segregated free lists, boundary tags) | `libc-test` (split adjacency, odd-size alignment, forced move, shrink, zeroing, realloc preservation, coalescing, calloc overflow including a wrapping product, near-SIZE_MAX/PTRDIFF_MAX ENOMEM, limited-brk ENOMEM), host and QEMU; the low-RLIMIT_AS case is host-only; `malloc-test-run` (D-121): no single call examines more than 64 headers (checked after every call; measured at most 20 in eleven workloads including four adversarial ones, 9 in the Rust test, 31 in the differential traces; D-013 needed up to 65,000 per call on average, the first round up to 16,006 in one call), heaps within 5/4, 3/2 or 2 times D-013's on the same traces, Rust metadata entries up to 131,072, 21 misuse and corruption probes with fixed outcomes plus 25 characterisation probes in the default and UBSan builds, a fitting free last block hidden behind eight smaller free blocks of its class reused without heap growth (break unrestricted and pinned, all four builds), differential traces of about 1.58 million calls against a model in all four builds with and without a heap limit; `malloc-debug-run` adds writes to the first and last byte of a freed payload |
| UBSan trap build (`libsloplibc-ubsan.a`, `libsloplibc-ubsan-debug.a`, D-017) | implemented | `libc-test-ubsan` passes every `libc-test` script mode on the host and `make run-test-libc-ubsan` in QEMU (761 trap sites, none hit); `libc-test-ubsan-debug` and `malloc-debug-ubsan` run the suite and the allocator corruption probes against the UBSan debug allocator (host); `ubsan-trap`: signed overflow, shift, integer division by zero, out-of-bounds index, misaligned load, null read, float-to-int overflow, `__builtin_unreachable` and an overflow inside sloplibc's `abs` each end with status 132; both libraries contain traps, every UBSan binary links a UBSan library, no sanitizer runtime symbols (mutation-checked) |
| allocator debug mode (`-DSLOP_MALLOC_DEBUG=1`) | implemented | `malloc-debug`: guard-canary overwrite (including alignment slack), double free, write-after-free and realloc-after-free each abort with status 134 and a diagnostic; normal allocation passes; `libc-test-debug` runs the full suite against this allocator |
| `strlen` `strcpy` `strncpy` `strcat` | implemented | `libc-test-string.c` (empty and 1000-byte strings, embedded NUL, guard bytes after each destination, `strncpy` NUL padding, no terminator at count, truncation, count 0, no read past the source NUL), host and QEMU |
| `strcmp` `strncmp` | implemented | `libc-test-string.c` (equal, ordering both ways, prefixes, unsigned-char comparison of high bytes, bytes after NUL ignored, `strncmp` count 0 and count limit), host and QEMU |
| `strchr` `strstr` | implemented | `libc-test-string.c` (first/middle/last match, absent, `strchr` finds the NUL, int-to-char conversion, high bytes; `strstr` empty needle and haystack, needle past the end, retry after a partial match), host and QEMU |
| `strtok` | implemented (one stream per thread, D-159) | `libc-test-string.c` (initial NULL state, empty fields, leading/trailing and multi-byte delimiter sets, only delimiters, empty string, no delimiter, empty set, set changed between calls, NULL after the end), `libc-test-time.c` (worker isolation), host and QEMU |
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
| `getenv` `setenv` `unsetenv` | synchronized (D-160) | `libc-test-env.c`: retained lookup across worker writes and exit, fork in QEMU, whole-name matching, overwrite flag, empty and `=` values, growth to 200 variables, 1000 replacements under the debug allocator, an assigned `environ` with duplicates, EINVAL cases, ENOMEM (limited run), host and QEMU |
| `exit` `atexit` (32 handlers) | synchronized (D-163) | host modes: reverse order, registration during exit, parallel registration, TLS before handlers, 33rd registration rejected, stdio flush, return from `main` |
| pthread lifecycle and TLS destructors | integration-tested (D-163/164) | `libc-test-pthread.c`, `libc-test-thread.c`, `libc-test-keys.c`, `tests/rust/abi.rs`: host and KVM, including explicit exit, join race, detached reclamation and Rust `Drop` |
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

- [x] 1. Static x86_64 slopsh passes the ELF audit; `repro-check` compares byte-identical builds.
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
  `login`, slopsh and `sloplogd` PASS 2026-12-05 (D-056). The UBSan binaries are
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
  passed all 11 suites: slophello, libc, libc UBSan, five slopinit images, the slopsh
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
    slophello, libc, libc UBSan, the five slopinit images, the slopsh console (49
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
    (slophello, libc, libc UBSan, the five slopinit images, the slopsh console 49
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

## PR commit attribution (2026-12-21)

- D-226 adds a PR-only check for the model credits required by AGENTS.md §6.
  The range excludes the target branch and GitHub's synthetic merge.
  Run `make attribution-test` or check a range with
  `python3 scripts/check-attribution.py origin/main HEAD` in a full checkout.
- Local tests passed for valid credits, bad addresses, conflicting identities,
  malformed trailers, side branches, merges and invalid revisions. A retrospective
  run on #441 found the expected eight address mismatches and one missing credit
  in 95 commits. Existing commits remain unchanged.
- 2026-12-22 (Claude Opus 5.6): after the review of #442 and a merge of main at
  439f6645, commits already on `origin/main` are excluded, an uncredited merge
  passes only when it equals Git's automatic merge, and a `---` line in a message
  no longer hides the trailers. The six new tests fail with the previous script.
  `make attribution-test` (10 tests), `decisions-check`, `decisions-check-test`
  and the check of this PR's own commits against `origin/main` passed. The CI
  job, `make check` and `make run-tests` were not run.

## Rust host CI follow-up (2026-12-15)

- From #231: the P-256 branch audit now includes sloplibc's `errno.o`.
  The D-155 accessor has no conditional branches; it is checked, not exempted.
- From #229: `check-env` accepts matching Clippy without build metadata
  (26 tools, 14 version cases passed). The SPAM expiry test distinguishes
  HTTP 404 from port 40469; the original CI diagnostic now passes and a
  diagnostic with an added HTTP 404 still fails.

## Known issues

- **`make check` takes 83 minutes on the 14l branch (CI, `6857a2b1`, 2026-12-13):**
  11:28:18 to 12:51:49 UTC (the root job 62 minutes), against 43 minutes on 14i and 14j
  and 62 on 14k. 14l adds two stage-2 builds, eleven slopcc suites again with `-O1`, a
  10,000-program fuzz and 236 counted runs under `qemu-x86_64`. Which of these belong in
  `make check` is for the owners (D-151 choice 13); nothing was moved. The exact
  instruction counts depend on CI's rolling `qemu-user` (the gain check enforces the
  thresholds).
- **`passwd-test` on the slopcc build: a check with little room (2026-12-20, not
  observed).** It requires a wrong password to take at least 1.4 s longer than a right one
  (`passwd`'s 2 s delay), so two password hashes may differ by 0.6 s; with slopcc's code
  one hash takes 4.7 to 13.6 s on CI's runners and up to 81 s in the D-070 VM. No run has
  failed on it; the test is unchanged (D-149 question C).

- **The slopcc-built debug libc-test is slower (14i, D-145 O2):** under `qemu-x86_64`
  one run took 71.9 s before 14f's review round and 33.2 s after it (GCC `-O0` 14.4 s,
  GCC 6.6 s): the debug allocator's poison check copied each word with a `rep movsb`
  until D-144 choice 15. CI booted it in QEMU in 34 s of the 60 s limit before that
  change, in 9 s on `c71a9d34` and in 12 to 30 s since the thread library. The host runs
  need up to 667 s in the D-070 test VM; their limit is 2,670 s per run since 2026-12-20
  (D-145), so a hang there is reported late.
- **Intermittent `getcwd` failures under `qemu-x86_64` in the dev container (D-145
  O3):** three `getcwd` checks of libc-test failed in 2 of 9 local debug-allocator runs
  (one slopcc, one GCC `-O0`) and passed on rerun.
- **Three slopsh tests fail on the slopcc build and are left out of its suites (14j,
  D-149 open question A):** `test_deep_recursion_through_nested_bodies`,
  `test_eval_and_dot_nesting_with_a_small_stack` and
  `test_nesting_limits_with_a_small_stack` overflow a 1 MiB stack, because slopcc gives
  every value its own frame slot. Since 14l they run, and pass, on the `-O1` build (owners'
  decision, 2026-12-19, D-151 choice 28).
- **The branch audit of slopcc's slopcrypto does not see conditions (14j, D-149 choice
  4):** it compares the number and the kind of the jumps. slopcc compiles a 128-bit shift
  into branches on the count, so a shift by a secret count, which no source has today,
  would branch on the secret, and the audit would not notice where a listed shift by a
  constant changed into one. Review the listed functions when slopcrypto or slopcc's code
  generation changes.
- **slopcc 14k, `getcwd` under emulation (local only):** on the Docker Desktop bind mount
  `slopcc-ubsan-libc` under `qemu-x86_64` now and then fails `getcwd` with ENOENT (the
  "getcwd with a short buffer sets ERANGE" failure seen once) and four `access` checks; none
  of this happens on container-local storage or on CI. Its time limits are the build's own
  since 2026-12-20.

- **PID 1 allocates (D-121, owner rule of 2026-12-07):** code running as PID 1 must not
  allocate, because the allocator ends the process on detected heap corruption, but
  slopinit does: `logfwd.c` mallocs and frees each journal record it forwards,
  `main.c` calls `setenv` for the default environment, and unit loading calls
  `opendir`, `slop_config_parse_file`, `getpwnam` and `getgrnam`, which allocate in
  sloplibc. Until this is removed, a detected heap corruption in PID 1 ends PID 1 and
  the kernel panics. The owners' answers (relayed by the project member who forwards
  the owners' decisions, 2026-12-11): until then, PID 1 "ends like every other process
  (the system stops)", which is what is built; making slopinit allocation-free: "Do it
  now", as a separate pull request in `slopinit`. **That work has not been started.**
  No build-time check yet (it would fail); see *Next tasks*.
- **Allocator residual (D-121):** an overflow that rewrites consistent headers and
  boundary records (216 bytes in the probe), or a write after free by an attacker who
  knows heap addresses and controls two blocks, can still obtain an overlapping block
  inside the arena; never outside it.
- Build sandbox tests in CI containers (D-112): Docker's default seccomp profile refuses
  `unshare` (even `unshare(0)`) and `clone` with namespace flags with EPERM. On such a
  host `libc-test` skips its three `unshare` checks with a named SKIP (only when
  `unshare(0)` returns EPERM, which the kernel itself never does), and
  `spam-sandbox-run` reports its real sandbox runs as SKIP (`UserNamespaces`). Both
  run fully in the QEMU suites (`run-test-libc`, `run-test-libc-ubsan`,
  `run-test-spam-sandbox`) and in the test VM. Under Rosetta (local only) `close_range`
  returns ENOSYS, so the libc `close_range` checks cannot pass there; CI runs natively.
- Build sandbox residuals (D-112): a Unix socket file inside a declared input can be
  connected to; no disk quota for the build area or the output file; no cgroup
  namespace (the host cgroup path is visible); `/proc/1/cmdline` shows the caller's
  command line; the session keyring is inherited; supplementary groups stay; no
  total memory bound without cgroups; `/proc/self/uid_map` and `gid_map` show which
  real IDs the build ID 7000 stands for. The build area is untrusted after a run (the
  script can leave set-ID files of the user there); by the owner's answer `spam build`
  will use a fresh private area and copy out only declared outputs.
  The overlap check is untested on btrfs, does not see one tree reached through two
  separate FUSE or network mounts, and refuses overlayfs. A caller must not reap
  children it did not create while `run` runs.
- HTTPS repositories (D-120): the owners answered A–K on 2026-12-11 (built); the
  agent's choices for those answers await the owners (L–S): `repo set-ca` makes no
  connection, keeps the last update's result, refuses a repository that is not
  `https://` as `invalid` and replaces identical bytes; `install --json`'s field is
  `tls_warnings` with one string per warning; a refused certificate outranks every
  network failure that is no certificate refusal; a complete TLS response waiting
  for close_notify is finished at the job's deadline; a server refused for a file is
  asked once more in SPAM's separate runs for that file (D-120 S). The QEMU suite's deadline and the host suite have TCG/Rosetta
  measurements only from the Mac. The HTTPS suites' server side is Python's `ssl`
  (OpenSSL) on the test host, never in an image.
- HTTPS in the download library (D-119): the owners answered the open questions on
  2026-12-07 (a refused certificate now fails that mirror only; the rest as built)
  and D-119's three later points on 2026-12-11 (144.a and 146.a confirmed, 145.b
  built); the wording per alert and the agent's choices of fix round 3 (D-119) still
  await them. Before that,
  each was implemented conservatively (a refused certificate stopped the job; mixed http/https
  mirror lists refused; https → http redirects refused; no anchors: refused; a TLS
  failure after a complete response fails; no connection reuse or resumption). Since
  part 6 (D-120) it serves `https://` repositories: `repo add`, `repo update`/`update`,
  `install NAME`, `upgrade`, `import` and `spam build`'s build dependencies (D-139);
  `spam build` refuses `https://` sources (D-133). The loopback suite's certificate
  cases use OpenSSL as the server; OpenSSL will not send a leaf whose own signature
  uses SHA-1 to this client (it does not list SHA-1 in signature_algorithms_cert), so
  SHA-1 is tested on an intermediate. Every request is a new connection with a full
  handshake.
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
- SPAM HTTP repositories (D-118): `https://` repositories exist since D-120 (`repo add
  … --ca FILE`, line below); an interrupted download restarts
  on the next run; while the main URL is down every update of that repository
  fails, whatever its mirrors (owners' answer 170.b); the per-attempt time limits
  are settings in the configuration files since D-132 (`stage8-12d-config`; the
  per-file limit follows them, a question for the owners); progress draws one
  updating line, not one per download (no multi-line cursor movement in Slopinux yet); an install's archives
  briefly exist twice in memory (bounded by 128 MiB per install).
- SPAM repositories (D-114): `https://` repositories need `repo add … --ca FILE`
  (D-120); superseded trusted-state files are deleted after each successful update
  (D-114 round 2); retained states of removed repositories stay until resumed,
  forgotten or dropped (D-114, answers 164 and 166.b); cached archives stay until `spam cache clean`
  (D-138); a repository whose last update
  failed is unavailable until an update succeeds, and a bad cached archive is
  refused until it is removed (`spam cache clean` removes the cached archives; both
  open questions of D-114); at most 16 repositories per scope, 512 candidates and
  128 MiB of archives per install. `run-test-spam-unit` took 141 s under TCG on the
  busy Mac (2026-12-07) against its 180 s `SPAM_UNIT_TIMEOUT`; by D-081's rule that
  run would ask for 570 s. The cases #9 part 2 adds take under a second of it
  (`spam-unit` 40 s under Rosetta before and after); not changed here, to be
  re-derived from a quieter or CI TCG run (148 s on 2026-12-07 after review round 1).
- SPAM publishing (D-116): the owners answered the thirteen questions on
  2026-12-07 (the remove-package command's meaning was answered on 2026-12-11 and
  is built on `stage8-9d-repo-unpublish`, D-130, whose fifteen agent's choices and
  four open questions await the owners; lost keys can now be replaced); they answered the three questions from
  review round 2 and the one from review round 4 (a), as built (149.a–151.a, 194.a,
  relayed by the project member who forwards the owners' decisions, 2026-12-11): a lost-key rotation needs no extra option, an expired pending release
  is given up and made again, a repository damaged by the old plan-edit flaw is
  created again, and an expired release whose publication had started is put in
  place and renewed; whether giving one up should also remove the versioned files
  it wrote is still the agent's choice (removed by hand, D-116); a
  lost-key rotation gives a client that updates between the new `repository.json`
  and the new root file one signature error; a `repository.json`
  replaced by an older, validly signed one with no newer versioned files is not
  noticed by the publisher (clients refuse it as a rollback); key bytes are wiped
  where the program holds them, not in compiler-made copies; `run-test-spam-publish`
  has TCG measurements only from the Mac (14–23 s, deadline 120 s).
- A damaged repository state can only be repaired by remove and add, which starts
  fresh and forgets its rollback protection (D-114 answer C); so does `repo remove
  --forget` (D-114 round 4).
- SPAM profiles (D-093): retired profile directories (`profiles/.removed-NAME-HEX/`)
  and staging directories left by an interrupted `profile create`
  (`profiles/.create-HEX/`) are never cleaned up: item 12 adds no cleanup for them
  (`doctor` notes a `.create-` directory and deletes nothing, D-136); they keep
  their data on disk. `profile list` (and anything else that lists a state
  directory) fails above 32,768 directory entries (`fs::Fd::children` limit).
- SPAM's metadata cost under the old allocator: D-013's first fit over all blocks made
  every allocation O(live blocks), so a targets document of 1,024 entries parsed in
  8.5 s and one of 2,048 in 38 s under Rosetta (2026-12-07); 500 / 1,000 / 2,000
  entries through the repository commands took 1.3 / 5 / 19 s (D-114 review round 1
  point 8). D-121 (PR #128) bounds every allocator call; `malloc-scale-rust` builds
  16,384 metadata entries through Rust's global allocator with at most 9 headers per
  call. **Not measured yet:** the real `Targets::parse` and the repository commands
  on a 16,384-entry document; the repository fuzz families still keep no
  cross-scenario caches (TESTING.md).
- SPAM core (D-097, D-090): one default user profile; several versions per name
  with aliases (#7); named/system scopes and ~/.local/bin integration are #8.
  Generic (non-SemVer) versions have only exact aliases. Database formats 1/2
  from development builds are refused, not converted (D-090). The owner accepted initially refusing owner-unreadable files
  and owner-unreadable/unsearchable directories. State/database are bounded and
  inactive data is retained, except old generations, which `spam clean` removes
  (D-131); no command removes store objects. Mutations refuse dirty or
  unmanaged data rather than merging it. UTF-8 paths, safe ownership/modes and
  no-follow directory walks are required for state and trusted key paths.
  A failure after the pointer rename reports commit uncertainty; reopen/check the
  actual generation before retrying. Crypto remains without independent review.

- SPAM #4 limits (D-096): in-memory archive/verified-file storage, 128 MiB archive,
  256 MiB unpacked, 1 MiB index and 4,096 entries. Low-level extraction is
  into a fresh private staging directory only. A disk/permission error can leave
  that unpublished directory. #5 now provides atomic activation and retry recovery;
  inactive store objects are retained (no command removes them; the store cleanup
  of D-139 C5 is not built), and old generations until `spam clean` (D-131).
- Stage 6 #5b `passwd` is security-sensitive and has not had an independent review
  (D-048, D-057). A rigorous self-review on 2026-12-05 covered real-uid target selection,
  old-password reauthentication, symlink/hard-link/owner/mode checks, atomic shadow
  replacement, privilege drop, external commands, environment/argv, error paths and
  TOCTOU; it found no privilege-escalation defect and recorded low-severity residuals
  (a user can hold the password-database lock while being prompted; no rate limit on
  old-password guesses against one's own account; some password buffers are not zeroed;
  a shadow line longer than the 1 KiB replacement buffer cannot be edited but fails
  safely). Since #70/#71 (D-082, D-083) no prompt holds the lock and the buffers are
  wiped; the 1 KiB limit stands. Since #118 (D-194) non-root `passwd` enforces the
  bounded per-account policy in `/etc/.slopuser.attempts` (root:root 0600, validated,
  atomic writes, short `flock` updates, one per-account pending verification lock
  during PBKDF2): five failures impose 30/60/120/240/300 s cooldowns, reset by
  successful authentication/password change or after 15 minutes, never permanently
  locking the account. The fixed two-second delay remains friction, not the guessing
  limit. Tampered or malformed attempt state fails closed until root removes it (for
  example from `slop.rescue`); cooldowns use wall-clock timestamps, so root clock
  changes can shorten them. The host suite runs `passwd` from a scratch root with simulated IDs and
  injected privilege-drop failures, including a UBSan-trap test build; the QEMU login
  image exercises the real 4755 setuid path and password change, but the successful
  post-write drop itself is only observed indirectly (the process exits). The test build
  relaxes the root-owner check for scratch files and must never be installed. An
  independent review is still required.
- The Stage 6 #5b login image is an initramfs and loses `/etc` and home changes at
  poweroff; the Stage 6 #9 ext4 image and the two-boot suite now exercise the same
  getty/login path on a persistent root. Both images use public test salts
  (`config/slop/login-overlay`, `config/slop/stage6-overlay`). Login journals failures
  only; there is no successful-session accounting, `su`, PAM or password-quality policy;
  the shared attempt policy is D-194.
- `sloplogd` accepts at most four concurrent root-only ingest clients (PID 1, login and
  two spare slots), and counts and logs a refused fifth connection (D-053). The socket is
  protected only by its 0600 mode and the root-owned `/run/slop` directory. A `/var` or
  `/var/log` created 0700 by an older `sloplogd` (before D-147) is not repaired by the
  daemon; the administrator must change it to 0755.
- `slopuser`'s lock-contention, `ENOSPC` and fsync-failure paths use a held `flock`,
  a stopped holder and injected failures, not a full or failing filesystem. `passwd`
  covers the shared lock and read-only/unsafe-file paths. Multi-file edits are committed
  through an intent record and finished by the next locked edit (D-083, replacing
  D-051's rollback); if root deletes the staged files of a pending change by hand, the
  next edit takes them for published (`slopuser check` lists them first).
- D-196 protects the account lock from caller signals. Root can still stop a
  holder, in which case every waiting edit times out after 10 seconds until root
  continues or kills the process. Readers and console login do not need this lock.
- Root can also stop `passwd` while it holds the shared attempt lock (all
  accounts) or the pending verification lock (one hash slot). Waiters fail
  closed after 10 s. D-196 protects both from the caller.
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
  slopinit, its tools, slopbox, slopsh, test services, units and `/dev/console`.
- slopsh `$(...)` costs one fork per substitution and its output is never split into
  fields, so `for f in $(ls)`-style scripts need rewriting (D-027); glob results are
  sorted by insertion sort, bounded by the 4,096-argument limit. Backquotes and
  `$((...))` are syntax errors.
- slopsh here-documents use `memfd_create(2)`; a project-built kernel must keep
  `CONFIG_MEMFD_CREATE` (D-028). `cd` is physical only (no `-L`, no `CDPATH`), and
  case patterns treat expansion results literally, and a here-document inside
  `$(...)` must have its body before the `)`; all go into the POSIX deviation
  table (Stage 5 #7).
- `make run` runs the interactive development shell as root with no login; its output is
  not journaled, and the initramfs cannot keep history across boots. The Stage 6 #9 ext4
  image uses getty/login instead. An interactive shell ignores SIGTERM (POSIX), so the
  `shell` unit has `stop_timeout = 1` and is killed one second into a shutdown.
- slopsh job control (D-030) has no `kill` builtin (`kill %1`), lists no jobs in
  subshells, sends no SIGHUP to jobs when it exits, and `wait` does not return for a
  stopped job. A Ctrl-C typed in the instant between starting a command and handing it
  the terminal reaches the shell instead (it abandons the rest of the line once the
  command ends). Two host tests rely on short sleeps (0.2–0.3 s) to let a command take
  the terminal or `wait` block; the suite passed in all 9 runs after they were added (2026-12-04).
- slopsh's prompt is configured only in `~/.slopsh.conf` and only when the editor
  starts (D-101); `PS1`/`PS2`, executable startup files and dynamic prompt commands
  are not supported. The left prompt is limited to 200 cells, the right prompt to 120,
  and the right prompt is hidden on a terminal too narrow for both. A blank line keeps
  the previous status and duration; only a command that runs replaces them.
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
  exceeding its 16 KiB share of the 64 KiB forwarding queue, and completes without blocking PID 1; PID 1
  keeps serving the control socket and supervising `selftest`; `sloplog` exits 1 with
  "cannot connect". Mutation-checked: `restart = no` on `logger` and a queue that waits
  for room instead of dropping both fail the boot.
- A `sloplogd` that dies mid-run is covered by `run-test-slopinit`: PID 1 reconnects,
  flushes the queued record and reports the overflow drop count after the automatic
  restart (#163); the host `logfwd-test` still covers the partial-record drop on a lost
  connection.
- slopinit runs units without `user` as root, exposes control and journal sockets only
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
  final run finished all of them in 67.45 s. `libc-test-debug` took about 82 s there
  (over the old fixed 60-second per-run limit, now D-191's 360 s). The guest's GCC cannot link,
  so `check-env`, `analyze`, `analyze-test` and `repro-check` run in the container
  instead (D-070). The dev image has no `fakeroot`, so the Stage 6 disk and root
  images, `run-test-stage6-disk`, `run-test-stage6-system` and its UBSan variant were
  not run on this branch, and it has rustc 1.100.1, not the pinned 1.96.0, so
  `check-env` fails there. The guest has no Rust toolchain: `clippy` and
  `toolchain-check`'s Rust check run in the container, and `rust-test-run`'s sysroot
  audit case cannot run in the guest (its other seven cases pass). Native x86_64
  `make check` and all QEMU suites have since passed (2026-12-06, *Next tasks* item 7);
  the slow host's libc debug builds now have D-191's measured per-run limits.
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
  real server. The DHCP boot checks that stopping the client removes its lease and
  restores the configured resolver (D-187); SIGKILL or a crash still leaves lease
  state behind because they cannot be caught.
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

Rust host track (owner request 2026-12-14): see [ROADMAP](ROADMAP.md#rust-host-workstream-owner-request-2026-12-14)
item 6 (D-167/D-169): the opt-in `rust` SPAM package, distinct package audit,
clean-guest install/compile/run/remove gate and static-Cranelift native `rustc`
with original `rust-slopld` are merged. D-227 moves generated R6 files to
`$(BUILD)/rust-native-toolchain/`; the default archive input is still
`$(BUILD)/r6/rustc-1.100.1-src.tar.xz`. Remaining later gates:
proc macros, Cargo, self-hosting, guest inline assembly (packaged assembler),
and a production signing key/licence release review. Keep the base `no_std`
audit intact.

1. Display (owner request 2026-12-10, D-123–D-128). Phases T, G0/G1a, G2a and G3 are
   implemented: VGA text, the explicit `tty` key, dual-console tests, the `bochs` module
   in `gfx-initramfs`, `/dev/fb0` + `/dev/dri/card0`, `sloplibc` `mmap`/`ioctl_int`,
   `slopgfx info/clear/image/text/demo`, 32 bpp fills, rectangles, lines, bounded P6 PPM
   images, RGB blits, an original 5x7 bitmap font with centered text and
   `KD_GRAPHICS`. G4a/b added the scene, evdev and supervised desktop.
   G5a/b added private channels, window management, two-slot buffers and
   selected Counter/Palette clients. G6 added per-instance Counter actions
   from slopsh. G7 added the benchmark and opt-in KMS presentation. G8
   added Bars and host-only wire prototypes (D-184, D-185). The native
   PTY terminal runs slopsh (D-186). WM1–WM3 added runtime launch,
   task switching and a system menu (D-199). D-201 added terminal reflow,
   UTF-8 decoding and Polish input/output. D-202 added Latin-1, arrows,
   boxes and blocks; D-203 composes supported Latin accents. D-204 added
   PPM fitting and integer zoom. D-205 added BMP and image alpha. D-206
   added a key-driven viewer and D-207 added PNG. D-208 added shared SlopUI
   buttons with stable Counter IDs. D-209 added keyboard focus, D-210 added
   scriptable text fields and D-211 added cross-window copy/paste.
   D-212 added read-only SlopFiles with scriptable navigation. D-213
   added SlopPad notes. D-218 added application icons and D-215 the alpine
   wallpaper. D-216 and D-217 added local graphical login. Next: settings
   (owner sequence).
   A killed `slopgfx` process can leave the VT in graphics mode. The default
   images do not load graphics modules or include `slopgfx`.
2. Stage 8 — SPAM (D-064): item #6 is implemented and tested (D-089); #98, #100 and
   #102 are merged into `main`, and so is item #7 (PR #106, `bbc1175`); its alias
   tree amendment (D-090, 2026-12-06) had three points that the owner confirmed as
   implemented. Item #8 is merged (D-093, PR #110), including the PR #110 review
   fixes and the relayed answers to D-093 I–N and (a)–(h); the owner should confirm
   the relayed answers (D-093 records their provenance). PR #121 (#11 part 1, an
   isolated build sandbox) is open. #9 part 1 (D-091, PR #109) and part 2 (D-114,
   `stage8-9b-repo-commands`, PR #124, containing PR #109's branch) are implemented;
   the owners should answer the agent's choices of D-114 round 4 (a)–(j);
   record PR #124's CI result. A faster sloplibc allocator (D-114 round 1 point 8) is
   an unclaimed `sloplibc:` task. #9 part 3 (D-116, publisher commands and `spam key generate`) is implemented on
   `stage8-9c-repo-publish` (stacked on PR #124, PR #126); the owners answered its
   thirteen questions (review round 2 applied them); #9 part 4 (D-130, `spam repo
   unpublish` and `repo clean`) is implemented on `stage8-9d-repo-unpublish`; the
   owners should answer D-130's agent's choices and open questions and D-116's
   remaining agent's choice (removing a given-up release's versioned files); record
   the PR's CI result. Item 10's integration
   (D-118, HTTP repositories, `stage8-10b-http-repos`, PR #129, stacked on PR #126)
   is implemented with the owners' answers of 2026-12-07 and 2026-12-11 and the
   review fixes; the owners should confirm D-118's four agent's choices (170, 171,
   175, 192); record its PR's CI result. 174.b's settings are built on top of it by
   item 12 part 4 (D-132, `stage8-12d-config`): the owners should answer D-132's
   twenty questions (the per-file limit derived from the settings first).
   #12 part 2 (D-134, `outdated`, `upgrade`, recommendations) is implemented on
   `stage8-12b-upgrade`, stacked on PR #129; the owners should answer D-134's
   agent's choices (a)–(s) and the independent review's seven questions; record
   its PR's CI result.
   #12 part 3 (D-135, `lock`, `unlock`, `export`, `import`) is implemented on
   `stage8-12c-lock`, stacked on `stage8-12b-upgrade`; the owners should answer
   D-135's first two questions (the lockfile and export file formats), its
   agent's choices (a)–(s) and the independent review's four questions; record
   its PR's CI result. (`import` and `upgrade` are in `cli::downloads()` on the
   combined branch.)
   Item 12 part 5 (D-136, `spam doctor` and `spam env shell`, `stage8-12e-doctor`,
   PR #170, stacked on PR #129) is implemented with the independent review's fixes;
   the owners should answer D-136's 25 agent's choices and its six questions; record
   its PR's CI result.
   HTTPS (#13: D-115, D-117, D-119, D-120) is on `main`. #12 part 7 (`spam cache clean`, D-138) is on `stage8-12g-cache-clean`, stacked on
   this branch; the owners should answer D-138's agent's choices, except the now decided
   build-cache locking question (#438). All seven #12 parts are combined on
   `stage8-12-management`, and items 11 and 12 together on `stage8-11-12-spam` (top
   of this file), merged in #202. Start with
   [docs/spam/HANDOFF.md](spam/HANDOFF.md); docs/spam/README.md/D-089, D-090 and D-093 describe the
   contracts (D-090 supersedes D-089's v1/v2 readability). #10
   uses the merged resolver/TCP API
   with its own I/O limits. #14 is the original compiler `slopcc` (D-064, D-095),
   worked on in parallel: see item 3.
   Item #11 part 1 (the build sandbox library, D-112) is on `stage8-11a-sandbox`
   (stacked on PR #110; CI passed on `f24dce5`); the owner answered every D-112
   question on 2026-12-07 (recorded there); build the next #11 parts on it following
   docs/spam/README.md's "Still for the build command" list. Part 2 (source
   archives and patches, D-129) is on `stage8-11b-archives`, stacked on #121; its
   agent's choices await the owners. Part 3 (recipes, `spam build`, `spam package`,
   the build cache, D-133) is on `stage8-11c-build`, stacked on part 2; its agent's
   choices await the owners. Part 4 (build dependencies from repositories, D-139) is
   on `stage8-11d-build-deps`, stacked on part 3 with the repository stack merged
   in; its agent's choices await the owners. Left on #11: `spam install --build NAME`
   and `install NAME --build`/`--binary` (after the owners answer D-139's question on
   how repositories carry recipes). Verify the #437 seccomp changes in CI.
   #81 is resolved by the owners' decision of 2026-12-16 (Option 1, documented in
   docs/spam/README.md); #79, #80 and #82 were fixed on `main`.
   Item #13 (HTTPS): part 3 (`sloptls/` X.509, D-115) is PR #123 on
   `stage8-13c-x509` (part 2, PR #114, is merged); the owners answered D-115's open
   questions on 2026-12-07 and fix round 2 implemented them, and fix round 3
   (2026-12-11) answered the maintainer's second review (consequences tabulated in
   docs/sloptls/README.md §8a). Part 4 (the TLS 1.3 client, D-117) is PR #125 on
   `stage8-13d-tls13`, stacked on PR #123; the owners' answers to its questions are
   recorded in D-117. Part 5 (`https://` in the download
   library, D-119) is on `stage8-13e-https-download`, stacked on PR #125 and
   containing PR #111; the owners answered D-119's questions on 2026-12-07. Part 6
   (D-120, `https://` repositories in the `spam repo` commands with `--ca FILE`, the
   QEMU HTTPS test of criterion 11) is on `stage8-13f-https-repos`, based on PR #129
   with PR #127 merged in; the owners answered D-120 A–K on 2026-12-11 (built; the
   agent's choices for them, L–S, await the owners). Item #13 is
   complete once #123, #125, #127, #129 and part 6 are merged and CI is green.
3. Stage 8 #14, slopcc ([docs/slopcc/README.md](slopcc/README.md) §2, §7): the compiler work
   resumed on 2026-12-12 after the pause of 2026-12-07. Merged to `main`: 14a (lexer and
   preprocessor, PR #108), 14b (the parser, D-111, PR #112), 14c (semantic analysis,
   D-113, PR #122), 14d (code generation for integer and pointer code, D-140, PR
   #185), 14e (floating point, D-143, PR #188), 14f (variadic functions, structures by
   value, the rest of the ABI, `__int128`, builtins, `__asm__`, D-144, PR #211), which runs
   14e's libc-test acceptance part, 14g (the assembler `slopas`, D-142, PR #187) and 14h (the
   static linker `slopld` and the archiver `sloparc`, D-141, PR #186) and 14i (sloplibc
   and libc-test built by slopcc, slopas, sloparc and slopld alone, D-145, PR #212; its
   choices other than questions A and B await the owners) and 14j (every other C
   component and the components' C test programs with slopcc's tools, D-149, PR #217), its
   suites in a CI job of their own since 2026-12-19; the agent's remaining choices await
   the owners.
   In review: 14k (trap-on-undefined-behaviour instrumentation, D-150, branch
   `stage8-14k-slopcc-ubsan`, PR #218 against `main`), implemented, not yet accepted:
   slopsh's three small-stack tests run on 14l's `-O1` build only, and its choices await
   the owners; and, on top of it, 14l (basic optimisation and the measured gain, D-151,
   branch `stage8-14l-slopcc-opt`, PR #221), both thresholds of criterion 12.6 met; its
   choices await the owners; and 14m (self-hosting,
   D-152, branch `stage8-14m-slopcc-selfhost`) is stacked on 14l and implemented, not
   yet accepted: stage 2 = stage 3 byte for byte at `-O0` and `-O1`, with the thread
   features and `slopcc -c`, and every slopcc suite passed on stage 2 in CI (run
   50599417993). Confirm CI after the merge of 14l at `d1a9a8b1`. 14n (the SPAM packages,
   D-219, branch `stage8-14n-slopcc-package`, PR #387) is stacked on 14m and implemented;
   handoff in docs/slopcc/README.md §7. The owner answered
   every compiler question on 2026-12-06 and 2026-12-07 (D-095 items 1-29): the
   archiver is `sloparc` and the criteria wording the agents added is approved; the
   choices of the 2026-12-12 review rounds marked "awaiting the owners" are in D-095,
   D-111, D-113, D-140, D-142, D-143, D-144 and D-145.
4. Make slopinit allocation-free in PID 1 (owner rule, D-121; the owners' answer of
   2026-12-11: "Do it now", a separate pull request; not started): a fixed-size queue for
   forwarded journal records instead of `malloc`, the default environment without
   `setenv`'s heap copy, and unit loading without `opendir`, the configuration parser's
   and the user database's heap use (or those made allocation-free in sloplibc). Then
   add the build-time check: slopinit's linker map must not include sloplibc's
   `malloc.o` (ARCHITECTURE.md §2).
5. Stage 7 (bugs and known issues, D-032), deferred until after Stage 8 (D-064). It
   collects the low-severity
   `passwd` residuals recorded in D-057 and the other *Known issues*; its proposed
   criteria need the owner's confirmation before it starts. A bug that blocks current
   work is still fixed in that work.
6. A full independent review before `passwd` is called production-ready (D-048,
   D-059). The D-057 residuals are hardened on `main` (#70, #71; D-082, D-083);
   #118 (D-194) adds the per-account policy for non-root `passwd`
   (fixed delay remains friction). The review should still look at the D-196 signal
   protection, attempt state fail-closed/wall-clock limits, the `slop.rescue` boot
   (D-077) and the refused shadow modes (D-076).
7. Record a kernel config once a project-built kernel is approved (D-010).
8. CI (D-085): Actions is enabled and has passed on `Slopinux/slopinux`; the owners
   can make the `make check` and `make run-tests` jobs required checks for merging;
   both are repository settings only they can change.
   `ci.yml` no longer passes `TIMEOUT=120`, and `run-tests` requires KVM (D-081);
   its KVM runs and the x86_64 TCG runs (manual `qemu_accel=tcg`) are recorded above.
   Re-derive a deadline by the rule when a suite changes much, from a TCG run's
   `qemu-timing:` lines. The root `make check` job (D-087) passes on current pull
   requests (e.g. PR #154, 2026-12-10).
9. Stage 9 follow-ups: native x86_64 `make check` and all nineteen QEMU suites
   passed again on 2026-12-06 on the SPAM branch before `main` was merged into it
   (evidence above); the merged tree is verified by CI. Port `scripts/dev-container/`
   to `main` so the emulated setup is reproducible; `make run` now has networking (D-098).
