# Decisions

Numbered, never renumbered. To change a decision, add a new entry that supersedes the old
one and mark the old one `Superseded by D-NNN`.

## Where decisions live

- **This file:** decisions that apply to the whole project or to more than one component:
  rules, licensing, languages and interoperation, toolchain, build, boot, images, QEMU,
  CI, stage scope and order, security policy.
- **`docs/<component>/DECISIONS.md`:** decisions that change nothing outside one
  component. A decision that affects several components belongs here, and the affected
  components link to it.
- **Numbers (D-234).** An entry in this file takes the next free `D-NNN`: the highest in the
  index below *and in any open pull request* plus one. An entry in a component's file takes
  that file's next `<component>-NNN`, for example `slopcc-001`. Never reuse or renumber.
  Component entries up to D-233 keep their numbers.
- **Every `D-NNN` has one row in the index below** (number, title exactly as in its
  heading, file). `<component>-NNN` entries have none: their name says which file they are
  in. `make decisions-check` (part of `make check`) fails if a number is duplicated or
  skipped, is in the wrong file, or if the index does not match the headings.
- To find a decision by number, look it up in the index or `grep -rn '^## D-073' docs`.
- "STATUS.md" in entries up to D-233 means [STATUS-ARCHIVE.md](STATUS-ARCHIVE.md).

## Index

| Decision | Title | File |
|---|---|---|
| D-001 | Agent rules live in AGENTS.md | project (this file) |
| D-002 | MIT license | project (this file) |
| D-003 | C by default, Rust where it clearly fits better | project (this file) |
| D-004 | Smaller documentation set than the original brief | project (this file) |
| D-005 | No libgcc / compiler-rt in C runtime binaries | project (this file) |
| D-006 | No kernel UAPI headers | project (this file) |
| D-007 | Originality rule: implement from specifications | project (this file) |
| D-008 | Mandatory automated ELF audit; flags are not proof | project (this file) |
| D-009 | Toolchain flags verified on the build host | project (this file) |
| D-010 | Kernel image for QEMU boots | project (this file) |
| D-011 | Initramfs is an uncompressed newc cpio built by GNU cpio | project (this file) |
| D-012 | libc-test doubles as the PID 1 QEMU fixture | project (this file) |
| D-013 | Single-threaded first-fit heap on brk(2) | [sloplibc](sloplibc/DECISIONS.md) |
| D-014 | Strings and ctype: "C" locale only, defined out-of-range behaviour | [sloplibc](sloplibc/DECISIONS.md) |
| D-015 | stdio: buffering rules, exact printf, close-on-exec streams | [sloplibc](sloplibc/DECISIONS.md) |
| D-016 | Environment, termination, exact maths and time with time zones | [sloplibc](sloplibc/DECISIONS.md) |
| D-017 | UBSan trap build of sloplibc and its test suite | [sloplibc](sloplibc/DECISIONS.md) |
| D-018 | Transcendental maths: scope, design and test oracle (Stage 2 #8) | [sloplibc](sloplibc/DECISIONS.md) |
| D-019 | slopinit architecture and Stage 3 scope | [slopinit](slopinit/DECISIONS.md) |
| D-020 | Original newc writer replaces GNU cpio for initramfs images | project (this file) |
| D-021 | slopbox is a multi-call binary with a narrow first command set | [slopbox](slopbox/DECISIONS.md) |
| D-022 | Stage 4 #5 commands use narrow, documented subsets | [slopbox](slopbox/DECISIONS.md) |
| D-023 | slopsh Phase 1 uses freestanding C and the Unix process interface | [slopsh](slopsh/DECISIONS.md) |
| D-024 | Text pipelines start concurrently with ordered redirections | [slopsh](slopsh/DECISIONS.md) |
| D-025 | `console = interactive` units and the `make run-slopsh` image | [slopinit](slopinit/DECISIONS.md) |
| D-026 | Stage 5 covers slopsh Phases 1, 2 and 5; Phases 3, 4 and 6 move to Stage 10 | [slopsh](slopsh/DECISIONS.md) |
| D-027 | slopsh command substitution, globbing and multiline input | [slopsh](slopsh/DECISIONS.md) |
| D-028 | slopsh compound commands, functions and here-documents | [slopsh](slopsh/DECISIONS.md) |
| D-029 | `true`, `false` and `test`/`[` are slopsh builtins first | [slopsh](slopsh/DECISIONS.md) |
| D-030 | slopsh signals, traps and job control without signal handlers | [slopsh](slopsh/DECISIONS.md) |
| D-031 | `"$@"` and `$*` without field splitting | [slopsh](slopsh/DECISIONS.md) |
| D-032 | Missing POSIX features join Stage 5; a stabilisation stage before packaging | project (this file) |
| D-033 | Stage 5 #13 is delivered in six PRs; `set` supports every POSIX option | [slopsh](slopsh/DECISIONS.md) |
| D-034 | Prefix assignments, `readonly`, `exec` and `command` in slopsh | [slopsh](slopsh/DECISIONS.md) |
| D-035 | `set` operands, `shift`, `eval`, `.` and `times` in slopsh | [slopsh](slopsh/DECISIONS.md) |
| D-036 | slopsh shell options (`set -e`, `-u`, `-x`, … and `-o` names) | [slopsh](slopsh/DECISIONS.md) |
| D-037 | `${...}` parameter operators and tilde expansion in slopsh | [slopsh](slopsh/DECISIONS.md) |
| D-038 | Arithmetic expansion `$((...))` in slopsh | [slopsh](slopsh/DECISIONS.md) |
| D-039 | `read`, `umask` and `getopts` in slopsh; Stage 5 #13 closes | [slopsh](slopsh/DECISIONS.md) |
| D-040 | slopsh prompt editor and history | [slopsh](slopsh/DECISIONS.md) |
| D-041 | slopsh UBSan trap builds and bounded lexer/parser corpus | [slopsh](slopsh/DECISIONS.md) |
| D-042 | slopsh editor highlighting, suggestions and configuration | [slopsh](slopsh/DECISIONS.md) |
| D-043 | Boot to slopsh by default and test that boot directly | project (this file) |
| D-044 | slopsh editor: UTF-8 letters and review fixes | [slopsh](slopsh/DECISIONS.md) |
| D-045 | Stage 6 scope, split, order and login privilege model | project (this file) |
| D-046 | Stage 6 persistence uses an ext4 root on a virtio disk | project (this file) |
| D-047 | Identity database parser limits and lifetime | [slopuser](slopuser/DECISIONS.md) |
| D-048 | Console login, password changes and the setuid `passwd` threat model | [slopuser](slopuser/DECISIONS.md) |
| D-049 | Shared configuration parser syntax and limits | [sloplibc](sloplibc/DECISIONS.md) |
| D-050 | Per-service users in slopinit units | [slopinit](slopinit/DECISIONS.md) |
| D-051 | slopuser multi-file rollback and account-ID uniqueness | [slopuser](slopuser/DECISIONS.md) |
| D-052 | Service readiness, reload reconciliation and required-unit failure policy | [slopinit](slopinit/DECISIONS.md) |
| D-053 | Persistent journal format, `/dev/log` credentials and rate limiting | [sloplogd](sloplogd/DECISIONS.md) |
| D-054 | The real Stage 6 root image and the two-boot integration suite | project (this file) |
| D-055 | The first ioctl wrapper takes a pointer argument | [sloplibc](sloplibc/DECISIONS.md) |
| D-056 | UBSan trap builds for every Stage 6 runtime component | project (this file) |
| D-057 | Setuid `passwd` security review (self-review only) | [slopuser](slopuser/DECISIONS.md) |
| D-058 | A deterministic journal-record fuzz suite | [sloplogd](sloplogd/DECISIONS.md) |
| D-059 | The `passwd` review record: attribution and the standard-descriptor defect | [slopuser](slopuser/DECISIONS.md) |
| D-060 | PBKDF2 precomputes the HMAC key state; slopcrypto wipes secrets | [slopcrypto](slopcrypto/DECISIONS.md) |
| D-061 | A shutdown request interrupts a start wait; `ready_timeout` must be at least 1 s | [slopinit](slopinit/DECISIONS.md) |
| D-062 | sloplibc `errno` defines the codes its functions report | [sloplibc](sloplibc/DECISIONS.md) |
| D-063 | Stages 2, 3, 4 and 6 declared complete | project (this file) |
| D-064 | Stage 8 is SPAM, the whole specification, before Stage 7 | project (this file) |
| D-065 | SPAM is the first Rust component; Rust calls the C sloplibc and slopcrypto | project (this file) |
| D-066 | SHA-512 and Ed25519 go into C slopcrypto | [slopcrypto](slopcrypto/DECISIONS.md) |
| D-067 | SPAM's formats, version order and constraints; `bcmp` in sloplibc | [spam](spam/DECISIONS.md) |
| D-068 | Stage 9 (networking) starts before Stages 6–8; its scope includes DHCP | project (this file) |
| D-069 | Stage 9 parsers are written in C | [slopnet](slopnet/DECISIONS.md) |
| D-070 | Building and testing Stage 9 on an arm64 Mac | project (this file) |
| D-071 | Network card drivers in test images come from the kernel's own modules | project (this file) |
| D-072 | slopnet configuration: one file per interface under /etc/slop/slopnet | [slopnet](slopnet/DECISIONS.md) |
| D-073 | DHCP client and resolver design | [slopnet](slopnet/DECISIONS.md) |
| D-074 | The resolver and TCP connect become a sloplibc API for SPAM | [sloplibc](sloplibc/DECISIONS.md) |
| D-075 | A user-database lookup that finds nothing leaves errno alone (POSIX) | [sloplibc](sloplibc/DECISIONS.md) |
| D-076 | Trusted reads of passwd, group and shadow for privileged processes | [sloplibc](sloplibc/DECISIONS.md) |
| D-077 | The account database writer validates; FILE:LINE diagnostics; the `slop.rescue` boot | [slopuser](slopuser/DECISIONS.md) |
| D-078 | `/dev/log` rate-limit table: reclaim refilled slots, then evict the least recently used uid | [sloplogd](sloplogd/DECISIONS.md) |
| D-079 | Required-unit depth limit and shared request writes in slopctl/sloplog | [slopinit](slopinit/DECISIONS.md) |
| D-080 | The real root image has the ext4 journal; an unclean power-off is tested | project (this file) |
| D-081 | QEMU uses KVM when usable; suite deadlines come from measurements | project (this file) |
| D-082 | Wiping passwords and derived keys in login, passwd and slopuser | [slopuser](slopuser/DECISIONS.md) |
| D-083 | Account tool residuals: lock hold, wrong-password delay, stale temporary files, crash-safe multi-file edits, shadow ownership checks | [slopuser](slopuser/DECISIONS.md) |
| D-084 | Follow-ups to the PR #67 re-review: resolver file owner, resolv.conf writer, host test guard | [slopnet](slopnet/DECISIONS.md) |
| D-085 | Continuous integration on GitHub Actions | project (this file) |
| D-086 | The system resolv.conf rule behind a symlink, and the resolv.conf writer's directory sync | [slopnet](slopnet/DECISIONS.md) |
| D-087 | CI runs `make check` a second time, as root (amends D-085) | project (this file) |
| D-088 | Run CI from a checkout under the test user's trusted home | project (this file) |
| D-089 | Resolve signed local candidates as one profile transaction | [spam](spam/DECISIONS.md) |
| D-090 | Several installed versions, automatic aliases, use and pin | [spam](spam/DECISIONS.md) |
| D-091 | Signed repository metadata: TUF roles, embedded signatures, caller-supplied trust | [spam](spam/DECISIONS.md) |
| D-092 | SPAM's HTTP/1.1 client: redirects, mirrors and parallel downloads in one process | [spam](spam/DECISIONS.md) |
| D-093 | SPAM scopes, named profiles and executable integration | [spam](spam/DECISIONS.md) |
| D-094 | HTTPS: TLS 1.3 scope, and its primitives in C slopcrypto | [slopcrypto](slopcrypto/DECISIONS.md) |
| D-095 | slopcc: the original Slopinux C compiler (Stage 8 #14) | [slopcc](slopcc/DECISIONS.md) |
| D-096 | SPAM's native indexed `.slpkg` v1 container and bounded gzip | [spam](spam/DECISIONS.md) |
| D-097 | SPAM core uses a store and one atomic generation pointer | [spam](spam/DECISIONS.md) |
| D-098 | Internet access in the default development boot | project (this file) |
| D-099 | Rust 1.96.0 is a minimum, with matching Clippy (amends D-065) | project (this file) |
| D-100 | Bind network images to the selected kernel and support built-in drivers | project (this file) |
| D-101 | slopsh prompt configuration: data, not a startup script | [slopsh](slopsh/DECISIONS.md) |
| D-102 | Apply and review the owner-supplied Stage 7 security patch | project (this file) |
| D-103 | Restrict the runtime tmpfs from the owner's second security patch | project (this file) |
| D-110 | Public-key primitives in slopcrypto: P-256 ECDH, ECDSA and RSA verification | [slopcrypto](slopcrypto/DECISIONS.md) |
| D-111 | slopcc's parser and syntax tree (Stage 8 #14b) | [slopcc](slopcc/DECISIONS.md) |
| D-112 | SPAM's isolated build sandbox (Stage 8 #11 part 1) | [spam](spam/DECISIONS.md) |
| D-113 | slopcc's semantic analysis: types, conversions, constants and layout (Stage 8 #14c) | [slopcc](slopcc/DECISIONS.md) |
| D-114 | SPAM repository commands and install by name from signed local repositories | [spam](spam/DECISIONS.md) |
| D-115 | sloptls part 3: X.509 parsing, chain validation and host names | [sloptls](sloptls/DECISIONS.md) |
| D-116 | Repository publishing: `spam repo create|publish|sign|rotate-key` and `spam key generate` | [spam](spam/DECISIONS.md) |
| D-117 | sloptls part 4: the TLS 1.3 client (record layer, key schedule, handshake) | [sloptls](sloptls/DECISIONS.md) |
| D-118 | HTTP repositories in the `spam` commands: transport, mirrors, progress | [spam](spam/DECISIONS.md) |
| D-119 | HTTPS in SPAM's HTTP client and download library (Stage 8 #13 part 5) | [spam](spam/DECISIONS.md) |
| D-120 | `https://` repositories in the `spam` commands (Stage 8 #13 part 6) | [spam](spam/DECISIONS.md) |
| D-121 | The heap allocator scales with the number of blocks (supersedes part of D-013) | [sloplibc](sloplibc/DECISIONS.md) |
| D-122 | Decisions split into project-wide and per-component files | project (this file) |
| D-123 | VGA text console uses the kernel's virtual terminal, not 0xB8000 | project (this file) |
| D-124 | `tty` unit key selects a terminal for `console = interactive` | [slopinit](slopinit/DECISIONS.md) |
| D-125 | `ioctl_int` for virtual-terminal requests that take an integer | [sloplibc](sloplibc/DECISIONS.md) |
| D-126 | slopgfx starts on fbdev, 32 bpp, with KD_GRAPHICS | [slopgfx](slopgfx/DECISIONS.md) |
| D-127 | slopgfx G2: bounded P6 PPM images and line/blit primitives | [slopgfx](slopgfx/DECISIONS.md) |
| D-128 | slopgfx G3: an original 5x7 bitmap font and text rendering | [slopgfx](slopgfx/DECISIONS.md) |
| D-129 | Source archives and patches for the build system (Stage 8 #11 part 2) | [spam](spam/DECISIONS.md) |
| D-130 | Removing a package from a repository: `spam repo unpublish` and `spam repo clean` | [spam](spam/DECISIONS.md) |
| D-131 | SPAM history, rollback and clean of package states (Stage 8 #12 part 1) | [spam](spam/DECISIONS.md) |
| D-132 | Configuration files and `spam config`: the per-attempt download limits as settings | [spam](spam/DECISIONS.md) |
| D-133 | Recipes, `spam build` and `spam package` (Stage 8 #11 part 3) | [spam](spam/DECISIONS.md) |
| D-134 | `spam outdated`, `spam upgrade [NAME]` and recommendations of optional dependencies | [spam](spam/DECISIONS.md) |
| D-135 | `spam lock`, `spam unlock`, `spam export FILE` and `spam import FILE` | [spam](spam/DECISIONS.md) |
| D-136 | `spam doctor` and `spam env shell` | [spam](spam/DECISIONS.md) |
| D-137 | `spam completion`, the slopsh completion hook, and metapackages | [spam](spam/DECISIONS.md) |
| D-138 | `spam cache clean` (Stage 8 #12 part 7) | [spam](spam/DECISIONS.md) |
| D-139 | Build dependencies from repositories (Stage 8 #11 part 4) | [spam](spam/DECISIONS.md) |
| D-140 | slopcc's code generation for integer and pointer code (Stage 8 #14d) | [slopcc](slopcc/DECISIONS.md) |
| D-141 | slopld, the static linker, and sloparc, the archiver (Stage 8 #14h) | [slopcc](slopcc/DECISIONS.md) |
| D-142 | slopcc's assembler `slopas`: GNU as syntax to ELF64 objects equal to GNU as's (Stage 8 #14g) | [slopcc](slopcc/DECISIONS.md) |
| D-143 | slopcc's floating point: constant expressions and code generation (Stage 8 #14e) | [slopcc](slopcc/DECISIONS.md) |
| D-144 | slopcc's variadic functions, structures by value, the rest of the ABI, `__int128`, builtins and `__asm__` (Stage 8 #14f) | [slopcc](slopcc/DECISIONS.md) |
| D-145 | sloplibc and libc-test built by slopcc, slopas, sloparc and slopld alone (Stage 8 #14i) | [slopcc](slopcc/DECISIONS.md) |
| D-146 | `spam build` and `spam package` accept the `spam key generate` key file | [spam](spam/DECISIONS.md) |
| D-147 | sloplogd creates missing journal parents 0755 and keeps the journal directory 0700 | [sloplogd](sloplogd/DECISIONS.md) |
| D-148 | slopfetch: an original system-information tool | [slopfetch](slopfetch/DECISIONS.md) |
| D-149 | Every other C component and the components' C test programs built by slopcc's tools (Stage 8 #14j) | [slopcc](slopcc/DECISIONS.md) |
| D-150 | slopcc's trap-on-undefined-behaviour instrumentation (Stage 8 #14k) | [slopcc](slopcc/DECISIONS.md) |
| D-151 | slopcc's basic optimisation and its measured gain (Stage 8 #14l) | [slopcc](slopcc/DECISIONS.md) |
| D-152 | slopcc self-hosting: stage 2 equals stage 3 (Stage 8 #14m) | [slopcc](slopcc/DECISIONS.md) |
| D-153 | Shared aligned allocation for C and Rust | [sloplibc](sloplibc/DECISIONS.md) |
| D-154 | Initial-thread static TLS on x86_64 | [sloplibc](sloplibc/DECISIONS.md) |
| D-155 | One thread-local errno slot for C and Rust | [sloplibc](sloplibc/DECISIONS.md) |
| D-156 | Internal joinable workers with guarded stacks and static TLS | [sloplibc](sloplibc/DECISIONS.md) |
| D-157 | Private futex mutex for the shared heap | [sloplibc](sloplibc/DECISIONS.md) |
| D-158 | Thread-specific keys and worker exit destructors | [sloplibc](sloplibc/DECISIONS.md) |
| D-159 | Per-thread token and calendar results with a locked zone cache | [sloplibc](sloplibc/DECISIONS.md) |
| D-160 | Locked environment and one retained lookup per thread | [sloplibc](sloplibc/DECISIONS.md) |
| D-161 | Thread-local account lookup results and process-wide trust policy | [sloplibc](sloplibc/DECISIONS.md) |
| D-162 | Per-stream stdio locking and fork handling | [sloplibc](sloplibc/DECISIONS.md) |
| D-163 | Serialized process exit and static TLS destructors | [sloplibc](sloplibc/DECISIONS.md) |
| D-164 | Public x86_64 pthread lifecycle, join ownership and detached teardown | [sloplibc](sloplibc/DECISIONS.md) |
| D-165 | Returning x86_64 signal handlers and alternate stacks | [sloplibc](sloplibc/DECISIONS.md) |
| D-166 | Native Unix I/O, process, path and lookup contract for Rust | [sloplibc](sloplibc/DECISIONS.md) |
| D-167 | Native Rust toolchain as an opt-in SPAM package | project (this file) |
| D-168 | Opt-in native Rust `std` target and adapter boundary (R5) | project (this file) |
| D-169 | Static Cranelift native Rust compiler, original rust-slopld linker and opt-in package (R6) | project (this file) |
| D-170 | Expired or inactive accounts cannot change their password | [slopuser](slopuser/DECISIONS.md) |
| D-171 | Managed journal records carry and rate-limit a unit's non-root identity | project (this file) |
| D-172 | Shutdown detaches `/dev` lazily so PID 1's console does not block it | [slopinit](slopinit/DECISIONS.md) |
| D-173 | Display sessions, window composition and scriptable controls | project (this file) |
| D-174 | G4b local desktop on a supervised virtual terminal | [slopgfx](slopgfx/DECISIONS.md) |
| D-175 | Private display channels and fixed-size client buffers | project (this file) |
| D-176 | Bounded close for private display clients | [slopgfx](slopgfx/DECISIONS.md) |
| D-177 | Serial-bound window resizing | [slopgfx](slopgfx/DECISIONS.md) |
| D-178 | Paired display slots and replacement releases | [slopgfx](slopgfx/DECISIONS.md) |
| D-179 | Private desktop application launch contract | [slopgfx](slopgfx/DECISIONS.md) |
| D-180 | Counter controls and atomic snapshots | [slopgfx](slopgfx/DECISIONS.md) |
| D-181 | Scoped slopsh control of one display client | [slopgfx](slopgfx/DECISIONS.md) |
| D-182 | Frame measurements and exposed-strip damage | [slopgfx](slopgfx/DECISIONS.md) |
| D-183 | Opt-in KMS scanout with completion fencing | [slopgfx](slopgfx/DECISIONS.md) |
| D-184 | Fixed software canvas and Bars port | [slopgfx](slopgfx/DECISIONS.md) |
| D-185 | Local application compatibility lab | [slopgfx](slopgfx/DECISIONS.md) |
| D-186 | Windowed slopsh over a private PTY | [slopgfx](slopgfx/DECISIONS.md) |
| D-187 | slopnet DHCP removes lease state and restores the configured resolver | [slopnet](slopnet/DECISIONS.md) |
| D-188 | Narrow the Stage 7 stale-console claim to defense in depth | project (this file) |
| D-189 | CI runs the suites in parallel with make -j (amends D-085) | project (this file) |
| D-190 | slopbox applet help is declared per command | [slopbox](slopbox/DECISIONS.md) |
| D-191 | `libc-test` per-run limits follow D-081 and can be overridden | project (this file) |
| D-192 | `spam check` audits every store object and names damaged reused objects | [spam](spam/DECISIONS.md) |
| D-194 | Per-account policy for non-root passwd reauthentication | [slopuser](slopuser/DECISIONS.md) |
| D-195 | Console login resets the complete terminal baseline | project (this file) |
| D-196 | Protect the passwd database transaction from caller signals | [slopuser](slopuser/DECISIONS.md) |
| D-197 | `spam remove` and `upgrade` still-needed use install's claimed-name rule | [spam](spam/DECISIONS.md) |
| D-198 | slopbox adds data and pipeline applets | [slopbox](slopbox/DECISIONS.md) |
| D-199 | Dynamic desktop windows, taskbar and application menu | [slopgfx](slopgfx/DECISIONS.md) |
| D-200 | slopcc supports the thread features Slopinux's sources use | [slopcc](slopcc/DECISIONS.md) |
| D-201 | Terminal UTF-8 output and bounded line reflow | [slopgfx](slopgfx/DECISIONS.md) |
| D-202 | Terminal bitmaps and full-cell graphics | [slopgfx](slopgfx/DECISIONS.md) |
| D-203 | Compose supported Latin accents in terminal output | [slopgfx](slopgfx/DECISIONS.md) |
| D-204 | PPM image fitting and integer zoom | [slopgfx](slopgfx/DECISIONS.md) |
| D-205 | Bounded BMP decoding and image alpha | [slopgfx](slopgfx/DECISIONS.md) |
| D-206 | Supervised keyboard image viewer | [slopgfx](slopgfx/DECISIONS.md) |
| D-207 | PNG with fixed-workspace DEFLATE | [slopgfx](slopgfx/DECISIONS.md) |
| D-208 | Shared buttons and scriptable Counter toggles | [slopgfx](slopgfx/DECISIONS.md) |
| D-209 | Client-local button focus | [slopgfx](slopgfx/DECISIONS.md) |
| D-210 | Single-line text fields and atomic script snapshots | [slopgfx](slopgfx/DECISIONS.md) |
| D-211 | Desktop text clipboard on physical shortcuts | [slopgfx](slopgfx/DECISIONS.md) |
| D-212 | SlopFiles read-only navigation and scoped selectors | [slopgfx](slopgfx/DECISIONS.md) |
| D-213 | SlopPad multiline notes and exclusive UTF-8 copies | [slopgfx](slopgfx/DECISIONS.md) |
| D-214 | slopcc preprocesses assembly sources (`.S`) | [slopcc](slopcc/DECISIONS.md) |
| D-215 | Retained alpine desktop background | [slopgfx](slopgfx/DECISIONS.md) |
| D-216 | Share local login verification across front ends | project (this file) |
| D-217 | One-shot graphical login in the dedicated graphics image | project (this file) |
| D-218 | Shared launcher and taskbar icons | [slopgfx](slopgfx/DECISIONS.md) |
| D-219 | slopcc as a SPAM package built from source (Stage 8 #14n) | [slopcc](slopcc/DECISIONS.md) |
| D-220 | Assembly macro separation across empty arguments | [slopcc](slopcc/DECISIONS.md) |
| D-221 | Preserve aggregate values across operand evaluation | [slopcc](slopcc/DECISIONS.md) |
| D-222 | Password renewal before shell access | [slopuser](slopuser/DECISIONS.md) |
| D-223 | Separate trusted and untrusted journal retention rings | [sloplogd](sloplogd/DECISIONS.md) |
| D-224 | Symlink-safe cp targets and descriptor-anchored rm recursion | [slopbox](slopbox/DECISIONS.md) |
| D-225 | Non-blocking readiness peer processing in PID 1 | [slopinit](slopinit/DECISIONS.md) |
| D-226 | Check model credits on incoming PR commits | project (this file) |
| D-227 | Optional Rust process capture, linker limits and package inputs (#286) | project (this file) |
| D-228 | Stage 10 UEFI media and blank-disk installation | project (this file) |
| D-229 | One RAM-only Live image for UEFI optical and USB boot | project (this file) |
| D-230 | Build standalone SlopBoot for all Stage 10 media | project (this file) |
| D-231 | Select graphical or text Live sessions in SlopBoot | project (this file) |
| D-232 | Atomic publication of private SPAM exports | [spam](spam/DECISIONS.md) |
| D-233 | Atomic creation of SPAM signing key pairs | [spam](spam/DECISIONS.md) |
| D-234 | Status, tests and new decisions in one file per component | project (this file) |
| D-235 | Build rules in each component's directory | project (this file) |
| D-236 | CI runs `make check` in two halves and skips the suites for documentation (amends D-085, D-087) | project (this file) |
| D-237 | The Stage 6 root image can be built from installed packages | project (this file) |
| D-238 | A component builds from its own directory and an SDK | project (this file) |
| D-239 | A separate program checks the password for the graphical login (amends D-216, D-217) | project (this file) |
| D-240 | SDK releases: a versioned archive with a test image | project (this file) |
| D-241 | One release generator for every component | project (this file) |
| D-242 | Shared CI for components in their own repositories | project (this file) |
| D-243 | A package must not hide a system command (amends D-237) | project (this file) |
| D-244 | CI boots the disk, the installer and Live through UEFI (amends D-085) | project (this file) |
| D-245 | One file defines the packages of the base system | project (this file) |
| D-246 | A component's repository is written by a script and tested here first | project (this file) |
| D-247 | One function prepares the root tree of every image (amends D-237) | project (this file) |
| D-248 | The SDK also has what components' tests link and sloplibc's source | project (this file) |
| D-249 | One way to write and test every component's repository (amends D-246) | project (this file) |
| D-250 | A released image is built from the inputs its lock file names | project (this file) |
| D-251 | Every image has a report of what is in it | project (this file) |
| D-252 | A fix in a shared library means a new release of every program that contains it | project (this file) |
| D-253 | slopcc's own suites move with it; the slopcc build of the components stays | project (this file) |
| D-254 | A library is released as source, and its user pins the archive (amends D-242, D-249) | project (this file) |
| D-255 | slopcc's repository: two packages in a release, and a pinned checkout for the system's sources | project (this file) |
| D-256 | The owners' answers to the open questions of the split (amends D-243, D-250) | project (this file) |
| D-257 | The images get Linux 7.4 from kernel.org (completes D-256) | project (this file) |
| D-258 | One repository and one package for every program and library (amends D-254, D-256) | project (this file) |
| D-259 | The released packages are checked for the libraries they contain (amends D-252) | project (this file) |
| D-260 | sloplibc builds in its own repository, and a component can be tried with a candidate of it | project (this file) |
| D-261 | A library's package, and how slopcc and sloplibc share the C library (amends D-219, D-241, D-254) | project (this file) |
| D-262 | A component's repository that exists already is written again without a new history (amends D-246) | project (this file) |
| D-263 | slopcrypto declares its functions for Rust itself and builds in its own repository (amends D-065, D-260) | project (this file) |
| D-264 | The first boot program and the installer get a repository each (amends D-245, D-246, D-249) | project (this file) |
| D-265 | The two test programs of Stage 6 get a repository each (amends D-241, D-245, D-249) | project (this file) |
| D-266 | Shared code has one place, packages come as source and binary, the compiler is one package (amends D-219, D-258, D-261) | project (this file) |
| D-267 | A package made in this repository has a tag of its own (amends D-259) | project (this file) |
| D-268 | `slopfetch` is only a SPAM package, in no image (amends D-245, D-246, D-256) | project (this file) |
| D-269 | Where the header of a protocol is and what it holds (amends D-265) | project (this file) |
| D-270 | What `slopauth` holds and what its header shows (details of D-266) | project (this file) |
| D-271 | The packages `slopinit` and `sloplog` are divided, `slopuser` is not (amends D-245, D-258, D-266) | project (this file) |
| D-272 | A component's repository pins the header of another program (amends D-254, D-269) | project (this file) |
| D-273 | The journal's tests divide by program, and a chain test stays here (amends D-269, D-271) | project (this file) |
| D-274 | The images that test slopinit stay here, and slopctl gets a suite of its own (amends D-269) | project (this file) |
| D-275 | ZBager signs the base packages for `core`; binaries first, recipes later (amends D-266) | project (this file) |
| D-277 | Which `slopcc` the recipes of the components ask for (amends D-261) | project (this file) |
| D-278 | `slopcc` is pinned to a release, and its files here are gone (amends D-236, D-253, D-255) | project (this file) |
| D-279 | No program is named after a stage of the roadmap (amends D-264, D-265) | project (this file) |
| D-280 | The SDK runs the recipe of a library's package, and a published number is not used again (amends D-240, D-261) | project (this file) |
| D-281 | A package may have programs in `bin/` and in `libexec/` (amends D-264) | project (this file) |
| D-282 | How the account programs get their repository; the images with the console login stay here | project (this file) |
| D-283 | The builds here take the pinned release of our kernel (completes D-257, replaces D-010 here) | project (this file) |
| D-284 | A disk is installed from packages, and Slopinux is a rolling release (replaces D-228's installer) | project (this file) |
| D-285 | A component may consist of `slopsh` scripts (completes D-240, D-265) | project (this file) |
| D-286 | The tests here take released programs from GitHub release pages, pinned by SHA-256 (completes D-278, D-284) | project (this file) |
| D-287 | Two trees: images take the components' released programs, and what needs sources is built from their pinned commits (completes D-258, D-286) | project (this file) |
| D-288 | SDK 5 and one round of releases: a pinned kernel for the components, and recipes that use the package `sloplibc` (completes D-261, D-283; replaces D-010) | project (this file) |
| D-289 | The ISOs are on the website, and the kernel's licence goes with them (completes D-250, D-284) | project (this file) |
| D-290 | The installer and the installed system use the screen and the serial console (changes D-228, D-284) | project (this file) |
| D-291 | An installed system connects at boot and adds the repository `core` (completes D-284) | project (this file) |
| D-292 | What the images set for the kernel, and a disk that may have any name | project (this file) |
| D-293 | Ordinary users may make user namespaces, because `spam build` needs them | project (this file) |
| D-294 | The images have the licence of everything in them (completes D-289) | project (this file) |
| D-295 | Network and official channel catalog on the installer medium (completes D-284 and D-291) | project (this file) |

---

## D-255 — slopcc's repository: two packages in a release, and a pinned checkout for the system's sources

- **Date:** 2026-12-23 · **Status:** the owner approved the step
  ([DECENTRALIZATION.md](DECENTRALIZATION.md), phase 3C); the details are proposed for review.
- **Problem:** `slopcc` does not fit the general way for components (D-249). It compiles all of
  `sloplibc` from source, a release has two packages, of which one has no recipe, and some of its
  suites compile all of Slopinux (D-253, group B).
- **Choice:**
  1. `slopcc/repository/settings.mk` copies the SDK's `source/sloplibc` to `sloplibc/`, where the
     packages and the recorded builds name it, and `make check` compares the two. With a
     `sloplibc.lock` there is no copy, because that archive is unpacked there (D-260). The list of
     sloplibc's objects is its own file for that, `sloplibc/objects.mk`. The build driver
     (`slopcc-build.py`, `slopcc-record.sh`) stays here and is in the SDK.
     `split.toml` names the copy as `generated`: Git ignores it and `make clean` deletes it in
     slopcc's repository only, and the script refuses the name of a directory with the component's
     own files.
  2. `component.mk` reads `settings.mk` before the component's `rules.mk`, so that it can set
     what the rules use, and sets `BUILD_FILES`, as the `Makefile` here does. A `settings.mk` that
     names neither programs nor a library for the release
     has its own target `release`.
  3. slopcc's `release` writes what `make slopcc-packages` prepares, to `build/release/slopcc` and
     `build/release/slopcc-bootstrap`, and tries both, `slopcc` also as an update. `split-test`
     requires the bytes of `make slopcc-packages` here, and builds the recipe with the starting
     package: the result must be the `slopcc` package, byte for byte.
  4. Group B runs in a checkout of this repository, in which slopcc's own files replace those of
     the checkout. `slopinux.commit` has the full commit ID and an https address. Git checks the
     content by the ID. The user's global git settings are not read. Three targets run it:
     `system-check`, `system-stage2` and `system-stage2-opt`.
  5. The shared CI has a job for each of them, only in the repository `slopcc`.
  6. `tests/slopcc-build/` has copies of `as_elf.py`, `elfread.py` and `linkmap.py`.
     `slopcc-libc-compare-test` requires them to equal slopcc's as long as both are here.
- **Alternatives:** a Git submodule would be fetched by everybody who only builds `slopcc`, and
  hides the commit. A symbolic link to the SDK's source is refused by the build driver, rightly:
  a source has to be a file below the build's own directories. Two repositories or two tags for
  the two packages would separate a recipe from the package that builds it.
- **Limits:**
  - A change to a component here meets a new `slopcc` only when `slopinux.commit` there is raised.
    Nothing reminds of that.
  - Git gets the commit over the network. The tests here use a local copy of this repository.
  - The jobs of the shared CI have not run on GitHub yet.
  - After `slopcc/` is removed here, the checkout needs a change
    ([DECENTRALIZATION.md](DECENTRALIZATION.md), phase 3C).

## D-254 — A library is released as source, and its user pins the archive (amends D-242, D-249)

- **Date:** 2026-12-23 · **Status:** the owner approved the step
  ([DECENTRALIZATION.md](DECENTRALIZATION.md), phase 4); the details are proposed for review.
- **Problem:** `sloptls` is a library in Rust without a program, but everything for components
  in their own repositories was made for programs in C: a release was a package with a recipe,
  the static analysis refused a repository without C sources, and the shared CI had no Rust.
- **Choice:**
  1. A release of `sloptls` is one file, `sloptls-VERSION.tar.gz`: the directory `sloptls/` with
     the source, the build rule and the licence. `scripts/release.py source` writes it, always
     with the same bytes. An owner adds it to the release page of the tag. Who uses it pins its
     address and SHA-256, as components pin the SDK. It is not a SPAM package and not signed.
  2. `make release` unpacks the archive beside a copy of the SDK and of the libraries that the
     library's own lock files pin, builds it from these alone and requires the same bytes.
  3. What a user needs is in `sloptls/`: the rule in `library.mk`, and in `testing/` the two
     files that `spam`'s HTTPS test includes. The rules of `sloptls`'s own suites stay in
     `rules.mk`, which the archive does not have.
  4. The shared CI installs Rust only in a repository with Rust sources, in the version that
     `toolchain.mk` of the pinned SDK names. `component-ci-test` compares the commands with
     those of `ci.yml`.
  5. `analyze.sh` accepts a repository without C sources if it finds Rust crates and Clippy
     covers all of them.
  6. The first release is 0.1.0. The version is only in `sloptls/repository/settings.mk`.
  7. A component that links a library names it under `libraries` in `split.toml`.
     `split-component.py --library` then writes `NAME.lock`, and the shared Makefile fetches,
     checks and unpacks that archive to `NAME/` with the rule it uses for the SDK. Every run of
     make compares `NAME/` with its lock and stops if a file was changed or added.
  8. `spam` is written in Rust, which Slopinux cannot compile by itself (D-167), so its package
     has no recipe. With no `RELEASE_SOURCES`, `release.py` makes and tries such a package, and
     refuses a manifest that names a source or build packages.
  9. `spam`'s suites take `slopsh`, `slopbox` and `slopnet` from the SDK's test image, which
     now has `slopnet` for that, and build `slophello` from a copy of its source. The SDK also
     has `kernel-module.py`, which takes network modules from the kernel that the caller names.
     The SDK stays version 2, which is not published yet.
  10. The SDK's own `spam` is the program that `SDK_SPAM` in the `Makefile` names.
- **Alternatives:** a compiled library works only with exactly the rustc that made it. The
  archives that GitHub makes of a tag may change their bytes, and hold tests and documents too.
  A copy of `sloptls` inside `spam`, or a Git submodule, would hide which version is used.
- **Limits:**
  - A correction in `sloptls` reaches `spam` only when `spam` pins the new archive and is
    released again.
  - `make clean` in a component's repository keeps the unpacked library. When its lock or one of
    its files changes, make stops and says to delete the directory.
  - The Rust steps of the shared CI have not run on GitHub yet, only their scripts here.

## D-253 — slopcc's own suites move with it; the slopcc build of the components stays

- **Date:** 2026-12-23 · **Status:** the owner approved the step
  ([DECENTRALIZATION.md](DECENTRALIZATION.md), phase 3C); the details are proposed for review.
- **Problem:** `slopcc` moves to its own repository, but many of its suites compile, run or
  boot the other components. The rules of all of them were in `slopcc/`.
- **Choice:**
  1. What a suite tests decides where it runs. The full list is in
     [slopcc's TESTING.md](https://github.com/Slopinux/slopcc/blob/main/docs/slopcc/TESTING.md#where-each-suite-runs-after-the-move).

     | Group | Tests | Needs | Runs in |
     |---|---|---|---|
     | A: 26 targets, such as `slopcc-test`, `slopld-test`, `slopcc-selfhost` | the compiler | the SDK | slopcc's repository |
     | B: such as `slopcc-diff`, `slopas-diff`, `slopcc-ubsan-libc`, `slopcc-packages` | the compiler, on the components' sources | also a checkout of this repository at a pinned commit | slopcc's repository |
     | C: `slopcc-libc*`, `*-slopcc`, `run-test-*-slopcc` | the components as compiled by `slopcc` | the components and a `slopcc` | here, with a pinned package |

  2. The rules of group C are in `slopcc-build/`, their scripts in `tests/slopcc-build/`.
     `slopcc/` uses nothing of them, so it can move with its rules as they are.
     `slopcc-packages` therefore builds `slophello` itself, as its recipe does.
  3. Group C takes the compiler from one variable, `SLOPB_TOOLS`, a directory with `slopcc`,
     `slopas`, `sloparc` and `slopld`. The default is still the one built here.
  4. The hashes of the tools are kept beside the build (`build/slop.tools`), and other tools
     make it again. File times are not enough: a package can be older than the build.
  5. `make slopcc-pinned-test` runs group C with the tools of the prepared package and
     requires the same bytes, and a failure with missing and wrong tools.
- **Alternatives:** moving group C too would make `slopcc`'s repository test every component's
  programs, and a change to a component would be tested with `slopcc` only later. Leaving
  group B here would let a change in `slopcc` be released without them. Putting the
  components' sources into the SDK for group B would change the SDK with every commit; the
  suites also read this repository's build rules.
- **Limits:** the default is still the `slopcc` built here. Of group B, `slopcc-diff`,
  `slopcc-parse`, `slopas-diff`, `slopld-diff` and `sloparc-test` ran by hand in a separate
  checkout with a `slopcc` built from the SDK alone (`SLOPCC_TOOLS`); how slopcc's repository
  does this is still to be written. The compiler in the package is `slopcc` compiled by itself, today's
  default is compiled by GCC; `slopcc-libc-stage2` requires both to make the same build. In
  `make check` nine suites of group C now start after `slopcc`'s own; they were before and
  between them. What is missing for the move is in [DECENTRALIZATION.md](DECENTRALIZATION.md), phase 3C.

## D-252 — A fix in a shared library means a new release of every program that contains it

- **Date:** 2026-12-23 · **Status:** proposed for the owners' review. The plan asks for it
  before the first component moves ([DECENTRALIZATION.md](DECENTRALIZATION.md), phase 4).
- **Problem:** all programs are static. While everything is built from one tree, a fix in
  `sloplibc`, `slopcrypto` or `sloptls` reaches all of them with the next build. With separate
  repositories a component keeps the SDK it pinned, and nobody would notice that one still
  ships the faulty code.
- **Choice:** every package that contains the library is released again with a higher version, in
  a fixed order: the fix and the SDK, the packages of this repository, `slopcc`, the other
  components, then the locks and images. Then the faulty versions are withdrawn. "After a fix in a
  shared library" in DECENTRALIZATION.md has the steps and the table of who uses which library.
  One loop over the lock files shows a component that was forgotten.
- **Alternatives:** shared libraries would need one fix only, but the audit allows no
  interpreter and no `DT_NEEDED`, and that rule is not up for discussion here. Releasing only
  the programs that call the faulty function saves work, but needs a call graph of each release,
  and a mistake in it stays hidden.
- **Limits:**
  - The steps are written down, not automated, and were not tried: no SDK and no base package is
    published yet.
  - The programs of an installed image are not installed packages. `spam upgrade` does not change
    them and `spam check` does not warn about them. They change with a new image, or for logins
    with `spam install NAME` (D-243).
  - A faulty `slopcc` cannot be withdrawn yet, because `admin.py` in `spam-tools` has no
    `--ignore-dependents` and recipes need `slopcc`.
  - Programs that users compiled themselves are not found by any of this.

## D-251 — Every image has a report of what is in it

- **Date:** 2026-12-23 · **Status:** the owner approved the step
  ([DECENTRALIZATION.md](DECENTRALIZATION.md), phase 2 item 4); the details are proposed for
  review.
- **Problem:** nobody could see from a finished image which package and version a file comes
  from, or whether a file is in it that should not be.
- **Choice:**
  1. The build of each of the four images writes `IMAGE.report` beside it, for development
     and for releases: a text table with one sorted line for each file, link, directory, FIFO
     and device. It is not in the image, and the images keep their bytes.
  2. A line has the path, type, mode, SHA-256, package, version, audit result and source. The
     SHA-256 is that of the bytes in the image, for example with the text that Live adds to a
     unit. A file from no package names its file in this repository or in `build/`, or the
     script that made it. The package of a program is the one that SPAM says owns the file. If
     `packages/base.toml` has the program in another package, no image is built. The files, their
     packages and the versions are those of one generation of the profile. If SPAM changes the
     profile during the build, there is no image, because the report could name another version
     than the one in it.
  3. The report covers the FAT partition, the ISO files and the root filesystem. The SHA-256
     of the whole image is at the top, so a report of another image is noticed. The disk
     inside the installer is one line with its SHA-256 and the name of its own report,
     `slopinux.iso.disk.report`, which every build of the installer writes beside the ISO.
     The report of `slopinux.img` is not enough: `disk.lock` and `installer.lock` can both be
     valid and select different versions, and then it describes another disk than the one
     that people install. An image, its reports and the
     tree it is made from are in a private directory. The image and its reports, for Stage 6 also
     the tree, which `base-commands-test` reads, replace the old ones as one set (D-250 item 7): if
     one of them cannot be replaced, all stay. A link or directory in the place of a file is
     refused, and so is a link or file in that of the tree, and a tree that overlaps the image or
     the programs. Of two builds at the same time, one replaces its whole set after the other. The
     installer reads `slopinux.img` once, together with its report, while no other
     build can replace them, so both reports are about the disk that is in it.
  4. A package has no linker map, and three of the seven checks of the ELF audit need it. The
     report's `4/7` says that the other four passed on exactly the bytes in the image: static
     x86-64 program, no dynamic sections, no undefined symbols, no host paths. If one fails,
     no image is built. They run on every file that is placed as a program, whatever it
     contains, and also for development images, so `4/7` always means the same.
  5. The full audit is unchanged and still needs the map. `make` runs it on every program
     before an image or a package is made from it.
  6. Tests read the finished images with `debugfs`, `mcopy` and `xorriso`, without the code
     that writes the report, and require the same entries. They show that a changed, an
     additional and a missing entry are noticed. For the installer they also take the disk out
     of the ISO and compare it with its report. If that report is missing, is about another
     disk, has a wrong entry or is not named in the report of the ISO, the check fails.
- **Alternatives:** refusing a set of images whose installer has another disk would need no
  additional file, but the locks of the disk and the installer could then only change together, and an ISO alone
  would still not come with the report of its disk. Running all seven checks when a map happens
  to be in `build/bin` would make the report depend on more than the image. Putting maps into
  packages would allow the full audit later, but a map names the paths of the build host and
  would have to be trusted as well. JSON is harder to read and to compare.
- **Limits:**
  - `4/7` alone does not prove that a program contains no foreign code. For that, the program
    has to be packed from an audited build, which only the publisher sees.
  - Owners of files are not in the report.
  - The boot sectors, partition tables and other data outside files are covered only by the
    SHA-256 of the image.
  - The report is not signed.
  - The Stage 6 tree is a directory and cannot be replaced in one step. After `kill -9` or a crash
    it can be missing, or newer than the image, until the image is built again.

## D-250 — A released image is built from the inputs its lock file names

- **Date:** 2026-12-23 · **Status:** the owner approved the step
  ([DECENTRALIZATION.md](DECENTRALIZATION.md), phase 2 item 3); the details are proposed for
  review.
- **Problem:** an image must say exactly what it is made of, and a build must not take
  whatever is newest or happens to be in `build/bin`.
- **Choice:**
  1. The profile of an image is what D-247 made: `STAGE6`, `DISK` and `LIVE` in
     `scripts/stage10.py`. Its packages follow from its programs and `packages/base.toml`, so
     there is no second list. `scripts/locked_image.py` adds only the tools of each image.
  2. A lock is a text file, `packages/IMAGE.lock`, with one sorted line for each input: `KIND NAME
     VERSION SHA256`. It names the packages, the SPAM repository with the SHA-256 of its root
     metadata, the kernel, each kernel module and their load order, the loader, each file of
     `config/slop` that is in the image, the scripts that write it, which decide modes, links and
     accounts, the ELF audit, whose results are in the report about it, and the versions of the
     tools that write it: `mke2fs` and its configuration file, `mkfs.fat`, `mcopy`, `xorriso`,
     Python and zlib. A loader, a module and a file have no version of their own; their SHA-256 is
     enough. The line `places` has a digest of where `packages/base.toml` says each program of the
     image is in which package: another place could be another file of the same archives. A program
     with two places is refused, and so is a place that is not a plain path inside a package, such
     as an absolute one: the file there could change without the lock. The rest of that file, such
     as the version for the next release, changes no lock.
  3. `locked_image.py build` copies the kernel, loader, modules, `mke2fs.conf`, the files of
     `config/slop` and the scripts, installs the locked versions into an empty SPAM state,
     compares everything with the lock and only then builds, with the same functions as every
     other image. Whatever is missing, different or additional is listed and stops the build. The
     previous image stays. The copies are compared and used, so a file that changes during the
     build cannot get into the image. Each program must be from the package that
     `packages/base.toml` names. The tools cannot be copied, so their versions are compared again
     after the build.
  4. It works in a directory of its own that has no `bin`, so it cannot fall back to
     `build/bin`.
  5. A newer version in the repository does not stop the build and changes nothing: the
     locked version is still taken. Otherwise every release of a package would make the
     existing locks useless.
  6. Only `locked_image.py write` writes a lock, and only it looks for the newest versions. A
     lock that is not exactly as this command writes it is refused. Before it writes one, it
     builds the image from these inputs once and throws it away. So there is no lock for an image
     that cannot be built, for example because a package does not have a program at the place
     that `packages/base.toml` names. `make image-locks` takes as long as `make locked-images`.
  7. For the owners there are `make image-locks` and `make locked-images`, for the disk, the
     installer and Live together. Each replaces all three files or none. The installer builds
     its disk again from its own lock. Both run `scripts/locked_set.py`, and every other build of
     an image replaces its files with the same functions, those in `scripts/file_set.py`:
     - It checks the place before it makes or removes anything. Images go below `build/`, locks
       into this repository. Only a regular file is replaced, not a directory or a link.
     - It works in a new directory below `build/` and removes only that one. All files that
       `locked_image.py` leaves there are one set.
     - The old files get a second link there before the first one is replaced. If a
       replacement fails, or Ctrl-C, SIGTERM or SIGHUP comes in between, all old files are put
       back and files that were not there before are removed. If that fails too, the directory
       with the old files stays and the message names it.
     - Runs in the same checkout replace their sets one after the other. A build copies all
       locks before it uses the first, and not while another run replaces them. For both, a run
       locks the directory of the checkout with `flock`. That lock ends with the program.
     - The locks are written one after the other. Before they replace the old ones, what several
       of them name must be the same in all, and the tools and the files of this repository must
       still be as the locks say. Otherwise the old locks stay and the command has to run again.
     - It writes no byte of an image, so it is not in the locks.
  8. Images for development and CI are built from this tree as before. Every program is
     static, so a change in sloplibc changes all packages, and no lock could follow that.
- **Alternatives:** TOML would need a writer, which Python does not have. SPAM's own
  `lock.json` (D-135) has the packages only, and all in one line. Stopping when a newer
  version exists would find forgotten updates, but `make image-locks` and `git diff` show
  them too.
- **Limits:**
  - The tests use a repository and keys of their own, never the committed locks. Those name the scripts that
    write an image, so after a change of one of these an image can only be built from the commit of the locks
    or with new ones.
  - The Stage 6 image contains test programs and public passwords and is never released. Its
    lock is made in a test only, and names no kernel because the image contains none.
  - Tools are compared by version, not by content, and only those that write the image. Other
    settings of the host, for example `/etc/mtools.conf`, are not compared. So the lock and the
    images belong on the same system, best with the package snapshot of CI.
  - The configuration and the scripts come from the checkout, not from a package. After a change
    in one of them the images need new locks, even if no byte of an image changes. So locks are
    written and used on the same commit, or on one that changed none of these files.
  - The `spam` that installs the packages is the one built from this tree.
  - Python loads the scripts when the program starts, a moment before they are copied and
    compared. A script that changes in that moment is not noticed.
  - The kernel is the one of Arch Linux. A kernel of our own is a decision for the owner.
  - A base package that needs another package outside the image is refused.
  - A set can be mixed after `kill -9`, a crash or a power failure between two replacements,
    which are three renames in a row. The old files are then in `build/locked-set-*/old`; after
    a power failure nothing is certain, because nothing is synced to the disk. Running the
    command again gives a whole set.
  - Only these two commands wait for each other. Whoever copies the locks or images with another
    program has to do it when neither runs.
  - The files are renamed, so `build/` and the place of the locks must be on one filesystem.
    Otherwise the command fails and changes nothing.

## D-249 — One way to write and test every component's repository (amends D-246)

- **Date:** 2026-12-23 · **Status:** the owner approved the step
  ([DECENTRALIZATION.md](DECENTRALIZATION.md), phase 4); the details are proposed for review.
- **Problem:** D-246 prepared the repository of `slopfetch`. Its tools named that component, and
  its Makefile, CI and rules would have been copied six times. `slopbox` is the next one, and the
  others follow at the same time.
- **Choice:**
  1. What differs is in files of the component, in `<component>/repository/`. `split.toml` lists
     what moves, what is copied because others here need it too, and what stays in spite of
     its name. No path may be, or be below, one of another list. `settings.mk` has the version,
     programs, sources and boot tests, and `make check` fails on a `*-ubsan` program that it does
     not name. So two
     components can be added at the same time without a conflict in the tools.
  2. The files that every repository needs are once in `scripts/component-repository/`, and
     `split-component.py` puts the component's name into them: a Makefile that only fetches the
     SDK, the CI, the agent rules and the build and release instructions.
  3. The main targets are in the SDK, in `component.mk`. It uses the scripts of this repository:
     `analyze.sh`, and `ubsan-check.sh`, which was a part of `ubsan-trap-test.sh`. A correction
     reaches a component with its next SDK. `make release` refuses every `BUILD` but `build/`, from
     which it takes the files: otherwise it would audit one program and package another.
  4. A rule names a shared script as `$(SCRIPTS)/NAME`, which is `scripts` here and `sdk` there.
     So `slopbox`'s find race test boots in both places from the same rule and the same bytes.
  5. Every component with a `split.toml` gets a target `split-test-NAME`, and `run-test-sdk`
     boots it. What is the same for all is tested with `slopfetch` only. For the others the
     test is short: the same bytes when written again, the ordinary build's programs, one trial
     release, and the host suite with the program of the recipe.
  6. The version of `slopbox` is `RELEASE_VERSION` in its `settings.mk`, and only there, because
     the program does not print one. The first release is 0.1.0.
- **Alternatives:** a complete set of files per component, as D-246 had it, makes each repository
  easy to read here, but a correction needs seven edits. A table of all components in
  `split-component.py` is one place where all branches would meet. A `--version` option for
  `slopbox` would change the program only for its release. Running the whole `make check` of each
  new repository here would test the same bytes twice.
- **Limits:**
  - The shared files are copies once a repository exists: later changes to
    `scripts/component-repository/` do not reach it. Changes to `component.mk` need a new SDK.
  - `hostcaps.py` and its test are in two repositories after the move and can become different.
  - `packages/base.toml` also names a version of `slopbox`, until its entry is removed (step 9 of
    the move). No test compares the two.
  - `component.mk` was written for components in C. A component in Rust brings its library and
    its Clippy targets through its `rules.mk`, but nobody has tried a whole one yet.
  - `slopbox`'s commands need links in the images, so a new command is a change in both
    repositories.
  - A package has no UBSan build. When a component has moved, `run-test-slopinit-ubsan`,
    `run-test-login-ubsan` and `run-test-stage6-system-ubsan` boot its ordinary program. Its
    UBSan build is then tested only by the suites of its own repository, not in a whole image.

## D-248 — The SDK also has what components' tests link and sloplibc's source

- **Date:** 2026-12-23 · **Status:** the owner approved the step
  ([DECENTRALIZATION.md](DECENTRALIZATION.md), phases 3C and 4); the details are proposed for
  review.
- **Problem:** with the SDK of D-238 and D-240 a component builds its programs, but not its
  UBSan builds and one other test program, and `slopcc` cannot compile itself: they need
  files that stay in this repository.
- **Choice:**
  1. The SDK gets `test/`: `libsloplibc-ubsan.a`, `libslopcrypto-ubsan.a` and
     `rsa-test-entry.o`, `slopcrypto`'s `rsa.c` with its test-only entry (D-110), which
     `sloptls-trace` links. `sdk.mk` gives them the variable names of the ordinary build, so
     the components' rules are unchanged. There is no UBSan `start.o`: it is assembly, and
     both builds make the same bytes.
  2. `test/` is a directory of its own, and no rule for a production program names it.
     `make sdk-test` fails if a production build uses it: it reads the commands and the
     dependency files. In a component's repository `make check` and `make release` run
     `sdk-parts-check` for this, but only for `RELEASE_PROGRAMS`, not for libraries or `slopcc`'s
     packages.
  3. `sdk.mk` has the audit rule for `*-ubsan` programs that is in the top Makefile here.
     The audit is the same one.
  4. The SDK gets `source/sloplibc/`: the C and assembly sources, all headers and the build
     rules of `sloplibc`, without its tests. `slopcc`'s second and third stage and its
     package need exactly these. A Makefile copies the directory to `sloplibc/`, because the
     package's build script names the files so. No `-I` option finds the private headers.
  5. Small ties are cut in the components: `sandbox-probe.c` has its own system call stub, and
     `slopgfx`'s check of what it is built from knows the SDK's names.
  6. `make sdk-test` builds 25 test programs and `slopcc`'s stage 2 outside this repository
     and requires the bytes of the ordinary build.
- **Alternatives:** a second archive for the source would keep 155 kB out of the other
  components' SDK, but needs its own version, pin and release, and could be paired with a
  `libsloplibc.a` made from other source. Compiling the UBSan libraries in each component
  needs all sources there. Copying `hostcaps.py` and `dnsserver.py` into `slopbox` and `spam`
  now would only make two copies in one repository; they are copied when the component moves.
- **Limits:** the archive grows from 1.57 to 1.88 MB. The UBSan and other builds of `sloplibc`
  with the debug allocator are not in it: only `slopcc`'s suites use them, and phase 3C first
  decides which of those move. Any change to a source of `sloplibc` now changes the SDK, also
  one that leaves the library's bytes alone.

## D-247 — One function prepares the root tree of every image (amends D-237)

- **Date:** 2026-12-23 · **Status:** the owner approved the step
  ([DECENTRALIZATION.md](DECENTRALIZATION.md), phase 2 item 2); the details are proposed for
  review.
- **Problem:** `make-stage6-root-image.sh` wrote the root tree of the Stage 6 image and
  `scripts/stage10.py` those of the disk and of Live, each with its own list of programs,
  slopbox links and modes. The next steps give each image a profile, a lock file and a
  report of its files, and would have had to do that twice.
- **Choice:**
  1. `prepare_tree` in `scripts/stage10.py` writes all three trees. The installer has no
     system tree of its own: it carries the finished disk image.
  2. What differs is data: `STAGE6`, `DISK` and `LIVE` name `/init`, the programs, units,
     accounts, extra files and modes. Slopbox links, directories and common modes are
     listed once. A tree without `passwd`, `group` or `shadow` stops the build.
  3. It returns the regular files it placed, with path, source and mode, for the later
     report. Links, directories and FIFOs are not in that list. No mode comes from the
     checkout, so its umask does not change an image.
  4. One small function, `program`, says where a program is: in a `bin` directory or in an
     installed SPAM profile. At first only the Stage 6 tree could be made from a profile, with
     the option `--installed`: the disk also needs `stage10-firstboot`, which its package has
     in `libexec/`, where the function looked only for `passwd`. Since D-250 it takes the places
     from `packages/base.toml` and works for all three trees.
  5. `make-stage6-root-image.sh` is gone; `stage10.py stage6` replaces it. As a wrapper it
     would only have passed its arguments on. The refused paths, the check for missing
     programs and `spam check` before the image is touched are the same.
  6. The unit directory and the overlay are no longer arguments, because every caller passed
     the same ones. Units are named one by one, and `stage10-test` fails if one in
     `config/slop/services-stage6` is not named.
  7. The disk's tree already has `passwd` as 4755, so that the list is right. Before, only
     `make-disk-image.sh` set it. The image is the same.
- **Evidence:** the Stage 6 image, its UBSan build, both slopcc builds of it, the disk, the
  installer and Live are byte-identical before and after.
- **Alternatives:** a separate module for the tree would be one more file, and the plan
  names `stage10.py`. Reading the slopbox links from `BASE_COMMANDS` in `release.py` would
  save the second list, but `base-commands-test` compares the two to find a mistake in
  either.
- **Limits:**
  - The test images made by `make-slopinit-initramfs.sh` and `make-sdk-image.py` keep their
    own lists.

## D-246 — A component's repository is written by a script and tested here first

- **Date:** 2026-12-23 · **Status:** the owner approved the step
  ([DECENTRALIZATION.md](DECENTRALIZATION.md), phase 3B); the details are proposed for
  review.
- **Problem:** `slopfetch` moves to its own repository with its history, and six more
  components follow. A move by hand cannot be reviewed or repeated, and a forgotten file or a
  hidden need for this repository would show only afterwards.
- **Choice:**
  1. `scripts/split-component.py` writes the new repository from commits of this one. `PATHS`
     in it lists what belongs to the component. It refuses a path without files, and a file
     with the component's name in its path that no entry covers.
  2. The result has two branches. `main` is the history: the commits that `git log -- PATHS`
     lists, with their author, dates and message. Git leaves out commits of a merged branch if the
     merge has the other side's version of these paths. So of the same change on two branches one
     is there, and a change that a merge dropped is not. `build/slopinux-sdk` adds one commit that
     makes the repository build on its own, so that the owner can review it as a pull request.
  3. Files keep their paths, so `vars.mk`, `rules.mk` and the tests work in both places
     unchanged. What only the new repository needs (Makefile, CI, recipe, README, agent rules)
     is in `<component>/repository/` here, and that one commit moves it to the top.
  4. The address and SHA-256 of the published SDK and the commit of the shared CI are
     arguments, because they exist only after an owner's release. The commit also turns links
     to documents that stay here into web addresses.
  5. The same commits and arguments give the same commit IDs. When this repository has moved
     on, another run usually only adds commits to `main`. But if a merge brought a change that was
     here already, `main` can have the other of the two commits, and changed lists change the whole
     history. A push is never forced: D-262 says how a repository that has a `main` is written
     again. The one new commit has the author, date and model credit of the last change to
     `<component>/repository/`. The script uses the network only for D-262, pushes nothing and
     refuses a shallow clone.
  6. `make split-test` writes the repository from the working tree and runs its `make check`
     and `make release` with the SDK archive of the same build. The program must equal the
     ordinary build's, and the recipe must also compile a source file that is added.
     `make run-test-sdk` boots it with the new repository's `make run-tests`.
- **Alternatives:** `git subtree split` moves one directory to the top and cannot take tests
  and documents along. `git filter-repo` is another tool to install for what `git fast-export`
  does with a list of paths. A copy without history loses who wrote what and why. Templates
  outside the component would not be in its history. Writing `sdk.lock` by hand is a step
  that no test sees.
- **Limits:**
  - `#123` in an old message means an issue or pull request of `Slopinux/slopinux`; the new
    repository's README says so. Signatures of old commits are lost, because their IDs change.
  - The history starts at the paths as they are now, unless `split.toml` names former ones
    (D-264). What a component once had in shared
    files, such as the old `Makefile` and `docs/TESTING.md`, stays only here.
  - The check for forgotten files goes by name. A file without the component's name is
    noticed only if a test needs it.
  - The recipe's commands run on the host with this build's `slopsh`, `slopcc` and C
    library, not in SPAM's sandbox and not with the published `slopcc` package.
  - The new repository's CI does not check the model credit in commits
    (`check-attribution.py`).
  - `slopfetch-test-slopcc` stays here until 3C decides where it runs (it went with the files, D-268).

## D-245 — One file defines the packages of the base system

- **Date:** 2026-12-23 · **Status:** the owner approved the step
  ([DECENTRALIZATION.md](DECENTRALIZATION.md), phase 1 item 4); the details are proposed for
  review.
- **Problem:** images are to be built from packages (phase 2), but only the packages of the
  Stage 6 programs were defined, and only in the code of a test. `slopnet`, `slopfetch`,
  `spam`, `slopgfx` and the two Stage 10 programs had no package here.
- **Choice:**
  1. `packages/base.toml` has the version, the description and the programs of each package,
     with each program's place in it. Everything else is the same for all of them and is in
     `packages/package.toml.in`.
  2. `make packages` writes the trees for `spam package` to `build/packages/NAME/`, with
     `SHA256SUMS`, from the audited programs in `build/bin`. It signs and publishes nothing.
  3. The Stage 10 programs are one package each (D-264), and are in `libexec/`: each is only
     the `/init` of an image and refuses to run as anything else.
  4. The two test programs of the Stage 6 image are one package each (D-265), marked
     `test-only`. `make packages` leaves them out.
  5. All versions start at 0.1.0. `slopfetch` is 0.1.3, because 0.1.0 to 0.1.2 were
     published in the retired `main` repository.
  6. `make base-commands-test` requires every program of the Stage 6 image, the disk, the
     installer and Live to be in exactly one package, every packaged program to be in an
     image, and no `test-only` package in the last three. It runs `stage10.py` with files
     that contain only their own name, so it reads no script. It also compares the written
     packages with `build/bin` and audits them again.
  7. `make stage6-packages-test` packs, publishes and installs all packages together, in a
     version of its own.
- **Alternatives:** a `package.toml` for each package would repeat the same ten lines eleven
  times. A definition in each component's directory would move with the component, but the
  test needs all of them, and a component that moves gets its own `package.toml.in` for
  `release.py prepare` (D-241) anyway; its entry here is then removed.
- **Limits:**
  - These are binary packages only. There are no recipes, so `spam build` cannot build them
    inside Slopinux.
  - The images still take their programs from `build/bin`; that changes in phase 2.
  - No package names a dependency, although `slopgfx login` needs `/bin/login-verify` from
    the image.
  - `slopfetch --version` still prints 0.1.2. Its `VERSION` has to be raised before the
    package is released.
  - `live-session` and `load-gpu-modules` stay parts of the Live image (D-243), and the
    configuration, the kernel and its modules are in no package.

## D-244 — CI boots the disk, the installer and Live through UEFI (amends D-085)

- **Date:** 2026-12-23 · **Status:** the owner approved the step
  ([DECENTRALIZATION.md](DECENTRALIZATION.md), phase 2 item 1); the details are proposed for
  review. The job runs on GitHub for the first time with its pull request.
- **Problem:** the next steps change how the disk, the installer and Live are built. CI
  checked the layout of the disk but booted none of the three, so only an agent who ran
  `run-test-stage10` and `run-test-live` by hand would have noticed a medium that does not
  boot.
- **Choice:**
  1. One more CI job, `make run-tests-media`, runs both suites side by side. The target is
     not part of `make run-tests`, so a developer without the media tools can still run that.
  2. The job is one more entry of the existing job list, so it has the same container,
     package snapshot, ordinary user, KVM rule, artifact and documentation-only rule as the
     others. Its entry names what only this job needs: the packages `clang`, `lld`,
     `dosfstools`, `mtools`, `libisoburn` and `edk2-ovmf`, and the Git submodule `slopboot`.
  3. It builds `iso` and `live-iso` instead of everything. On four processors of the
     developer host the build took 33 s and the suites 3.5 minutes.
  4. Both suites write the console of every boot, and Live its screenshots, to `build/logs/`,
     which CI keeps for 14 days.
  5. Live's limit for one boot is 240 s instead of 180 s, which is D-081's rule for the
     slowest boot measured without KVM.
  6. `check-parts-test` fails if the job or one of its suites disappears, or if the job may
     run without KVM.
- **Alternatives:** putting the suites into the `make run-tests` job needs no ninth machine,
  but then that job installs a second compiler and gets longer.
  A separate workflow file would repeat the container and all setup steps. Running it only
  when a file of the images changed would miss a fault in a program or in the kernel
  package.
- **Limits:** the firmware is QEMU's OVMF, not a real machine. The suites have not run on
  GitHub's slower machines without KVM; a manual run with `tcg` measures that. A change in
  SlopBoot reaches CI only when the pinned commit here changes.

## D-243 — A package must not hide a system command (amends D-237)

- **Date:** 2026-12-23 · **Status:** the owner approved the step
  ([DECENTRALIZATION.md](DECENTRALIZATION.md), phase 1 item 3); the details are proposed for
  review.
- **Problem:** the login `PATH` has the programs installed with SPAM before `/bin` (D-093).
  A package with `bin/passwd` would therefore replace `/bin/passwd` for every user, and
  could not work: `passwd` needs the set-user-ID bit, which a package cannot hold (D-096).
  Any package with `bin/ls` would replace `ls`.
- **Choice:**
  1. The base commands are the names in `/bin` of the Stage 6 image, the disk and Live,
     `slopbox`'s links included, without the two test programs of the Stage 6 image. Each
     belongs to one package, and only that package may have it in `bin/`. So a newer
     `slopsh` package may replace `slopsh`, which is what an update is for.
  2. `passwd` is in `bin/` of no package. The `slopuser` package has it as `libexec/passwd`,
     which is on no `PATH`. The image build alone copies it to `/bin/passwd`, mode 4755.
     `live-session` and `load-gpu-modules` are in no package either: they are parts of the
     Live image.
  3. The list is `BASE_COMMANDS` in `scripts/release.py`, and the function that writes a
     package's tree refuses a package that breaks the rule. The packages of `spam/recipes/`
     and of the Stage 6 test are written by it, and through the SDK those of components
     with a repository of their own.
  4. `make base-commands-test` compares the list with `/bin` of the images in both
     directions and requires that no set-user-ID program has a package.
  5. `make run-test-stage6-packages` installs `slopuser`, updates it and goes back, and an
     ordinary user changes her password after each step. It also installs a package with
     `bin/passwd` and requires the same check to fail.
  6. `login-verify` (D-239) is `bin/login-verify` in the `slopuser` package, because
     `slopgfx` needs it from there. It hides nothing: `slopgfx` starts `/bin/login-verify`
     by its path, and for anybody but root it stops at once. The Stage 6 image still does
     not contain it, because nothing there uses it.
- **Alternatives:** `/bin` first in `PATH` would hide every update of a base program that
  SPAM installs. Forbidding all base commands in packages would do the same. A check in SPAM
  at install time would also cover packages of others; it changes SPAM for its users and is
  left to the owner.
- **Limits:**
  - SPAM installs a package that breaks the rule, if somebody else made it. In the system
    scope only root can do that; in the user scope it affects that user alone.
  - The list is written by hand. The test fails when an image gets a command that is not
    in it.
  - `release.py prepare` checks the files of the package, not what its recipe installs. Here
    `split-test` and `run-test-slopcc-package` compare the two; a component's own repository does
    not.
  - The list comes with the SDK. A component with an older SDK does not know newer commands.
  - An installed base program is used by logins only. Services, `init` and programs started
    by a fixed path still use `/bin`, and a new image does not replace an older version
    in the profile.

## D-242 — Shared CI for components in their own repositories

- **Date:** 2026-12-23 · **Status:** the owner approved the step
  ([DECENTRALIZATION.md](DECENTRALIZATION.md), phase 3A); the details are proposed for
  review. The two new workflows run on GitHub for the first time after they are on `main`.
- **Problem:** `slophello`'s repository has its own copy of the CI: the container, the
  package snapshot, the ordinary user, a full build of this repository for the SDK, and a
  test that the copy still names the same tools. Six more repositories would copy it again.
- **Choice:**
  1. `.github/workflows/component.yml` is a reusable workflow. A component's workflow calls
     it at a full commit SHA of this repository and contains nothing else. It runs `make
     check`, `make run-tests` and `make release` in the container of `ci.yml`, as an
     ordinary user.
  2. It has read access only, takes no secret and publishes nothing. For a tag
     `vMAJOR.MINOR.PATCH` on `main` it keeps the unsigned release as a tar in the artifact
     `release`; an owner checks and signs it ([LIVE-REPO.md](spam/LIVE-REPO.md#publishing)).
  3. A component's repository pins the SDK in `sdk.lock`, one line with the SHA-256 and the
     URL of the archive. Its Makefile fetches the archive when `sdk/` is missing or older
     than the lock, and unpacks it only if the SHA-256 is right.
  4. An owner publishes an SDK with the tag `sdk-N` on a commit of `main`.
     `sdk-release.yml` builds nothing: it releases the archive that this commit's own CI run
     on `main` built and tested, and fails if there is no such run or N is not the archive's
     version.
  5. `make component-ci-test` compares the image and the snapshot of the two workflows. It
     fails if `component.yml` gets more permissions or a secret, and if `sdk-release.yml` could
     publish anything but the archive that a successful run of `ci.yml` on `main` kept for the
     tagged commit.
- **Alternatives:** a template that each repository copies drifts apart. Building the SDK in
  each component's CI takes longer than the component itself, needs Rust, and tests an
  SDK that nobody else uses. A Git submodule brings the whole repository. Signing in CI needs a
  key on GitHub, which the owners have ruled out for production.
- **Limits:** whoever can push a tag here can publish an SDK, but only one that CI built from
  `main`. GitHub could replace a release's file; every component would then refuse it,
  because the SHA-256 is in its own repository. An update of `component.yml` or of the SDK
  reaches a component only when its pin is changed. `component.yml` installs no Rust, so
  `sloptls` and `spam` need an addition to it when they move.

## D-241 — One release generator for every component

- **Date:** 2026-12-23 · **Status:** the owner approved the step
  ([DECENTRALIZATION.md](DECENTRALIZATION.md), phase 3A); the details are proposed for
  review.
- **Problem:** two programs wrote source archives, recipes and package trees: one here for
  `slopcc`, one in `slophello`'s repository. Each new repository would have added a copy,
  with its own trial release.
- **Choice:** `scripts/release.py`, one file that needs only Python 3.11, so that the SDK can
  hold a copy.
  1. `prepare` fills in a component's `package.toml.in` and `build.sh.in` and writes the
     inputs of `spam package` for the package and for the recipe, with `SHA256SUMS`. Both
     have the same `package.toml`, so the package has the metadata that `spam build` gives
     it, except `[local-build]` (D-219).
  2. The version is an argument, `MAJOR.MINOR.PATCH`, and appears in the templates only as
     `@VERSION@`. The versions of the recipes in `spam/recipes/` are in
     `make-slopcc-packages.py`, which uses the same functions.
  3. Sources keep their path in the archive. Only regular files are read, by plain relative
     names; modes, owners, times and order are fixed.
  4. `try` makes a complete release with keys of its own in a directory below `build/` that
     it removes. With `--previous` the client also updates from an earlier version and goes
     back to it.
  5. It has no way to sign a real release and reads no key but its own. An owner signs the
     prepared inputs with `spam package` ([LIVE-REPO.md](spam/LIVE-REPO.md#publishing)).
- **Alternatives:** a generator in each repository drifts apart. A list of sources and
  programs in a file would be a second format beside `package.toml`; the component's
  Makefile has these lists already. Building the package with `spam build` needs Slopinux,
  so it stays a QEMU test.
- **Limits:** the bytes of the source archive can differ with another Python or zlib, so
  prepare a release once, in the pinned container. `SHA256SUMS` has no modes; `try` refuses
  a program in `bin/` that lost its own. The trial repository holds one component, so a
  package with runtime dependencies cannot be tried. The previous version is prepared
  again, not downloaded. `prepare` fills in no list of objects, which `slopcc`'s recipe
  needs when it moves.

## D-240 — SDK releases: a versioned archive with a test image

- **Date:** 2026-12-23 · **Status:** the owner approved the step
  ([DECENTRALIZATION.md](DECENTRALIZATION.md), phase 3A); the details are proposed for
  review.
- **Problem:** a component in its own repository needs a fixed SDK that it can name and
  check, a way to boot its program in Slopinux, and `spam` to package it, all without this
  repository.
- **Choice:**
  1. `make sdk-archive` packs `build/sdk/` as `build/slopinux-sdk-N.tar.gz` and prints its
     SHA-256. The archive depends only on the files: sorted, owner, group and times 0,
     modes 0755 or 0644, everything in `sdk/`. A component's repository pins the address and
     the SHA-256 of the archive.
  2. N is the integer in `scripts/sdk-version`, in the SDK as `VERSION`. It is raised with
     the first change to the SDK after an archive with the current number was published.
  3. The SDK has unchanged copies of `run-qemu.sh`, `qemu-accel.sh`, `kernel-version.py`
     and `mkcpio.py`. The runner finds the others beside itself. The kernel is not in the
     SDK; `KERNEL` names the host's, with the one default in `toolchain.mk` (D-010).
  4. `image/base.cpio` is a small Slopinux: slopinit, slopctl, sloplogd, slopsh and slopbox
     with its links. `BOOT_TEST` in `sdk.mk` appends a second archive with the component's
     audited programs and its script `/test`. The kernel unpacks both in order, so a program
     also replaces the image's own of the same name. One named `slopinit` is put in as `/init`, the
     others in `/bin`.
  5. slopinit runs the script as the unit `test`. A second unit, `result`, asks PID 1 how it
     ended, prints `boot-test: PASS` or `FAIL` with the reason and powers off. The test
     passes only if the console has the whole line `[result] boot-test: PASS`. slopinit
     puts the unit's name before every line of output, so the script cannot print that line,
     and a script that fails, is killed, is missing or hangs never leads to it.
  6. `BOOT_INIT` boots an initramfs with only the program as `/init`. It must print a given
     whole line and power off.
  7. `bin/spam` is the audited program of the ordinary build. It is static and runs on the
     build host, so only a component written in Rust needs a Rust toolchain.
- **Alternatives:** one image for each component, built here, would need a new SDK for
  every new test. Running the script and printing its status in one unit would let the
  script print the success line itself. A kernel in the SDK would be a second one to keep
  up to date, and tests here use the host's.
- **Limits:**
  - The script runs as root and could write to `/dev/console` itself. The check is against
    mistakes, not against a script that wants to deceive.
  - The test image has no network, disk, login or second user. Suites that need several
    components stay here.
  - The bytes also depend on the compilers and on Python's zlib, so another host can get
    another SHA-256 from the same source. The published archive is the reference.
  - All times in the archive are 0. Unpack it with `tar -xzm`, or make does not see that a
    new SDK's headers are newer than old objects.

## D-239 — A separate program checks the password for the graphical login (amends D-216, D-217)

- **Date:** 2026-12-23 · **Status:** implemented (#478); the details are proposed for
  review. Self-review only, like the rest of the login code (D-057, D-059).
- **Problem:** `slopgfx` moves to its own repository and `slopuser` and `slopcrypto` stay
  here ([DECENTRALIZATION.md](DECENTRALIZATION.md), phase 4), but `slopgfx` compiled and
  linked their password code.
- **Options:** a library and headers from `slopuser`: every login fix would need a new
  `slopgfx` release, which would still contain the password code. A copy in `slopgfx`: two
  copies drift apart. A separate `slopuser` program: chosen. The greeter already did the
  check in a child process that returned two IDs through a pipe.
- **Choice:** `/bin/login-verify` (`slopuser/login-verify.c`), started by the greeter's
  prompt process (`slopgfx/login.c`) by that fixed path.
  - Request on descriptor 0: name, NUL, password, NUL, end of file; at most 256 and 128
    bytes. No arguments, an empty environment.
  - Answer on descriptor 1: user and group ID, 32 bits each, both zero for a refusal. Exit
    status 0 accepted, 1 refused, 2 nothing checked and nothing answered.
  - It is in the images that contain `slopgfx` (the graphics image and Live), and in the
    console-login images because their suite tests it. Console login does not use it.
- **Security review:**
  - *Who may run it.* Mode 0755, never setuid. Unless both real and effective uid are 0 it
    stops with status 2 before it reads anything, and an ordinary user could not read
    `/etc/shadow` anyway. So it is no way to guess passwords; `passwd` with its limit
    (D-194) stays the only program that checks one for an ordinary user. Root gains
    nothing: it can read the hashes.
  - *Guessing at the screen.* Unchanged. It is a local login like `login`, which D-194
    exempts from the per-account limit so that nobody can lock out the console; it neither
    reads nor changes that state. Every refused password costs one hash, a journal entry
    and two seconds, and one greeter makes one attempt.
  - *Same result for every refusal.* `login_verify` still does the check, so unknown,
    locked, expired and wrong-password accounts take the same work. The answer does not
    say why; only the root-only journal does. The greeter shows "Login incorrect" when the
    answer arrives and then waits for the program, whose exit ends the two seconds.
  - *Hostile input.* The program reads to end of file, at most one byte more than the
    longest request. A missing terminator, a third string, an extra byte or a string that
    is too long is refused with status 2 without a check. Short reads are joined.
  - *What it inherits.* Descriptors 0 and 1 are the pipes and 2 the greeter's; all others
    are closed, so it holds no framebuffer, keyboard or session pipe. Signals stay blocked
    as in the greeter. It is killed when the prompt process ends.
  - *A program that is missing or misbehaves.* The greeter accepts exactly eight bytes, end
    of file and the matching exit status within 120 s, and nothing earlier counts. For
    anything else, or if the supervisor ends, it kills the program and reports "login
    failed". No case opens a session. 120 s is far more than a hash takes on the slowest
    test machine.
  - *Password copies.* The greeter writes the password to the pipe and wipes its buffer
    before it forks, so the new process never has a copy. The program parses the request
    where it was read, without copying it; `login_verify` wipes the password, and the whole
    request is wiped before the answer. The kernel's pipe buffer is outside this, as in
    D-082.
  - *Account rules.* The program refuses uid 0 and 65534, gid 0 and every shell but
    `/bin/slopsh` ("desktop account not permitted" in the journal), and accounts that must
    change their password. The renderer checks the IDs again before it uses them, so a
    wrong answer cannot open a root session.
  - *Trust in the path.* Whoever can replace `/bin/login-verify` is root, as for
    `/bin/passwd`, which `login` starts.
- **What `slopgfx` has itself:** dropping to the answered IDs and verifying the drop, the
  D-093 login `PATH`, and a wipe function. None of them decides who may log in. The `PATH`
  rule now exists twice; both test suites compare it with the same strings.
- **Kept that way by** `tests/slopgfx/login.py`: `slopgfx`'s sources, build rules,
  dependency files and linker maps may name only `slopgfx` and `sloplibc`.
- **Limit:** request and answer are an interface between two packages. A change to either
  needs a new decision and both released together; a mismatch refuses every login.

## D-238 — A component builds from its own directory and an SDK

- **Date:** 2026-12-23 · **Status:** the owner approved the step
  ([DECENTRALIZATION.md](DECENTRALIZATION.md), phase 3A); the details are proposed for
  review.
- **Problem:** the components that move to their own repositories have to build without a
  copy of this one, and nothing showed what each still takes from it. The shared `CFLAGS`
  even find private headers of `sloplibc`, `slopinit` and `sloplog` for every component.
- **Choice:**
  1. `make sdk` writes `build/sdk/`, a plain directory: the public headers of `sloplibc`
     and `slopcrypto`, `start.o`, `libsloplibc.a`, `libslopcrypto.a`, the source of the
     Rust interface crate, the build rules, `build-step.sh`, `elf-audit.py` and
     `SHA256SUMS`. Every file is a copy; `sdk.mk` checks the sums before each build.
  2. The tools, flags and `RUST_PROGRAM` are in `scripts/toolchain.mk`. The top Makefile
     and the SDK use the same file, so the two builds cannot drift apart.
  3. A component is built with its own `vars.mk` and `rules.mk`, unchanged. They name the
     audit `$(ELF_AUDIT)` and the headers `$(SLOPLIBC_INCLUDE)`.
  4. The Rust interface is source. An rlib can be read only by the exact `rustc` that made
     it, so a compiled one would tie every component to this repository's compiler.
     `rustc` compiles it in `sdk/`, so that the library is the same as here.
  5. The audit is the same script without a new option. It accepts only linker inputs below
     `build/` of the directory above its own, so the SDK has to be `sdk/` of the
     component's repository, and `sdk.mk` copies the objects and archives into `build/`.
  6. `make sdk-test` builds each component from a copy of its directory and the SDK, and
     requires the bytes of the ordinary build.
- **Alternatives:** a Makefile of its own in each component would repeat the lists of
  objects and could differ from the build that is tested here. An option that names more
  directories for the audit would weaken it.
- **Limits:** `spam` also needs the source of `sloptls`. The SDK has no UBSan libraries.
  Its test tools, version and archive are D-240.

## D-237 — The Stage 6 root image can be built from installed packages

- **Date:** 2026-12-23 · **Status:** the owner approved the step
  ([DECENTRALIZATION.md](DECENTRALIZATION.md), phase 1 items 1 and 2); the details are
  proposed for review.
- **Problem:** images take their programs from `build/bin`. Before images are built from
  packages, a test has to show that packing, publishing and installing change nothing.
- **Choice:**
  1. `make-stage6-root-image.sh --installed SPAM STATE …` takes the programs from the
     default profile of a SPAM state directory instead of a `bin` directory. Everything
     else in the script is shared, and the normal target still passes `build/bin`.
  2. The script runs `spam check` on that state after it has copied the programs, so a
     program changed before its copy is noticed. This and the check for missing programs
     come before the image is touched.
  3. Every program is in `bin/` of its package, `slopinit` and `passwd` too, with mode
     0755. The image build alone puts `slopinit` at `/init`, makes `/bin/passwd` 4755 and
     adds slopbox's command links. A package cannot hold a set-user-ID file (D-096).
  4. `stage6-packages-test` makes the packages, keys and repository in its own directory.
     The package metadata exists only there, so no real package is defined yet.
  5. `spam package` refuses root (D-112). When the suite runs as root, as in CI, it packs
     as user 65534 and does the rest as root; nothing is skipped.
- **Alternatives:** a second image script would let the two builds drift apart. Copying
  the profile into a `bin` directory first would leave the script unchanged, but its
  programs would then be unchecked. Checking each file against its own list of hashes
  would repeat what `spam check` does.
- **Limits:** where `passwd` goes in a published package is phase 1 item 3. A valid
  package with other programs is accepted; fixed versions and hashes are phase 2.

## D-236 — CI runs `make check` in two halves and skips the suites for documentation (amends D-085, D-087)

- **Date:** 2026-12-23 · **Status:** implemented (owner request). The users, tools,
  accelerator and `make` options of D-081, D-085, D-087, D-088 and D-189 are unchanged.
- **Problem:** a CI run takes about 1.5 hours. In the last three successful runs before
  this change `make check` took 62 to 101 min and `make check (root)` 77 to 91 min, every
  other job 49 min or less. About a quarter of the commits since 2026-12-08 change
  documentation only, and waited as long.
- **Measured** (each suite of `make check` started by itself, eight at a time): slopcc's
  suites use most of the processor time. `slopcc-opt-suites` with the eleven plain suites
  it needs first is a little over half of all the work.
- **Options considered:**
  - Run only the suites of the changed component and what uses it. Not now: a fault in a
    skipped suite would appear only on `main`, and nearly everything uses sloplibc.
  - Three or more parts of `make check`. Not now: `slopcc-stage2-opt-suites` takes 37 to
    49 min by itself, so a third part would not shorten the run.
  - Drop slopcc's suites from the root job. Rejected: fewer tests.
  - Two halves, and no suites for documentation. Chosen.
- **Choices:**
  - `check-slopcc-opt` is `slopcc-opt-suites` and its eleven plain suites, which must stay
    together because the two runs share scratch directories. `check-rest` is everything
    else in `check`, so a new suite is in it without further work. `make check` itself is
    unchanged. `check-parts-test` compares the three and CI's job list.
  - A pull request whose every changed path is Markdown in `docs/`, at the top of the
    repository or a component's `README.md` skips the suites (`scripts/docs-only.py`). A
    rename counts under both names; a link or an executable file is not documentation. An
    error or a missing answer runs everything, and so does every push to `main`.
  - The attribution job makes that decision, because it already has the full history, and
    checks the decision records, the only documentation a suite reads.
- **Consequence:** a full run uses eight machines instead of six, so many runs at once
  can wait longer for a machine. A suite that starts to read a document must be added to
  the attribution job.

## D-235 — Build rules in each component's directory

- **Date:** 2026-12-23 · **Status:** the owner approved the split
  ([DECENTRALIZATION.md](DECENTRALIZATION.md), phase 0 item 2); the details are proposed
  for review.
- **Problem:** all build rules were in one `Makefile` of 5,082 lines. Unrelated changes met
  in it, most often in the long lists of `.PHONY`, `all`, `check` and `run-tests`.
- **Choice:**
  1. Each component has `<component>/vars.mk` and `<component>/rules.mk`. Rules for the
     slopcc build of other components are in `slopcc/`, and an image or suite is with the
     component it tests. What belongs to no single component stays in the `Makefile`.
  2. Two files, not one: the image rules of slopinit, slopuser, slopsh and others use each
     other's variables in their prerequisites, which make expands on reading, so no order
     of single files works. All `vars.mk` are read first.
  3. Components add to the main targets through `ALL_TARGETS`, `CHECK_TARGETS`,
     `QEMU_SUITES` and `SLOPCC_QEMU_SUITES`. The suites of `check` that need a quiet
     machine stay in the `Makefile`, where their `.WAIT` order is visible.
  4. The slopcc builds depended on `Makefile`; they now depend on all these files
     (`BUILD_FILES`).
- **Effect:** target names, commands and outputs are unchanged. The order of the
  prerequisites of `all`, `check`, `clippy` and `run-tests` changed, which shows only in
  a build without `-j`; every `.WAIT` barrier separates the same suites as before.
- **Alternatives:** one file per component with `.SECONDEXPANSION` would change how every
  prerequisite is written. Recursive make would lose the dependencies between components.

## D-234 — Status, tests and new decisions in one file per component

- **Date:** 2026-12-22 · **Status:** the owner approved splitting the shared documents;
  the details are proposed for review. Amends D-122 (one number sequence).
- **Problem:** every PR had to edit `docs/STATUS.md`, usually at the top. Repeating the 681
  merges made from 2026-12-08 to 2026-12-22 with `git merge-tree` gives 483 with
  conflicts: 432 touched STATUS.md, 130 this file and 71 TESTING.md, and 267 had conflicts
  in shared documents only. STATUS.md had grown to 9,485 lines, 8,453 of them a log, and
  every agent has to read it first.
- **Choice:**
  1. `docs/<component>/STATUS.md` holds a component's state, claims, known issues and next
     tasks; `docs/STATUS.md` is an index plus shared matters. Status files hold current
     facts only. The evidence for a change goes into its commits and PR.
  2. The old file is kept unchanged as `docs/STATUS-ARCHIVE.md` and is frozen.
  3. Tests of one component are described in `docs/<component>/TESTING.md`.
  4. New component decisions are numbered per file (`slopcc-001`) and need no index row, so
     parallel PRs on different components no longer compete for a number.
- **Alternatives:** Git's `union` merge driver for STATUS.md would hide conflicts, keep
  outdated text and does not apply to merges made on GitHub. Generated indexes would add a
  tool for little gain. Moving the log into the component files would keep its size.
- **Limits:** two PRs on the same component can still conflict, as can those that add a
  project-wide decision or edit the Makefile.

## D-226 — Check model credits on incoming PR commits

- **Date** 2026-12-21 (owner request).
- **Problem** An audit of #441 found eight DeepSeek credits with an Anthropic
  address and a merge missing its credit. Rewriting shared history would
  change commit IDs and disrupt dependent branches.
- **Choice** Check the Git trailer block on each commit reachable from the
  PR head but absent from both the base and `origin/main`. This covers side
  branches and local merges. GitHub’s temporary merge, commits already on the
  base and main's own commits merged into a stacked PR are outside the range.
  The check fails if `origin/main` is not available.
  Run a separate read-only PR job. A push to main can include a GitHub-generated
  merge without agent metadata, so this check runs at review time.
- **Merges** (2026-12-22, review of #442) GitHub's merge button leaves an
  uncredited merge in a stacked PR's parent, which nobody may rewrite. A merge
  with no co-author trailer passes only if it has two parents and its tree
  equals the result of a conflict-free `git merge-tree --write-tree P1 P2`, so
  it contains no work of its own. Git repeats the merge in an empty repository
  that borrows the objects; local configuration and `.gitattributes` cannot
  settle a conflict there. Conflicts, octopus merges, unrelated histories and
  Git errors (`--write-tree` needs Git 2.38) all still require a credit. A
  trailer that is present is always checked. Author, committer and message are
  not evidence because anyone can set them.
- **Remedy** A pushed commit that fails stays as it is. Put the work on a new
  branch with credited commits and open a replacement PR, or the owner accepts
  the failure explicitly on the PR.
- **Alternatives** Checking only the tip misses earlier mistakes. Checking
  all ancestors would make unrelated changes fail for historic credits.
- **Limits** Match the model names and addresses in AGENTS.md §6. This checks
  consistency only. A trailer cannot authenticate an author or prove model use.

## D-217 — One-shot graphical login in the dedicated graphics image

- **Date:** 2026-12-19 · **Status:** implemented for the QEMU development image. D-239
  moves the password check into `/bin/login-verify`.
- **Scope:** `slopgfx login` starts from the root serial development shell.
  The normal demo desktop still runs as 65534. Reuse the Stage 6 login
  overlay in this image only; its public test passwords and open serial
  shell make it unsuitable as a machine access boundary.
- **Threats:** avoid credentials in application messages, clipboard, script
  selectors, arguments and environment. The VT supervisor retains ownership
  of tty1. After the keyboard grab, the renderer forks a dedicated root
  prompt before starting clients. Its only inputs are fixed evdev events
  and local trusted account files. A separate bounded ASCII buffer holds
  each field. Paint password markers only. Abort on overflow, dropped
  events or device loss. Use D-216, journal rejection and delay retries.
- **Handoff:** require a clean prompt exit and exact UID/GID record on an
  inherited private pipe. Reject root UID or GID, the demo UID and shells
  other than `/bin/slopsh`. Clear supplementary groups and drop and verify
  IDs before any client starts. The prompt's shadow memory dies with it.
  No new setuid file, login script grant, listener or automatic boot service.
  The first client opens a terminal in the user's home. This is not a
  persistent login manager or session-wide process cleanup facility.
- **Review #376:** the prompt polls the supervisor pipe alongside the
  keyboard and renderer channel. Before restoring text the supervisor
  waits for the renderer and for EOF from the login processes. Drain
  queued mouse and keyboard events before starting clients. Authenticated
  terminals use the D-093 login PATH and `TERM=slopterm`. Keep
  `PR_SET_NO_NEW_PRIVS` on clients and descendants: setuid `passwd`
  cannot gain root in this terminal. Pass `NULL` to `login_verify` so
  mandatory password changes deny desktop access until completed via
  console login. The verifier still wipes the entire password buffer.

---

## D-216 — Share local login verification across front ends

- **Date:** 2026-12-19 · **Status:** implemented for console login;
  graphical login uses it through `/bin/login-verify` (D-239).
- **Problem:** a second local login front end must apply the same trusted
  database, lock, expiry, failure logging and password lifetime rules.
- **Choice:** extract the console verifier into `slopuser/login-policy.c`.
  `login_verify` enables trusted reads, checks the account, wipes the entire
  supplied password buffer and records failures before returning a boolean.
  The console also receives the password-change flag from `auth_aging`;
  when set, it may only drop privileges and execute `/bin/passwd`.
  Callers without this flow pass `NULL` and verification rejects accounts
  requiring a change.
  The caller shows a generic error, then calls `login_failure_delay` before
  retrying. Keep the existing single-threaded passwd storage lifetime.
  Input, privilege drop and session launch belong to each front end.
- **Why:** sharing this code avoids a second password checker and keeps
  credential handling out of the desktop scripting interface. This change
  adds no privileged executable and no authentication IPC.

---

## D-231 — Select graphical or text Live sessions in SlopBoot

- **Date:** 2026-12-21 · **Status:** implemented on owner request.
- **Goal:** one Live ISO offering either a local desktop or the tty1 shell.
- **Choice:** mode `L` in SlopBoot uses one initramfs for both paths and
  appends `slop.live=graphical` (G) or `slop.live=text` (T, Enter, V or
  eight seconds without a key). Text is the default for machines without
  compatible graphics or input. Modes `0` and `1` keep their existing boot
  behaviour. Use the existing graphics module selection and desktop.
- **Access and recovery:** only graphical startup loads GPU/input modules
  and mounts devpts. The terminal runs as uid 65534. Esc, closing the
  desktop or a setup error returns to the existing passwordless Live root
  console. A marker under `/run` prevents restart loops. This is a private
  Live session, with no login boundary between the desktop and local root.
- **Review #453 (2026-12-22):** `desktop --live terminal` shares forty
  100 ms waits across keyboard and mouse discovery for asynchronous USB
  probes. F2 exits like Esc because Live has no shell on tty2. Ordinary
  desktop sessions retain their immediate probe and tty2 switch.

## D-230 — Build standalone SlopBoot for all Stage 10 media

- **Date:** 2026-12-21 · **Status:** implemented on owner request. Supersedes
  the bootloader choice in D-228, including its use in D-229.
- **Goal:** maintain our own UEFI loader separately and build it with the
  distribution without relying on a host bootloader binary.
- **Choice:** pin `Slopinux/slopboot` as a Git submodule. A fresh checkout
  needs an explicit submodule update for media builds. No network fetches
  happen in Make. As of the 2026-12-22 review, compare the committed gitlink
  with the loader's HEAD before invoking its build. A missing or unverifiable
  revision fails closed, including in archives. Only the explicit Make
  argument `ALLOW_UNPINNED_SLOPBOOT=1` accepts that compatibility risk;
  inheriting it from the environment could affect unrelated builds.
  The loader uses the firmware filesystem, image services,
  optional GOP logo and Linux EFI stub. All media use the same executable
  and a bounded three-line configuration on the ESP. The root disk boots
  without an initramfs. Both ISO variants use a `LoadFile2` provider.
- **Boundary:** Clang and LLD emit PE32+ for firmware, checked for machine,
  subsystem, entry point, imports, section permissions and relocations.
  The existing userspace ELF audit remains unchanged. This unsigned loader
  assumes trusted media. Real hardware and Secure Boot remain unverified.

## D-229 — One RAM-only Live image for UEFI optical and USB boot

- **Date:** 2026-12-21 · **Status:** proposed for review.
- **Goal:** try Slopinux from removable media without running the installer.
- **Choice:** share the D-228 FAT32 ESP between El Torito and GPT using
  xorriso's `-efi-boot-part --efi-boot-image`. OVMF failed to boot the
  optical image with an ESP appended outside the ISO volume. The kernel
  unpacks the full system from gzip cpio into RAM, so no storage driver or
  root-device discovery is required after firmware loads the files.
- **Boundary:** the VGA shell service grants local root on tty1 for a
  private session. No installer, first-boot setup, disk mounts or network
  services are enabled. Root can manually change physical disks. Never
  use this image as an unattended login system.

## D-228 — Stage 10 UEFI media and blank-disk installation

- **Date:** 2026-12-21 · **Status:** proposed for review.
  The bootloader choice is superseded by D-230. D-284 replaces the installer.
- **Problem:** boot a persistent installation without QEMU supplying the kernel
  and without exposing the Stage 6 test credentials.
- **Choice:** target a single QEMU virtio disk, x86-64 OVMF and the kernel EFI
  stub. Use the existing systemd-boot EFI executable solely as a bootloader
  (AGENTS §3); no systemd code enters userspace. This avoids implementing a
  firmware loader or needing privileged host mounts. Both media use a FAT32
  ESP. A DOS partition table gives the disk an ESP at 1 MiB and a journaled
  ext4 root at 65 MiB. The ISO uses El Torito and a gzip initramfs containing
  the complete disk image, trading RAM for a small installer with no partition
  editor, optical driver or filesystem formatter in userspace.
- **Safety:** the installer runs as PID 1 to mount devtmpfs and write the raw
  device. It holds an exclusive descriptor, accepts only the fixed geometry,
  checks every byte for zero, requires an exact console confirmation, syncs,
  invalidates the guest block cache with checked `BLKFLSBUF`, then reads
  back and compares the written image. This verifies the virtio view;
  host and device caches can still serve reads. An interrupted write may require a new
  blank disk. Never attach a host device. Use trusted media and a private
  console: whoever completes first boot sets the passwords. Root starts
  locked; the first-boot process uses slopuser and passwd, then replaces
  `/init` atomically with slopinit before starting services. No installation
  command or test accounts remain. Secure Boot and physical disks are out
  of scope for this QEMU milestone.

## D-191 — `libc-test` per-run limits follow D-081 and can be overridden

- **Date:** 2026-12-17 · **Status:** implemented (#163).
- **Problem:** `scripts/tests/libc-test.sh` ran every build under one fixed
  `RUN_TIMEOUT=60`. On the slowest supported host (the emulated x86_64 setup of D-070),
  `libc-test-debug` takes 79-86 s and `libc-test-ubsan-debug` 213-216 s, so both debug
  allocator runs were killed even though the tests passed.
- **Options:** raise every run to one large fixed value; derive per-build limits from the
  slow-host measurements by D-081's rule; make the limit overridable; or do both.
- **Choice:** both. Each build gets a limit from D-081's rule: 4x the slowest measured
  run, rounded up to 30 s with a 60 s minimum. The recorded D-070 test-VM measurements
  are: default 1-3 s, UBSan 1-2 s, debug 79-86 s (86 s on the base branch),
  UBSan-debug 213-216 s. That gives 60 s for the default and UBSan builds, 360 s for
  debug (4 x 86 = 344 -> 360) and 870 s for UBSan-debug (4 x 216 = 864 -> 870).
  `RUN_TIMEOUT=N` on the `make` command line or in the environment overrides every run;
  anything other than a positive integer is refused before any run starts. The script
  logs each build's limit.
- **Why:** one 900 s limit would weaken hang detection for the fast builds, while a fixed
  60 s fails proven slow hosts. D-081 already defines how to turn measurements into a
  failure detector, and the override lets a slower host or a debugging session raise the
  guard without editing the script.
- **Consequences:** a hung default or UBSan libc run still fails within 60 s; the debug
  builds get the measured slow-host margin; `make libc-test-run RUN_TIMEOUT=N` changes
  all four. `docs/TESTING.md` lists the values and measurements.
- **Evidence (2026-12-17):** native x86_64 host, `make libc-test-run` PASS in all four
  builds; its log records `normal per-run timeout: 60s`, `debug per-run timeout: 360s`,
  `ubsan per-run timeout: 60s`, `ubsan-debug per-run timeout: 870s`.
  `RUN_TIMEOUT=300 make libc-test-run` PASS and records 300 s for all four;
  `RUN_TIMEOUT=abc scripts/tests/libc-test.sh` exits 2 with the refusal before running.
  No slow-host run was repeated here (the 79-86 s and 213-216 s figures are the recorded
  D-070 measurements).


## D-195 — Console login resets the complete terminal baseline

- **Date:** 2026-12-17 · **Status:** implemented (issue #135).
- **Problem:** terminal line-discipline state belongs to the tty, not the session, and
  survives logout, process exit, vhangup and reopening. A previous session (or a
  `login` killed by Ctrl-C at `Password:`, while `ECHO` is off) can change any
  `c_iflag`, `c_oflag`, `c_cflag`, `c_lflag` or `c_cc` entry and lock out the next
  user: clearing `ICRNL` or `CREAD` denies every account until reboot, `IUCLC` folds
  password case, redefining erase/kill/intr keys mangles or kills the next prompt, and
  `TCOOFF`/Ctrl-S suspends output separately from the termios flags so a new getty can
  block writing its prompt. `auth_read_line()` also discarded CR and waited for LF,
  which only works while ICRNL is set.
- **Choices:**
  - `getty` calls `reset_terminal()` before every prompt. It installs the complete
    baseline: `BRKINT|IGNPAR|ICRNL|IXON|IMAXBEL` input flags (all other input flags
    off), `OPOST|ONLCR` output flags (others off), `ISIG|ICANON|ECHO|ECHOE|ECHOK|
    IEXTEN|ECHOCTL|ECHOKE` local flags (others off), `CS8|CREAD|HUPCL|CLOCAL` control
    flags (line-size, stop-bit, parity and hardware-flow bits off), the configured
    baud unless it is `B0` or `BOTHER` (normalized to `B9600`), and the standard
    `c_cc` array (`VINTR` ^C, `VQUIT` ^\, `VERASE` DEL, `VKILL` ^U, `VEOF` ^D,
    `VSTART` ^Q, `VSTOP` ^S, `VSUSP` ^Z, `VEOL` 0, `VREPRINT` ^R, `VDISCARD` ^O,
    `VWERASE` ^W, `VLNEXT` ^V, `VMIN` 1, `VTIME` 0, unused entries 0). `tcflow(fd,
    TCOON)` clears TCOOFF. Apply the baseline with IXON temporarily disabled
    using TCSANOW to resume Ctrl-S and clear CRTSCTS. Where termios works, do
    this before restoring N_TTY (TIOCSETD can itself wait for output), and
    repeat the IXON-off setting under N_TTY. If another discipline rejects
    TCGETS (e.g. N_NULL), restore N_TTY first, then read the speed and run
    the full reset. TCSAFLUSH drains output,
    restores IXON and flushes stale input. A failure is reported and
    retried rather than prompting in an unknown state.
  - `sloplibc` gains the complete termios flag, `c_cc` and flow-control constants for
    the x86_64 ABI and `tcflow()` over the `TCXONC` ioctl (`TCOOFF`..`TCION`,
    `EINVAL` for an unknown action, `ENOTTY`/`EBADF` from the kernel).
  - `auth_read_line()` ends a line at either CR or LF, so it no longer depends on
    ICRNL translating typed CR. A following LF on the same stream is skipped.
  - The test-only helper `tests/login/tty-survivor.c` is packed into
    `build/login-survivor-initramfs.cpio`; `scripts/tests/login-termios-test.py`
    (`make run-test-login-termios`) drives each surviving-state case over the serial
    console, including a `check-baseline` comparison of every field.
- **Why:** resetting at the one point that starts every console session covers every
  field and flow-control state without changing `login`'s normal restore path or
  trusting the previous session to clean up. Keeping the line speed preserves a
  boot-loader-selected console speed; choosing `B9600` for `B0`/`BOTHER` avoids a
  hung or undefined speed.
- **Evidence (2026-12-17, x86_64 host and KVM, kernel 7.3.7-zen1-1-zen):** before the
  fix the new QEMU suite failed 11 of 19 checks (ECHO not restored after Ctrl-C, CR
  did not end the user name, the baseline check failed, then setup logins could not
  continue; report `build/reports/login-termios-20261217T175615Z-1672014.txt`) and the
  new host CR line-reader check failed `slopuser-auth-test-run`
  (`slopuser-auth-20261217T175549Z-1669834.txt`). During development, calling
  `tcsetattr(TCSAFLUSH)` before `tcflow(TCOON)` left the next prompt blocked after a
  `tcooff` session on the serial console; restarting flow first made the prompt
  appear in the same test. After the final order: `make run-test-login-termios` PASS
  34 checks (`login-termios-20261217T181310Z-1857161.txt`); `run-test-login` PASS 51
  checks; `run-test-login-ubsan` PASS 51 checks; `console-image-test` PASS 7 cases;
  `slopuser-auth-test-run` PASS 74 checks (`slopuser-auth-20261217T181232Z-1849333.txt`);
  `libc-test-run` PASS (four host variants); `login-initramfs-test` PASS 59;
  `initramfs-deps-test` PASS 28; `decisions-check` and `decisions-check-test` PASS;
  `make analyze` PASS (258 C sources, 30 Rust crates;
  `analyze-20261217T180945Z-1825565.txt`). After merging `origin/main` 982035f8 the
  decision was renumbered (now D-195) and `slopuser-auth-test-run`, `libc-test-run`,
  `login-initramfs-test`, `decisions-check`, `decisions-check-test` and
  `run-test-login-termios` (34 checks) passed again.
- **Review evidence (2026-12-19):** The private pty test stops output with
  Ctrl-S, switches to N_NULL and requires N_TTY and a successful prompt write.
  It failed before the fix and with only the second IXON-off call: N_NULL
  rejected TCGETS. With the fallback all 77 host auth checks passed, including
  plain Ctrl-S and consecutive CRLF lines. `run-test-login-termios` passed
  37 QEMU checks including serial Ctrl-S recovery.
- **Consequences and residuals:** a Ctrl-S sent while a program still owns IXON and
  blocks writing can stop the predecessor before it exits, so getty never runs and
  only Ctrl-Q recovers; once getty runs, the reset restarts output. A leftover process
  that keeps a usable console descriptor across logout and changes termios later is a
  separate issue (#117, whose vhangup hardening is not in this tree); this reset
  protects state left at session end, not a concurrently writing survivor. The
  baseline intentionally clears `IUTF8` and baud-selection leaks; real serial hardware
  still has no configured console-speed option.

## D-175 — Private display channels and fixed-size client buffers

- **Date:** 2026-12-16 · **Status:** implemented G5a, an experimental subset of D-173.
- **Problem:** test independent drawing, input routing and client failure before
  admitting arbitrary processes to a display session. Sending pixel data over a
  socket would require large messages; trusting a resizable mapping risks SIGBUS.
- **Choice:** two explicitly launched counter processes. Each receives only
  its own connected Unix sequenced-packet socket and a server-sized, sealed
  memfd across exec. Extend sloplibc's `fcntl` for `F_ADD_SEALS`/`F_GET_SEALS`.
  The slot cannot shrink, grow or acquire more seals. One slot per demo client
  plus an immediate compositor snapshot is simpler than retaining two shared
  slots for this fixed-size, event-driven first profile. The extra copy is
  bounded at 259168 bytes per commit. See ARCHITECTURE.md for the state machine.
- **Input limit (2026-12-22, #455):** keep the first 16 pending events and
  discard arrivals while the queue is full. A burst during a slow frame
  can lose keystrokes, but it cannot destroy unsaved client state. This
  keeps memory bounded without blocking other clients or changing the wire
  protocol. Transport and protocol errors still disconnect the peer.
- **Limits:** no public endpoint, client discovery or stable binary ABI. The
  renderer launches trusted in-tree clients after dropping credentials. They
  have no inherited device handles or framebuffer mappings after exec, but share
  a uid; this is fault containment, not a sandbox against malicious same-uid
  programs. Closing a disposable demo terminates it, including a stopped one.
  A graceful close protocol is required before admitting document applications.

## D-173 — Display sessions, window composition and scriptable controls

- **Date:** 2026-12-16 · **Status:** owner requested direction; proposed contracts,
  only the local scene experiment implemented.
- **Problem:** a program that owns the VT cannot share a desktop. We want smooth
  independent windows, scripts that operate controls and a path for foreign clients.
- **Options:** a global object tree with server drawing makes inspection easy but
  couples rendering to round trips and exposes unrelated clients. Exchanging only
  pixel buffers keeps rendering local but discards the meaning of controls.
- **Choice:** local client drawing, atomic surface commits, and a separately
  authorised tree of actions. Keep the useful X11 ideas (asynchronous requests,
  inspectable objects, replaceable window policy and remote clients) without
  global input authority. Borrow explicit buffer lifetime, frame feedback and
  focused input from Wayland. Neither protocol is the native ABI.
  See [the display plan](ROADMAP.md#display-session-design-d-173).
- **Boundary:** one session owns devices. Ordinary apps cannot read other apps'
  input, map their buffers or drive them. Automation, remote access and legacy
  translation are distinct privileges. No network listener, new privileged
  binary or third-party runtime is authorised by this decision.

## D-001 — Agent rules live in AGENTS.md

- **Date:** 2026-12-01 · **Status:** accepted (owner)
- **Problem:** several different AI tools work on the project; each looks for its own rules file.
- **Options:** per-tool files (CLAUDE.md, .cursorrules, …); one shared file.
- **Choice:** `AGENTS.md` holds all rules. `CLAUDE.md` contains only `@AGENTS.md` (an import),
  no rules of its own. Other tools get pointer files the same way if needed.
- **Why:** one source of truth; AGENTS.md is the most widely supported convention.

## D-002 — MIT license

- **Date:** 2026-12-01 · **Status:** accepted (owner)
- **Choice:** MIT, copyright "The Slopinux contributors".

## D-003 — C by default, Rust where it clearly fits better

- **Date:** 2026-12-01 · **Status:** accepted (owner)
- **Choice:** C17 freestanding is the default. Rust (`no_std`, `panic = "abort"`, only
  `core`/`alloc`, no crates.io runtime dependencies) for components where it clearly makes
  more sense — typically parsers of untrusted input, crypto, networking, package handling.
  Each Rust component needs its own decision entry giving the reason.
- **Consequence:** Rust's `core` and its `compiler_builtins` are toolchain-provided language
  runtime that cannot be avoided without rebuilding the standard library. They are accepted
  for Rust components and listed in DEPENDENCIES.md. Whether that also requires building
  `core` from source (`-Z build-std`) is decided with the first Rust component.

## D-004 — Smaller documentation set than the original brief

- **Date:** 2026-12-01 · **Status:** accepted; amended by D-122 (per-component decision and reference files)
- **Problem:** the original project brief (not kept in the repository) asked for 19 root-level documents, many
  overlapping (goals/vision/readme; architecture/system design/SSI;
  status/roadmap/plan/known issues). With many agents editing, overlap causes drift.
- **Choice:** README, AGENTS.md and `docs/` {VISION, ROADMAP, ARCHITECTURE (incl. SSI and
  filesystem layout), STATUS (incl. known issues and next tasks), DECISIONS, DEPENDENCIES}.
  Git history replaces a hand-kept changelog until releases exist.
- **Consequence:** a topic gets its own file only when its section outgrows the parent doc.
  `docs/TESTING.md` was split out on the same day because test categories and quality gates
  are referenced by every component. Build system and security model live in
  ARCHITECTURE.md §8–9 instead of separate BUILD_SYSTEM.md / SECURITY.md files.

## D-005 — No libgcc / compiler-rt in C runtime binaries

- **Date:** 2026-12-01 · **Status:** accepted
- **Problem:** `-nostdlib` drops libgcc; some code makes the compiler emit calls into it,
  and the compiler emits `memcpy`/`memset`/`memmove`/`memcmp` calls even when freestanding.
- **Options:** link libgcc (third-party runtime code in every binary); avoid it and implement
  what is needed.
- **Choice:** do not link libgcc/compiler-rt. sloplibc provides the memory functions from
  Stage 1 onward and any other compiler helper the moment the ELF audit reports one undefined.
- **Why:** keeps the "only the kernel is pre-existing" rule literal for C code; the needed
  set on x86_64 is small.

## D-006 — No kernel UAPI headers

- **Date:** 2026-12-01 · **Status:** accepted
- **Choice:** Slopinux defines its own syscall numbers, constants and kernel structures,
  per architecture, citing kernel documentation. Compile with `-nostdinc`.
- **Why:** keeps the build independent of host headers and makes every ABI detail explicit
  and reviewable.

## D-008 — Mandatory automated ELF audit; flags are not proof

- **Date:** 2026-12-01 · **Status:** accepted (owner, relayed from the project's originator)
- **Problem:** `-ffreestanding` / `-nostdlib` do not guarantee independence. Compilers and
  linkers can silently add CRT objects, libgcc/compiler-rt helpers, stack-protector or PIE
  runtime requirements and libc calls.
- **Choice:** original `_start`; explicit `-nostdlib -nostartfiles -nodefaultlibs`; every
  runtime binary is inspected by an automated audit (ARCHITECTURE.md §4.1) whose primary
  check is that the linker map contains only Slopinux inputs. The build fails on any finding.
  Compiler-generated dependencies are never silently accepted: each is either removed via
  flags or implemented in Slopinux, with a DECISIONS.md entry.

## D-007 — Originality rule: implement from specifications

- **Date:** 2026-12-01 · **Status:** accepted
- **Problem:** "do not copy other projects" is fuzzy for models trained on musl, BusyBox, etc.
- **Choice:** no pasting, porting or line-by-line transliteration of external source; work
  from POSIX, man pages, RFCs, ABI and kernel documentation. No external source in the tree.

## D-009 — Toolchain flags verified on the build host

- **Date:** 2026-12-01 · **Status:** accepted (verified experimentally)
- **Problem:** distribution compilers and linkers enable defaults that silently add runtime
  dependencies, and `-ffreestanding -nostdlib` alone proves nothing (D-008).
- **Host defaults observed** (GCC 16.2.1 20260810, Arch Linux, `gcc -v`,
  `gcc -Q --help=common`, `gcc -dM -E`): `--enable-default-pie` (`-fPIE` on),
  `--enable-default-ssp` (`-fstack-protector-strong` on), `-fcf-protection=full`,
  `-fasynchronous-unwind-tables` and `-funwind-tables` on, `-fident` on;
  `_FORTIFY_SOURCE` is not predefined by the compiler.
- **Choice:** compile with
  `-std=c17 -O2 -ffreestanding -fno-builtin -nostdinc -fno-stack-protector -fno-pie
  -fno-asynchronous-unwind-tables -U_FORTIFY_SOURCE -Wall -Wextra -Werror
  -ffile-prefix-map=<repo>=.`
  and link with `-static -no-pie -nostdlib -nostartfiles -nodefaultlibs` plus
  `-Wl,-Map=<binary>.map`. `-O2` is the fixed optimization level so that every component
  and every reproducibility run uses the same codegen.
- **Notes:** `-fno-pie` cancels the default PIE; `-fno-stack-protector` cancels the default
  SSP; `-fno-asynchronous-unwind-tables` also disables `-funwind-tables` on this compiler
  (verified: a recursive function compiles with no `.eh_frame`); `-U_FORTIFY_SOURCE` guards
  against environments that define it. CET codegen from `-fcf-protection=full` is kept: it
  only adds `ENDBR64` instructions and a `GNU_PROPERTY` note, no runtime dependency, and the
  audit accepts it. `-fident` still embeds the compiler version string in `.comment`; that
  is not a dependency and two builds with the same toolchain stay identical.
- **Evidence:** `tests/toolchain/probe.c` + `tests/toolchain/start.S` (original `_start`,
  raw `write`/`exit` syscalls) built with these flags is `ELF64` `ET_EXEC` x86_64, has no
  `PT_INTERP`, no `PT_DYNAMIC`, two linker inputs, both under `build/`, no undefined
  symbols, and passes all six audit checks; `make check` reproduces this.
- **Consequence:** a toolchain update that changes defaults is caught by `make check`; the
  flags are never assumed, every binary is still audited (D-008).

## D-010 — Kernel image for QEMU boots

- **Date:** 2026-12-01 · **Status:** accepted; default path revised 2026-12-03 (Stage 2 #7,
  see *Update* below); since D-283 only for the components' own repositories
- **Problem:** Stages 1–8 boot in QEMU and need a kernel image; ARCHITECTURE.md §3 proposed
  starting with an image already on the build host.
- **Options:** use the host's installed kernel image; download an upstream image (needs
  owner approval and network); build our own kernel now (needs source and approval).
- **Choice:** `/usr/lib/modules/7.3.6-zen1-2-zen/vmlinuz`, version `7.3.6-zen1-2-zen`, from
  the Arch package `linux-zen 7.3.6.zen1-2`, already present on the build host. No download.
  The Makefile takes the path from a `KERNEL` variable whose default is this file.
- **Why:** available now, no owner approval, boots to an initramfs with a serial console and
  needs no modules for that.
- **Evidence (2026-12-01):** QEMU 11.1.3 with `-kernel`, `-nographic`, `-append "console=ttyS0
  panic=1"` printed the kernel log on serial; without an initramfs it panicked at
  `VFS: Unable to mount root fs`, as expected. With a test initramfs (newc cpio, a
  freestanding audited binary as `/init`) the kernel ran `/init` from the initramfs, the
  message appeared on serial, `/init` powered the VM off via `reboot(2)`, QEMU exited 0 and
  no modules were loaded. devtmpfs and `/proc` are exercised when slopinit mounts them
  (Stage 3); the image's embedded config could not be extracted with host tools, so nothing
  beyond the boot evidence is claimed.
- **Consequence:** the path is host-specific and not reproducible on another machine; a
  project-built kernel with a recorded config replaces it later (needs owner approval, §7).
  `make run-test` fails with a clear message when the image is missing; `check-env` cannot
  check `KERNEL` because the path is a make variable (default recorded above).
- **Update 2026-12-03 (Stage 2 #7, follow-up from the PR #2 review):**
  - **Problem:** the pinned default `/usr/lib/modules/7.3.6-zen1-2-zen/vmlinuz` disappears
    when the host's `linux-zen` package is upgraded, and every QEMU test then fails.
  - **Options:**
    1. Keep the pinned path and only improve the error message: every upgrade breaks
       `make run-tests` until someone edits the Makefile.
    2. Pick the newest directory under `/usr/lib/modules` automatically: more code, and the
       choice depends on directory order and leftover directories (this host has three).
    3. Use `/boot/vmlinuz-linux-zen`, the stable name mkinitcpio rewrites on every
       `linux-zen` install or upgrade.
  - **Choice:** option 3. The default `KERNEL` is now `/boot/vmlinuz-linux-zen`. On
    2026-12-03 it was byte-identical to the old pinned file, and all three QEMU suites
    passed with it. It is readable without root on this host. The Makefile holds the only
    default: `scripts/run-qemu.sh` no longer has its own fallback and refuses an unset
    `KERNEL`. Before this change, `run` mode with an empty `KERNEL` silently fell back to
    the pinned path.
  - **Recording what booted:** the kernel prints nothing about its version on the serial
    console here. So every QEMU report has a `kernel version:` line, read from the
    bzImage setup header by `scripts/kernel-version.py`:
    - the header must start with the `HdrS` magic at 0x202 and use boot protocol 2.00 or
      later;
    - `kernel_version` at 0x20E, plus 0x200, gives the string's offset;
    - every offset is bounds-checked, and the string must be printable ASCII.

    It reads `7.3.6-zen1-2-zen (linux-zen@archlinux) #1 ZEN SMP PREEMPT_DYNAMIC …`, the
    same version `file(1)` reports.
  - **Error messages:** a missing or unset kernel fails both runner modes with a message
    naming `KERNEL=` and an example (`make run-tests KERNEL=/boot/vmlinuz-linux`).
  - **Tests:** `scripts/tests/run-qemu-test.sh` (in `make check`, no boot) covers the
    missing and unset cases in both modes, the report's FAIL result and unknown version,
    the header parser's unit tests (`kernel-version-test.py`: valid header, short file, no
    magic, old protocol, zero or out-of-range pointer, missing NUL, overlong, empty,
    non-printable and non-ASCII strings), and reading the default kernel's version when it
    exists. Against the old runner the test reported 8 failures.
  - **PR #12 review fixes:**
    - `PYTHON` may carry arguments, as everywhere else in the build.
    - The reader exits 2 for a file that is unreadable or not a bzImage, and 1 for a
      malformed bzImage. `make check` skips the default kernel on exit 2 (a root-only
      `/boot/vmlinuz-*`, an ELF `vmlinux`), so it never needs a kernel file.
    - Test mode checks `KERNEL` before looking for QEMU, so the message is right on a
      host without QEMU.
    - The reader avoids Python 3.9 syntax.
    - `run-qemu-test` covers these cases: 14 cases, run with both `PYTHON=python3` and
      `PYTHON="python3 -X dev"`.
  - **Consequences:**
    - Test results can now silently change kernels after an upgrade. The report's
      `kernel version:` line is the record of which kernel a result belongs to.
    - The default is still specific to Arch with `linux-zen`. Other hosts set `KERNEL=`.
    - A project-built kernel (needs owner approval) remains the long-term replacement.

## D-011 — Initramfs is an uncompressed newc cpio built by GNU cpio

- **Date:** 2026-12-01 · **Status:** accepted; writer superseded by D-020 (format unchanged)
- **Problem:** Stage 1 needs an initramfs the kernel unpacks to `/init`, and ARCHITECTURE §8
  requires reproducible images.
- **Options:** GNU cpio; an original Python writer; a compressed (gzip) archive.
- **Choice:** uncompressed newc cpio assembled with
  `touch -d @0` on every rootfs entry (mtimes), then
  `find . -print0 | LC_ALL=C sort -z | cpio --null -o --format=newc --owner=0:0
  --reproducible`, one file per archive (`/init`): slophello for the boot image and
  libc-test for the QEMU libc suite. Rootfs modes are fixed at 0755 so the caller's
  umask cannot change the archive. `SOURCE_DATE_EPOCH` defaults to 0. `cpio` is a
  build-time dependency listed in DEPENDENCIES.md.
- **Why:** newc support is built into the kernel whenever `CONFIG_BLK_DEV_INITRD` is set
  (proven by the Stage 1 boot); `--reproducible` normalizes device numbers, inode numbers
  and link counts, and the explicit `touch` fixes mtimes, which cpio does **not** normalize;
  GNU cpio avoids maintaining a writer before the format needs more.
- **Evidence:** `scripts/tests/initramfs-test.sh` lists both archives, checks the newc
  magic, the executable mode and compares each `/init` with its built binary;
  `scripts/tests/repro-test.sh` builds twice into different `BUILD=` directories and
  compares both binaries and both archives byte for byte.
- **Consequence:** compression and ownership/path policy beyond `SOURCE_DATE_EPOCH` and
  `--reproducible` are deferred until an image needs them; switching to a Slopinux writer
  later replaces the tool, not the archive format.

## D-012 — libc-test doubles as the PID 1 QEMU fixture

- **Date:** 2026-12-01 · **Status:** accepted
- **Problem:** Stage 2 needs libc unit/error tests inside QEMU, but the image runs a single
  `/init` and there is no shell, test runner or exec wrapper yet.
- **Options:** a separate test init that runs the suite (needs exec or a link at build time);
  embedding a runner in the image; or letting the test binary detect PID 1.
- **Choice:** `libc-test` checks `getpid() == 1`; as PID 1 it skips the host-only sentinel
  and exact-environment assertions, keeps the argv/environ/auxv/syscall checks, prints
  `libc-test: PASS` and powers the VM off through `reboot(2)`. Failures also power off, so
  the QEMU runner fails on the missing PASS banner instead of a kernel panic.
- **Why:** smallest design that gives real in-VM coverage without a new component; the same
  binary stays harmless and audited on the host.
- **Consequence:** the heuristic requires both PID 1 and `argv[0] == "/init"`, so a test
  binary that merely happens to be PID 1 does not enter it. If it did in a non-initial PID
  namespace, `reboot(2)` would require `CAP_SYS_BOOT` in that namespace and at most end that
  namespace's init; the host is not at risk. Replace the fixture with a real test runner
  when one exists.

## D-020 — Original newc writer replaces GNU cpio for initramfs images

- **Date:** 2026-12-03 · **Status:** accepted.
- **Problem:** Stage 3 needs an initramfs with directories, regular files, symlinks and a
  real `/dev/console` device node. Creating a device node on the build host needs root;
  GNU cpio cannot archive one that does not exist on disk. The Stage 1 review already
  required `/dev/console` in the initramfs (D-011).
- **Options:** keep GNU cpio and create device nodes on disk with root; generate a
  temporary archive with cpio and inject a device header; write an original newc writer.
- **Choice:** `scripts/mkcpio.py`, a build-time Python writer for the newc format. It
  walks the staging tree in bytewise sorted order, assigns inode numbers in that order,
  writes uid/gid 0 and mtimes from `SOURCE_DATE_EPOCH` (default 0), stores symlinks as
  links, and accepts `--device PATH:MODE:MAJOR:MINOR` for device nodes that never exist
  on the host. Since issue #140 it also accepts `--owner PATH:UID:GID`, validated as an
  existing relative entry with decimal 32-bit IDs, for entries that need an explicit
  owner (the login image's home directories). `--list` and `--extract` are used by the
  tests and skip device creation.
  `scripts/make-initramfs.sh` (single-binary test images) and
  `scripts/make-slopinit-initramfs.sh` (Stage 3 image) both use it.
- **Why:** the writer is small, reproducible, needs no privileges and supports exactly the
  newc features the kernel's initramfs reader accepts. It also removes the dependency on
  GNU cpio's archive quirks from the image path. `cpio` is still used by
  `scripts/tests/analyze-test.sh` to copy the tree into a scratch directory, so it stays a
  build-time dependency.
- **Evidence:** `scripts/tests/mkcpio-test.py` covers entries, modes, uid/gid, mtimes,
  symlink targets, virtual device nodes, extraction, bad/duplicate/unsafe device paths,
  truncated and bad-magic archives, determinism and reproducibility.
  `scripts/tests/slopinit-initramfs-test.py` checks the real Stage 3 archive (including
  `/dev/console` 5:1) and `scripts/tests/repro-test.sh` compares all eight archives.
- **Consequences:** `mkcpio.py` is now part of the build and must be changed with the newc
  format tests. Compression remains deferred, as does ownership policy beyond explicit
  per-entry `--owner`.

## D-032 — Missing POSIX features join Stage 5; a stabilisation stage before packaging

- **Date:** 2026-12-04 · **Status:** decided by the owner.
- **Problem:** The POSIX table of Stage 5 #7 showed that slopsh lacks features
  ordinary scripts use (prefix assignments, `set`, `shift`, `eval`, `exec`, `.`,
  `readonly`, `${...}` operators, `$((...))`, tilde expansion, `read`), outside the
  Stage 5 criteria agreed on 2026-12-03. Bugs and known issues also accumulate in
  STATUS.md with no stage that is responsible for them.
- **Choice (owner):**
  - Stage 5 gains work item **#13** for these features, done next, and acceptance
    criterion 10 in ROADMAP.md, so Stage 5 is not complete without them.
  - A new **Stage 7 — Stabilisation** is dedicated to fixing bugs and known issues,
    between System management and packaging. Its proposed criteria are in
    ROADMAP.md and are confirmed with the owner before the stage starts.
  - The later stages move up by one: sloppkg and slopcrypto 7 → 8, Networking
    8 → 9, Complete distribution 9 → 10, Structured slopsh 10 → 11. Earlier
    DECISIONS.md entries keep the numbers they were written with (D-026 says
    Stage 10 for Structured slopsh, now Stage 11); current docs use the new ones.
- **Consequences:** the first PR of #13 needs a plan for splitting the features
  into reviewable pieces. A bug that blocks the work at hand is still fixed in that
  work; Stage 7 is for the rest.

## D-043 — Boot to slopsh by default and test that boot directly

- **Date:** 2026-12-04 · **Status:** implemented (Stage 5 #11; D-026).
- **Problem:** The interactive shell was available via `make run-slopsh`, but
  `make run` still booted the service self-tests and the serial test did not
  cover the default target or the full Stage 5 session.
- **Choice:** Promote the existing interactive image to `make run`. Keep
  `make run-slopsh` as an alias and the service self-test images under
  `make run-tests`. The serial test launches `make run` rather than duplicating
  the QEMU invocation. It drains the console at power-off, and can terminate
  the entire launcher's private process group if the run times out.

## D-045 — Stage 6 scope, split, order and login privilege model

- **Date:** 2026-12-04 · **Status:** split, order and PBKDF2 direction accepted (owner
  reviewed the plan and replied "W takim razie zaczynaj" — "in that case, begin" — on
  2026-12-04); the setuid-`passwd` exception is an agent decision recorded here and
  reviewed again in #5b. Supersedes the Stage 6 parts of D-019 noted below.
- **Problem:** Stages 0–5 are complete, but Stage 6 was only a one-line goal. It
  combines identity, permissions, login, persistent state, configuration and service
  management, so it needs reviewable pieces, a persistence route and a decision about
  who may write `/etc/shadow`.
- **Options considered:**
  - Persistence: keep the RAM-only initramfs until Stage 10, or introduce an ext4 root
    on a virtio disk in Stage 6. Chosen: ext4 root, because a user database and journal
    that reset on every boot are not a real multi-user system.
  - Login authentication: accept any name until Stage 8, or implement the first
    slopcrypto primitives in Stage 6. Chosen: PBKDF2-HMAC-SHA256 in Stage 6; a login
    without authentication would be a fake feature.
  - Password change: root-only `slopuser passwd`, a setuid-root `passwd`, or a
    privileged helper. Chosen: setuid-root `passwd` with a single, audited code path and
    no external commands; it is the only setuid binary in the image.
  - Order: Stage 7 after Stage 6; Stage 8 (crypto/packages) and Stage 9 (networking)
    may then run in parallel on separate branches; Stage 10 waits for both; Stage 11
    follows Stage 10 unless the owner decides otherwise.
- **Choices:**
  - Stage 6 is delivered as items #1–#9 in ROADMAP.md. `#2a`/`#2b` and `#5a`/`#5b` are
    PR-sized parts of one item, not new numbers. `#5a` (SHA-256, HMAC, PBKDF2,
    `getrandom`, vectors) must land before `#5b` (login).
  - Item #1 proves the ext4 root on virtio with a marker probe (D-046, the evidence
    entry in PR #44). If it cannot,
    Stage 6 stops before #2/#7 and the owner chooses between a project kernel and moving
    persistence, criterion 1, criterion 5 and criterion 9 to Stage 10. Stage 6 is not
    declared complete on a volatile image.
  - PBKDF2-HMAC-SHA256 format: `$pbkdf2-sha256$<iterations>$<salt-hex>$<hash-hex>`,
    16-byte salt from `getrandom`, 32-byte derived key, 600,000 iterations, lowercase
    hex, constant-time comparison, and a maximum accepted iteration count of
    10,000,000 to bound a hostile shadow file. Vectors: NIST CAVP SHA-256 vectors (the
    FIPS 180-4 algorithm), RFC 4231 for HMAC-SHA256, RFC 6070-derived PBKDF2-HMAC-SHA256 reference vectors.
    A malformed or oversized field fails the login closed.
  - Privilege model: `getty` and `login` run as root from slopinit's console unit and
    exec the user's shell after `setgroups`/`setgid`/`setuid`. `slopuser` is root-only.
    `passwd` is the only setuid-root binary (mode 4755): it uses the real uid, verifies
    the old password for non-root, refuses symlinked/hard-linked or unsafe shadow files,
    writes a temporary file in `/etc`, `fsync`s and renames it, drops privileges and
    never runs an external command. A shadow password field starting with `!` or `*`
    locks the account; `slopuser lock`/`unlock` set and clear it. Login writes failed
    attempts to PID 1's root-only ingest socket before dropping privileges. This setuid
    exception is reviewed as part of #5b and its threat model is recorded there.
  - The real root image boots slopinit from ext4 on virtio (not the #1 probe), so `/etc`
    and `/var` persist. The initramfs remains the default development image until #9
    wires the root image and its tests. Base accounts baked into the image use fixed test
    salts so the image stays byte-reproducible; users created at runtime are test state,
    not build output.
  - Stage 3 follow-ups move into Stage 6 #8: readiness notification, `slopctl reload`
    and `enable --now`. Socket activation, targets and cgroups remain deferred.
  - The D-019 sentence "on-disk persistence waits for a writable disk image (Stage 9)"
    referred to the old stage numbering; today's Complete distribution is Stage 10, and
    the writable root now arrives in Stage 6 #1/#9. D-019's readiness and `enable --now`
    deferrals are superseded by this entry; its socket activation, targets and cgroups
    deferrals stand.
  - Out of scope for Stage 6: socket activation, targets, cgroups, `su`/`sudo`,
    network-authenticated login, encrypted home directories, and a graphical login.
- **Why:** a real multi-user system needs persistent `/etc` and `/var`; a login prompt
  that accepts any name would be a fake feature. Splitting the stage keeps each PR
  testable and lets review run while the next independent piece starts. PBKDF2 is a
  standard, well-specified KDF that can be implemented and vector-tested without a
  third-party library. Setuid-root `passwd` is the smallest standard way for an
  unprivileged user to change a shadow password; keeping it to one strict binary avoids
  a privileged daemon or a setuid shell.
- **Consequences:** the build gains build-time `mke2fs`/`fakeroot` dependencies for the
  root image (D-046). The first crypto code arrives in Stage 6 #5a, so Stage 8's
  slopcrypto work starts from a tested hash/HMAC/KDF core. The journal stays volatile
  until #7. `passwd` needs a security review and a setuid-mode test before it ships;
  `login` and `slopuser` never become setuid.

## D-046 — Stage 6 persistence uses an ext4 root on a virtio disk

- **Date:** 2026-12-04 · **Status:** implemented (Stage 6 #1).
- **Problem:** Stage 6 needs persistent `/etc` and `/var`, but every image so far is an
  uncompressed initramfs in RAM. The host kernel's filesystem and block-driver support
  was not verified, and a fork of the filesystem code would be a large, risky component.
- **Choices:**
  - Use the kernel's ext4 driver on a virtio-blk disk. Slopinux does not implement a
    filesystem; the kernel is the only pre-existing runtime component and already owns
    that interface.
  - Build the image at build time with `mke2fs` (e2fsprogs) inside `fakeroot`, so the
    build does not need root. The image carries a fixed UUID and directory hash seed and
    is built with `SOURCE_DATE_EPOCH=0`; two builds are byte-identical.
  - The probe image contains `/init` (the test), an empty `/persist` and a real
    `/dev/console` node. QEMU boots it with
    `root=/dev/vda rw rootfstype=ext4 rootwait init=/init console=ttyS0`.
  - The first boot writes `/persist/marker` and syncs before `reboot(2)`; the second
    boot verifies the exact bytes. Both boots must print their phase line, power down
    without a panic, and leave the marker intact.
- **Why:** the host kernel has `CONFIG_EXT4_FS=y`, `CONFIG_VIRTIO_BLK=y` and
  `CONFIG_VIRTIO_PCI=y`, so no modules or project kernel are needed. Using the kernel
  driver keeps Slopinux code small and the on-disk format standard. `mke2fs` and
  `fakeroot` are build-time tools only; the ELF audit still proves that no host code
  enters a runtime binary.
- **Evidence:** `make run-test-stage6-disk KERNEL=/usr/lib/modules/7.3.6-zen1-2-zen/vmlinuz`
  PASS 2026-12-04, report
  `build/reports/stage6-disk-20261204T212955Z-1124686.txt`; phase 1 wrote the marker,
  phase 2 verified it, both boots powered down with no panic. The reported image SHA-256
  is `5b76c597b29c32a5efef6d283f42c882d47420704235b7611219134314047f4b`; QEMU 11.1.4 and
  mke2fs 1.47.4. `repro-check` builds the probe binary and the image twice and compares
  both byte for byte.
- **Consequences:** `mke2fs`, `fakeroot`, `truncate`, `awk` and `sha256sum` join
  `docs/DEPENDENCIES.md` as build-time tools. The probe image is 64 MiB and has no
  journal; the real root image for users and the journal will be larger and will be
  built by the same script in a later Stage 6 item. The disk image is part of
  `repro-check`; the initramfs remains the development/test image until the disk root
  carries slopinit and the tools.

  **Integration note (2026-12-05, #9):** the real root image now exists and carries
  slopinit and the tools; it is built by `scripts/make-stage6-root-image.sh` with the
  same fixed UUID/hash-seed and fakeroot approach. See D-054 for the layout and the
  two-boot evidence.

## D-054 — The real Stage 6 root image and the two-boot integration suite

- **Date:** 2026-12-05 · **Status:** implemented (Stage 6 #9). Builds on D-045, D-046,
  D-049, D-050, D-051, D-052 and D-053; completes criteria 1 and 9 and records what
  remains of criterion 8.
- **Problem:** Stage 6 had each feature tested in a RAM initramfs, plus the #1 marker
  probe. Criterion 1 requires the real image: `/etc` and `/var` must persist so a user
  created in boot 1 can log in during boot 2 and a boot-1 journal record can be queried
  after the reboot. Criterion 9 requires two users, a service running as one of them,
  passwd-backed `id`/`whoami`, no root shell without credentials, and one scripted QEMU
  suite. The independently developed branches also had to be merged without dropping a
  feature: #4 and #8 both changed the unit parser, #6 replaced it, #7 reworked `sloplogd`
  and #5b had already added a second ingest connection, and #3 hardened the database
  reader that #5b's `passwd` test build uses.
- **Options considered:**
  - Keep the probe and add a data disk for `/var`, or boot the real userland from ext4.
    Chosen: the real root, because the criterion is about `/etc` and `/var` together and a
    data-disk shortcut would not prove a real system image.
  - Bake both users and their passwords into the image, or create the second user in
    boot 1. Chosen: bake root and alice with fixed test hashes, create bob in boot 1 with
    `slopuser` and set his password through a pipe. This exercises the account writer on a
    real disk and still makes the image itself reproducible; runtime changes are not build
    output.
  - Add an automatic boot-1 setup unit that powers off, or drive boot 1 over the login
    console. Chosen: drive it, because a oneshot cannot call `slopctl poweroff` while PID 1
    waits for it, and a root login with the fixed test password is the simpler honest path.
  - Write the boot-1 journal marker through a test helper, a failed login, or a service's
    stdout. Chosen: a test-only `stage6-journal-record` helper writing a managed record to
    the root-only ingest socket. It gives an exact payload and is audited; the helper is
    installed only in the test image.
  - Run two independent QEMU commands or one script. Chosen: one Python driver
    (`scripts/tests/stage6-system-test.py`) that copies the built image, boots it twice
    with the same disk and checks both serial logs, so the state transition is a single
    test result.
- **Choices:**
  - `scripts/make-disk-image.sh` gained `--tree`: it copies a prepared root, applies
    root ownership, the alice/locked fixed home UIDs, mode 4755 `passwd` and a real
    `/dev/console` inside fakeroot, then writes ext4 with
    `-U 11111111-… -E hash_seed=…,root_owner=0:0`, `E2FSPROGS_FAKE_TIME` and fixed
    mtimes. The probe mode is unchanged.
  - `scripts/make-stage6-root-image.sh` assembles the 256 MiB root from
    `config/slop/services-stage6` (logger, getty, `userdemo`), `config/slop/stage6-overlay`
    (root/alice passwd, group and shadow, alice's home) and the audited binaries. The
    image is under `build/`, has a fixed UUID, and two builds are byte-identical.
  - `userdemo` runs as alice with `group = alice`, writes `id` to
    `/home/alice/userdemo-id` and then blocks reading a FIFO in her home, so it stays
    running without a `sleep` command. Its stdout is journaled as `userdemo`.
  - `run-test-stage6-system` copies `build/stage6-root.img` to a per-run image, so a rerun
    always starts from the reproducible build and never from a modified disk. Boot 1 logs
    in as root (`rootpw`), runs `slopuser add bob`, sets his password through a pipe,
    records `stage6boot` / `boot1-persistence-marker`, and powers off through
    `slopctl`. Boot 2 proves the console is a login prompt (typing `id` is a user name and
    fails), logs in as bob (uid/gid 1001, created in boot 1) and alice (uid 1000), checks
    `id`/`whoami` and alice's service identity, then logs in as root and returns
    `sloplog -u stage6boot` and `sloplog -u userdemo` before powering off.
  - Merge resolutions: the journal decision was renumbered to D-053 because D-048 was
    already the login decision; the merged unit parser keeps #6's shared parser while
    adding #4's `user`/`group` resolution and #8's `notify`/`ready_timeout`; `sloplogd`
    keeps #5b's four ingest clients on top of #7's persistent store; the local sloplog
    config parser was replaced by the shared one; and `db_read` relaxes its root-owner
    check for `SLOPPASSWD_TEST` as it already did for `SLOPUSER_TEST`, because #5b's test
    build owns its scratch files and `passwd` performs its own metadata checks.
- **Why:** the real root is the smallest honest way to satisfy criterion 1, and driving
  boot 1 through a credential-checked console exercises the same login path that a user
  sees. A fixed-fixture plus runtime-created second user keeps the image reproducible
  while proving `slopuser` writes to the disk. A test-only managed-record writer avoids
  relying on a login-failure side effect for the persistence marker. Copying the image per
  run keeps the suite repeatable without weakening the reproducibility check.
- **Consequences:** the root image and the test-only writer join the ELF audit and
  `repro-check`. The public fixture passwords/salts in `config/slop/stage6-overlay` are
  test data, not a deployment recipe. The image is 256 MiB and its build needs `mke2fs`,
  `fakeroot`, `truncate` and `mkfifo` (all build-time only). The per-user service blocks
  on a FIFO, so it deliberately has no output after its initial `id`. `stage6-journal-record`
  is test-only and must not enter a normal image target. Criterion 8 remains open: the
  UBSan trap builds for slopinit/slopctl/slopbox/slopuser/passwd/login/sloplogd and an
  independent `passwd` review are still missing.

  **Update (2026-12-05, D-056–D-058):** the missing UBSan builds now exist, are audited
  and run in three additional QEMU suites, and the journal-record fuzz suite is
  implemented; `run-tests` has fifteen suites. D-057 records a `passwd` self-review only,
  so the independent review remains missing.
- **Evidence:** `make check` PASS 2026-12-05 (149 sources, 19 audit runs, `repro-check`
  including both disk images). `make run-tests KERNEL=/usr/lib/modules/7.3.6-zen1-2-zen/vmlinuz
  TIMEOUT=180` PASS 2026-12-05: all twelve suites, including `run-test-stage6-system`
  (33 checks; report `build/reports/stage6-system-20261205T005641Z-2215287.txt`) and the
  #1 probe. The base image SHA-256 was
  `e6f1189b11078721d55c020edb27bac0823e247289042ea7c18563c49cc8d4de`; a rebuild produced
  the same hash. `make analyze` PASS in `make check` (149 sources).

## D-056 — UBSan trap builds for every Stage 6 runtime component

- **Date:** 2026-12-05 · **Status:** implemented (Stage 6 criterion 8). Builds on D-017
  (UBSan traps), D-045/D-048 (the login and setuid components) and D-054 (the root image).
- **Problem:** criterion 8 names UBSan trap builds of `libc-test`, `slopcrypto`,
  `slopinit`, `slopctl`, `slopbox`, `slopuser`, `passwd`, `login`, slopsh and `sloplogd`.
  Only the first, `slopcrypto` and slopsh existed. The remaining components' success
  paths need root or a booted image (`slopinit`, `slopctl`, `sloplogd`, `login`, `passwd`,
  `slopuser`), so a build and audit alone would not show that the instrumented code runs
  its real path.
- **Options considered:**
  - Only build and audit the missing binaries. Chosen as the minimum, but extended: the
    host suites and QEMU images below actually execute them.
  - Instrument only the production binaries, or also the `passwd`/`slopuser` test builds.
    Chosen: both. The production binary's unprivileged path is only its refusal, while
    the test build contains the same source and its scratch-root success paths.
  - Run the existing normal images, or rebuild them with the UBSan binaries. Chosen:
    rebuild separate images, so the normal runtime binaries and their reproducibility
    are untouched.
- **Choices:**
  - Every component object is compiled into `$(OBJ)/ubsan/<component>/` with
    `UBSAN_FLAGS`, then linked against `$(SLOPLIBC_UBSAN_START)` (the original `_start`),
    `libsloplibc-ubsan.a` and, for `slopuser`, `login` and `passwd`,
    `libslopcrypto-ubsan.a`. The new binaries are `slopinit-ubsan`, `slopctl-ubsan`,
    `sloplogd-ubsan`, `slopbox-ubsan`, `slopuser-ubsan`, `login-ubsan`, `passwd-ubsan`,
    plus `slopuser-test-ubsan` and `passwd-test-ubsan`.
  - `ubsan-components` builds and audits all of them with `scripts/elf-audit.py`; it is
    part of `all` and `make check`. `scripts/tests/ubsan-trap-test.sh` now scans every
    `build/bin/*-ubsan` for `ud2` traps, sanitizer-runtime symbols and a UBSan sloplibc
    in its linker map, rejects a plain `libsloplibc`/`libslopcrypto` input, and checks
    `libslopcrypto-ubsan.a` for traps as well.
  - The host suites take binary-override environment variables: `BOX` in
    `slopbox-test.sh` (a symlink named `slopbox` because the dispatcher reads `argv[0]`),
    `SLOPUSER_TEST_BIN`/`PROD` in `slopuser-test.sh`,
    `PASSWD_TEST_BIN`/`PROD` in `passwd-test.sh`, and `SLOPLOG_LOGD` in
    `sloplog-test.py`. `make check` runs the slopbox 208-check, slopuser, scratch-root
    passwd and 49-check journal suites against the UBSan builds; slopsh already runs its
    160-test host suite against `slopsh-ubsan`.
  - A `$(BUILD)/bin-ubsan` directory of symlinks gives the image scripts the expected
    names. It is used for `slopinit-ubsan-initramfs`, `login-ubsan-initramfs` and
    `stage6-root-image-ubsan`; the normal binaries are used for the components criterion 8
    does not name (`sloplog`, `getty`, the selftests and `stage6-journal-record`).
  - `run-test-slopinit-ubsan`, `run-test-login-ubsan` and
    `run-test-stage6-system-ubsan` join `run-tests`. The UBSan login PBKDF2 work is much
    slower, so the stage6 UBSan suite passes `FAILED_LOGIN_TIMEOUT=60` and
    `LOGIN_TIMEOUT=90`; the same assertions still run, the normal suite keeps 15 s/30 s.
  - `repro-check` builds `ubsan-components` in both clean trees and compares every new
    binary byte for byte. `make check` and the UBSan QEMU suites are the evidence, not
    only the existence of a binary.
- **Why:** the criterion is about checking the real components under UBSan traps, not
  about producing files with sanitizer flags. Running the root-only paths in QEMU is the
  only way to see the setuid `passwd`, PID 1 and the journal daemon actually execute
  instrumented code. Keeping these builds out of normal images preserves the runtime
  dependency rule.
- **Consequences:** these are test-only binaries; no sanitizer runtime is linked and the
  ELF audit plus the trap scan enforce it. A UBSan build proves only that executed code
  did not trap; unexercised paths remain unproven. `make check` and `make run-tests` take
  longer (three extra QEMU suites), and the UBSan stage6 suite's longer timeouts are an
  explicit accommodation for instrumented PBKDF2. The independent `passwd` review is a
  separate matter (D-057); it is not created by these builds.
- **Evidence:** `make check` PASS 2026-12-05 (all UBSan builds audited; UBSan host suites
  PASS); `make repro-check` PASS 2026-12-05, report
  `build/reports/repro-20261205T022856Z-2478131.txt`; `make run-tests
  KERNEL=/usr/lib/modules/7.3.6-zen1-2-zen/vmlinuz TIMEOUT=180` PASS 2026-12-05 (fifteen
  suites), including `run-test-slopinit-ubsan` (144 selftest checks, log
  `build/logs/qemu-test-20261205T014405Z-2317214.log`), `run-test-login-ubsan` (35
  checks, report `build/reports/login-console-20261205T014426Z-2317487.txt`) and
  `run-test-stage6-system-ubsan` (33 checks, report
  `build/reports/stage6-system-20261205T014533Z-2318360.txt`); no trap, no kernel panic.
  The UBSan host reports are `slopbox-20261205T022730Z-2444538.txt`,
  `slopuser-20261205T022812Z-2470576.txt`, `passwd-20261205T022834Z-2474295.txt` and
  `sloplog-20261205T022730Z-2443802.txt` under `build/reports/`.
- **Correction (2026-12-06, found by the review of PR #101):** `run-test-login-ubsan`
  never booted the UBSan console-login image. Its harness checked that
  `login-ubsan-initramfs.cpio` existed and then started `make run-login`, whose recipe
  sets `INITRAMFS` to the normal `login-initramfs.cpio` itself, so the inherited
  selection was lost; this wiring dates from this decision's own commit (`0ddfc55`).
  Every `run-test-login-ubsan` result recorded before 2026-12-06 (the 35 checks above,
  later 39, and the timings in D-081) comes from the normal login image with the
  UBSan suite's longer step deadlines. In QEMU, the UBSan `login` and `slopuser` ran
  only in `run-test-stage6-system-ubsan`, which starts QEMU itself and was not
  affected; the UBSan setuid `passwd` did not run in QEMU at all (that suite does not
  call it), and `getty` has no UBSan build. The fix gives the UBSan image its own target
  (`run-login-ubsan`), makes the harness check the image it actually booted, and adds
  `console-image-test` to `make check` (D-081).

## D-063 — Stages 2, 3, 4 and 6 declared complete

- **Date:** 2026-12-05 · **Status:** accepted (owner).
- **Problem:** Stages 2, 3 and 4 had "all criteria met 2026-12-03" in ROADMAP.md but were
  never declared complete; Stage 6's criteria 1–9 were met on 2026-12-05 (#66). D-059 had
  said whether Stage 6 could close depended on the owners accepting a partial `passwd`
  review as "criterion 8's independent-review item".
- **Choice:** the owner declared Stages 2, 3, 4 and 6 complete on 2026-12-05, after a
  check of each stage's written criteria against STATUS.md. Stage 2's last open point,
  the `errno` subset, was accepted in D-062; Stage 4's narrow command subsets were
  already accepted in D-022.
- **Correction to D-059:** Stage 6 criterion 8 (ROADMAP.md) lists the test, analysis,
  audit, reproducibility, UBSan and fuzz gates; it does not include an independent
  `passwd` review. That requirement comes from D-048, and it applies to calling
  `passwd` production-ready, not to completing Stage 6. It remains open: D-059 is an
  attributed partial review, and a full independent review is still required.
- **Consequences:** the bugs found after these stages were completed (for example the
  `sloplogd` SIGPIPE crash fixed in #66) and the issues filed as #68–#71 belong to
  Stage 7, not to the completed stages.

## D-064 — Stage 8 is SPAM, the whole specification, before Stage 7

- **Date:** 2026-12-05 · **Status:** accepted (owner, 2026-12-05; the Stage 8
  acceptance criteria in ROADMAP.md were confirmed the same day).
- **Problem:** ROADMAP.md had Stage 7 (bugs and known issues, D-032) before Stage 8,
  and Stage 8 was a one-paragraph `sloppkg` plan. The owners wrote a specification
  for the package manager, SPAM (Slop PAckage Manager), and want it built next. Parts
  of it touch Slopinux rules: HTTPS needs an original TLS stack, compression needs an
  original compressor, and building from source on Slopinux needs a compiler.
- **Choice:**
  - Stage 8 starts before Stage 7. Stage 7 follows Stage 8, with the same proposed
    criteria. A bug that blocks Stage 8 work is still fixed in that work.
  - Stage 8 implements the whole specification, kept in `docs/spam/README.md` (the owners'
    text unchanged, plus implementation notes). `sloppkg` is renamed SPAM; the command
    is `spam`, the directory `spam/`, packages stay `.slpkg`.
  - Metadata people write (`package.toml`, recipes, configuration) is a documented
    TOML subset; generated metadata and `--json` output are JSON (RFC 8259).
  - Packages are compressed with gzip (RFC 1952, DEFLATE RFC 1951), implemented for
    SPAM. The format records its compression method.
  - Authenticity comes from Ed25519 signatures over SHA-256 checksums and signed
    repository metadata, never from the transport. Repositories come in this order:
    local directory, plain HTTP, then HTTPS as the last item of the stage together
    with the compiler.
  - A compiler on Slopinux is in the stage, last. It is an **original Slopinux
    compiler** (owner, 2026-12-05), not a third-party compiler installed as a package:
    the dependency rule (AGENTS.md §3) is unchanged. Its scope and criteria are written
    with the owners before that item starts.
  - SPAM's network repositories use the resolver and TCP connect that PR #67 (Stage 9
    networking) is asked to move into sloplibc (review of 2026-12-05).
- **Why:** the owners want the package manager to set the direction for the rest of
  the system. Ordering transports by risk lets every earlier item be tested without a
  TLS stack, while signatures make even plain HTTP safe against tampering.
- **Consequences:** Stage 8 is much larger than the earlier stages, so it is split into
  14 work items (ROADMAP.md, docs/spam/README.md). The *Known issues* stay open longer. TLS and the
  compiler are each large projects of their own inside the stage.

## D-065 — SPAM is the first Rust component; Rust calls the C sloplibc and slopcrypto

- **Date:** 2026-12-05 · **Status:** accepted (owner, 2026-12-05; toolchain choice
  delegated to the agent). Over-aligned allocation superseded by D-153.
- **Problem:** AGENTS.md §4 and D-003 leave three things to the first Rust component:
  why Rust, how Rust and C code interoperate, and how `core` is built. The unaccepted
  branch `experiments/rust-rewrite` (its own "D-047", not this repository's D-047)
  rewrote the whole userspace in Rust; its build and audit work is useful, its rewrite
  is not adopted.
- **Why Rust for SPAM:** it parses hostile input everywhere (archives, TOML, JSON,
  HTTP, repository metadata, version strings) and holds intricate state (dependency
  graphs, profiles, transactions). This is the case D-003 names.
- **Options for interoperation:** (a) Rust calls the existing C sloplibc and
  slopcrypto through FFI; (b) a separate Rust runtime with its own syscalls, allocator
  and startup, as on the experimental branch.
- **Choice:** (a). Rust code declares the C functions it uses by hand (`extern "C"`,
  no binding generator) in one Rust crate that every Rust program links
  (`sloplibc/rust/`, Stage 8 #1), which also holds the panic handler and a global
  allocator over sloplibc's `malloc`/`realloc`/`free`. `malloc` guarantees 16-byte
  alignment; for a larger alignment the allocator takes `size + align` bytes from
  `malloc` and stores the block's address just before the aligned pointer it returns,
  so sloplibc needs no `aligned_alloc`. The process starts in sloplibc's `_start`,
  which calls a Rust `main` exported with the C ABI (`sloplibc::entry!`). Hashing and
  signatures come from C slopcrypto (D-066).
- **Toolchain:** the rustup toolchain **rustc 1.96.0** (with its Clippy) is pinned;
  `check-env` fails on any other version. The Arch package in `/usr/bin` (1.100.1 now)
  changes with every system update and is not used. Rust is built as on the
  experimental branch: `make` calls `rustc` directly (no Cargo, no crates), target
  `x86_64-unknown-linux-gnu` with its prebuilt `core`, `alloc` and
  `compiler_builtins` (no `-Z build-std`, which needs nightly), `panic = "abort"`,
  overflow checks on in every build, and GNU `ld` called directly with
  `-static -nostdlib --strip-debug` so no driver adds CRT objects or libraries (and
  the debug sections of the prebuilt libraries are dropped). The aborting
  `rust_eh_personality` and `_Unwind_Resume` that the prebuilt `alloc` refers to are
  provided by Slopinux. `--remap-path-prefix` maps the repository to `.` and the
  toolchain's sysroot to `/rust-sysroot`: with the `rust-src` component installed,
  rustc otherwise writes the absolute path of the library sources (under the user's
  home) into panic locations, which a regression test in `rust-test-run` now catches.
- **ELF audit:** every Rust binary passes all existing checks. The audit admits exactly
  the pinned sysroot's `core`, `alloc` and `compiler_builtins` rlibs as linker inputs
  and still rejects `std`, `libc`, CRT objects and libgcc. A new check requires every
  definition of `memcpy`, `memmove`, `memset`, `memcmp`, `bcmp` and `strlen` to come
  from an input under `build/`, so `compiler_builtins` cannot supply them silently.
  Admitting these rlibs is the consequence D-003 foresaw, not an allowlisted finding.
- **Why:** one syscall layer, one allocator, one startup and one crypto library to
  test and maintain; the experimental branch shows how large a second runtime gets.
- **Consequences:** Rust code sees C's conventions at the boundary (`-1` and `errno`
  for the POSIX-style functions, negative errno for the Slopinux ones) and wraps them
  in `Result`. `unsafe` stays in the FFI crate and at raw memory, each block with a
  `SAFETY` comment, enforced by Clippy's `undocumented_unsafe_blocks`. Clippy joins
  `make analyze`; Rust binaries join `repro-check`. A panic prints one line,
  `sloplibc: panic at FILE:LINE:COL: MESSAGE`, and aborts (SIGABRT).
  The Rust overflow checks replace a UBSan trap build for Rust code.

## D-068 — Stage 9 (networking) starts before Stages 6–8; its scope includes DHCP

- **Date:** 2026-12-04 · **Status:** decided by the owner.
- **Note on numbering:** the Stage 9 records were first written as D-050–D-055 on
  their branch. They are D-068–D-073 because `main` had reached D-067 (Stage 8) when
  the branch was last merged with it; D-074 records the PR #67 review.
- **Problem:** the owner asked for Stage 9 while Stages 6 (system management), 7
  (stabilisation) and 8 (packages and crypto) are unfinished, and the stage had no
  acceptance criteria.
- **Choice (owner):**
  - Stage 9 starts now. It needs nothing from Stages 6–8: slopnet runs as root, as
    every service does today, and goes into the initramfs directly.
  - The criteria in ROADMAP.md Stage 9 are accepted, with a DHCPv4 client added
    (work item #8, criterion 7). IPv6 addresses and routes are configured
    statically; there is no DHCPv6 or router-advertisement handling of our own.
  - This session's machine is an arm64 Mac; the owner chose to build and test in an
    emulated x86_64 Arch Linux container on it (D-070 records how tests run there).
- **Consequences:** Stage 6 work that touches the same files (slopinit units,
  initramfs scripts) merges with Stage 9's; whoever merges second resolves it.

## D-070 — Building and testing Stage 9 on an arm64 Mac

- **Date:** 2026-12-05 · **Status:** in use for Stage 9 (owner chose Docker, D-068).
- **Problem:** the build host of DEPENDENCIES.md is x86_64 Arch Linux; this machine
  is an arm64 Mac. In an x86_64 container emulated by Docker Desktop (Rosetta), GCC
  and QEMU work, but Slopinux's static test binaries die with SIGTRAP (exit 133)
  before `main`, so the host suites cannot run there.
- **Choice:** reuse the `slopinux-dev` image and test VM made for the Rust experiment
  (D-047 on the `rust-rewrite` branch, `scripts/dev-container/`): compile and run the
  build-side checks in the container; run the host suites in a QEMU guest booted from
  the image (a real x86_64 Linux kernel, TCG, unprivileged user, `lo` up as on a
  normal host); run `make run-tests` in the container (TCG). The scripts stay on that
  branch; this session ran local copies adapted to `main`'s targets.
- **Known limits:** `slopsh-fuzz` has a fixed 90-second budget and runs out of time in
  the emulated guest after about 10,800 of its 12,288 inputs (no crash, trap or
  per-input timeout); everything else passes there. A result from this setup names
  it, so it is not mistaken for a native run.
- **Follow-up:** porting `scripts/dev-container/` to `main` (with targets that match
  `main`'s Makefile) would make this setup reproducible for every agent.

## D-071 — Network card drivers in test images come from the kernel's own modules

- **Date:** 2026-12-05 · **Status:** in use for the Stage 9 QEMU network test.
- **Problem:** the Stage 9 QEMU suite needs a network card. The Arch kernel used for
  `make run-tests` builds `virtio` and `virtio_pci` in, but `virtio_net` (with
  `failover` and `net_failover`) and `e1000` are loadable modules. A Slopinux image
  had no way to load a module.
- **Options:** require a kernel with the drivers built in (a custom kernel build, a
  large download and new build dependency); use QEMU's e1000 (still a module here);
  load the matching modules from the kernel package at boot.
- **Choice:** load modules. sloplibc wraps `finit_module(2)`; `slopbox insmod FILE
  [PARAM...]` loads one file. At build time `scripts/kernel-module.py` reads the
  release from KERNEL's boot header, takes `virtio_net` and its dependencies from that
  release's `modules.dep` under `/usr/lib/modules`, decompresses them (zstd needs
  Python 3.14's `compression.zstd`; xz and gzip use the standard library) and checks
  that each is an x86_64 ELF relocatable file. The image's `modules` oneshot loads
  them in `load-order`, before the `network` unit.
- **Why:** kernel modules are part of the Linux kernel, the one pre-existing component
  a Slopinux image may contain (AGENTS.md §3); they are copied, not built or changed.
  The modules must match the booting kernel exactly, which a lookup by its release
  guarantees; the kernel itself refuses a mismatched one.
- **Consequences:** the network image is not reproducible across kernels, only for one
  kernel. `make check` does not build it (it needs the kernel's module tree);
  `make run-tests` does. No module autoloading (no udev, no `modprobe`): an image
  lists the modules it needs.

## D-080 — The real root image has the ext4 journal; an unclean power-off is tested

- **Date:** 2026-12-05 · **Status:** implemented (#64). Amends D-046 and D-054.
- **Problem:** `scripts/make-disk-image.sh` built every image with `mke2fs -O ^has_journal`. That suited the Stage 6 #1 probe, which writes one marker, syncs and powers off cleanly. But the real root (`build/stage6-root.img`, D-054) went through the same command, although it holds `/etc/passwd`, `/etc/shadow` and the persistent system journal, and Slopinux has no `fsck`. An unclean end (QEMU killed, a hang ending in a timeout, a host crash) could leave the filesystem inconsistent with nothing to repair it, and nothing tested that case.
- **Options considered:**
  - Keep the root unjournaled and record a recovery path. Rejected: without a journal the only repair is `fsck`, and the kill test showed real damage.
  - Write a Slopinux `fsck`. Rejected for now: it is a large component, and the kernel's journal replay covers an interrupted power-off without new code.
  - Journal every image or only the root. Chosen: only the root image. The #1 probe keeps `^has_journal` as a minimal, clean-power-off regression of the virtio/ext4 path.
  - Keep mke2fs's default error behaviour `continue`, or record `remount-ro`. Chosen: `remount-ro` (`mke2fs -e remount-ro`), the usual choice for a root filesystem. Once the kernel finds an inconsistency it stops writing instead of building on it, and without `fsck` nothing would repair the added damage later. Setting it in the superblock leaves the kernel command lines unchanged.
- **Choices:**
  - `make-disk-image.sh --tree` runs `mke2fs -O has_journal -e remount-ro`: a 16 MiB internal journal in inode 8. Probe mode keeps `-O ^has_journal`. The fixed UUID and hash seed, `root_owner=0:0`, `E2FSPROGS_FAKE_TIME`, `SOURCE_DATE_EPOCH=0`, the fixed mtimes and fakeroot are unchanged. The journal superblock takes the filesystem UUID and the fake time, so nothing new needs pinning; two builds are byte-identical (`cmp`, `repro-check`).
  - Mounting is unchanged: `root=/dev/vda rw rootfstype=ext4 rootwait`, no `rootflags`. `/` is mounted read-write directly with `data=ordered` and the superblock's `errors=remount-ro`.
  - After an unclean end, the needs-recovery flag is still set. At mount, the kernel (jbd2) replays every committed transaction, drops the uncommitted one, processes the orphan list and logs `EXT4-fs (vda): recovery complete` before the mount completes. No userspace step is involved.
  - If the replay or the mount fails, there is no fallback: root cannot be mounted, the kernel panics, and with `panic=1` and `-no-reboot` the VM ends.
  - The suite `run-test-stage6-crash` (`scripts/tests/stage6-crash-test.py`, in `run-tests`) uses the test-only writer `stage6-crash-writer` (`tests/stage6/crash-writer.c`; audited, in the normal and UBSan root images, in `repro-check`).
    - **Writer:** appends 64-byte records that depend only on tag and index. Every 16 records it fsyncs the log, replaces a state file (temporary file, fsync, rename, directory fsync), and only then prints `durable N`.
    - **Image check:** the suite checks the superblock (journal present, `remount-ro`) and boots a scratch copy four times.
    - **Every boot** must reach the login prompt. As root, `dmesg` must show `/dev/vda` mounted read-write and, after a kill, `recovery complete`. It must show no ext4 error, "mounting unchecked fs", "fs with errors", read-only remount or root-mount failure. `/` must be writable. The verifier must accept every earlier cycle with at least as many valid records, and a state count at least as large, as the last `durable` line the host saw before the kill. `sloplogd` must accept a record that `sloplog` returns.
    - **Boots 1-3** then start the writer and SIGKILL QEMU after 1, 4 and 12 `durable` lines plus 0, 0.5 and 1.5 s, while it is still writing; the suite checks that the writer had not finished or failed.
    - **Boot 4** also logs in as alice and must power off cleanly.
    - The actions are fixed; the exact cut point varies with timing.
- **Why:** the journal turns an interrupted write into a replay the kernel already performs, which is the only recovery available without `fsck`. The kill test shows that it works, and its negative run shows that the risk was real.
- **Evidence (2026-12-05, measured on PR #90's branch, which first carried this change; TCG under Rosetta on an arm64 Mac; kernel 7.3.6-zen1-2-zen; QEMU 11.1.4; mke2fs 1.47.4):**
  - `make run-test-stage6-crash` PASS, 93 checks, four times in the change's own runs: three with `TIMEOUT=300`, one with the default deadline.
  - Boots 2-4 always logged `recovery complete` and kept every acknowledged record, with no bytes after the last valid one (for example, acknowledged/found/state 224/240/224, 1104/1120/1104, 2240/2256/2240). There was no ext4 error line, and both users logged in.
  - **Negative:** the same suite against the same tree imaged by the previous script (no journal, `errors=continue`) failed 22/90, 19/89 and 21/88 checks:
    - every later boot logged "mounting unchecked fs, running e2fsck is recommended";
    - "failed to insert inode 89: doubly allocated?", "iget: checksum invalid" and "extent tree corrupted" appeared;
    - reading the writer's logs failed with EIO or EUCLEAN;
    - fsynced data was lost: cycle 1 had 256 records verified intact after the first kill and 0 valid records after the second; later state files were missing.
    - The unjournaled system still booted and accepted logins, so the journal-replay, error-line and data checks, not "boots and logs in", are what separate the two cases.
  - `repro-check` PASS with the journaled image and `stage6-crash-writer`.
  - In the re-delivery: `make run-test-stage6-crash TIMEOUT=300` PASS (93 checks) on 2026-12-06 in the dev container (TCG; records acknowledged/found 96/96, 1792/1808, 5680/5680). On x86_64 with KVM, CI runs 47644461746 and 47646208347 (2026-12-06) passed it with the default deadline, together with `repro-check` in `make check`: the writer got further before each kill (acknowledged 352 and 432, 2192 and 2640, 7792 and 7888 records in cycles 1-3), every later boot replayed the journal and kept every acknowledged record.
- **Consequences:**
  - The root image carries a 16 MiB journal out of 256 MiB, and the recorded root-image hash changes (STATUS.md has the current one).
  - **Still not covered:**
    - damage the journal cannot repair stays, because there is no `fsck`;
    - a corrupted or unreadable journal makes the root unmountable (kernel panic at boot);
    - media errors are untested; with `errors=remount-ro`, `/` would turn read-only and the system would run without persistence until the next boot;
    - data written but not fsynced may be lost, because `data=ordered` journals only metadata. The suite reports trailing bytes, which were 0 in every journaled run.
    - three cut points per run, not every possible one;
    - QEMU runs with `cache=writethrough`, so a real disk's write cache is not modelled.

## D-081 — QEMU uses KVM when usable; suite deadlines come from measurements

- **Date:** 2026-12-05 · **Status:** implemented (#65). Builds on D-010, D-045 and D-056.
- **Problem:** no QEMU invocation asked for KVM, so every suite ran under TCG, and each login, failed login or `passwd` costs a 600,000-iteration PBKDF2-HMAC-SHA256. Deadlines were not derived from anything: one `TIMEOUT ?= 60` for every suite (the console suites needed `TIMEOUT=180` by hand), hard-coded 20/30 s waits in the login suite, and unmeasured 60/90 s for the UBSan two-boot suite. Nothing checked that the shipped iteration count stays 600,000.
- **Options considered:**
  - `-machine accel=kvm:tcg`, or several `-accel` options, so QEMU falls back itself. Rejected: QEMU then prints KVM warnings into the captured serial log on every host without KVM, and the report could not say what actually ran.
  - Probe `/dev/kvm` in every script. Rejected: several copies to keep in step.
  - One helper used everywhere. Chosen.
  - Pin `-cpu` (for example `host` under KVM). Rejected: QEMU's default x86_64 model is the same under both accelerators, and the images target the x86-64 baseline, so leaving `-cpu` out keeps the guest CPU identical; no test depends on a CPU feature.
  - Lower the PBKDF2 iteration count in test images. Rejected: the measurements show every suite finishes in minutes with 600,000, so no image uses a lower count.
- **Choices:**
  - `scripts/qemu-accel.sh` prints `kvm (...)` when `/dev/kvm` (or `QEMU_KVM_DEVICE`) is a character device the user can read and write **and** a probe QEMU starts KVM with it (`qemu-system-x86_64 -machine none -accel kvm -nodefaults -display none -monitor stdio`, fed `quit`: it opens the device and creates a VM without running anything; libvirt probes QEMU the same way). Otherwise it prints `tcg (...)` with the reason, for a failed probe QEMU's last error line. `QEMU_ACCEL=tcg` forces TCG and runs no probe. `QEMU_ACCEL=kvm` forces KVM and is refused (exit 2, QEMU's message quoted) when the device is not usable or the probe fails. Any other value is refused.
  - Why the probe (added after the PR #90 review, which asked for the KVM branch to be read with care before its first real run): with systemd, `/dev/kvm` is a static device node of mode 0666 whenever the `kvm` module exists, even where KVM cannot run (VT-x/AMD-V off, a VM without nested virtualization). The device test alone chose `kvm` there, and every boot then failed with QEMU exit status 1. Checked in the dev container (no KVM): with `QEMU_KVM_DEVICE=/dev/null` the real QEMU 11.1.4 probe fails with "failed to initialize kvm: No such file or directory" and the choice is `tcg (...)`; forced `kvm` is refused; the same probe command with `-accel tcg` exits 0, so the command line and the `quit` path work. The successful KVM probe first ran in CI on 2026-12-06 (see the evidence below).
  - Every QEMU start (`run-qemu.sh` in both modes, which also covers the slopnet suites, `disk-persistence-test.sh`, and the Python suites that start QEMU themselves) passes `-accel <choice>`.
  - Every report has an `accelerator:` line. Run mode prints `run: accelerator: ...`, which the console suites copy into their reports. `make check-env` prints the choice for information only.
  - Every suite also prints, and writes into its report, one line per measured interval: `qemu-timing: accel=<kvm|tcg> duration=<seconds>s deadline=<seconds>s <what>`. The intervals are each QEMU boot (`run-qemu.sh` test mode, so also the slopnet suites; each boot of `run-test-stage6-disk`, `run-test-stage6-system` and its UBSan build, and `run-test-stage6-crash`), the whole run of the two console suites (from starting `make run`/`run-login` until QEMU has ended), and each PBKDF2 step of the login, two-boot and crash suites, each with the deadline that bounded it. `grep qemu-timing:` over a CI log or the uploaded `build/reports/` gives the accelerator and every margin, so the rule below can be reapplied from any run without reading serial logs (added after the PR #90 review).
  - `run-qemu-test` uses a fake QEMU that records its arguments, with `QEMU_KVM_DEVICE` stand-ins: `/dev/null` as usable; a missing path, a regular file and, where present, a character device without access as unusable. The fake also answers the probe, succeeding or failing on request. It checks `-accel kvm|tcg`, forcing, the refusals (QEMU not started), the report and run-mode lines, no `-cpu`, identical arguments apart from the accelerator, exactly one probe when KVM is a candidate and none otherwise, and a usable device whose probe fails: TCG with QEMU's message in the report and run-mode line, and a refused `QEMU_ACCEL=kvm`. The test unsets `QEMU_ACCEL` and `QEMU_KVM_DEVICE` first, so the caller's environment cannot change it.
  - **Rule:** a deadline is 4x the slowest measured TCG time of what it bounds, rounded up: to 30 s with a 60 s minimum for a whole run or boot, and to 5 s for one PBKDF2 step. The slowest supported host governs: every host with TCG measurements counts (the emulated Mac of D-070, the slowest, and GitHub's x86_64 runners so far), and a deadline must hold on all of them. Where a host has only a total over several boots, a boot is taken as that total times the largest share that boot has in any per-boot TCG measurement (wording made explicit on 2026-12-06, after the first per-boot TCG run showed that the even split used until then underestimated the later boots). The factor leaves room for a busy shared host while a hang is still reported within minutes. Re-deriving a value needs only the `qemu-timing:` lines of a TCG run (`QEMU_ACCEL=tcg` on a KVM host): the largest `duration=` of that kind, times 4, rounded up. KVM timings show CI's margin but do not set deadlines, because a deadline must also hold on a host without KVM.
  - `TIMEOUT=N` (command line or environment) overrides every suite. Otherwise each Makefile rule passes its own value through `qemu_timeout`, and `TIMEOUT ?= 60` stays for the short suites and for rules that pass `$(TIMEOUT)`. `LOGIN_TIMEOUT` and `FAILED_LOGIN_TIMEOUT` override the step deadlines, now also in the UBSan rules. Empty values mean the default.
  - **Values** (docs/TESTING.md has the table and the measurements): 60 s for the short single-boot suites and the #1 disk probe per boot; 120 s for the slopinit suites, slopinit-UBSan and slopsh; 360 s for `run-test-login`; 660 s for `run-test-login-ubsan` (540 s until 2026-12-06); 180 s per boot for the two-boot suite and 270 s per boot for its UBSan build; 480 s per boot for `run-test-stage6-crash` (150, 210 and 360 s until 2026-12-06, from even splits of whole-suite totals); PBKDF2 steps 25 s for normal images and 70 s for UBSan images (40 s until 2026-12-06).
  - **CI (D-085):** the `run-tests` job sets `QEMU_ACCEL=kvm`, so every boot fails instead of falling back to TCG when KVM does not start, and a passing run shows that KVM was used; the job no longer passes `TIMEOUT=120`, so each suite runs with its own deadline. Neither `make check` job, as `slop` or as root (D-087), sets it: they boot nothing real. A manual run (`workflow_dispatch`) has the input `qemu_accel`, `kvm` (default) or `tcg`: with `tcg` the `run-tests` job runs every suite under TCG on an x86_64 runner, with the deadlines as committed, and its `qemu-timing:` lines are the x86_64 TCG measurements the rule needs. Pushes and pull requests always use `kvm`. The value reaches the shell only through an environment variable and is checked against `kvm|tcg` before use.
  - **Iteration count:** checked from outside `slopuser/auth.c`. `run-test-login` reads `/etc/shadow` as root after alice's `passwd` change and requires `$pbkdf2-sha256$600000$` on root, alice and locked, plus a non-fixture salt for alice. `run-test-stage6-system` does the same for root, alice and bob after `slopuser passwd bob`, in the normal and UBSan images.
- **Why:** one decision point makes every suite fast where KVM exists and identical where it does not, and reporting the choice keeps results comparable. Deadlines are failure detectors; they should follow measurements, with a rule a later agent can reapply.
- **Evidence (2026-12-05, measured on PR #90's branch, which first carried this change):**
  - Measured on an arm64 Mac with QEMU 11.1.4 TCG in an x86_64 container under Rosetta, while other VMs ran. This is an upper bound for the slow path, not the x86_64 build host's numbers (D-060 measured 0.23 s natively for 600,000 iterations).
  - PBKDF2 steps, seconds from sending the password to the result (normal / UBSan): successful login 4.2-5.2 / 4.2-6.6; failed login (to the `Login incorrect` line, printed before the fixed 2 s delay, which is therefore not included) 4.4-6.1 / 4.4-9.6; `passwd` wrong old password 2.4-3.0 / 2.4-3.6; old-password check 2.4-2.8 / 2.4-3.4; new hash and write 3.2 / 3.0-4.0; `slopuser passwd` 2.6-3.0 / 5.2-5.8.
  - Whole runs: `run-test` 11 s, libc 12, libc-UBSan 14, slopinit 28, reboot 29, SIGTERM 27, SIGINT 25, nolog 13, slopinit-UBSan 27, slopsh 25, disk probe 20 (two boots), rust 9, spam-unit 10, login 84, login-UBSan 128, two-boot 66, UBSan two-boot 73, crash suite 351 (four boots, busy machine) and 70-77 (idle).
  - The UBSan PBKDF2 steps here are 1.0-1.6x the normal ones, not the large factor D-056 assumed.
  - `run-qemu-test` failed 20 checks against the previous runner. It now passes 25 cases in the container and 27 in the test VM.
  - At that time the KVM branch had not run for real: no host used for the change had `/dev/kvm`. It first ran in CI on 2026-12-06, below.
- **Evidence added in the re-delivery (2026-12-06, after the PR #90 review):**
  - x86_64 TCG whole-suite times from the six CI `make run-tests` jobs that ran before this change (no `-accel`, so TCG; `TIMEOUT=120`): runs 47584222800 and 47584160699 on `main`, 47581240349, 47593420448, 47590064953 and 47613751542 on pull requests. Each time is the job log's timestamp of the suite's PASS line minus the second-resolution start stamp in its report or log name. Every suite is within its deadline by at least the factor 4 except the UBSan two-boot suite: 40-102 s for two boots, so up to about 51 s a boot by the half-total convention used for the Mac numbers, which gives 4 x 51 = 204, rounded up to 210 s per boot (the Mac alone gave 150 s); superseded on 2026-12-06 by the measured per-boot split, below. The full table is in TESTING.md.
  - Those jobs' reports had no step timings, so no x86_64 TCG PBKDF2 step time exists yet. In the same jobs the whole login suites took 40-61 s against the Mac's 84 and 128 s, which suggests the x86_64 TCG steps are faster than the Mac's, not slower; the 25 s and 40 s step deadlines stand on the Mac numbers until a TCG run on x86_64 records `qemu-timing:` step lines.
  - `run-qemu-test` with the probe and timing-line cases: 28 cases PASS in the dev container on 2026-12-06 (one SKIP: no character device without access there); against the previous `qemu-accel.sh` the new probe cases fail (14 failure lines).
- **CI evidence (2026-12-06, x86_64 with KVM on GitHub's runners):** runs 47644461746 (head `6391f76`, tested as the merge `f50dc6f` into `main` `e8c8dc4`) and 47646208347 (head `e7b6584`, the same tree with signed-off commits, tested as the merge `00ee8db`).
  - Both jobs passed in both runs with the deadlines exactly as committed and no `TIMEOUT` override: `make check` printed `check: PASS` (8 min 27 s and 8 min 18 s), `make run-tests` passed all twenty suites (4 min 30 s and 4 min 23 s).
  - The KVM path ran for real: `check-env` in the `check` job printed `QEMU accelerator       kvm (/dev/kvm is usable and QEMU starts KVM)`, the first successful probe, and all 51 `qemu-timing:` lines of each `run-tests` job say `accel=kvm` (a plain `grep qemu-timing:` finds 53 because the job log also echoes the workflow's own comment twice) (that job forces `QEMU_ACCEL=kvm`, so a TCG fallback would have failed it).
  - Margins: no boot or console run used more than 11 % of its deadline (`run-test-slopsh`, 13.4 of 120 s); the UBSan two-boot boots took at most 11.0 of 210 s. The ten UBSan PBKDF2 steps took 0.4-1.2 s against 40 s, the fifteen normal ones 0.4-0.6 s against 25 s. TESTING.md has the per-suite table ("measurements C").
  - These are KVM times; they do not set deadlines. The x86_64 TCG times follow.
- **x86_64 TCG evidence (2026-12-06):** manual CI run 47648592442 on the fork `diffiii/slopinux` (`qemu_accel=tcg`, head `8360c0e`, GitHub's `ubuntu-24.04` runner in the CI container). Both jobs passed with the deadlines as committed and no `TIMEOUT` override (`make check` 10 min 58 s, `make run-tests` 7 min 14 s, all twenty suites); all 51 `qemu-timing:` lines say `accel=tcg`.
  - No boot or run used more than 15 % of its deadline (two-boot boot 2: 22.2 of 150 s; UBSan two-boot boot 2: 29.8 of 210 s; slopinit UBSan 17 of 120 s). The fifteen normal PBKDF2 steps took 1.6-3.2 s against 25 s, the ten UBSan steps 1.6-5.2 s against 40 s. TESTING.md has the table ("measurements D").
  - The PR #90 review asked for the UBSan step deadlines (60/90 s lowered to 40 s) to be checked against CI timings: on x86_64 they take 1.6-5.2 s under TCG and 0.4-1.2 s under KVM. By the rule x86_64 TCG alone would give 25 s; the Mac's 9.6 s gives 40 s and governs, so 40 s stays. Likewise 25 s for the normal steps (x86_64 alone: 15 s), and every whole-run deadline (each is set by the Mac's numbers, which are slower than x86_64's).
  - Per-boot times show the two boots of the two-boot suites are not equal: boot 2 takes 67 % of the total (65 % in the UBSan build) under TCG, and about the same share under KVM; the crash suite's boot 4 takes 33 % of four. The 150 s, 210 s and 360 s per-boot deadlines had been derived from even splits of whole-suite totals (A: 66 s, B: 102 s, A: 351 s). With the measured shares the rule gives 180 s for `run-test-stage6-system`, 270 s for its UBSan build and 480 s for `run-test-stage6-crash`, so those three were too short and were raised to these values. x86_64 TCG alone would give 90, 120 and 60 s.
  - Still not measured: per-boot times on the Mac (the multi-boot suites have only totals there, so the share estimate stands in for them), and `run-test-spam-unit` with the Stage 8 PRs (71-73 s under CI's TCG in set B).
- **Rule wording (2026-12-06):** every recorded TCG run counts, on every host, not only the latest. GitHub's shared runners varied from run to run: two TCG runs of the same binaries (TESTING.md sets D and F) differed by 1.1-1.75x for normal code and up to 2.7x for UBSan code, and in the slower one UBSan code ran 2.5-3x slower than on the Mac, so "the Mac is the slowest host" holds for most suites but not all. The factor 4 is kept; a slower run recorded later can raise a deadline again.
- **Correction (2026-12-06, found by the review of PR #101):** `run-test-login-ubsan` had always booted the normal login image (its harness started `make run-login`, whose recipe sets `INITRAMFS` itself; see the D-056 correction). Every "UBSan console login" number above and in TESTING.md sets A-D is therefore the normal image: the Mac's 128 s whole run, the console-login part of set A's UBSan step ranges, set B's 42-61 s, set C's 19.2 s and 0.4-0.6 s steps and set D's 44.4 s and 1.6-3.2 s steps. The real UBSan steps in those sets are only the two-boot suite's (C 0.8-1.2 s, D 5.2 s).
  - Fix: the UBSan image has its own target, `make run-login-ubsan`; `run-test-login-ubsan` passes `RUN_TARGET=run-login-ubsan` to the harness, which starts that target. Both console harnesses read the image QEMU was given from run-qemu.sh's `run: booting` line, record it as `initramfs booted:` and check it is the requested file. `make console-image-test` (in `make check`) runs the three console suites through their real targets with a fake QEMU and checks each `-initrd`; against the previous wiring it fails (the UBSan suite's `-initrd` was the normal image).
  - Audit of the same kind of fault: only the two console suites start QEMU through a nested make. `run-test-slopsh` starts `make run`, which boots the same image the harness requests (no variant; now checked too). Every other QEMU suite passes its image to `run-qemu.sh` or starts QEMU itself with it: the slopinit, libc, slophello, rust, spam-unit and slopnet suites (`INITRAMFS` set by the suite's own recipe), and the disk, two-boot (and its UBSan build) and crash suites (`IMAGE`). The environment the harness passes on does reach the nested make's `run-qemu.sh`: `QEMU_ACCEL`, `KERNEL` and `BUILD` are inherited (the x86_64 TCG run's console suites report `accel=tcg` although auto mode would have chosen KVM there); `TIMEOUT`, `LOGIN_TIMEOUT` and `FAILED_LOGIN_TIMEOUT` are read by the harness itself.
  - First real run (set E in TESTING.md): `make run-test-login-ubsan TIMEOUT=300` on the Mac (TCG), PASS with 40 checks, no trap; whole run 75.8 s, PBKDF2 steps 5.25-5.68 s. By itself that gives 330 s and 25 s.
  - x86_64 runs of the real image (head `4e8e9e2`, 2026-12-06), both jobs green with the deadlines as committed then: KVM, CI run 47652671170: steps 0.8-1.0 s, whole run 23.2 s; TCG, manual run 47652664524 on the fork: steps 13.8-17.2 s, whole run 160.6 s, and the two-boot UBSan steps 13.8-14.0 s (5.2 s in the earlier TCG run 47648592442; that job was 1.58x faster overall). By the rule the TCG run gives 70 s per UBSan PBKDF2 step (4 x 17.2) and 660 s for the UBSan console-login run (4 x 160.6), so the 40 s and 540 s deadlines were too short and were raised to 70 s and 660 s. CI run 47656035045 (2026-12-06, head `7c4cbfe`, tested as the merge `699af73` into `main` `04db648`) ran them: all three jobs PASS, the UBSan steps 0.8-1.0 s against `deadline=70s`, the UBSan console-login run 23.2 s against `deadline=660s`, all 51 `qemu-timing:` lines `accel=kvm`. Every other deadline still follows from the rule with the slower run included (TESTING.md has the per-deadline list); the UBSan two-boot suite's 270 s per boot holds narrowly (4 x 66.3 = 265).
- **Consequences:** on a KVM host every suite gets faster without a change. A host where `/dev/kvm` is accessible but KVM cannot start runs under TCG and says why in every report; `QEMU_ACCEL=kvm` turns that into a failure where KVM is required (CI). The UBSan PBKDF2 step limits went down from 60/90 s to 40 s on the Mac's numbers; the first x86_64 TCG run of the real UBSan console-login image showed that was too low by the rule (17.2 s, needing 70 s), which is the PR #90 review's concern. The iteration count in shipped and test images stays 600,000, and both console suites fail if any stored hash does not carry it.

## D-085 — Continuous integration on GitHub Actions

- **Date:** 2026-12-05 · **Status:** implemented; passes on `Slopinux/slopinux` and
  on the fork (see Evidence). (D-075 to D-084 are taken by the open PRs #90 and #91.)
  **Update (D-081):** the TCG period below has ended in the change that brought
  `scripts/qemu-accel.sh`: `make run-tests` runs with `QEMU_ACCEL=kvm` and each suite's
  own deadline, without the `TIMEOUT=120` override. The bullets below describe the
  first version.
- **Problem:** a full `make check` and `make run-tests` takes 50 to 75 minutes on the
  arm64 Mac (D-070), where every host suite runs in an emulated test VM, and only an
  agent with the right machine can run them at all. PRs were merged on the evidence of
  whoever ran the tests last, and nothing re-ran them on the merged result.
- **Options considered:**
  - Run on the Ubuntu runner directly (apt packages). Rejected: Ubuntu 24.04 has an
    older GCC (warnings and `-fanalyzer` findings differ under `-Werror`), no
    `linux-zen` kernel or modules, and a kernel image only root can read.
  - An `archlinux:latest` container. Rejected: a rolling distribution makes the
    toolchain change under the tests, so a CI failure could come from Arch, not the
    change.
  - Build and publish our own CI image. Rejected for now: it needs a registry, write
    permissions and a rebuild process, for a saving of about two minutes per run.
  - An Arch Linux container pinned to one Arch Linux Archive snapshot. Chosen.
- **Choices:**
  - `.github/workflows/ci.yml` runs on every pull request, every push to `main` and on
    demand. Two parallel jobs on `ubuntu-24.04` (x86_64): `make check` and `make
    run-tests`, each after `make -j all`. A newer push to the same PR cancels the older
    run.
  - The container is `archlinux:base` with a fixed image tag; pacman's only server is
    the Arch Linux Archive snapshot `ARCH_SNAPSHOT` (2026/12/05), and `pacman -Suu`
    brings every package to that snapshot's version: GCC 16.2.1, binutils 2.47, Python
    3.14.10, QEMU 11.1.4 and `linux-zen` 7.3.6-zen1-2, the versions in DEPENDENCIES.md.
    The downloaded packages are cached per snapshot, so the archive is only used when
    the snapshot changes. Rust is rustup's toolchain at the Makefile's `RUST_VERSION`
    (1.96.0, the version `make check-env` requires) with Clippy (D-065), read from the
    Makefile so the two cannot drift apart, and called through its toolchain
    directory, not the rustup proxy.
  - `/boot/vmlinuz-linux-zen` (D-010's default) is installed by the kernel package's
    mkinitcpio hook, so the commands are the ones in the docs, with no `KERNEL=`.
  - The suites run as an ordinary user (`slop`), as on a developer host, so the
    non-root checks run and root-only checks report SKIP as they do locally. A
    separate job as root is proposed in #93.
  - `make run-tests` gets `TIMEOUT=120` (local default 60 s) while QEMU runs under
    TCG: some leeway for the software emulator without letting a suite get several
    times slower unnoticed. The override is removed once KVM is used.
  - `/dev/kvm` is passed into the container and made usable by that user; QEMU uses it
    once PR #90's `scripts/qemu-accel.sh` (its D-081) is on `main`, and TCG until then.
    The device is required: on a runner without it the container does not start
    (GitHub's standard Linux runners have it).
  - `build/reports/` and `build/logs/` are uploaded as an artifact of every run, kept
    14 days, so a failure can be read without re-running it.
  - The token is read-only and `actions/checkout` keeps no credentials.
- **Why:** native x86_64 runs every host suite directly, with no test VM; GitHub's
  runners cost nothing for a public repository; a pinned snapshot keeps results
  comparable with DEPENDENCIES.md; and every PR gets the same evidence, produced the
  same way, before an owner merges it.
- **Consequences:**
  - A CI pass is evidence for AGENTS.md §5 only for the commit it ran on, and only
    for what it ran: SKIP lines in its reports stay SKIPs.
  - Changing a tool version is a change to `ARCH_SNAPSHOT` (or the Makefile's
    `RUST_VERSION`) plus DEPENDENCIES.md, made in its own PR, so a toolchain change is
    tested by itself.
  - Making the two jobs required checks for merging is a repository setting only the
    owners can change; until they do, CI informs and does not block.
  - The ELF audit, the dependency rule and everything else stay unchanged: CI is a
    build-time tool and nothing from it enters an image.
- **Evidence (2026-12-05):** run https://github.com/diffiii/slopinux/actions/runs/47577471456
  on commit `587c721`, from a draft PR inside the fork, because PR #92 got no run on
  `Slopinux/slopinux`. `make check` took 9 min 39 s and `make run-tests` 6 min 3 s
  (TCG); each job took 11 min 7 s and 7 min 30 s from start to end, and the two run at
  the same time. Uncached provisioning took 45 s plus 6 s for Rust. A PR's caches are
  only visible to that PR, so pushes to `main` seed the shared cache. The second run (commit
  `f69f714`, `TIMEOUT=120`, run 47578626963) restored both caches: provisioning 15 s,
  `make check` 7 min 14 s, `make run-tests` 5 min 28 s, slowest suite about 45 s.
  First run on `Slopinux/slopinux`: the push of the merge commit `b35cab0`, run
  https://github.com/Slopinux/slopinux/actions/runs/47579883604, both jobs PASS (jobs
  8 min 17 s and 9 min 3 s).

## D-087 — CI runs `make check` a second time, as root (amends D-085)

- **Date:** 2026-12-06 · **Status:** implemented (issue #93); the root job's first
  result comes from the CI run on its pull request (see Evidence).
- **Problem:** D-085's jobs run every suite as the ordinary user `slop`, so the test
  branches that need root never run in CI: the `geteuid() == 0` branches of
  `tests/sloplibc/libc-test-identity.c` against the host kernel and the host's
  `/etc/group`, the foreign-owner case of `tests/sloplibc/resolv_test.py`, and a
  meaningful owner/group-preservation check in `scripts/tests/passwd-test.sh` (as
  `slop` in CI it has no supplementary group, so the check compares a file with itself).
  Some suites had never run as root on a host at all.
- **Options considered:**
  - Run every job as root. Rejected: the non-root checks (EPERM from the kernel,
    unreadable files, the production `passwd`/`slopuser` refusing a non-root caller)
    would stop running, and they are the ones that model a developer host.
  - Repeat `make run-tests` as root too. Rejected: the QEMU suites already run their
    checks as root inside the guest: the guest kernel starts each suite's `/init` (a
    test binary such as libc-test, rust-test or spam-unit, or `slopinit`) as root, and
    the login suites additionally log in as the ordinary user `alice`. As root on the
    host only the harness (`scripts/run-qemu.sh` and its Python serial readers) would
    change user.
  - A separate workflow or a copied job. Rejected: the step list would exist twice and
    drift.
  - One more entry in the existing job's matrix. Chosen.
- **Choices:**
  - The matrix lists its three jobs with `include:` and a `user` field: `check` and
    `run-tests` as `slop`, and `check` as `root`. The ordinary-user jobs keep their
    names (`make check`, `make run-tests`) and artifact names; the new one is
    `make check (root)` with the artifact `check-root-reports`. Their steps and what
    they test are unchanged.
  - The root job builds and tests as the container's root with Docker's default
    capability set (CHOWN, DAC_OVERRIDE, FSETID, FOWNER, MKNOD, NET_RAW, SETGID,
    SETUID, SETFCAP, SETPCAP, NET_BIND_SERVICE, SYS_CHROOT, KILL, AUDIT_WRITE; not
    SYS_ADMIN, NET_ADMIN, SYS_MODULE, SYS_BOOT, SYSLOG, DAC_READ_SEARCH) and
    Docker's default seccomp profile, which GitHub's container jobs use. Every job
    prints its `Cap*` lines into the log.
  - The root job `chown -R root:root`s the checkout (the slop jobs give it to `slop`),
    so the workspace directory, created by the runner as another uid, does not trip
    git's "dubious ownership" check in `scripts/tests/analyze-test.sh` (`git ls-files`).
    It creates no `slop` account: the root-only branches switch to numeric ids
    (65534, gid 1 or 2), never to a named user.
- **AGENTS.md §7:** the rule forbids running Slopinux system components on a developer
  host. A CI container is created for one job and thrown away, so root there can harm
  nothing that outlives the run; the rule is unchanged for developer hosts, and the
  workflow and TESTING.md say not to run `make check` as root there. The audit below
  was still done first, so that a mistake in a suite cannot reach the runner either.
- **Safety audit of `make check` as uid 0** (every prerequisite of `check` and every
  script and test binary it runs, read on 2026-12-06):
  - No suite boots QEMU (`run-qemu-test` uses a fake `qemu-system-x86_64` and kernel
    files it writes), mounts, loads a module, reboots, sets the time or changes the
    network.
  - Reboot: libc-test, rust-test, slopcrypto-test and spam-unit call `reboot(2)` only
    as PID 1, `stage6-disk-test` refuses to run unless it is PID 1, and no suite runs
    `slopinit`. On the host the tests are never PID 1 (CI's `--init` is).
  - Network: `slopnet-test`'s changing cases (`addr add/del`, `link set`, `route`,
    `up`) run only when `scripts/tests/hostcaps.py` says the process is not root and
    holds neither `CAP_NET_ADMIN` in `CapEff` nor in `CapAmb`; uid 0 is always
    "skip". The cases that run as root name the missing interface `slop-none0` (the
    kernel answers ENODEV before changing anything), `up` only with `-n` (print the
    plan), and `dhcp` only on `slop-none0`, an over-long name or, when
    `/etc/slop/slopnet` does not exist, no interface; all fail at the interface or
    configuration lookup, before any link change or DHCP packet. `ping` sends one
    echo to 192.0.2.1 (TEST-NET-1), as it does for `slop`. `slopnet`'s resolv.conf
    writer is tested on a scratch path.
  - Modules and kernel log: `slopbox insmod`'s refusal case is guarded by the same
    helper (`sys_module`); the cases that run fail on usage, a missing file or an
    over-long parameter before `finit_module`. libc-test calls `finit_module` on the
    host only when not root. `slopbox dmesg`, `mount` and `umount` are tested for usage
    errors only, which are decided before any syscall; libc-test's `klogctl` calls are
    an invalid action and the size query.
  - Host files: the production `passwd` and `slopuser` would edit the host's `/etc`
    as root; both suites run them only when `id -u` is not 0 (now with a SKIP line).
    The test builds (`passwd-test`, `slopuser-test`) are always given `--root` on a
    scratch directory under `build/`; without it they would default to `/etc`, which
    is a risk only if a future test line forgets the option. `sloplogd` unlinks and
    binds its socket paths at start; `sloplog-test` always sets all four
    `SLOPLOG_*` overrides to its scratch directory, so the host's `/dev/log` and
    `/run/slop` are never touched. Every other write is under `build/` or a
    `tempfile` directory; `make-initramfs.sh` and `make-disk-image.sh` refuse a rootfs
    outside `build/`, and `initramfs-test` checks that refusal with paths that do not
    exist.
  - Processes: `kill` is sent only to the suites' own children and shells, `kill -0`
    to `$$`, and `kill -0 2147483647`. As root a stale pid could reach a foreign
    process where an ordinary user would get EPERM; the suites wait for their children
    before signalling them, so this is not expected, but it is one more reason not to
    run `make check` as root on a developer host.
  - Identity: libc-test's root branches change ids only in forked children.
    `fakeroot` (disk images, also in `repro-check`) really chowns files under `build/`
    when the caller is root.
  - With the full capability set (`sudo make check` on a developer host) the same
    guards hold; the extra capabilities (NET_ADMIN, SYS_MODULE, SYS_ADMIN, SYS_BOOT,
    SYSLOG) are not reached by any case that runs as root. The leftovers are a
    root-owned `build/` and the pid point above.
- **Root behaviour audit and fixes:**
  - `scripts/tests/slopuser-test.sh`: "a read-only `/etc` must fail" chmods the
    scratch directory to 0555, which root's CAP_DAC_OVERRIDE ignores, so the add
    succeeded and the suite failed as root. The case now runs only where a probe file
    cannot be created in the 0555 directory, and reports
    `SKIP: read-only database` otherwise. The existing root SKIP for the production
    binary is now printed too, not only logged. Same for `slopuser-test-ubsan-run`.
  - `scripts/tests/passwd-test.sh`: as root the shadow file gets gid 1 (2 if the
    primary group is 1) before the first change, so the owner/group-preservation check
    compares against a group the process does not have, as it does for a user with a
    supplementary group (the same choice as the open PR #90). The two cases that were
    skipped silently as root (production setuid refusal, unreadable shadow file) print
    SKIP lines.
  - `scripts/tests/libc-test.sh`: libc-test leaves out its `finit_module` EPERM case
    as root on the host; its output is compared byte for byte, so the script prints
    the SKIP line.
  - `tests/slopsh/test_slopsh.py`: three checks were left out silently as root (a
    pattern in a mode-0 directory, `[ -r ]`/`[ -w ]` on a mode-0 file, `.` of a mode-0
    file). Each is now a `subTest` that calls `skipTest` as root, and the suite prints
    one `SKIP:` line per skipped check after its result line.
  - Already correct as root, by reading: `elf-audit-test` (unreadable map) and
    `run-qemu-test` (unreadable kernel) probe with `[ -r ]` and SKIP; `slopnet-test`
    and `slopbox-test` SKIP their EPERM cases through `hostcaps.py`;
    `resolv_test.py` runs its foreign-owner case only as root; the identity and
    `access()` checks of libc-test have root branches; slopsh's EACCES cases use files
    with no execute bit, which root cannot execute either.
- **Consequences:**
  - A check skipped in one job may run in the other: `check-reports` and
    `check-root-reports` together are the evidence for both users.
  - One more job of about the length of `make check` runs in parallel with the others.
  - Root-only checks added later (PR #90's D-076 and D-083 cases) run in this job
    once they are on `main`; a failure there is a failing test like any other.
- **Evidence (2026-12-06):** local, on the arm64 Mac: the workflow parses (Ruby's
  YAML loader: three matrix entries, the job and artifact name expressions), every
  `run:` script passes `bash -n`, the changed shell scripts pass `sh -n` and the
  Python file parses. In the test VM (x86_64 Linux under QEMU TCG), as root with the
  bounding set cut to Docker's defaults by `setpriv` (`CapEff: 00000000a80425fb`, uid 0,
  groups 0): the previous `slopuser-test.sh` failed with "add succeeded on a read-only
  database" and "read-only add left a passwd entry"; the new `make slopuser-test-run`
  passed with `SKIP: read-only database` and `SKIP: production non-root check`. As
  `slop` in the same VM, `make slopuser-test-run` passed and ran the read-only case
  (its log shows `slopuser: cannot add charlie: Permission denied`, no SKIP). The VM
  does not apply Docker's seccomp profile.
  The full root `make check`, a full-capability root run, and the other changed suites
  (`passwd-test`, `libc-test`, `slopsh-test`, as root and as `slop`) were not run
  locally (owner decision: CI runs them). The pull request's CI run is the evidence for
  those (STATUS.md, *CI*).
- **Addendum (2026-12-06, when D-081 met this job):** three parts of `make check` from
  D-081 run as root here and were not in the audit above. `check-env` starts a real
  QEMU once to probe KVM (`-machine none -accel kvm`, quit through its monitor: it
  creates a VM with no machine and runs nothing). `console-image-test` runs the console
  suites' make targets with a fake QEMU. `run-qemu-test`'s accelerator case for a
  device the user cannot read and write cannot be built as root and reports SKIP
  ("running as root"), following the convention above. Checked in the dev container as
  root (on a copy of the tree) and as uid 1000: `run-qemu-test` PASS (28 cases) and
  `console-image-test` PASS (4 cases) both ways. In CI run 47656035045 (2026-12-06, head `7c4cbfe`, tested as the merge `699af73` into `main` `04db648`) both
  check jobs printed `console-image-test: PASS (4 cases)`, and the root job printed
  `run-qemu-test: SKIP: accel kvm-no-access: root can read and write every device
  (running as root)` and `check: PASS`.

## D-088 — Run CI from a checkout under the test user's trusted home

- **Date:** 2026-12-06. **Status:** implemented for PR #100; inspect that PR's
  latest checks for CI validation of its current head.
- **Problem:** Stage 8 #5's first host CLI command failed with `unsafe state path
  ancestor`. Diagnostic run [47612710533](https://github.com/Slopinux/slopinux/actions/runs/47612710533)
  printed the actual container layout: `slop` is uid/gid 1000, the checkout was
  chowned to 1000, but `/__w` and `/__w/slopinux` are uid/gid 1001, mode 0755.
  Chowning the checkout leaves foreign-owned state and key ancestors. Production
  SPAM correctly refuses them under D-097.
- **Choice:** copy the checked-out repository, including Git metadata, to
  `/home/slop/slopinux`, chown that copy to `slop`, and run both build and tests
  there. Build output stays inside that repository's ignored `build/`. Upload
  reports/logs from the copied checkout. Retain numeric ancestor diagnostics and
  add a quick real-CLI empty-state probe before the long suites.
- **Why:** the existing trust rules then apply to CI just as on a developer host.
  Do not allowlist UID 1001, exempt CI paths, skip the suite, run tests as root,
  change shared mount ownership, or relax the production filesystem boundary.
  The toolchain, runtime and dependency rules remain unchanged; `cp`/`chown` are
  already build dependencies.
- **Regression:** host cases refuse writable ancestors even above private state
  leaves. QEMU alone creates a uid-1001 0755 directory containing a uid-1000
  private leaf; the real uid-1000 CLI refuses both state and trusted-key paths
  through it without creating state, then installs through safe paths. The old
  CI layout fails the existing empty-state test; the fixed workflow must pass
  that same test and its new early probe.
- **Local evidence:** `make check` PASS (539 core commands and previous suites),
  targeted core QEMU PASS (27 checks), Clippy and ELF audit of the modified
  selftest PASS. Full QEMU/reproducibility evidence is recorded in STATUS.md.
- **Root CI job (2026-12-06):** when `main` was merged into the SPAM stack, its third
  job, `make check` as root (D-087), was given the same treatment: it copies the
  checkout to `/root/slopinux`, owned by root below root-owned `/`, and builds and
  tests there, so SPAM's checks see trusted ancestors for uid 0 as well. The
  ordinary-user jobs still run as `slop` in `/home/slop/slopinux`.

## D-098 — Internet access in the default development boot

- **Date:** 2026-12-06
- **Problem:** the owner wants `make run` to have internet access and ping
  `www.kernel.org`; only the Stage 9 test images configured a network card.
- **Choice:** build a separate `run-initramfs.cpio` with the existing Slopinux
  slopnet, kernel-matched virtio modules and a small development overlay. Load the
  driver and apply a static IPv4 configuration before starting the shell; QEMU
  user networking provides NAT, gateway and DNS. No DHCP daemon is necessary for
  QEMU's fixed development subnet. Keep the kernel-independent shell archive for
  host archive checks and reproducibility. The network units report failure while
  leaving the shell available to diagnose it.
- **Alternatives:** attaching a card alone leaves the driver and configuration
  missing; TAP/bridging requires host configuration and privileges; reusing the
  network test image runs test services and shuts the VM down.
- **Boundary:** no third-party userspace is added to the guest, no ports are
  forwarded, and the runner does not change host configuration. Internet echo
  depends on host ping socket permissions and remote ICMP policy. Ping takes a
  hostname; TCP port 443 reachability does not imply HTTPS/TLS support.
- **Validation:** fake-QEMU regression for both aliases; boot configuration and
  gateway echo in the standard console suite; opt-in live kernel.org DNS, echo and
  TCP test. Session results and environment limitations are in STATUS.md.

## D-099 — Rust 1.96.0 is a minimum, with matching Clippy (amends D-065)

- **Date:** 2026-12-06
- **Problem:** the exact Rust 1.96.0 requirement rejects newer stable compilers,
  including the owner's installed 1.99.1 despite its passing build and runtime tests.
- **Owner decision:** accept Rust 1.96.0 or above.
- **Choice:** `RUST_VERSION` is the minimum stable release. Compare major, minor
  and patch numerically; reject older, malformed and prerelease version strings.
  Check Clippy against the selected compiler's release series rather than the
  minimum. Keep the target rlib checks and the complete ELF audit unchanged.
- **CI:** continue installing 1.96.0 to exercise the minimum supported compiler;
  builds on newer compilers must pass the same checks. Reproducibility means two
  builds with the same toolchain, not identical output across compiler versions.
- **Validation:** `rust-version-test` exercises the minimum, newer patch/minor and
  three-digit minor versions, old/malformed/prerelease strings and mismatched
  Clippy. See STATUS.md for this session's full host check result.

- **Integration with current main:** Clippy 1.99 rejected constant
  `chunks_exact(2)` calls in SPAM's hex decoder and gzip fixture decoder. Use
  `as_chunks::<2>().0.iter()` in both, preserving the existing validation and
  decoding behavior rather than suppressing the warnings. The ordinary Clippy
  targets failed before these edits and pass after them (12 crates).

## D-100 — Bind network images to the selected kernel and support built-in drivers

- **Date:** 2026-12-06. **Trigger:** PR #113's requested review changes.
- **Problem:** a kernel selected through `KERNEL` could be older than the staged
  module list and so reuse a previous kernel's drivers. The packager also treated
  built-in drivers as missing and omitted a modular virtio PCI transport.
- **Choice:** before checking the module-list target, run a content-based selection
  check. A host-only `kmods-net/selected-kernel` stamp records the resolved kernel
  path, embedded release, selected module directory and requested drivers. Write
  it only when these change. The stamp invalidates the load order and all network
  archives on selection changes, including older-dated kernels and changed symlink
  targets; unchanged selections keep archive mtimes unchanged. The kernel image
  also remains a prerequisite for ordinary rebuilds at the same path/release.
- **Drivers:** request both `virtio_pci` and `virtio_net`, with dependencies before
  each driver. Skip built-ins identified by `modules.builtin`, including built-in
  dependencies; a fully built-in setup may have no `modules.dep` and an empty load
  order. Missing drivers still fail the build, and cycles remain errors. Remove
  obsolete staged .ko files when switching to built-ins. Built-in semantics follow
  the [kernel Kbuild documentation](https://www.kernel.org/doc/html/latest/kbuild/kbuild.html#modules-builtin).
- **Boundary:** the stamp contains host paths but is not copied into an image.
  Only the selected Linux kernel's modules enter the guest; no host module loader,
  host configuration change or additional runtime dependency is introduced.
- **Validation:** `kernel-module-test` drives the real run-image recipe with
  synthetic bzImages and module metadata, extracts the archive and compares its
  payloads. Fixtures are never loaded or booted. Session evidence is in STATUS.md.

- **Re-review follow-up (2026-12-06):** the reviewer approved the three fixes but
  reproduced stale archives after replacing a module within the same release.
  The host selection stamp now also records SHA-256 fingerprints of every selected
  module source (the compressed source when applicable), `modules.dep` and
  `modules.builtin`. The graph is resolved before fingerprinting so transitive
  dependencies are included. Content changes refresh staging and all dependent
  images even when input timestamps are preserved; unchanged content leaves the
  stamp and archives untouched. Python's existing build-only hashlib does the
  fingerprinting; no hashing library or cache data enters the guest. Tests replace
  direct/transitive modules and both metadata files at their old timestamps.

## D-102 — Apply and review the owner-supplied Stage 7 security patch

- **Date:** 2026-12-07
- **Scope:** the owner requested application and review of
  `slopinux-stage7-security.patch`. This is a bounded hardening change, not the
  start or acceptance of the entire deferred Stage 7 milestone.
- **Choice:** login checks the account expiry day and the configured password
  inactivity deadline after password verification. A clock error refuses login.
  The existing parser bounds each shadow day field at 2147483647, so the sum of
  three fields fits the supported x86_64 `long`. This does not implement a forced
  password-change conversation or a complete password-aging policy.
- **Choice:** sloplog renders message controls and non-ASCII bytes as `\xHH`,
  doubles literal backslashes and indents embedded newlines. Tabs remain literal.
  The journal retains the original bytes. Human-readable output therefore changes
  for Unicode, backslashes and multiline messages; the stored/query-protocol
  payload does not change.
- **Choice:** interactive service children explicitly call the original Slopinux
  `vhangup` syscall wrapper before reopening the console, while ignoring SIGHUP
  for that operation, then restore its disposition before exec. Any reported
  setup failure ends the child before a user shell starts.
- **Review qualification:** a guest-only probe forks an unprivileged descendant
  which ignores SIGHUP, calls setsid and retains its console descriptors across
  logout. On this host's kernel, both the original and patched supervisor revoke
  them: write returns EIO and read returns EOF. Thus this review does not reproduce
  the pre-patch console leak asserted in the patch comment, and cannot attribute
  its prevention in that scenario to the new vhangup call. The console change is
  retained as explicit hardening, with no demonstrated regression in the tested
  path. A different reproducer is needed to substantiate that vulnerability claim.
- **Evidence:** the isolated before/after images do reproduce expired-account
  admission and raw terminal controls/unindented forged journal lines before the
  patch, and their refusal/escaping afterwards (`build/stage7-review.log`, images
  and serial captures under `build/stage7-review/`). The new permanent journal
  regression fails two assertions with the original client and passes all 59
  checks with the patched client, with both ordinary and UBSan daemons. Full
  host/QEMU results are recorded in STATUS.md. No dependency was added.
- **Update (D-188):** the console review was extended to the session/tty
  lifecycle, surviving background/detached descendants and open/reopen failure
  paths; the vulnerability assertion in the comment was narrowed to explicit
  defense in depth. See D-188.

## D-103 — Restrict the runtime tmpfs from the owner's second security patch

- **Integration (2026-12-18):** main already sets and tests mode 0755. This PR adds
  the 10% capacity limit and the guest capacity and unprivileged-create checks.
  The before/after comparison below is against the original patch base.

- **Date:** 2026-12-07
- **Problem:** the earlier guest penetration probe observed `/run` mounted mode
  1777, allowing uid 1000 to create an 8 MiB file and reserve names there. Creating
  the underlying mount-point directory as 0755 does not set the tmpfs root mode.
- **Choice:** apply the additional change in the cumulative
  `slopinux-stage7-security-2.patch`: pass mount data through `mount_one` and mount
  `/run` with `mode=0755,size=10%`. Other mounts continue to receive NULL data.
  The first patch's changes were verified already present and were not applied
  twice. `/tmp` retains its existing shared writable behavior.
- **Consequences:** ordinary users cannot create entries directly in `/run`.
  Services needing writable runtime directories must receive suitable separately
  owned subdirectories. The size limit bounds tmpfs file capacity; it is not a
  complete per-user memory quota or protection against filling `/tmp`. Existing
  mount-failure handling still logs failures and continues; this change adds no
  fail-closed boot policy. Journal retention and its flooding finding are unchanged.
- **Regression evidence:** three permanent checks fail against the previous
  supervisor, then pass after application: root:root mode 0755, actual tmpfs
  capacity at 10% of guest RAM (statfs against MemTotal, one-page rounding
  tolerance), and EACCES on an exclusive create attempted by the existing
  unprivileged service. The capacity test reads statistics instead of filling the
  filesystem. These tests run only in QEMU. Logs:
  `build/stage7-patch2-before.log`, `build/stage7-patch2-after.log`; full suite and
  follow-up penetration-probe results are recorded in STATUS.md. No dependency
  was added.

## D-122 — Decisions split into project-wide and per-component files

- **Date:** 2026-12-08 · **Status:** accepted (owner), implemented. Amends D-004.
- **Problem:** `docs/DECISIONS.md` had grown to 5,103 lines and 100 entries, about two
  thirds of them about a single component (slopsh alone had 20). Agents had to read past
  them to find the rules that apply everywhere. Component reference docs
  (`SLOPSH.md`, `SLOPNET.md`, `SPAM.md`, `SPAM-HANDOFF.md`, and `SLOPCC.md`/`SLOPTLS.md`
  in open PRs) were piling up as unrelated files at the top of `docs/`.
- **Options:** keep one file; split it by stage; split it by component with renumbering;
  split it by component and keep the global numbers.
- **Choice:** split by component, with global numbers.
  - `docs/DECISIONS.md` holds the decisions that apply to the whole project or to more
    than one component (rules, licence, languages and interoperation, toolchain, build,
    boot, images, QEMU, CI, stage scope and order, security policy), plus an index of
    every decision number with its title and file.
  - `docs/<component>/DECISIONS.md` holds the decisions that change nothing outside that
    component; `<component>` is the top-level source directory's name.
  - A component's own reference doc becomes `docs/<component>/README.md`
    (`SLOPSH.md` → `slopsh/README.md`, `SLOPNET.md` → `slopnet/README.md`, `SPAM.md` →
    `spam/README.md`, `SPAM-HANDOFF.md` → `spam/HANDOFF.md`).
  - Numbers are never renumbered and stay unique across all files, so the `D-NNN`
    references in code and docs stay valid. Each entry was moved unchanged except for
    the paths of the moved docs.
  - `scripts/check-decisions.py` (`make decisions-check`, part of `make check`) fails on
    a duplicate number, a malformed heading, or an index that does not match the
    headings; `scripts/tests/decisions-check-test.py` tests it.
- **Why:** an agent reads the project file and its own component's file. Global numbers
  keep every existing reference correct and let a grep find any decision; the index and
  its check make a number collision visible in `make check`. The split was landed in one
  PR, and every open PR was then updated to the new layout by merging `main` (no rebase,
  AGENTS.md §6) rather than asking each author to redo it.
- **Not done here:** `STATUS.md` (about 1,000 lines of session log above the current state)
  and `TESTING.md` (about 1,000 lines of per-component test descriptions) are not split yet.

## D-123 — VGA text console uses the kernel's virtual terminal, not 0xB8000

- **Date:** 2026-12-10 · **Status:** implemented (display workstream, phase T).
- **Problem:** every image booted with `console=ttyS0` and `-nographic`, so the only
  usable terminal was the serial port. The owner asked for a VGA text console first and
  framebuffer graphics later. The legacy VGA text buffer at `0xB8000` is not a graphics
  framebuffer and is owned by the kernel's `vgacon`.
- **Options:** (a) write characters to `0xB8000`/`/dev/mem` from a userspace program;
  (b) use the kernel's virtual terminals (`/dev/ttyN`) with `vgacon` and run getty/login
  there; (c) write a framebuffer terminal with an own font immediately.
- **Choice:** (b). The dual-console image registers `console=tty0` in addition to the
  serial console and runs one `getty` on `ttyS0` and one on `tty1` (D-124). The kernel's
  `vgacon` draws characters, owns the font, cursor, scrolling and the PS/2 keyboard;
  Slopinux only reads and writes the tty. `make run-vga` shows the VGA console in a QEMU
  window; `make run-test-vga` drives it headlessly through QMP. Nothing writes `0xB8000`.
- **Why:** this is the smallest safe change. `0xB8000` is legacy physical text memory:
  `/dev/mem` is restricted, the kernel already owns it, and writing beside `vgacon`
  corrupts the console state. A userspace framebuffer terminal would need a graphics
  driver, an original font and an output loop before showing the first prompt. The VT
  path reuses the kernel's tested console and the existing login/terminal code.
- **Evidence (2026-12-10):** `make slopinit-test-run` PASS, 162 host checks (the new
  `tty` parser cases are in D-124); `make run-test-vga` PASS, 11 checks under KVM, QEMU
  11.1.4, kernel 7.3.7: serial login, `/dev/vcs1` carrying the `tty1` prompt, QMP
  `send-key` logging in alice on the VGA console, `id` showing uid 1000, a command's
  output in `/dev/vcs1`, a non-empty PPM screenshot, clean poweroff and no kernel panic.
  `make run-vga` started QEMU with the GTK backend; the automated proof does not depend
  on the window.
- **Consequences:** the VGA text console is 80x25 with the kernel's font and colours;
  it is not a graphics API. Colour bars, shapes and bitmaps need `/dev/fb0`/DRM and a
  separate graphics component and decision (the proposed phase G). The default serial
  boot and all serial suites are unchanged. A manual `make run-vga` needs QEMU built with
  GTK or SDL; the tests use `-display none` and QMP. Text on a non-active VT blocks in
  `read()` until that VT becomes active; the default active VT is `tty1`.

## D-171 — Managed journal records carry and rate-limit a unit's non-root identity

- **Date:** 2026-12-16 · **Status:** implemented (#136). Amends D-053's managed-record
  attribution and rate limit.
- **Problem:** PID 1 forwarded every service's output over the root-only managed ingest
  socket with the same `RECORD` header regardless of the unit's resolved `user=`/`group=`.
  `sloplogd` attributed every managed record to its own uid/gid and applied the per-uid
  token bucket only to `/dev/log`, so an unprivileged unit owner could write at disk
  speed without the limiter and have its output look root-owned (issue #136).
- **Options:** (a) rely only on socket peer credentials, which are always PID 1's root
  and lose the unit's identity; (b) add optional `uid=<uid> gid=<gid>` managed-header
  fields for non-root units and share the existing per-uid token bucket; (c) rate-limit
  every managed writer, which would throttle root units and the fixed `login` writer.
  Chosen: (b).
- **Choice:** The managed header is
  `RECORD <timestamp_ns> <pid> <service> <stream> <len> [uid=<uid> gid=<gid>]\n`.
  `slopinit` adds the fields only when the unit's resolved identity is not root
  (`svc->uid` or `svc->gid` non-zero); root units, the fixed `login` writer and
  `stage6-journal-record` omit them. `sloplogd` requires both fields or neither,
  rejects incomplete identities and attributes
  the record to that uid/gid, and calls the existing `rate_allow()` table for an explicit
  non-root uid before appending; a dropped record increments the existing `rate_limited`
  counter. An absent `uid=` and `uid=0` stay trusted and unlimited, so the existing
  root-only managed bursts still work. `sloplog` prints the uid and gid on managed
  records whose uid or gid is non-zero and reports the counter as
  `journal record(s) rate-limited`.
- **Why:** This closes the bypass with one optional wire extension and no second rate
  table. Only PID 1 and the root-only writers can send on `/run/slop/log.sock`, so a
  non-root unit cannot omit its identity or claim another uid; a unit that stays within
  the per-uid limit retains the same retention behaviour as `/dev/log` (#115 is
  unchanged).
- **Evidence (2026-12-16):** `make sloplog-test` on the unmodified fix base failed 3 of
  59 checks (`a non-root managed identity is rate-limited`, `a managed record carries
  its unit uid/gid, not the daemon's`, `rate-limited managed records are counted`) with
  `0` accepted records and `rate_limited` unchanged; after the fix `make sloplog-test`
  and `make sloplog-test-ubsan` PASS 59 checks, including the existing 600/1000-record
  root-managed bursts. `make logfwd-test-run` PASS 8 checks (the non-root record header
  carries `uid=1000 gid=1002`, the root record omits the fields); `make
  slopinit-test-run` PASS; `make run-test-slopinit` PASS in QEMU (KVM, 12 s), including
  the new guest check that the `serviceuser` record carries uid 1000 gid 1002.
- **Consequences:** A non-root unit's managed records share the 64-slot per-uid bucket
  with its `/dev/log` traffic; root units and the `login` writer remain unlimited. The
  counter is now shared by both channels and survives only until `sloplogd` restarts,
  like the limiter table itself.

---

## D-167 — Native Rust toolchain as an opt-in SPAM package

- **Date:** 2026-12-15 · **Status:** accepted by owner; package planned.
- **Problem:** a native Rust compiler needs upstream code beyond the `no_std`
  allowance of D-065. Bundling it by default would change the base system.
- **Decision:** permit upstream `std`, `rustc`, the target sysroot and necessary
  toolchain components only for a separately installed SPAM package, provisionally
  `rust`. Use sloplibc, never glibc or musl. Record exact inputs, versions,
  licenses and reasons before shipping. This is not a general crates.io exception.
- **Boundary:** neither default images nor their dependency closure may pull in
  this package. No static `std` in base programs, including SPAM. Existing host
  Rust build tools and the base `no_std` policy are independent of this decision.
  Keep upstream sources outside version control and build/test the port separately.
  Retain the base ELF audit and require a distinct package audit of the actual
  static ELF and link inputs before distribution.
- **Acceptance:** boot a clean guest without the toolchain, explicitly install
  the signed package with SPAM, verify it, compile and run a Rust `std` program
  in the guest, remove the package and verify that the base still works.


---

## D-168 — Opt-in native Rust `std` target and adapter boundary (R5)

- **Deletion limit (review #242):** `read_dir` skips both dot entries.
  Recursive removal uses the shared path-based traversal. It does not
  defend against a concurrent rename or symlink substitution between
  inspection and descent. Use only on trees whose writers are trusted
  and excluded during removal, pending a descriptor-relative walker.

- **Date:** 2026-12-15 · **Status:** accepted; R5 opt-in prototype gate
  passed. The signed SPAM package and native compiler remain D-167/R6 work.
- **Problem:** upstream `std` needs Rust platform modules and C ABI contracts
  that a GNU host target does not provide for Slopinux. Enabling `std` in the
  base build would violate D-065/D-167; changing the target to `cfg(unix)`
  would pull in the upstream Unix/libc modules before their bindings exist.
- **Choice:** keep the base `no_std` toolchain untouched. `rust-port/` holds
  the opt-in target JSON (`x86_64-unknown-slopinux`, `target_os="slopinux"`,
  no `target_family="unix"`), Rust platform adapters and a small C ABI shim.
  `rust-port/build.py` verifies the SHA-256 of the local official
  `rust-src-1.100.1.tar.xz` archive, extracts it only under `build/`, copies
  our adapters into the target selectors and builds a separate `std` sysroot
  with the host 1.100.1 `rustc`/`cargo` and `RUSTC_BOOTSTRAP=1`. Upstream
  sources are not vendored. `rust-port/platform.c` is compiled with sloplibc
  headers and the guest links with `start.o`, `libsloplibc.a`, `platform.o`
  and `init.o`; the ELF audit and a strict link-input check allow only those
  objects plus the 13 target rlibs (no `libc`/`unwind` archive members).
- **Adapters:** allocation (`posix_memalign`/`free`), TLS errno, stdio,
  `getrandom`, pthread-backed `std::thread`, static TLS destructors, futex
  synchronization, pipes, filesystem, process spawning, TCP/UDP sockets and
  address lookup, startup arguments, environment, paths and time. The shim
  keeps `pthread_attr_t`, `stat`, `dirent`, `sockaddr` and `iovec` layouts
  identical to sloplibc; `std::process::exit` calls sloplibc `exit`. The path
  adapter treats Slopinux root paths as POSIX absolute paths. Unimplemented
  adapters return errors (for example no-follow chmod and timestamps, creation
  time, multicast); these are adapter gaps, not missing kernel features, and
  they never report success.
- **Boundary:** this is a dedicated opt-in guest, not part of default images,
  `make check`, or `make run-tests`. Unsupported areas remain: dynamic loading,
  unwinding (`panic=abort`), `std::os::unix::*` extension APIs, asynchronous
  signal/stack-overflow integration in `std`, `pre_exec`, process groups and
  multicast. `Command` supports argv, cwd, environment changes and
  stdin/stdout/stderr pipes and reports exec failures through a CLOEXEC pipe.
  The signed `rust` SPAM package, its package audit and removal acceptance
  test, and a native hosted `rustc` are still R6 work.
- **Evidence (2026-12-15):** with the local checked
  `rust-src-1.100.1.tar.xz`, `make BUILD=build/r5
  RUST_SRC_ARCHIVE=... run-test-rust-std` built 13 target archives and a
  static guest, passed ELF audit 7/7 with 24 allowed link inputs, and passed
  QEMU: `Hello from Slopinux!`, `std: threads joined`, `std: fs ok`,
  `std: process ok`, `std: network ok`, `std: tls dropped`, `rust-std: PASS`.
  The guest exercises `println!`, `thread::scope`, `Mutex`/`Barrier`, four
  worker TLS destructors, `std::io::pipe`, args/env/paths, filesystem create/
  read/write/seek/sync/permissions/copy/rename/symlink/read_dir/remove,
  `Command::output`/`status`/ENOENT, TCP echo with `ToSocketAddrs`, and UDP
  loopback. GCC `-fanalyzer` passed on `rust-port/platform.c` and
  `tests/rust/optional-init.c`. Base regression on the same branch:
  `libc-test-run` (four variants), `rust-test-run` (8 cases), targeted Clippy
  and `decisions-check` passed.

---

## D-169 — Static Cranelift native Rust compiler, original rust-slopld linker and opt-in package (R6)

- **Update (2026-12-21):** D-227 records the new build directory, bootstrap
  key, archive member inventory and linker limits. The package audit detects
  accidental foreign inputs. It cannot authenticate an object deliberately
  made to match a permitted member's name, metadata and symbols.

- **Owner review (2026-12-16):** D-141 reserves `bin/slopld` for the
  C toolchain. Install the distinct Rust linker as `bin/rust-slopld` and
  select it in the native target so SPAM can install both. The historical
  evidence below predates this rename. Rebuild the bootstrap tree on changes
  to adapters, target or source patches; force a relink for changes confined
  to native objects. Verify both
  unstripped ELFs and GNU ld maps before stripping, then enforce the package
  file list, modes and paired crate hashes. Ship Rust and Cranelift licence
  texts and the LLVM exception in `share/licenses/rust`.
  GNU ld retains an undefined `__tls_get_addr` symbol after TLSGD relaxation
  in the original unstripped R6 programs. The port now implements the ABI
  for the one static TLS module using the same rounded PT_TLS span as
  sloplibc. The native linker still rejects calls outside a recognized pair.

- **Date:** 2026-12-15 · **Status:** implemented and tested as an opt-in local
  package; production release key and publication review remain later work.
- **Problem:** R5 proved upstream `std` on the separate Slopinux target, but
  D-167 still requires a compiler hosted on Slopinux, a linker with no host
  GNU toolchain, a signed SPAM package and a clean-guest install/compile/run/
  remove acceptance test. LLVM would bring a large C++ runtime and dynamic
  loading; a dynamic Cranelift backend would require a dynamic loader that
  Slopinux does not provide.
- **Inputs and licences:** upstream Rust source archive
  `rustc-1.100.1-src.tar.xz` from `https://static.rust-lang.org/dist/`,
  SHA-256 `0478d9d8c0e462dfc51bc277c77dab80de8f93d83a39ad8f258bf92e6678a5ad`
  (Rust Project dual licence MIT OR Apache-2.0; individual vendored crates
  keep the licence files recorded in the archive, notably Cranelift 0.135.0
  under Apache-2.0 WITH LLVM-exception). The archive is extracted only under
  `build/rust-native-toolchain/src` by `rust-port/compiler.py`, never placed in the repository;
  no crates.io dependency was added. The original `rust-port/rust-slopld.rs`,
  `rust-port/platform.c`, sloplibc startup objects and `libsloplibc.a` are
  Slopinux source. The acceptance package is signed with a deterministic
  test-only Ed25519 seed (`0x4d` repeated 32 times); it must not be
  distributed as a release package.
- **Choice:** build the native `x86_64-unknown-slopinux` compiler with the
  static `rustc_codegen_cranelift` rlib linked into `rustc` (x86_64 only,
  `rustc_interface` static dispatch, no dynamic backend or LLVM). Patches
  applied by `rust-port/compiler.py` add the built-in Slopinux target
  (`Os::Slopinux`, panic abort, static relocation, local-exec TLS, linker
  `rust-slopld`), make `std/build.rs` treat Slopinux as a normal stable target,
  use a Vec-backed `memmap`, bind `getrandom` and `target-lexicon` to
  Slopinux, disable `libloading`/`ctrlc`, and let rustc locate its sysroot
  from `current_exe` on Slopinux. Bootstrap uses GNU `ld` only while
  building the host test compiler and passes the native start/platform/libc
  objects when linking the target compiler.
- **Linker:** `rust-port/rust-slopld.rs` is an original static ELF64 x86_64
  linker implementing the Rust/Cranelift link subset: ELF64 REL objects and
  GNU ar/rlib archives with lazy extraction, `--wrap`, `-Map`, GOT/
  GOTPCREL, static local-exec TLS (`TPOFF`/GOTTPOFF) and relaxation of a
  recognized Cranelift TLSGD/`__tls_get_addr` call pair to local-exec.
  Unpaired TLSGD or `__tls_get_addr` calls are refused. `rust-port/platform.c`
  also defines `__tls_get_addr` for the one static TLS module using the same
  rounded PT_TLS span as sloplibc (see Owner review), because GNU ld retains
  the symbol in unstripped programs. It appends the package's `self-contained`
  `start.o`, `platform.o` and `libsloplibc.a` from its install tree. Dynamic
  objects, linker scripts, LTO and COMDAT group deduplication are outside its
  scope and are rejected; it is not a general-purpose linker.
- **Package:** the opt-in `rust-1.100.1-x86_64.slpkg` payload contains
  stripped `bin/rustc` and `bin/rust-slopld`, the 26 public target `std` rlibs,
  gzip-compressed standalone `.rmeta` files (the `rustc_metadata` loader
  decompresses gzip via the already-linked `flate2`), and
  `lib/rustlib/x86_64-unknown-slopinux/lib/self-contained/{start.o,
  platform.o,libsloplibc.a}`, and the licence files
  `share/licenses/rust/{LICENSE-MIT,LICENSE-APACHE,LICENSE-Cranelift,
  LLVM-exception.txt}` (Rust and Cranelift texts plus the LLVM exception).
  Compression keeps the unpacked payload under SPAM's 256 MiB limit.
  `scripts/rust-package-audit.py` checks the static executables (ELF64 ET_EXEC,
  no interpreter/dynamic sections/relocations/undefined symbols), native
  objects, rlib archives, compressed metadata, licence files and the unpacked
  size. The package is built and installed only by opt-in
  `make rust-native-package` / `make run-test-rust-native`, never by base
  `make`, `make check` or `make run-tests`.
- **Acceptance and limits:** `tests/rust/native-init.c` boots as PID 1 in a
  clean guest, installs and verifies the package as uid 1000 with SPAM,
  compiles and runs `tests/rust/native-hello.rs` (stdout, thread, fs),
  removes the package and checks the base `slophello`. Not included: proc
  macros, Cargo, self-hosting, unwinding, inline assembly in the guest (no
  assembler is packaged; Cranelift requires an external `as` for asm).
- **Evidence (2026-12-15):** `rust-port/compiler.py` built the static
  `rustc 1.100.1` (Cranelift 0.135.0) and `slopld`, populated the 26-crate
  target std sysroot and produced `build/r6/rust-1.100.1-x86_64.slpkg`
  (108,352,359 bytes, SHA-256
  `d20f8b04f50c5d7dfa0412a754cff59f90d277088992b9c73476568c61bd52eb`);
  the payload has 63 entries and 257,715,516 unpacked bytes (under SPAM's
  256 MiB limit), with stripped `bin/rustc` 212,912,576 bytes and
  `bin/slopld` 1,099,024 bytes. `scripts/rust-package-audit.py` PASS:
  888 checks, 0 failed. The packaged stripped `rustc` read the compressed
  `.rmeta` sysroot and, with packaged `slopld`, compiled and ran a host smoke
  program (`println!`, thread, filesystem). `make run-test-rust-native`
  with the host kernel `7.3.7-zen1-1-zen`, QEMU 11.1.4, KVM, `QEMU_MEM=2048`: 63 s, 9/9 guest
  checks PASS (`rustc-native: PASS`), including clean install/verify,
  `rustc 1.100.1`, compile/link/run `native rustc: hello` + `threads ok` +
  `fs ok`, remove, link removed, base `slophello` still works and clean
  poweroff. A 1 GiB guest OOM-killed `spam install`; 2 GiB is the tested
  memory size. Base build, audit and `make check`/`run-tests` do not
  reference this package.

## D-227 — Optional Rust process capture, linker limits and package inputs (#286)

- **Date:** 2026-12-21 · **Status:** implemented. Amends D-168 and D-169.
- **Problem:** a reader thread could fail to start or leave a child unreaped on
  a read error. The linker silently accepted inputs it could not represent.
  The bootstrap cache survived host compiler changes, and the base audit
  reserved the common directory name `r6` while the package audit accepted
  foreign ELF objects in valid `.rlib` files.
- **Processes:** `Command::output` uses `poll` when capturing two streams.
  A single read per ready descriptor avoids starving the other pipe. Close
  readers before waiting and report the capture error after the wait. Keep
  the close-on-exec error writer above fd 2 before `fork`.
- **Linker:** refuse W+X, REL/CREL relocation sections and common/weak
  conflicts until their semantics are supported. Honor verbatim archive names
  and both rustc strip modes. Refuse non-regular destinations, including
  symlinks, immediately before rename. As with other build outputs, the
  caller must control the destination directory: another writer could race
  the metadata check.
- **Build:** reserve `rust-native-toolchain` below `BUILD`, keeping the old
  source archive location as the default. Keep rejecting old R6 toolchain
  inputs (ARCHITECTURE §4.1). Include `rustc -vV` in both the source cache
  and the copied host sysroot so that they change together.
- **Package:** verify GNU archive names including long names, Rust metadata,
  the crate-specific codegen unit names in `lib.rmeta-link`, the Rust compiler
  marker and matching assembly units. Only `compiler_builtins` may also carry
  the recorded 31 native helpers. Require each once with its expected global
  definition. These checks complement the pinned source digest and link maps;
  they do not prove the provenance of individual object bytes.

## D-189 — CI runs the suites in parallel with make -j (amends D-085)

- **Date:** 2026-12-17 · **Status:** implemented (owner request). Amends D-085; the
  jobs, users and accelerator of D-081, D-085, D-087 and D-088 are unchanged.
- **Problem:** `make check` took 24 min in each check job and `make run-tests` 7 min
  (run 50099588175), because only the build used `-j`. A run cost about 60
  job-minutes, and with many pull requests open, jobs also waited up to 32 min for a
  runner. The slowest suites were `repro-check` (256 s), `spam-fuzz` (156 s),
  `spam-core` (137 s) and the two HTTP repository suites (236 s, nearly all of it
  waiting for time limits), run one after the other.
- **Options considered:**
  - More jobs, each with a part of `make check`. Not now: every job repeats about
    2 min of setup and build and takes another runner, which lengthens the queue.
    It remains possible if this is not enough.
  - `make -j` within the existing jobs. Chosen.
- **Choices:**
  - The three jobs run `make -j$(nproc) -k -Otarget`. `-k` reports every failing
    suite instead of the first; `-Otarget` keeps each suite's output in one piece.
  - `run-tests` lists its suites as prerequisites instead of one sub-make per line,
    so `-j` applies. Without `-j` it still runs them one at a time, in order.
  - `spam-http-run` and `spam-https-run` bound wall-clock times tightly (for example
    1.4 to 2.0 s). They follow `.WAIT` in `check`, so each runs alone at the end. The two
    slopsh suites run there too, beside each other only: they give job control fixed
    0.2 s pauses, and in this PR's first CI run (50148188065, root job) a loaded machine
    needed longer, which failed `test_interactive_job_control`.
  - The console harnesses start their nested make with `--output-sync=none`. With the
    inherited `-Otarget` it held the whole console back until QEMU had ended, so the
    harness never saw a prompt. Removing `MAKEFLAGS` instead would lose variables
    given on the command line, such as `RUN_INITRAMFS`.
  - A manual TCG run keeps `run-tests` serial: its times set the deadlines (D-081).
- **Consequences:** a suite must not share a scratch path or a fixed port with another
  one. With `-Otarget` a suite's output appears when it ends, not while it runs.
- **Evidence (2026-12-17, ordinary user, 4 CPUs of the x86_64 host, KVM):** from a clean
  build, `make -j4 -k -Otarget check` PASS in 708 s (a disk with slow `fsync`, which
  `spam-fuzz` and `spam-core` call about 190,000 times) and `run-tests` with the same
  options PASS in 105 s, no guest above 25 % of its deadline. `console-image-test`
  fails its three new cases with the old harnesses and passes all 9 with the new ones.
  Not run locally: the root job (D-087); the pull request's CI run covers it.
## D-188 — Narrow the Stage 7 stale-console claim to defense in depth

- **Date:** 2026-12-17 · **Status:** implemented (#117); amends D-102's console
  review qualification.
- **Problem:** the D-102 source comment claimed that a process left by an earlier
  login (a background job ignoring SIGHUP or one that called `setsid`) keeps a
  usable console descriptor across logout, so without the added `vhangup` it
  could read the next user's credentials or draw a fake login prompt. The only
  review evidence was one guest probe on kernel 7.3.7-zen1-1-zen, where both the
  original and the patched supervisor returned EIO on write and EOF on read. #117
  asked for the exact session/tty lifecycle, normal logout, abnormal termination,
  surviving background/detached processes and terminal open/reopen failure
  behaviour before keeping or narrowing that claim.
- **Demonstrated in QEMU (kernel 7.3.7-zen1-1-zen):** the capture and login path
  is one session leader PID (`getty` execs `login`, which execs the shell) with no
  process change. On the login image, `/dev/ttyS0` and `/dev/console` are 0600
  root:root (`/dev/tty` is 0666). A uid 1000 login session (`alice`) started an
  ignored-SIGHUP/TTIN/TTOU background job in the same session and a forked
  descendant that called `setsid`; both kept inherited descriptors 0–2 plus an
  extra `/dev/tty` descriptor opened while the session was live. After a normal
  `logout` (session leader exit 0) **and** after `SIGKILL` to the session leader,
  on the patched supervisor **and** on a temporary pre-D-102 supervisor built
  from `d932249e^`:
  - every old descriptor was no longer a tty, nonblocking read returned EOF (0),
    and write returned EIO (-1, errno 5); the detached descendant had its own
    session, while the background job stayed in the old session;
  - unprivileged reopen attempts on `/dev/ttyS0` and `/dev/console` returned
    EACCES (13), and `/dev/tty` returned ENXIO (6);
  - a new login session acquired a controlling terminal (`isatty(0)=1`,
    `tcgetattr` succeeds, `tcgetpgrp(0)` equals its process group) and `/dev/tty`
    opens; PID 1's console logging continued after the new getty's `vhangup`
    (for example the reaped-orphan record from the probe).
  Thus the tested ordinary logout and fatal-signal paths already hang up the tty
  in the kernel before the next session's `vhangup`; the patch did not change
  their outcome. The failed reproduction is not proof that no other path exists.
- **Integration with D-124 (2026-12-18):** both opens use the same selector.
  A named tty is always reopened by that name, never redirected to the active
  console. Unnamed units retain the active-console fallback. D-170 already
  implements the account checks; keep the shared rule. Further aging policy
  remains tracked in #116.
- **Terminal open/reopen failure behaviour (source review and temporary
  instrumented QEMU images under `build/`, not committed):** in
  `child_exec_interactive`, a failed initial open, `sigaction`, `vhangup`, reopen
  or SIGHUP restore calls `child_fail` and exits the child 127 before `dup2`/exec
  (fail closed). Injecting an initial-open EACCES and a post-`vhangup` reopen EIO
  each produced `slopinit: getty: open/reopen the console failed: errno N` on the
  inherited console descriptor, parent status 32512 and `restarting in 0 ms`;
  getty retried rapidly (~392 and ~335 attempts in 2 s) with no prompt and no
  kernel panic, while PID 1's `/dev/console` log descriptor still worked after
  the successful `vhangup`. With the helper forced to `/dev/console` for both
  opens (the sysfs-active fallback), `setsid` + open `/dev/console` leaves no
  controlling terminal (`tty_nr=0`, `/dev/tty` ENXIO), `vhangup()` returned 0 as
  a no-op on this kernel, and the login prompt still appeared, without a
  controlling terminal, under both supervisors. Failure of `vhangup` itself
  (for example missing capability or kernel support) follows the same source
  fail-closed path; it was not separately injected.
- **Choice:** keep the explicit `vhangup`/reopen as **defense in depth**, not as
  a demonstrated fix for a pre-patch leak. The source comment now states that
  Linux's session-leader exit already hangs up the tty in the tested logout and
  SIGKILL paths, that the call keeps the hangup local to the supervisor for other
  configurations or lifetime paths, and that setup failures fail closed. Retain
  a permanent compatibility test in `run-test-login`/`run-test-login-ubsan`: it
  starts the same-session and detached descendants before alice's first logout,
  triggers them after the next alice login and after killing that replacement
  session leader with SIGKILL, and checks revoked descriptors, refused reopens,
  the new session's controlling terminal and PID 1's post-vhangup log. The test
  passes all 89 checks with both the patched and pre-D-102 supervisor on kernel
  7.3.7-zen1-1-zen, so it is compatibility evidence, not a failed-before/passed-
  after exploit regression.
- **Assumptions and limits:** results cover QEMU's serial console `ttyS0` on
  kernel 7.3.7-zen1-1-zen, normal exit and SIGKILL of a single-threaded session
  leader, and an unprivileged login user whose device nodes are 0600 root:root.
  Other fatal signals use the same kernel exit path but were not run separately.
  A privileged (root) descendant can reopen `/dev/ttyS0` by path; root is outside
  the credential boundary, and this review did not establish a root-reopen leak.
  Other console drivers/VT configurations, kernels with different hangup
  behaviour, multithreaded session leaders and future interactive-unit
  configurations remain assumptions outside the demonstrated set.
- **Evidence:** permanent test `login-console-test.py` PASS 89 checks with
  KVM/kernel 7.3.7-zen1-1-zen (pre-D-102 image also 89); `make run-tests` PASS
  all 22 QEMU suites with no kernel panic; targeted logs and temporary
  failure-injection images remain under ignored `build/`; full check results are
  recorded in STATUS.md. No dependency was added.

## D-256 — The owners' answers to the open questions of the split (amends D-243, D-250)

- **Date:** 2026-12-23 · **Status:** decided by the owners.
- **Problem:** D-243 to D-255 left some questions to the owners.
- **Choice:**
  1. **A package that hides a system command** (D-243): SPAM will warn when it installs one, also
     from other publishers. It does not refuse, because an owner of a system may want it. The
     release script still refuses such a package of ours. The warning is not written yet.
  2. **One signed SPAM channel for all base packages** of an image, `slopfetch` too. This is about
     where packages are published: each program and package has its own Git repository
     (Slopinux/slopinux#522).
  3. **A newer package does not stop the build of an image** (D-250): the lock file decides.
  4. **A change of `login-verify`** starts here, then `slopgfx` follows, and both packages come
     into the images in one pull request ([its README](https://github.com/Slopinux/slopuser/blob/main/docs/slopuser/README.md#changing-the-interface)).
  5. **`Slopinux/sloplibc` becomes the canonical home of `sloplibc`**, with its own versioned SPAM
     package. The SDK may include matching, pinned source and build artifacts for those who need
     them, as the compiler does for its self-build (D-248).
  6. **The kernel:** the images shall not depend on Arch's kernel. The owners want either a kernel
     that the user brings or one from kernel.org. D-257 has the choice. Until the images have
     that kernel D-010 applies.
- **Limits:** a build already takes any kernel with `KERNEL=FILE`, if the modules of its release
  are installed. An installed system has no command to change its kernel.

## D-257 — The images get Linux 7.4 from kernel.org (completes D-256)

- **Date:** 2026-12-23 · **Status:** decided by the owners. The images use it since D-283.
- **Problem:** D-256 left open which kernel replaces Arch's.
- **Options:** 7.3, which kernel.org lists as longterm until October 2028; 7.4, the mainline
  release of 2026-12-20; only a kernel that the user brings.
- **Choice:** mainline 7.4, unpatched, with every driver built in. The configuration and the build
  scripts are in [Slopinux/kernel](https://github.com/Slopinux/kernel); its `kernel.lock` pins the
  source archive by SHA-256. `KERNEL=FILE` still takes any other kernel.
- **Evidence:** `make run-tests` passes completely with it, and `make run-tests-media` passed in
  the trial. Two machines built the same file. It has not run on real hardware.
- **Consequences:** 7.4 is not a longterm release. kernel.org normally ends the fixes for such a
  version a few weeks after the next one, so the images then have to move to a newer version.
- **Open:** the owners still have to decide who watches for the fixes of 7.4 (7.4.1 and later).
  `Slopinux/kernel` pins exactly 7.4, and nothing there looks for a newer version.

## D-258 — One repository and one package for every program and library (amends D-254, D-256)

- **Date:** 2026-12-23 · **Status:** the target is decided by the owners
  ([#522](https://github.com/Slopinux/slopinux/issues/522)). The table, the order and the
  handling of shared code are proposed for review.
- **Problem:** #479 left `slopinit`, `sloplog`, `slopuser`, `slopnet`, `sloplibc` and `slopcrypto`
  in this repository, because their changes often span components. D-254 said that a library
  is not a package. Several packages hold more than one program.
- **Choice:**
  1. Every program, every library and every package gets its own Git repository, `sloplibc` and
     `slopcc-bootstrap` too. There are no permanent exceptions. How often changes span
     components decides the order and the tests.
  2. Packages with several programs are split: `slopinit` and `slopctl`, `sloplogd` and `sloplog`,
     the five account programs, the five compiler programs, the two of Stage 10 and the two test
     programs of Stage 6. A link such as `slopui` or a command of `slopbox` is not a program of
     its own.
  3. A library also gets a versioned SPAM package. Its source archive stays: builds pin it, and
     Rust needs it. The SDK records the version and SHA-256 of what it is made from.
  4. Code that several programs compile in becomes a library or a public header with one owner
     before they are separated. It is never copied for good.
  5. This repository keeps the integration: images, locks, common tests, SDK and shared tools.
  6. Publishing to the official SPAM repository happens only with the shared tools of the
     maintainers, never from a component's repository.
- **Consequences:** about 30 repositories. A fix in `sloplibc` needs a new release of every
  program, as before (D-252), but the steps are spread over more pull requests.
- **Limits:** only the plan and the agent rules change here. Which repositories are prepared is in
  [DECENTRALIZATION.md](DECENTRALIZATION.md#the-repository-of-each-program).

## D-259 — The released packages are checked for the libraries they contain (amends D-252)

- **Date:** 2026-12-23 · **Status:** asked for in the review of #502
  ([#522](https://github.com/Slopinux/slopinux/issues/522)); the details are proposed for review.
- **Problem:** D-252 looks for a forgotten component by reading `sdk.lock` on every `main`. That
  shows what would be built today. If the lock was changed but no release followed, everything
  looks right and the image still has the faulty code. `spam` can also pin an old `sloptls`
  while its SDK is new.
- **Choice:**
  1. `packages/released.txt` has one line for each published archive, also of a package that is
     in no image: name, version, SHA-256, repository and commit. The repository is the package's
     own or `slopinux`; `slopcc-bootstrap` comes from `slopcc`.
  2. `scripts/released_inputs.py` takes the archives from the image locks and the newest recorded
     release of each package. It reads `sdk.lock` and every other `NAME.lock` at the recorded
     commit, not on `main`. The commit must be the one of the release's tag, and a library pinned
     with its own lock must be the newest release. `slopcc-bootstrap` has a version of its own, but
     no tag: its commit must be that of the lowest release tag `vX.Y.Z` of `slopcc` with this
     version in its manifest. A commit without a release does not count, nor does a later release
     with the same version, because the starting package is signed only when its version is new.
     `spam` must have a `sloptls.lock`: without it nobody could tell which `sloptls` is in the
     release.
  3. Of the SDK it compares what gets into a program, not the number: `sloplibc/`,
     `scripts/toolchain.mk` without comments and the kernel for QEMU, and `slopcrypto/` for the
     packages that link it. They must be those of the SDK in `scripts/sdk-version` on `main`, and
     that SDK must have those of `main`. So a new SDK alone asks for no new release, and a fix
     without a higher number is noticed.
  4. A package made in this repository has no `sdk.lock` and no tag. `packages/base.toml` at its
     commit must have its version, and the same directories are compared at that commit. For
     `spam`, `sloptls/` must be that of the newest release, or of `main` before the first one.
  5. As long as this repository has a copy of `sloplibc` that was released on its own, the copy in
     the SDK must be that of the newest release.
  6. It only reads, and it is one program for all components. `make check` requires only a record
     for each package in a committed lock. An agent runs the rest, which needs the network, before
     new image locks are merged.
- **Alternatives:** the package could name its SDK itself, which would need no records. But a
  package built from the recipe on Slopinux is linked with the library of the `slopcc` package,
  not with the SDK, so the same field would mean two things.
- **Limits:**
  - The record connects an archive and a commit, and an owner has to compare it. The archive
    contains a signature, so nobody else can make it again from the commit. A tag shows that the
    commit was released, not that the archive was made from it.
  - A package made in this repository has no tag. If its record names another commit here with the
    same version in `packages/base.toml` and newer libraries, that is not noticed.
  - If the starting package was not signed with the lowest release of `slopcc` that has its version,
    but with a later one, it is refused and needs a new version.
  - A package in no image that was never recorded is not noticed. The `PASS` line lists what was
    checked.
  - Which program uses the faulty function is not known, so all of them are reported.
  - Another compiler option in the SDK's own files, `sdk.mk`, `component.mk` or `slopcc-build.py`,
    is not noticed. If every program has to be built again for it, name the packages by hand.
  - Any change in the library directories here counts, also one of a comment. One in `sloptls/`
    asks for a new `spam` made here.
  - A newer release of a library asks for new packages, unless `--library` names the older one.
    The release that it names must have its tag, like every other one here.
  - The packages that do not link `slopcrypto` are a list in the program. A name that is missing
    there is compared. When `slopcrypto` gets a repository, its copy here has to be compared with
    its releases too.
  - The packages `sloplibc` and `slopcrypto` are not compared with the SDK, which is made from
    them. They must be the newest release.
  - After a fix in `sloplibc` a recorded `slopcc-bootstrap` needs a new version too.
  - A recorded `slopcc` made in this repository is refused, because it is not in
    `packages/base.toml`. Only releases of its own repository can be recorded.
  - It has run only with the test's repositories, and once with `slophello` 1.0.1, which it
    refused because that release is older than the SDK. No base package is published yet.

## D-260 — sloplibc builds in its own repository, and a component can be tried with a candidate of it

- **Date:** 2026-12-23 · **Status:** the target is decided (D-258,
  [#523](https://github.com/Slopinux/slopinux/issues/523)); the details are proposed for review.
- **Problem:** every component takes `sloplibc` from the SDK. In `sloplibc`'s own repository the SDK
  is there too, with an older `sloplibc`. A test that links that one by accident passes and says
  nothing about the change.
- **Choice:**
  1. `sloplibc/library.mk` has the rules of `start.o`, `libsloplibc.a`, its UBSan build and the Rust
     crate. If that file is beside `sdk/`, `sdk.mk` names no `sloplibc` of its own: headers,
     libraries and crate all come from `sloplibc/`. There is no mixture and no fallback.
  2. The same works in every component. A `sloplibc.lock` pins a source archive, as for any library
     (D-254), and make unpacks it to `sloplibc/`. So a program is tested with a candidate before
     that is released. An unpacked `sloplibc/` without its lock is an error. An object depends only
     on the headers that it was compiled with, so `build/` belongs to one `sloplibc`: after a
     `sloplibc.lock` is added or removed, or the checkout was moved, make stops until `build/`
     is deleted. The UBSan build of a candidate is in `build/`, not in `sdk/test/`, so
     `sdk-parts-check` (D-248) also refuses a released program that links a `*-ubsan` library or an
     object of a test.
  3. `slopcrypto.h` has its own directory in the SDK, `slopcrypto/include/`. In one directory with
     the headers of `sloplibc`, a header that a candidate no longer has would be found in the SDK.
  4. A release is `sloplibc-VERSION.tar.gz`, the first one 0.1.0. `make release` builds all four files
     from the archive and the SDK's rules alone and compares them.
  5. `make split-test-sloplibc` spoils everything in the SDK that is or contains `sloplibc`, and
     requires the ordinary bytes of the test programs. This also shows that the library needs no
     `sloplibc` to be built, only GCC, binutils and rustc's `core` and `alloc`.
  6. `make-initramfs.sh` and the scripted DNS server `dnsserver.py` are shared scripts in the SDK.
     The server was in `tests/sloplibc/`, but `slopnet` and `spam` test with it too. It stays here
     with the other shared scripts, and no repository has a copy.
- **Alternatives:** an SDK without `sloplibc` for this one repository would be a second kind of SDK
  to publish. A variable that names the library to use can be forgotten; a missing file cannot. A new
  SDK for each candidate needs a build of the whole system first.
- **Limits:**
  - The SDK's `spam`, test image and `libslopcrypto.a` contain the older `sloplibc`, also in a
    build with a candidate. After a change of an interface they show nothing about it.
  - `slopcc` compiles a candidate as well, but `slopcc`'s package then has its files (D-255).
  - The files cannot be removed here yet
    ([what needs them](DECENTRALIZATION.md#what-this-repository-takes-from-the-components)).
  - The SPAM package of the library is part of D-261.

## D-261 — A library's package, and how slopcc and sloplibc share the C library (amends D-219, D-241, D-254)

- **Date:** 2026-12-23 · **Status:** the owners decided that every library gets a package
  (D-258, [#523](https://github.com/Slopinux/slopinux/issues/523)); how is proposed for review.
- **Problem:** `release.py` could not write a library's package. The published `slopcc` 0.1.1 has
  the headers, `start.o` and `libsloplibc.a` in it, at the same paths that a package `sloplibc`
  will have. `cc` looks only there, and recipes name `/deps/slopcc/lib` and `/deps/slopcc/include`.
- **Choice, the package of a library:**
  1. `settings.mk` lists its files in `RELEASE_PACKAGE` as `PLACE=FILE`. The release then has the
     source archive as before, the package tree and, if there is a `recipe/build.sh.in`, the
     recipe, all in one `SHA256SUMS`. `make release` also installs it, updates it and goes back.
     Without that variable, as in `sloptls`, a release is the source archive alone.
  2. The recipe builds from exactly the archive that others pin, in `/build/src/NAME`.
  3. A library may have no recipe. Then its `package.toml` must not name one.
  4. `sloplibc` can have a recipe, with `slopcc-bootstrap` as its build dependency and never
     `slopcc`, which will itself need `sloplibc`. `slopcc`'s recipe already compiles the whole
     library with that starting package. As long as `slopcc-bootstrap` is not published in the
     same channel nobody can use such a recipe, so publish it first or leave the recipe out.
- **What SPAM does today** (tested with `build/bin/spam` and in `run-test-slopcc-package`):

  | Case | Result |
  |---|---|
  | `sloplibc` and the old `slopcc` in one profile, in either order | refused: `file conflict at include/arpa/inet.h`; nothing changes |
  | `spam upgrade slopcc` from the old one to one without the files that needs `sloplibc` | both change in one step; `sloplibc` is installed as a dependency |
  | `spam rollback` after it | the old `slopcc` is back and `sloplibc` is gone |
  | both versions of `slopcc` installed, then `spam use` of the old one | refused: the same file conflict |
  | `spam remove sloplibc` while the new `slopcc` is there | refused: it is needed |
  | a recipe with `build = ["slopcc"]`, the new one | it sees `/deps/slopcc` and `/deps/sloplibc`; `/deps/slopcc/lib` is not there |
  | a recipe of `sloplibc` with `build = ["slopcc"]` | SPAM takes an older `slopcc` that does not need `sloplibc`, and refuses if there is none |

- **Choice, `cc`:** as long as the directory above its own has `lib/start.o` or
  `lib/libsloplibc.a`, nothing changes. Only if it has neither, `cc` takes the C library from the
  first of these: the profile, which is the directory above that of the last link it was started
  through, then `../sloplibc` beside its package, which is `/deps/sloplibc` in a build. It never mixes two
  places. Such a directory, its `lib/` and its `include/` must belong to root or to the owner of
  `cc`, and group and others may not write to them; what is below is not checked. If no library can
  be used, a failed run ends with a note that none was found, or that names the directory not used
  and why.
- **Choice, the order.** Every state in between works. An owner publishes each step:
  1. `slopcc-bootstrap`, unchanged, and `slopcc` 0.1.2 with the new `cc` and still with the files.
  2. `sloplibc` 0.1.0 with `include/`, `lib/start.o` and `lib/libsloplibc.a`, the same paths as
     now. Recipes can use it at once, because every package has its own directory in `/deps`. In a
     profile it is refused beside the old `slopcc`, which has these files itself.
  3. New releases of every recipe that names `/deps/slopcc/lib` or `/deps/slopcc/include`
     (`slophello`, `slopfetch`, `slopbox`, `slopsh`, `slopgfx`, `slopnet`,
     `slopsetup`, `slopdisk`, `test-journal-record`, `test-crash-writer`,
     `sloplogd`, `sloplog`, `slopinit`, `slopctl`, `slopuser`, `slopmatrix`):
     `build = ["slopcc@>=0.1.2", "sloplibc"]` and `/deps/sloplibc/...`, the paths and the
     dependencies in one change, not before `sloplibc` is in the channel. The limit `<0.2.0` of
     D-277 goes in the same change. They work with the old and the new `slopcc`.
     `split-test.py` then has to run each recipe with a `slopcc` that has only `bin/` and
     with the library beside it. `release-test` fails if a recipe is missing in this list.
  4. `slopcc` 0.2.0 without `include/` and `lib/`, with `runtime = ["sloplibc"]`. Before it,
     `release.py try` must be able to publish a dependency beside the package (it can since SDK 5, D-288), and
     `make-slopcc-packages.py` and `run-test-slopcc-package` must expect the new layout. Recipes
     from before step 3 fail from then on with a missing file, unless they ask for `slopcc@<0.2.0`,
     as twelve do (D-277). So a 0.1 release has to stay in the channel.
  5. Then the copy in `slopcc`'s package is gone
     ([the list of copies](DECENTRALIZATION.md#copies-that-exist-only-for-the-move)).

  `slopcc-bootstrap` stays the four tools. The compiler's self-build does not change in any step:
  its recipe compiles the pinned source of `sloplibc` and links its own programs with that, but from
  step 4 on does not put it into the package. So the result stays byte for byte stage 2, and
  neither recipe needs the other package.
- **Alternatives:** other paths for `sloplibc`, such as `lib/sloplibc/`, would let both be installed
  side by side, but then two C libraries would be in a profile and every path would change for
  good. `conflicts = ["slopcc@<0.2.0"]` in `sloplibc` gives a clearer message in a profile, but the
  same rule counts for build dependencies and would forbid step 3. Linking `slopcc`'s programs with
  the package `sloplibc` would make the bytes of the compiler depend on which compiler made
  that package. Searching `PATH` or an environment variable for the library would let the caller's
  surroundings choose what is linked.
- **Limits:**
  - The library in a release made on Linux is compiled by GCC, the one in `slopcc` 0.1.1 by
    `slopcc`. `slopld` links both (`slopcc-cc-test` uses GCC's). A recipe would give the second. The
    owners should decide which one is published.
  - `run-test-slopcc-package` tries the change twice: with the library that `slopcc`'s package has
    now, and with the package that `sloplibc`'s own repository prepares. So the library compiled by
    GCC works in recipes and profiles, and the rollback too. It uses `slophello` and a small
    program. All five steps are done since 2026-12-31, when `slopcc` 0.2.0 was published.
  - `sloptls` still has no package, although D-258 wants one for every library. A compiled Rust
    library works only with the `rustc` that made it, so the owners should decide whether its
    package holds the source or waits.
  - No test covers that a directory of another owner is refused, unless it runs as root.
  - The trial's previous version of a component has the same files. Added, changed and removed
    headers are tested in `release-test` with a stand-in library.

## D-262 — A component's repository that exists already is written again without a new history (amends D-246)

- **Date:** 2026-12-24 · **Status:** proposed for review
  ([#531](https://github.com/Slopinux/slopinux/issues/531)).
- **Problem:** `scripts/split-component.py` writes the whole history from the lists in `split.toml`.
  When a list changes, every commit since the first use of that file gets another ID. For `spam` and
  `slopbox` the `main` written now does not contain the published one, so it could only be pushed
  with force, which AGENTS.md §6 forbids. The published repositories also have a pull request each,
  with commits that exist only there.
- **Choice:** the option `--published REPOSITORY` reads both branches of the existing repository, and
  what the script writes contains them.
  1. **`main`:** if the new history contains the published one, it is used as it is. If not, the
     published history stays and gets one commit with the files of the new one. Its message lists
     the commits here since the last export and the files that are gone.
  2. **Changes made there:** the message of the script's commit names the commit here that it was
     written from. If the published `main` has other files than that commit, somebody changed it
     there. The script then stops and names the files.
  3. **`build/slopinux-sdk`:** a three-way merge of the published branch and the files written now.
     Its base is the last commit there that the script wrote, so what was changed only there stays.
     The script stops at a conflict and names the files.
  4. At the end the script checks that both branches contain the published ones. It still pushes
     nothing.
- **Alternatives:** a push with force loses the commits that the pull requests and other clones
  use. Lists that never change would keep files in a component that it no longer needs. A merge of
  the two histories would show each old commit twice. Doing it by hand, as the plan said before,
  cannot be repeated or tested.
- **Limits:**
  - The one commit has several changes at once, with the author and date of the last of them. The
    single commits stay here, and the message names them.
  - After such a commit the published `main` never is the written history again, so each later
    refresh adds one commit too.
  - A lock or workflow commit that was changed only in the pull request there conflicts with the
    one the script writes now. That is wanted: a person has to choose.
- **Evidence:** `split-test-slopfetch` writes a made-up component twice with a copied file that the
  second list no longer has, and pushes without force. On copies of the published repositories of
  `spam`, `slopbox`, `slopfetch`, `slopcc` and `slopnet` both branches contained the published ones and
  had the same files as a new export (2026-12-24, nothing pushed).

## D-263 — slopcrypto declares its functions for Rust itself and builds in its own repository (amends D-065, D-260)

- **Date:** 2026-12-24 · **Status:** the target is decided by the owners (D-258,
  [#522](https://github.com/Slopinux/slopinux/issues/522)); the details are proposed for review.
- **Problem:** the Rust declarations of `slopcrypto` were in `sloplibc`'s crate
  (`sloplibc/rust/ffi.rs`). With a repository each, a changed function would need a release of both.
- **Choice, the declarations:**
  1. They are a crate of `slopcrypto`: `slopcrypto/rust/lib.rs`, crate name `slopcrypto`. That is the
     only place where they are edited. It has no code and needs only `core`, so neither library's
     crate needs the other's. `sloptls` and `spam` are compiled with both.
  2. `slopcrypto-rust-test` compares the layout of `Sha256Ctx` with `slopcrypto.h`, with the same six
     values as before in `rust-test`, and hashes through the declared functions. It belongs to
     `slopcrypto`; `rust-test` compares only `sloplibc`'s types.
  3. The SDK has the crate as source in `slopcrypto/rust/`, beside the header, as it has
     `sloplibc`'s. It stays `sdk-2`, which is not published yet (D-240).
- **Choice, the repository:**
  1. `slopcrypto/library.mk` has the rules of the library, its UBSan build, the RSA test entry
     (D-110) and the crate. As with `sloplibc` (D-260), that file beside `sdk/` replaces the SDK's own
     `slopcrypto` completely: in its own repository, and with a `slopcrypto.lock` in that of any
     component. `slopcrypto/` without its lock, or a `build/` made with the other one, is an error.
  2. A release is `slopcrypto-VERSION.tar.gz`, the first one 0.1.0, and the package of D-261 with
     `include/slopcrypto.h` and `lib/libslopcrypto.a`. The description of the package says that the
     library has had no independent review. It has no recipe, like `sloplibc`'s.
  3. The package names no dependency, although what links it also needs `sloplibc`. Today that is in
     `slopcc`'s package, and the package `sloplibc` cannot be installed beside it (D-261).
     `runtime = ["sloplibc"]` belongs to step 4 of D-261. `release.py try` cannot try a package with
     a dependency before that either.
  4. `slopcrypto-test.sh` takes `errno.o`, whose branches it checks, from the `libsloplibc.a` that is
     linked. The list of branches for the build by `slopcc` stays here.
- **Alternatives:** `sloplibc`'s crate could include the file from `slopcrypto`, so that no caller
  changes. Then building `sloplibc` would need `slopcrypto`, and the two would again depend on each
  other. A copy in each user is what D-258 forbids.
- **Limits:**
  - No test compares the signatures of the functions with the header, as before. The suites of
    `sloptls` and `spam` call them.
  - The files cannot be removed here yet
    ([what needs them](DECENTRALIZATION.md#what-this-repository-takes-from-the-components)). `released_inputs.py` compares
    them with a release since 2026-12-28.
  - The library in the package is compiled by GCC. The owners' question in D-261, whether that one
    or `slopcc`'s is published, is the same here. The constant-time checks were read for each
    compiler's output separately.
- **Evidence:** of the 83 programs that `make all` wrote before, in a clean directory, every one but
  `rust-test`, whose check moved, has the same SHA-256 as before (2026-12-24). The Rust libraries
  `sloplibc`, `sloptls` and `spam` differ only in rustc's description of the crate; their object code
  is the same. `split-test-slopcrypto` passes, and in the repository that it writes so do `make check`
  and `make run-tests`.

## D-264 — The first boot program and the installer get a repository each (amends D-245, D-246, D-249)

- **Date:** 2026-12-24 · **Status:** the target is decided by the owners (D-258); the details are
  proposed for review.
- **Problem:** `stage10-firstboot` and `stage10-install` were two files in `stage10/`, beside the rules
  that make the media, and one package. A repository keeps the directory of its component and has
  one package. Both programs refuse to run except as `/init` and one writes to a disk, so no host
  test ran them: they would have had no test in their own repository.
- **Choice:**
  1. Each program has its own directory with the source, rules and `repository/`. `stage10/` keeps the
     rules of the media, SlopBoot and Live. The source files keep their names, so the programs have
     the same bytes as before.
  2. `former` in `split.toml` names the paths that files had before, and the history of the new
     repository begins there. The script refuses a path that still exists or never did, that is
     written in another way than Git's own, that is there twice, or that belongs to another
     component's `split.toml`. A path is never a pattern. The script cannot recognise in general that
     an old path was somebody else's: the agent who writes the list checks the files in the exported
     history (`git log --name-only main`).
  3. The package `stage10` becomes `stage10-firstboot` and `stage10-install`, both 0.1.0. It was never
     published. The programs stay in `libexec/`: `RELEASE_DIRECTORY` in `settings.mk` says so
     (`bin` or `libexec`, never from the environment or the command line), `make release` refuses a
     recipe that does not name the same place, and
     `split-test.py` compares each component's package with `packages/base.toml`.
  4. A host test of each program compiles its source together with replacements for every function
     that would change the system. Before that program runs, the test reads its object file and
     refuses any function of the C library that is not in a short list, and the instructions
     `syscall`, `sysenter` and `int $0x80`. So a new system call in the program stops the test
     instead of reaching the host. This is a guard against mistakes: code that hides such an
     instruction from `objdump`, for example inside another one or in data, would get through.
  5. In QEMU the new repository boots each program alone as `/init`, where it must give up and
     power off, and starts it as root in a running system, where it must do nothing.
  6. They are prepared before the components of items 4 and 5 of
     [the order](DECENTRALIZATION.md#the-order), because they share no code with anything.
- **Alternatives:** a history that begins with the move would lose who wrote the programs and why.
  Test hooks in the programs would put test code into something that writes to disks. Splitting the
  checks into files of their own would change both programs only for the test. Running the real
  programs on the host in a namespace is what AGENTS.md §7 forbids.
- **Limits:**
  - A whole installation and a whole first boot are tested only here, by `run-test-stage10`, which
    needs SlopBoot, the other programs and the media tools.
  - The host tests run the source as GCC compiles it for the test, not the released file.
  - `split.toml` of these two has no `recipe-suite`: the program built by the recipe is only built, not
    run. An agent tries it in QEMU in step 7 of the move.
  - The new repositories do not exist yet.

## D-265 — The two test programs of Stage 6 get a repository each (amends D-241, D-245, D-249)

- **Date:** 2026-12-24 · **Status:** the target is decided by the owners (D-258); the details are
  proposed for review.
- **Problem:** `stage6-journal-record` and `stage6-crash-writer` were two files in `tests/stage6/` and
  one package, `stage6-tests`. That package is marked `test-only` in `packages/base.toml`, but a
  repository of its own makes releases without that file, which look like those of any other program.
- **Choice:**
  1. Each program has its own directory and `repository/`, and its own package, both 0.1.0 and
     `test-only`, as D-264 did it for Stage 10. The source files keep their names, so the programs
     and the image have the same bytes as before.
  2. `RELEASE_TEST_ONLY := yes` in `settings.mk` makes `release.py` write a file `TEST-ONLY` beside the
     package and the recipe. It is in `SHA256SUMS`, and the last line of `make release` says it
     too. The variable is `yes` or empty and never from the environment or the command line. A fixed
     comment line in `package.toml.in` says the same, and `release.py` refuses one without the
     other, so the component's own repository notices a mark that was lost or misspelt.
     `split-test.py` requires it exactly for the packages that `packages/base.toml` marks. The
     package itself does not change: SPAM does not know the mark, and the tests here have to install it.
  3. `stage6-crash-writer` is an ordinary program that works only in the directory it is given, so
     its test runs on the host, also with the program that the recipe builds.
  4. `stage6-journal-record` always uses the socket of `sloplogd`. Its host test runs the source
     with another socket and compares what arrives. The program itself runs in the SDK's test image,
     where `sloplogd` must write its records to the journal.
  5. `stage6-journal-record` keeps the journal protocol written out instead of including
     `sloplog/protocol.h`. That copy goes when the header has an owner. Who that is, is an open
     question for the owners.
- **Alternatives:** a mark in the package would need a new key in SPAM's manifest, and a refusal
  to publish it would stop the temporary channels of the tests too. Without a mark only the README
  would keep somebody from publishing the package.
- **Limits:**
  - `TEST-ONLY` is a notice. `spam package` and the publishing tools do not read it.
  - The power cuts, the restart and `fsync` are tested only here, by the suites of the Stage 6 image.
  - The tests here still take both programs from `build/bin`. How a pinned release gets here is
    proposed in [DECENTRALIZATION.md](DECENTRALIZATION.md#moving-a-component), not written.
  - The new repositories do not exist yet.

## D-266 — Shared code has one place, packages come as source and binary, the compiler is one package (amends D-219, D-258, D-261)

- **Date:** 2026-12-25 · **Status:** decided by the owners. What is marked *proposed* is the agent's
  and is for review. Items 2, 3 and 4 are implemented so far, item 2 not yet in the programs that
  are only tests. D-269 has the details of items 3 and 4. Of item 5 the library exists here
  (D-270); it gets no repository and no package of its own any more (D-271).
- **Problem:** D-258 left open who owns the code that several programs compile in, and D-261 which
  compiler makes the package of a library and what the package of `sloptls` holds.
- **Choice, shared code:**
  1. The same code is never in two places, because every fix would have to be made in each of
     them. This comes before every other rule of the split. It also counts for small functions
     that are written out several times today: "write everything" in twelve private functions
     and seven loops, the rule for a valid account name in four files, and the journal protocol
     in `slopuser/auth.c` and `journal-record.c`.
  2. "Write everything" (`slop_write_all`) goes into `sloplibc`, before `sdk-2` is published.
  3. The program that listens owns a protocol and publishes it as one header: `slopinit` the
     control of services, `sloplogd` the journal. The others pin it.
  4. The protocols get no version number. They only grow, the listening program is released first,
     and something incompatible gets a new first word. A test keeps messages of today that every
     later version must understand.
  5. The code that the five account programs share becomes a library, `slopauth`, with a
     repository and a package of its own.
- **Choice, the compiler:**
  6. `slopcc`, `slopas`, `slopld`, `sloparc` and `cc` stay one repository and one package, `slopcc`.
     What they share is a library inside it. This is the one exception from D-258.
  7. `slopcc-bootstrap` is no package any more. It was never published, and its tools are those in
     the package `slopcc`. It existed because SPAM refuses a recipe that names its own package.
     *Proposed:* SPAM lets a recipe name it, and then shows the published binary in the
     build. A compiler of the same version gives the same bytes again (D-219). The recipe of
     `sloplibc` needs this too, because it builds with `slopcc`, which will need `sloplibc`
     (D-261). Until SPAM can do it, the tests keep the starting package.
- **Choice, packages:**
  8. Every package is offered as a binary and as source: `spam install --binary` and `--build`
     (D-139). So each gets a recipe beside its binary.
  9. The binary of `sloplibc` and `slopcrypto` is compiled by `slopcc`, as SPAM does it on the user's
     machine. *Proposed:* a test requires that both have the same bytes. The SDK and the binaries
     of our programs stay compiled by GCC.
  10. `sloptls` gets a package too, not only the source archive. Slopinux cannot compile Rust
      without the optional Rust package (D-167), which is not published. *Proposed:* the packages
      `sloptls` and `spam` get their recipes together with it, and the compiled library names
      exactly the version of `rustc` that made it.
  11. The publishing tools refuse a release with `TEST-ONLY` (D-265).
  12. A package that is released from this repository gets the tag `NAME-vX.Y.Z`.
  13. All packages are published at nearly the same time. Only dependencies decide the order.
- **Open:** who publishes the images, how users check them and who signs for `core`. The owners
  decide it when the time comes. `Slopinux/slopcrypto` is created after the first release of
  `sloplibc`, the other repositories when it is their turn.
- **Alternatives:** the account programs in one package would need one release after a fix in the
  password check, not up to six, but the same rule would be broken for a second time. A repository
  for the code that the compiler's programs share would add a release to every fix, for code that
  nobody else uses. A library compiled by GCC is faster and is the file that the SDK has, but
  nobody could make it again on Slopinux.
- **Limits:**
  - `slopcrypto` compiled by `slopcc` is slower: with `-O1` 2.8 MB/s for AES-128-GCM and 63.6 MB/s for
    ChaCha20-Poly1305, with GCC 5.1 and 154.3 (docs/slopcc/README.md). The pull request with the
    recipes decides whether they use `-O1`.
  - The reviewed list of its conditional jumps is for one build by `slopcc`. It has to be reviewed
    again for the build that is published. It is no statement about timing.
  - A program is still two different files as a binary, made by GCC, and built from source, made by
    `slopcc`.

## D-267 — A package made in this repository has a tag of its own (amends D-259)

- **Date:** 2026-12-25 · **Status:** decided by the owners in D-266 item 12; the details are
  proposed for review.
- **Problem:** a package made here had no tag. If its record named another commit with the same
  version, `scripts/released_inputs.py` did not notice it.
- **Choice:**
  1. A package of `packages/base.toml`, and `slopcc` as long as it is here, gets the tag
     `NAME-vX.Y.Z` on the commit of `main` that it is built from. Only an owner sets it.
  2. The record in `packages/released.txt` must name the commit of that tag. The commit must be in
     the history of `main` and have this version, for `slopcc` in
     `scripts/make-slopcc-packages.py`. So a `slopcc` made here can be recorded now.
  3. The tag comes before the signature. `released_inputs.py --tag NAME-vX.Y.Z` checks it and the
     libraries without a record, which exists only after signing. Until then a wrong tag can be
     deleted; a published version cannot be used again.
- **Alternatives:** a tag after signing would have the archive's SHA-256 beside it, but the first
  check would come when the version may already be published.
- **Limits:**
  - Nobody can see whether the archive was really built from the tagged commit.
  - GitHub does not protect these tags. A moved or deleted one is noticed at the next check.
  - `slopcc-bootstrap` made here gets no tag and its record is refused, as before: it is no
    package any more (D-266).
  - `slopcc` 0.1.1, published in `dev` before this, has neither a tag nor a record.

## D-268 — `slopfetch` is only a SPAM package, in no image (amends D-245, D-246, D-256)

- **Date:** 2026-12-25 · **Status:** decided by the owner ZBager; the details are proposed for
  review.
- **Problem:** `slopfetch` was in the installed system and in Live, so its move had to wait for
  `core` and for images made from packages. No part of the system needs it.
- **Choice:**
  1. No image contains it. Users install it with `spam install slopfetch`. It is no base package,
     so it needs no place in `core`, and `slopfetch` is no command of the system that another
     package must not have (D-243).
  2. Its only source is `Slopinux/slopfetch`. The files here are removed directly after its first
     release was installed from `dev` and built from its recipe. That release is 0.1.3; `VERSION`
     is raised there. `slopfetch-test-slopcc`, which D-246 kept here, went with them: it cannot run
     without the source.
  3. After `dev` the same signed files are published in `extra`, not in `core`: when two
     releases were tested, with an update and a rollback, as for every component.
- **Alternatives:** keep it in Live as something to try there: then the images would wait for its
  releases, for a program that only shows information.
- **Limits:**
  - Until the first release nobody can install it: no channel has it now, and the images of the
    next build do not either.
  - Live has no network set up, so there it can only be installed after that was done by hand.
  - Before the files are removed, some shared tests need another component as their example
    ([step 9](DECENTRALIZATION.md#moving-a-component)).
  - The binary package needs nothing else. To build it from its recipe, `slopcc` must be in one of the
    channels that the user has added.
- **Amended on 2026-12-29 by ZBager:** `slopfetch` is in `extra` since then, and `slopcc` is not. It is in `core`,
  the channel of the base system, which a user adds for its updates anyway. This said before that `slopcc` has to be in
  `extra` first.

## D-269 — Where the header of a protocol is and what it holds (amends D-265)

- **Date:** 2026-12-25 · **Status:** the target is decided by the owners in D-266 items 3 and 4; the
  details are proposed for review.
- **Problem:** the headers of the two protocols also had inner parts of their owner, and two
  programs wrote the journal's record out themselves. D-266 does not say where a header is, what
  belongs into it, or what a program does whose repository is prepared before its owner's.
- **Choice:**
  1. The header has the name of the program that listens and is alone in a directory `include/`, as
     `slopcrypto.h` is: `slopinit/include/slopinit.h` and `sloplogd/include/sloplogd.h`. Who uses it
     writes `#include "sloplogd.h"`, and only the option `-I` says where it is. It includes nothing.
  2. It has the format as text, paths, limits and the rule of D-266 item 4. Only the line `RECORD`,
     which three programs write, is also there as a format for `printf`.
  3. The readiness of a service (`READY=1`, D-052) is in `slopinit.h` too, because slopinit listens and
     any service may send it.
  4. The kept messages are in the owner's tests, `tests/sloplogd/messages.py` and
     `tests/slopinit/control-messages.h`, for both directions, and are only ever added to.
  5. `stage6-journal-record` takes a copy of `sloplogd.h` along to its repository, in place of the format
     written out in its source (D-265 item 5). It is changed only here, and goes when `sloplogd` has a
     release from its own repository that can be pinned.
- **Alternatives:** functions that send a record or a request would be a library, and the programs
  differ in how they wait and what they do after an error. The headers in the SDK would make
  every change of a protocol a new SDK.
- **Limits:** how a program in its own repository pins the header is not written yet.

## D-270 — What `slopauth` holds and what its header shows (details of D-266)

- **Date:** 2026-12-25 · **Status:** proposed for review.
- **Problem:** D-266 item 5 makes the shared code of the account programs a library. It does not say
  which code that is, what the programs may see of it, or how the test builds of `slopuser` and
  `passwd` get their hooks when the installed programs link a library without any.
- **Choice:**
  1. The library has the files that at least two programs used: `auth.c`, `login-policy.c`,
     `attempts.c` and `db.c`. The request of `login-verify` and the terminal reset of `getty` have
     one user each and stay in `slopuser/`.
  2. One public header, `slopauth/include/slopauth.h`, has only what the programs call. The headers
     in `slopauth/src/` are for the library and its tests. The names of the functions stay.
  3. The test builds compile the sources again with their hooks and do not link the library. The rule
     that makes the library runs `check-no-test-hooks.sh` on it and deletes it if there is a hook.
  4. `auth_valid_name` is the rule for an account name. It replaces four copies, which accepted the
     same names. It refuses NULL, as one of them did.
- **Alternatives:** a library with hooks for the tests would put a second `libslopauth` beside the
  installed one, and one wrong name in a link would ship it. A header for each source file would
  show the programs what they do not need.
- **Limits:**
  - `sloplibc/src/userdb.c` has the rule for a name a fifth time, because sloplibc cannot use a library
    that is built on it. A public function of `<slopuserdb.h>` could be the one place. That changes the
    interface of sloplibc, so it is left to the owners.
  - `login_failure_delay` and the delay in `passwd` are similar but not the same, and are not joined.

## D-271 — The packages `slopinit` and `sloplog` are divided, `slopuser` is not (amends D-245, D-258, D-266)

- **Date:** 2026-12-26 · **Status:** decided by the owner ZBager. It changes item 2 of D-258, which
  came from the other owner, so Brzechuu should confirm it in the review.
- **Problem:** three packages of `packages/base.toml` still held nine programs. D-258 wanted all
  three divided. That has to be settled before the first of them is published, because afterwards
  installed systems would have to change to packages with other names.
- **Choice:**
  1. `slopinit`, `slopctl`, `sloplogd` and `sloplog` are a package each. All start with version
     0.1.0, because none was published before.
  2. `getty`, `login`, `login-verify`, `passwd` and `slopuser` stay one package, `slopuser`. A package
     has one repository, so they also move together. After the compiler (D-266) this is the second
     exception from D-258.
  3. Their library `slopauth` gets no repository and no package of its own, because only these five
     programs use it. This replaces that part of D-266 item 5. It stays a library with its own
     directory and header (D-270), and `slopauth/` moves to the repository `slopuser` with them, as
     the compiler's shared code stays in `slopcc`.
- **Consequences:**
  - A fix in the password check needs one release, not one of the library and then up to five. The
    test builds of `slopuser` and `passwd`, which compile the library's sources again with their
    hooks (D-270), have them in the same repository.
  - The four packages name no dependency on each other, like all base packages: an image takes a
    fixed set of them. `slopctl` without a running `slopinit`, and `sloplog` without a running
    `sloplogd`, report that they cannot connect. The rule that the listening program is released
    first is in D-266.
  - The images do not change.
- **Limits:** if a program of another package ever needs `slopauth`, this has to be decided again: the
  code must not be copied (D-266).

## D-272 — A component's repository pins the header of another program (amends D-254, D-269)

- **Date:** 2026-12-26 · **Status:** the owner ZBager approved pinning a protocol's header to a release
  and a checksum, as for libraries; the details are proposed for review.
- **Problem:** `slopinit`, `sloplog`, `stage6-journal-record` and the account programs include
  `sloplogd.h`, and `slopctl` includes `slopinit.h`. D-269 did not say how they do that in repositories
  of their own. A copy in each would be the same code in many places (D-266).
- **Choice:**
  1. `NAME.header` beside the Makefile is one line like a `NAME.lock`: the SHA-256 and the https address
     of `NAME/include/NAME.h` at the tag of a release of `NAME`. GitHub serves each file of a tag, so the
     owner of the header does nothing more for a release.
  2. The Makefile that every component's repository has fetches the header to `NAME/include/NAME.h` before
     it builds anything. That is where it is in this repository, so the rules and the recipe
     do not differ. Git ignores `NAME/`. make refuses the directory if it holds anything but exactly
     that file, as it refuses a library that was edited (D-254). `split-component.py` writes the names
     of all pins into the Makefile, `sdk.lock` and those of libraries too, so a missing one is refused
     even if what it names is still there. Another digest compiles again whatever includes the
     header, even if the new header is older than the objects: `build/headers` has the pins of the last
     build, or `unknown` after a header had to be fetched.
  3. `headers = ["NAME"]` in `split.toml` and `--header URL SHA256` of `split-component.py` write it. The
     source archive of a release contains the header, so the recipe needs no network.
  4. `stage6-journal-record` pins `sloplogd.h` from the beginning and gets no copy. This replaces item 5
     of D-269. So its repository can be made only after `sloplogd`'s first release from its own.
  5. A pin may be older than the newest release: a protocol only grows, and what is valid keeps its
     meaning (D-266). So `released_inputs.py` does not ask for the newest header.
- **Alternatives:**
  - An archive with the header, as libraries have, needs another file in every release of `slopinit` and
    `sloplogd` and an owner who adds it to the release page.
  - The name `NAME.lock`: the SDK's `component.mk` takes each one for a library with a `vars.mk` and a
    `library.mk`. Another name works with the SDK as it is.
  - The headers in the SDK would make every change of a protocol a new SDK (D-269).
- **Limits:** a header that includes another file cannot be pinned this way. Neither of the two does
  (D-269).

## D-273 — The journal's tests divide by program, and a chain test stays here (amends D-269, D-271)

- **Date:** 2026-12-26 · **Status:** the owner ZBager approved preparing the repositories of `sloplogd`,
  `sloplog`, `slopinit` and `slopctl`; how the tests divide is proposed for review.
- **Problem:** `scripts/tests/sloplog-test.py` started three programs: `slopinit`'s forwarder in
  `logfwd-test`, `sloplogd` and `sloplog`. After the move they are in three repositories, and none of
  them can run it.
- **Choice:**
  1. `tests/sloplogd/test_sloplogd.py` has the daemon alone and speaks the protocol itself. It goes with
     `sloplogd`.
  2. `tests/sloplog/test_sloplog.py` has the client alone, with a socket of the test in the place of the
     daemon's. It goes with `sloplog`, and so do the kept answers of the daemon (D-266), which only the
     client must understand.
  3. `scripts/tests/journal-chain-test.py` stays here and runs the three together: the records that must
     not be lost in `slopinit`'s queue, and what `sloplog` shows of real records. After the move it takes
     the pinned packages. `logfwd-test` is in none, so it is then built from `slopinit`'s source at the
     pinned release.
  4. `sloplogd`'s repository runs two of the three fuzz builds. `journal-fuzz-debug` needs `sloplibc` with
     the debug allocator, which the SDK does not have. It keeps running here. Before step 9 of
     `sloplogd`'s move removes its source here, an SDK must have that library.
     `sdk-3` has it, so `sloplogd`'s repository runs all three when it pins that SDK.
  5. The documents divide too: `docs/sloplogd/` has what `docs/sloplog/` said about the daemon, with all
     decisions, and `docs/sloplog/` is about the client only.
- **Alternatives:**
  - The whole suite only here: then a change in `sloplogd`'s repository is tested first when its
    package is pinned here.
  - The other programs as pinned packages in each repository: `sloplogd` would need `sloplog`'s
    package for its tests, and `sloplog` needs `sloplogd`'s header. Neither could be released first.
  - The debug library in SDK 2: that changes an SDK which nine repositories are about to use.
- **Limits:** a stand-in is only as good as the answers it was given. That the two real programs
  understand each other is shown by the chain test and by the boot tests, not by the client's suite.

## D-274 — The images that test slopinit stay here, and slopctl gets a suite of its own (amends D-269)

- **Date:** 2026-12-26 · **Status:** the owner ZBager approved preparing the repositories of `sloplogd`,
  `sloplog`, `slopinit` and `slopctl`; how the tests divide is proposed for review.
- **Problem:** six boots test `slopinit`, and their image has programs of eight components. `slopctl` had no
  test of its own. The kept messages of the control protocol (D-266) were in one file for both sides.
- **Choice:**
  1. The self-test image, its self-test, its service and its rules are in `slopinit-selftest/` and
     `tests/slopinit-selftest/`. They stay here and take the pinned packages after the move. `slopinit/`
     and `tests/slopinit/` move whole.
  2. The kept requests stay in `tests/slopinit/`, now with the code that sends them. The new program
     `slopinit-control-test` runs that code in the boot test of `slopinit`'s own repository, so a
     `slopinit` that no longer understands an old request fails there, before its release. As long as the
     source is here the self-test uses the same code. After step 9 it uses `slopctl` to end the system.
  3. `slopctl` gets a host suite with a socket of the test in the place of PID 1's, as
     `stage6-journal-record` has it. The kept answers go there, unchanged. The self-test no longer sends
     them to `slopctl`.
  4. `slopctl` pins `slopinit.h` and `slopinit` pins `sloplogd.h` (D-272). So the order of the first
     releases is `sloplogd`, `slopinit`, `slopctl`.
- **Alternatives:**
  - The self-test moves with `slopinit`: then its repository needs seven pinned packages for its tests,
    among them `slopctl`, which itself waits for `slopinit`.
  - The socket's path as an environment variable in `slopctl`: a new way to misdirect a program of root,
    only for a test.
- **Limits:** `slopinit`'s repository tests less in a boot than the images here do: not the accounts of
  services, the terminals, the journal or the rescue shell. A release is pinned here only when those pass.
  `split.toml` of `slopinit` and `slopctl` has no `recipe-suite`: their host suites run test programs with
  the same source, so the program that the recipe builds with `slopcc` is only built, not run. Here
  `run-test-slopinit-slopcc` boots both as `slopcc` compiles them, and an agent tries the recipe's
  programs in QEMU in step 7 of the move.

## D-275 — ZBager signs the base packages for `core`; binaries first, recipes later (amends D-266)

- **Date:** 2026-12-26 · **Status:** decided by both owners, ZBager and Brzechuu.
- **Problem:** D-266 left open who signs for `core`. It also wants a recipe beside the binary of each
  package (item 8). The base packages have none as long as they are made here, because a recipe is
  written by a component's own repository. Waiting for all of those would also hold back the images
  made from packages.
- **Choice:**
  1. ZBager signs the twelve packages of `packages/base.toml` for `core`: the archives with the
     publisher key `3a9dc2f8…`, and the channel's `targets`. Brzechuu's keys stay valid for `core`,
     where one signature of two owners is enough.
  2. They are published as binaries first. The recipes follow for the same versions: SPAM accepts a
     recipe for a version whose binary is already in the channel.
  3. *Proposed:* the recipe of a published version is made from the sources of that version's tag,
     never from newer ones.
- **Consequences:**
  - `spam install NAME` and `--binary` work now, `--build` does not yet.
  - The first release from a component's own repository is 0.1.1, because 0.1.0 is taken.
- **Limits:** `spam` gets no recipe before the optional Rust package (D-266 item 10).

## D-277 — Which `slopcc` the recipes of the components ask for (amends D-261)

- **Date:** 2026-12-26 · **Status:** approved by ZBager, with both consequences: `slopcc`
  0.1.2 is published before the twelve programs, and a 0.1 version stays in the channel after 0.2.0.
- **Problem:** the recipes asked for any `slopcc`. The published 0.1.1 has no `slopio.h` and no
  `slop_write_all`, so `slopbox`, `slopsh`, `slopnet`, `slopgfx`, `stage6-crash-writer` and
  `stage6-journal-record` failed in the compiler
  ([#550](https://github.com/Slopinux/slopinux/issues/550)). `sloplogd`, `sloplog`, `slopinit` and
  `slopctl`, whose repositories were prepared since, use it too. The package made here has both, but
  was also called 0.1.1.
- **Choice:**
  1. The package made here is `slopcc` 0.1.2. `slopcc-bootstrap` stays 0.1.0: it was never
     published, and it has only the four tools, without the C library.
  2. Twelve recipes that take the C library from `slopcc`'s package ask for `slopcc@>=0.1.2,<0.2.0`:
     those ten, `stage10-firstboot` and `stage10-install`. That is the first release with what they
     use, and none without the library (D-261 step 4). SPAM then refuses 0.1.1 before it fetches or
     runs anything.
  3. The two programs of Stage 10 build with 0.1.1 today and ask for the same all the same. The tests
     build recipes only with this tree's compiler, and one rule is easier to keep than a list
     of who uses which function.
  4. `slopfetch` is the exception and asks for any `slopcc`. It has its own repository, where its files
     change from now on, its recipe builds with 0.1.1 (#550), and its release 0.1.3 comes before
     `slopcc` 0.1.2.
  5. When a component starts to use something newer of the C library, the lower limit of its recipe
     rises to the first release of `slopcc` that has it, in the same change.
- **Consequences:** `slopcc` 0.1.2 must be in the channel before the release of any of the twelve, but
  not before that of `slopfetch`.
- **Alternatives:** one place for the text instead of twelve would need a placeholder in `release.py`,
  which is in the published `sdk-2`, and each recipe goes to its own repository anyway.
  `release-test` requires the same text in all of them.
- **Limits:**
  - The recipe of `slopfetch` 0.1.3 can no longer be built when `slopcc` 0.2.0 is out, so `slopfetch`
    needs its release of D-261 step 3 before that.
  - `spam/recipes/slophello` and `slophello`'s own repository ask for any `slopcc` too: they work with
    every published one, until D-261 step 3 changes them.

## D-278 — `slopcc` is pinned to a release, and its files here are gone (amends D-236, D-253, D-255)

- **Date:** 2026-12-27 · **Status:** the owner approved the step
  ([DECENTRALIZATION.md](DECENTRALIZATION.md), phase 3C); the details are proposed for review.
- **Problem:** `slopcc` has its own repository and a release from there, but this repository still built
  its own copy and ran all of its suites. That was the same code in two places (D-258), and most of the
  time of `make check`.
- **Choice:**
  1. `slopcc-build/slopcc.lock` has one line, the SHA-256 and the https address of the release's
     `release.tar`, in the form of every `NAME.lock` (D-254). `scripts/slopcc-pin.py` fetches the
     file with `curl` and checks its sum before anything reads it. It unpacks the packages and the recipe
     to `build/slopcc-packages/`, and `SLOPB_TOOLS` is the package's `bin` by default.
  2. The file stays in `build/downloads/`. There is no network access as long as it has the right sum.
     Every make that needs the compiler compares all unpacked files and modes with their list and stops
     at a difference. Another line in the lock makes the packages and the slopcc build again.
  3. A new release of `slopcc` gets here by a change of this one line and a run of the suites in
     [slopcc-build/TESTING.md](slopcc-build/TESTING.md). An owner puts `release.tar` from CI's artifact on
     the release page. The tests take the versions from the packages.
  4. `slophello`'s package and recipe, which `make slopcc-packages` made until now, are made here with
     the pinned tools (`make slophello-package`).
  5. All that `moves` in slopcc's `split.toml` named is removed, and its suites with it: groups A and B
     run in `slopcc`'s repository. `make check` is one job in CI again, because the reason for two (D-236)
     was the time of slopcc's suites. The stage 2 jobs are gone too: the released tools are stage 2.
     `split-test.py` also tested rules of slopcc's repository: which version a release has, that a newer
     build rule makes stage 2 again, and that the copy of `sloplibc` follows the SDK or a
     `sloplibc.lock`. These tests are in that repository now
     ([slopcc#3](https://github.com/Slopinux/slopcc/pull/3)), which has to be merged first.
  6. `docs/slopcc/DECISIONS.md` stays as history for the index.
- **Alternatives:**
  - The `.slpkg` from the package repository: it has no recipe and not the starting package, which
    `run-test-slopcc-package` needs.
  - The archive in Git: 6.7 MB for each release, for good.
  - A Git submodule and a build of the compiler here: that keeps the time, and tests a compiler that no
    user has.
- **Limits:**
  - The first build with an empty `build/` needs the network and GitHub. A clone without network needs the
    file in `build/downloads/`; `SLOPCC_DOWNLOADS` names another directory for it.
  - The pinned package contains `sloplibc` as it was at the release (until D-261 step 4). A recipe here that
    uses something newer of the C library fails in `recipe-compiler-test` and in the split tests until a
    release of `slopcc` with it is pinned. D-277 point 5 asks for that release anyway, but now it comes
    first. The slopcc build itself compiles `sloplibc/` of this tree.
  - `make sdk-test` built slopcc with every new SDK. Now slopcc's CI does that, but only when its `sdk.lock`
    is raised. An SDK with which slopcc does not build is noticed then, not here.
  - Three more checks were here. The first two are in `slopcc`'s repository since
    [slopcc#4](https://github.com/Slopinux/slopcc/pull/4), the third is not:
    - `split-test.py` built the recipe of `slopcc` with the starting package and compared the result with the
      package. `run-test-slopcc-package` does this here, but only with a release that is already pinned.
      There `make system-check` runs the same suite before a release.
    - `repro-check` compared the ordinary builds of the compiler's programs from two builds, and
      `slopcc-libc-repro` the packages. There `repro-check` has the ordinary builds too, and the suite
      above builds the package a second time from its recipe.
    - slopcc's suites also ran as root here. `component.yml` runs them only as an ordinary user.
  - Its SHA-256 says that the file is the one that was tested here, not who made it. The packages in it are
    not signed.
  - `slopinux.commit` in `slopcc`'s repository names the commit of this one whose components group B
    compiles; it has to stay before this change until `settings.mk` there is adapted
    ([DECENTRALIZATION.md](DECENTRALIZATION.md), phase 3C). There is no
    `slopcc.commit` here: the lock names a release, not a commit, and `packages/released.txt` has the
    commit of each.
  - From 0.2.0 on `slopcc` has no C library in its package (D-261). Then the pin needs `sloplibc`'s package
    beside it, and `run-test-slopcc-package` another plan: more than one line.

---

## D-279 — No program is named after a stage of the roadmap (amends D-264, D-265)

- **Date:** 2026-12-28 · **Status:** the owner (ZBager) approved the four names; the details are proposed for
  review.
- **Problem:** four programs had the number of the stage in which they were written in their names. That says
  nothing about what they do, and the name of a repository and a package stays. Agents had chosen these names,
  and no decision was recorded.
- **Choice:**

  | Until now | Name |
  |---|---|
  | `stage10-firstboot` | `slopsetup` |
  | `stage10-install` | `slopinstall` |
  | `stage6-journal-record` | `test-journal-record` |
  | `stage6-crash-writer` | `test-crash-writer` |

  1. Directory, program, package, `make` targets and variables all change. The source files keep their names, so
     `slopsetup` and `slopinstall` have the same bytes as before. The two test programs print their own name, so
     they change.
  2. A program that is only for tests begins with `test-`.
  3. `former` in `split.toml` also has the old directories, so the history in the new repositories is complete.
  4. The first version of `slopsetup` and `slopinstall` is 0.1.0. `core` has 0.1.0 of both under the old names.
     These stay as they were published, and nothing uses them: no image was made from locks yet. An owner
     may take them out of the channel.
  5. An exception from D-259, whose check takes the newest record of every package: no later release can
     ever follow these two records, so they would stop the first image locks for good. So
     `released_inputs.py` leaves out the newest record of an old name as soon as `slopsetup` or
     `slopinstall` has one. A lock that names the old package is checked as before, and until then so
     is the old record.
  6. The stages themselves keep their numbers, and so do the images, their suites and `stage10/`, which has the
     rules of the media: `run-test-stage10` and `stage6-root.img` are tests and builds of this repository, not
     programs that somebody installs.
- **Alternatives:** renaming after the move costs more: a repository, a package and pins with the old name would
  exist already. Keeping the old names for the test programs, which nobody installs, would leave the same
  question for the next one.
- **Consequences:** older entries and [STATUS-ARCHIVE.md](STATUS-ARCHIVE.md) have the old names, except step 3 of
  D-261: that is a list of work that is still open, and `release-test` reads it. The old names are also in
  `packages/released.txt` and [LIVE-REPO.md](spam/LIVE-REPO.md) for what was published.

## D-282 — How the account programs get their repository; the images with the console login stay here

- **Date:** 2026-12-28 · **Status:** proposed for review.
- **Problem:** the five account programs and their library `slopauth` move as one package to one repository
  (D-270, D-271). Three things tied them to this one:
  1. Their rules also made the images with the console login, which need the programs of six other components.
  2. The recipe has to link `slopcrypto`. No recipe of a component had needed a second package so far.
  3. The check that no released program has a test hook (D-083) was partly in the top `Makefile`.
- **Choice:**
  1. The images, their suites and the two test programs that only they have stay here, in `login-images/` and
     `tests/login-images/`, as D-274 did it for `slopinit`. `tests/slopuser/boot.sl` tests the programs as root
     in the new repository: accounts in the real `/etc`, a login, and `passwd` set-user-ID root.
  2. The recipe asks for `slopcrypto@>=0.1.0,<0.2.0` beside `slopcc`, and links the library of that package. So
     `slopcrypto` must be in the channel before the recipe can be built.
  3. The check goes with the programs, and `slopuser/rules.mk` runs it for the UBSan builds too: the SDK's rule
     for them does not have it.
  4. `settings.mk` includes the rules of `slopauth/`. The SDK does not change for it.
  5. `slopuser-auth-test` also starts `getty`, without a terminal, so that the test of the recipe notices a
     broken `getty`.
- **Alternatives:** the source of `slopcrypto` in the archive of `slopuser`: the same code in two places
  (D-266, item 1), and a fix there would not reach the recipe. `slopauth` as a package of its own: D-271 decided
  against it. The login images in the new repository: they would need the other programs as packages there.
- **Limits:**
  - The released programs are those that GCC made with the SDK, as for every component. A package that a user
    builds from the recipe is compiled by `slopcc`. The host suite `slopuser-auth-test` runs with these programs,
    but no boot test does in the new repository; the login suites of the `slopcc` build stay here.
  - `getty` on a real console, `vhangup`, the lock of `passwd` under signals, and the attack cases with a second
    process are tested only here. A change of the programs has to run these suites before a release.
  - The package cannot hold the set-user-ID bit (D-243). Who makes an image sets it.
  - The code still has no independent review (D-048).

## D-281 — A package may have programs in `bin/` and in `libexec/` (amends D-264)

- **Date:** 2026-12-28 · **Status:** proposed for review.
- **Problem:** the package `slopuser` has four programs in `bin/`, and `passwd` in `libexec/`, because a package
  cannot hold the set-user-ID bit and may not hide `/bin/passwd` (D-243). `RELEASE_DIRECTORY` gives all programs
  of a component's package the same place (D-264), so `slopuser` could not be released from its own repository.
- **Choice:** `RELEASE_LIBEXEC` in `settings.mk` names those of the `RELEASE_PROGRAMS` that are in `libexec/`
  although the directory is `bin`. As with `RELEASE_DIRECTORY`, neither the environment nor the command line can
  change it, and `release.py` requires the same place in the recipe. A name that is not in `RELEASE_PROGRAMS`
  stops make.
- **Alternatives:** a place with each program, `libexec/passwd` in `RELEASE_PROGRAMS`; but these names are also
  those of `build/bin`, of the audits and of the linker maps. Two packages; D-271 decided for one.

## D-280 — The SDK runs the recipe of a library's package, and a published number is not used again (amends D-240, D-261)

- **Date:** 2026-12-28 · **Status:** the owner (ZBager) approved an SDK number 4 with this; the details are
  proposed for review.
- **Problem:**
  1. `slopcc` compiles the packages of `sloplibc` and `slopcrypto`, with the recipe that a user can build too
     (D-266, items 8 and 9). `sloplibc` has a script and rules for this in its own repository. `slopcrypto`
     needs the same, and the same code is never in two places (D-266, item 1).
  2. [#574](https://github.com/Slopinux/slopinux/pull/574) changed `analyze.sh`, which is in the SDK, after
     `sdk-3` was published, and nobody raised the number. So `main` made another archive with the number 3.
     No test noticed it.
- **Choice, the recipe:**
  1. A library sets `RELEASE_RECIPE`, the places of the files in its package, in the place of
     `RELEASE_PACKAGE`. `component.mk` then runs the recipe on the build machine, and the release packs
     exactly what it wrote. `make check` runs it a second time and compares.
  2. `slopcc.release` in the library's repository pins the release of `slopcc`. `slopcc-pin.py`, which
     fetches it for `slopcc-build/` here (D-278), is in the SDK now.
  3. `run-recipe.py` writes the recipe with `release.py`, as the release has it, and runs its script with the
     `slopsh` of the test image. The script gets the released source and the packages that `package.toml`
     names: `slopcc` and `slopcc-bootstrap` from the pinned release, and of `sloplibc` only the headers, because
     a library is compiled and not linked.
  4. The script must write exactly the files that `RELEASE_RECIPE` names, regular ones with the mode 0644.
  5. The package is made again when the content or the list of what it is made from has changed, so a
     source that was removed cannot stay in it.
- **Choice, the number:** `scripts/sdk-published` has a line for each published SDK, with a SHA-256 of the files
  that no compiler made. `sdk-test` fails if the SDK has a published number but other such files, or if an
  earlier number has no line; `sdk-2` was the first. An agent adds the line after a release; `sdk-test` prints it.
- **Alternatives:** a copy of `sloplibc`'s script in `slopcrypto`; that is what D-266 forbids. A package compiled by
  GCC until `slopcc` is faster: nobody could make it again on Slopinux. Running the recipe in QEMU at each
  release: that needs a kernel and longer, and `spam build` in QEMU is step 7 of a move anyway.
- **Limits:**
  - SPAM's sandbox gives the script the paths `/build` and `/deps`. Here they are directories below `build/`, and
    the script is a copy with these paths. `mkdir` and `cp` are those of the build machine.
  - It does not check that the pinned `slopcc` fits the versions that `package.toml` allows.
  - The files that a compiler made differ with its version, so the new list does not cover them: `bin/`, `image/`,
    `lib/` and `test/`. `released_inputs.py` compares `sloplibc`, `slopcrypto` and `toolchain.mk` with the SDK (D-259),
    and nothing compares `spam` and the programs of the test image.
- **Evidence:** with these rules in a copy of `sloplibc`'s repository, `make release` gave the same `SHA256SUMS` as the
  published 0.1.0, for all 54 files of the package, the recipe and the source.

## D-283 — The builds here take the pinned release of our kernel (completes D-257, replaces D-010 here)

- **Date:** 2026-12-28 · **Status:** the kernel is the owners' decision (D-257); how it is pinned is proposed for
  review.
- **Problem:** the images and all QEMU suites used the kernel of the build host. It changed with each update of
  the host, every machine had another one, and the first locks of the images would have named it.
- **Choice:**
  1. `scripts/kernel.lock` has one line like the other locks: the SHA-256 and the address of a release of
     [Slopinux/kernel](https://github.com/Slopinux/kernel). `scripts/kernel-pin.py` fetches it, checks every
     file against the list in the archive and unpacks it to `build/kernel/`. It uses `fetch()` of `slopcc-pin.py`,
     because the same code is never in two places (D-266).
  2. `build/kernel/vmlinuz` is the default of `KERNEL` in the `Makefile`. What uses the kernel is in
     `KERNEL_USERS` there and has the file as a prerequisite. `run-test-images-test` looks in make's database
     for a rule that uses the kernel without it. Each use compares the files in `build/kernel/` with the lock
     and with their SHA-256 (0.1 s), because a changed lock can have an old time; a difference is unpacked again.
  3. `KERNEL=FILE` takes any other kernel, as before. Then nothing is fetched.
  4. `make check` boots nothing and fetches no kernel. Its suites that build network images need only a
     driver list and get a stand-in (`scripts/tests/kernelfixture.py`): `split-test-NAME`, `repro-check` and
     `slopcc-libc-repro`. `run-test-spam-repo` and `run-test-spam-publish` were in `make check` as well as in
     `make run-tests`, without a decision; they are only in `run-tests` now. `run-test-images-test` refuses a
     way from `check` to the kernel, and the last two suites one in the makes that they start.
  5. CI does not install Arch's kernel any more.
- **Not changed:** `toolchain.mk` keeps `/boot/vmlinuz-linux-zen`, because the SDK has it too: another default there
  needs a new number of the SDK (D-280). So the components' own repositories still boot the build host's kernel.
  The next number after 4 can bring the lock and the program to them. (Done with number 5, D-288.)
- **Alternatives:** building the kernel here: about 5 minutes, more tools, and a copy of what
  Slopinux/kernel does. A submodule, as for SlopBoot: the same, and the images would not have the released file.
  Fetching it when `$(KERNEL)` is expanded: no list of rules, but `make -n` would download too.
- **Limits:** no boot here loads a driver module any more. The network's modules are loaded in `slopnet`'s
  repository, and `kernel-module-test` has stand-ins for them. For the graphics modules (`load-gpu-modules`, and
  `/lib/modules` of the Live image) no test is left; they matter only for `KERNEL=FILE` with a modular kernel.
  Whether such a kernel is still to be tested is open. It has not run on real hardware. The kept
  download has a name that begins with `slopcc-`, because `fetch()` gives it. Changing that would change the SDK. (Done, D-288.)

---

## D-284 — A disk is installed from packages, and Slopinux is a rolling release (replaces D-228's installer)

- **Date:** 2026-12-28 · **Status:** the owner (ZBager) decided points 1, 3 and 5, that `slopbase` is defined
  here, and that the disk program has its own repository. The rest is proposed for review. The
  medium is `slopinux.iso` since 2026-12-29, and D-228's installer is gone.
- **Problem:** the ISO copies a finished disk image. The installed disk has copies of the programs in `/bin`
  and no SPAM state, so `spam upgrade` cannot update the programs that the system really uses
  ([#580](https://github.com/Slopinux/slopinux/issues/580)).
- **Choice:**
  1. **Rolling release, similar to Arch.** There is no version of Slopinux as a whole. An installed system
     follows `core`, and every ISO is only a newer starting point.
  2. **`slopbase`** is a package without files that depends on every package of an installed disk, without
     versions. `spam bootstrap DIR slopbase` installs them all, and none can be removed while it is there. It is
     defined here, in `packages/base.toml`, beside the list of the images. `base-commands-test` compares it with
     the programs of the disk. A change of the list needs a new version.
  3. **`/bin/NAME` and `/init` are links into the SPAM profile.** So an upgrade changes the programs that are
     used, and `init` at the next boot. The price: a broken package can stop the boot.
  4. **The disk is prepared by a program of its own**, in its own repository. It writes a small prepared
     template and gives the rest of the disk to the last partition; then the kernel grows the ext4. So
     there is no `mkfs` here.
  5. **An ISO can install for one month.** `core`'s `timestamp` is valid for 7 days. The server signs metadata
     for 31 days for each ISO ([spam-tools#2](https://github.com/Slopinux/spam-tools/pull/2)). The price: for
     that long, somebody who controls the network of a new system can show it `core` as it was then.
  6. The disk keeps its MBR partition table, up to 2 TiB. The installer reads the whole disk and refuses one
     that is not empty.
  7. `/bin/passwd` is a real file, because a package cannot have a set-user-ID program (D-096, D-243). A service
     of the template copies it from `slopuser` at the first boot and after every update or rollback of that
     package. Until then it is a link, with which only root can change a password.
  8. `slopinux.img` gets the new layout later.
  9. `/media/links` on the medium lists every link of the template, made from the same tree. SPAM checks only
     what its packages installed, so the installer compares these links itself when it reads the disk back.
- **Not covered:** the kernel and SlopBoot are in no package. An installed system keeps the kernel of its ISO
  until there is a way to update it.
- **Alternatives:** our own `mkfs` for ext4: much code, and an error in it loses data later. A template of a
  fixed size: a larger disk could not be used. `slopbase` with exact versions: every update would need a new
  one. A repository of its own for the medium: SPAM takes upgrades only from the repository that a package
  came from, so the system would get none.

---

## D-285 — A component may consist of `slopsh` scripts (completes D-240, D-265)

- **Date:** 2026-12-28 · **Status:** the owners want `slopinstall` as a script (#580); the rules are proposed for
  review.
- **Problem:** `component.mk` expected at least one source in C or Rust and a linker map for each released
  program. A script has neither, so `make check` failed in a component that has only scripts.
- **Choice:** `RELEASE_SCRIPTS` in `settings.mk` names those of the `RELEASE_PROGRAMS` that are scripts.
  1. The first 14 bytes of each must be exactly `#!/bin/slopsh` and the line feed, as `stage10.py` requires for an
     image. A compiled program cannot pass as a script and so avoid the checks of its linker map.
  2. `analyze` accepts that there is no source only if every released program is a script and there is no library.
  3. `make check` fails for a name that is not in `RELEASE_PROGRAMS`.
- **Alternatives:** no name for scripts and a look at each file: a program that lost its map would then be checked
  as nothing at all. A separate `component.mk` for scripts: the same release rules in two places (D-266).
- **Limits:** a script has no `analyze` of its own. `slopsh -n` finds only wrong syntax, so a component with scripts
  needs tests that run them.

---

## D-286 — The tests here take released programs from GitHub release pages, pinned by SHA-256 (completes D-278, D-284)

- **Date:** 2026-12-29 · **Status:** the owner (ZBager) chose the release pages; the rest is proposed for review.
- **Problem:** the installer from packages needs `spam` 0.2.0, `slopdisk` and the script `slopinstall`. This tree has
  older copies of two of them and none of `slopdisk`, and a copy is never changed here (D-258). So
  `run-test-medium` could not run in CI.
- **Choice:**
  1. `stage10/programs.lock` has one line for each release, like the other locks: the SHA-256 and the address of
     the `release.tar` that the component's CI made for the tag and an owner put on its release page.
  2. `scripts/released-programs.py` fetches each file once and writes the programs to `build/released/`. Which
     programs a package has says `packages/base.toml`.
  3. `run-test-medium` uses them and is part of `run-tests-media`. `MEDIUM_PROGRAMS=DIR` tests others before a release.
     (Since D-287 the lock is `releases/programs.lock`, all images use it, the programs are in `build/bin/`, and a
     lock with a candidate takes the place of `MEDIUM_PROGRAMS`.)
  4. A test requires that every line names a version in `packages/released.txt`.
- **Alternatives:** the signed packages from `spam.piwo.ovh`: they are what users get, but then no pull request could
  pass while that server is down. The published packages are tested by the owners' image build from `core`.
- **Limits:** the programs in `release.tar` are not signed. The SHA-256 in the reviewed lock decides.

## D-287 — Two trees: images take the components' released programs, and what needs sources is built from their pinned commits (completes D-258, D-286)

- **Date:** 2026-12-29 · **Status:** the owner (ZBager) asked for the removal of the copies in one stack; how it is done
  is proposed for review.
- **Problem:** every component has its own repository, but this one still builds the images, the SDK, the UBSan
  images and the programs as compiled by `slopcc` from copies of their sources. Nobody may edit a copy (D-258), so
  they get old: `slopbox`, `slopuser` and `spam` differ from their releases already, and the tests here test
  programs that no user gets. An image needs only programs, but the other builds need the sources, also of the
  tests.
- **Choice:**
  1. The images here take their programs from the `release.tar` of each component, as D-286 did for the installer:
     `releases/programs.lock`. Nothing is compiled for them. `packages/base.toml` says which programs a package
     has, and `slopbase` is the only package that is made here.
  2. `make source-tree` writes `build/source`: the files of this repository, also those that are not committed, and
     beside them the sources and tests of the components at the commits in `releases/sources.lock`. Git
     fetches them, and the commit's ID fixes the content. A test requires that they are the commits of the
     same releases, or differ from these only in tests, documents and `scripts/`, so a corrected test needs no
     release.
  3. What needs sources is built and tested there with the same Makefile, which sees the file `SOURCES`: the SDK, the
     UBSan builds, `slopcc-build/`, `rust-port/`, the test programs of the images, the static analysis and the
     reproducibility check. `make check`, `make run-tests` and every such target start that build by themselves.
  4. `make check-components` runs the components' own suites there. CI does it as root, because the CI of their
     repositories runs them as an ordinary user, who skips the parts that need root. Their QEMU suites run
     only in their repositories, which have KVM.
  5. `scripts/split-component.py` goes, because nothing is left to move. Its test tried each repository with
     the SDK made here. That stays, as `component-repository-test.py`, with the real repositories at the pinned commits.
- **Alternatives:** Git submodules, which D-258 refuses, and which also put a second Makefile and other files of each
  repository here. A pinned checkout for each component, with rules that look for sources in 16 places: the rules, the
  linker maps and the reproducible paths all name `sloplibc/src/...`. Taking the UBSan programs and the test
  programs from releases too: then every repository has to publish files that no user needs.
- **Consequences:** a change of a component reaches this repository only with a release: new lines in both locks. The
  first build here needs the network, once for each release and commit. An SDK is made from pinned commits, and
  `released_inputs.py` compares these.
- **Limits:** a pinned commit is not signed, just as `release.tar`; the reviewed locks decide.

## D-288 — SDK 5 and one round of releases: a pinned kernel for the components, and recipes that use the package `sloplibc` (completes D-261, D-283; replaces D-010)

- **Date:** 2026-12-29 · **Status:** the owner (ZBager) approved the number 5 and the one round; the details are
  proposed for review.
- **Problem:**
  1. 16 recipes still take the C library out of `slopcc`'s package. Step 3 of D-261 needs a release of each.
     `released_inputs.py` also wants every package of an image made with the newest SDK. Two rounds would
     make an owner tag and sign everything twice.
  2. The components' own repositories boot the kernel of the build host (D-010), so their CI tests with another
     kernel than the images have (D-283).
  3. `release.py try` installs one package alone. `slopcc` 0.2.0 will need `sloplibc` to run (step 4 of D-261).
- **Choice, SDK 5:**
  1. `kernel.lock`, `kernel-pin.py` and `file_set.py` are in the SDK. `make run-tests` in a component's
     repository fetches the kernel that the lock pins and boots it, as here. `KERNEL=FILE` takes another
     one. A new kernel reaches the components with the next number.
  2. `release.py try --beside OTHER...` publishes other prepared packages first. SPAM must install exactly
     these with the one that is tried.
  3. `sloplibc` is 0.1.1, with `EXDEV` and four more names.
  4. A download is kept as `build/downloads/SHA256`. Before, a kernel had a name that began with `slopcc-`.
  5. `mkcpio.py` reads a file at once. It copied all that it had for every 64 KiB, which took minutes for the disk
     image of the installer.
  6. `BASE_COMMANDS` in `release.py` has `clear` and `sync` of `slopbox` and `slopui` of `slopgfx`, which come with this
     round. The list is in the SDK, so one that has them later would need another number. Until the images here
     have them, `COMING_COMMANDS` in `stage10.py` names them.
  7. The kernel is 7.4-2, with drivers for the disks and network cards of VMware, Hyper-V and older virtual
     machines. `kernel.lock` is in the SDK, so a later pin would need another number too.
- **Choice, the round.** Nothing of it is merged, tagged or published before the first real images exist,
  because `released_inputs.py` compares their packages with the newest SDK and `sloplibc`:
  1. `sloplibc` 0.1.1. It is published in `dev` before the rest, because a lock here may only name a published
     release. Then the SDK.
  2. One pull request for each component, with the new SDK, the recipe of step 3 of D-261 and the next
     version. All tags are set together, and all packages are signed together.
  3. One pull request here that pins these releases. `slopbase` gets a new version too.
  4. `slopcc` 0.2.0 without its copy of the library.
- **Changed test:** until then the pinned `slopcc` has an older `sloplibc` than this tree. So `slopcc-libc-repro` cannot
  compare the program in `slophello`'s package with the slopcc build's any more. It runs the two commands of the
  recipe with the library of that build.
- **Alternatives:** the recipes first with SDK 3 and 4, then a new SDK: two rounds. Only the lock in the SDK and the
  program in each repository: a copy in 17 places.
- **Limits:** CI still installs Arch's kernel for the components, because a pull request can have an older SDK. `sloptls`
  stays with its SDK: its release is only source, and the archive is the same.

---

## D-289 — The ISOs are on the website, and the kernel's licence goes with them (completes D-250, D-284)

- **Date:** 2026-12-29 · **Status:** the owners (Brzechuu and ZBager) decided that the website's CI makes the ISOs, that the
  website offers them, and that the text of the GPL and a link to the kernel's source go with them; how is
  proposed for review.
- **Problem:** the first images from locks exist, but nobody could get them. They contain Linux, which is under the GPL,
  version 2: whoever passes it on has to give the licence and the source too.
- **Choice:**
  1. [slopinux.github.io](https://github.com/Slopinux/slopinux.github.io) offers `slopinux.iso` and
     `slopinux-live.iso`. Its CI builds them with `make locked-images` from the locks here, at the commit that a file
     there pins. That file has the SHA-256 of both ISOs too, and with any other one nothing is published. So the
     public files are byte for byte those that were tested in QEMU.
  2. `slopinux.img` is not offered: the installer makes such a disk, and the file has 336 MB.
  3. The boot partition of every medium, and so of every installed disk, has `licenses/linux/` beside the kernel:
     `COPYING` and `GPL-2.0` from the kernel's own release, and `SOURCE.txt`, which names the release page of
     [Slopinux/kernel](https://github.com/Slopinux/kernel) with the source, and the file of kernel.org with its SHA-256.
     `scripts/stage10.py` makes that text from what `kernel-pin.py` unpacked, so it cannot name another kernel.
  4. The locks name these files. `locked-image-test` refuses a committed lock with a kernel but without them. A
     kernel of the build host, for tests, has none, and then the image has no such directory.
  5. `stage10.py` writes each file and folder of the boot partition by itself, in sorted order. `mcopy -s` takes the order
     in which the file system of the build computer lists a folder. That did not matter while no folder had two
     files, but with the three licence files the ISOs came out different on GitHub's computers.
- **Alternatives:** files on a GitHub release page: an owner would upload each by hand, and nothing would show that they are
  the tested ones. Images that the website's CI builds from the newest packages: nobody would have tested them.
- **Limits:** the ISOs have no signature, only the SHA-256 in the website's repository. GitHub gives a website 100 GB of
  traffic a month, about 1,400 downloads. An installer works for 31 days (D-284), so the pin needs a new commit each month.

## D-290 — The installer and the installed system use the screen and the serial console (changes D-228, D-284)

- **Date:** 2026-12-29 · **Status:** ZBager decided that this is fixed before the first ISOs are published (#618). How is
  proposed for review.
- **Problem:** the installer, the first setup and the login were on `ttyS0` only. In a normal window of a virtual
  machine there was a black screen with a cursor after the boot menu, and it looked like a crash. The first person who
  tried the ISO saw exactly that. On a computer without a serial port nothing could be installed at all.
- **Choice:** nobody can know which console the person sees, so both ask.
  1. The kernel gets `console=ttyS0,115200 console=tty0`. It writes to both, and slopinit to the screen.
  2. The medium has a unit for each console. Both run `/etc/slop/install`: `Press Enter to install Slopinux from this
     console`. The first console gets `slopinstall`; the other one says so when somebody presses Enter there.
  3. `/init` of a new disk leads to the script `/etc/slop/first-boot.sl`. It asks in the same way and starts `slopsetup`
     on the console with the answer. `slopsetup` still puts slopinit in the place of `/init`, so the script runs only until
     the accounts are made. It is reached through a second link, because `slopinstall` 0.2.0 wants `/init` to lead to a link.
  4. An installed system has a login on `tty1` and on `ttyS0`. The one on `ttyS0` starts with a script that waits
     instead if the kernel has found no serial port. `getty` would end at once and be started again without end.
- **Alternatives:** only the screen: it would shut out everybody who works over a serial line, and the tests. A key in the
  menu of SlopBoot: the wrong choice is again a black screen. Taking the screen whenever there is a graphics card: QEMU
  has one also with `-display none`. The question in `slopinstall` and `slopsetup` themselves: cleaner, but two new
  packages in `core` and new metadata from the server for the same result.
- **Limits:** one more Enter for the installation and one for the first setup. On other serial ports than the first there is
  nothing. Live still has its shell only on the screen.

## D-291 — An installed system connects at boot and adds the repository `core` (completes D-284)

- **Date:** 2026-12-29 · **Status:** ZBager decided the three parts: the certificate in the image, the network at boot, and
  `core` at the first connection (#619). How is proposed for review.
- **Problem:** the installer removes the repository of its medium at the end, and it cannot add the online one, because
  `spam repo add` needs a network. The system had no certificate for `https` and did not connect by itself. So
  everybody had to type a fingerprint of 64 characters and bring a file before the first update.
- **Choice**, all in the template of the disk and in no package:
  1. `/etc/slop/gts-root-r4.pem` is Google's public certificate `GTS Root R4`, from which `spam.piwo.ovh` has its own. It
     is the first file from others beside the kernel. It is data and not a program, and SPAM uses it for this repository
     only. The packages are checked with the keys of `core`, whatever a server or certificate says.
  2. The service `network` applies the files in `/etc/slop/slopnet`: with `slopnet up`, and with `slopnet dhcp` for the
     interface that has `method = dhcp`, which is `eth0`. Only slopnet reads the files. The service asks for the plan of
     `slopnet up -n`, so files that slopnet refuses give no address and no DHCP. The service is then `failed` and
     is not started again (#633). Without the card it waits. If there is no `eth0` but a `usb0`, as some USB cards and
     phones are called, it gets the address (#634), unless there is a file for it.
  3. The service `core-repository` runs `spam repo add` with the arguments in `/etc/slop/core-repository` until it works,
     with pauses of up to about a minute, and then never again: `/var/lib/slop/core-added` stays. Whoever
     removes `core` does not get it back. SPAM continues from what it trusted during the installation, so a server cannot
     show an older state.
  4. A system from an installer for development (`make iso`) does not trust the official `core`. The service sees that in
     SPAM's list and ends.
- **Alternatives:** `core` during the installation, without a network: the cleanest, but it needs a new command in SPAM, a new
  `slopinstall`, both in `core`, and new metadata from the server. It can replace part 3 later. A whole bundle of
  certificates: nothing else on the system uses one. A command for the person to type: it was forgotten at the first try.
- **Limits:** the DHCP client now runs as root at every boot and reads packets from the local network. It has tests with
  generated input, but no independent review. Every new system contacts `spam.piwo.ovh` once by itself. If that server gets
  a certificate from another authority, new systems need a new installer, and existing ones `spam repo set-ca`. Only one
  network card, `eth0`, and no Wi-Fi.

## D-292 — What the images set for the kernel, and a disk that may have any name

- **Date:** 2026-12-30 · **Status:** ZBager asked for all fixes from the first test of the ISOs. How is proposed for review.
- **Problem:** the kernel leaves some settings to the distribution, and our images set none: links to files of other
  people were possible, `slopnet ping` worked only for root, there were no pseudo terminals and no `localhost`. And
  `root=/dev/vda2` meant that a disk started only under that name: at another controller, or after a second disk, the
  computer showed a black screen or restarted for ever.
- **Choice:**
  1. The boot entry sets `fs.protected_hardlinks`, `fs.protected_symlinks`, `kernel.kptr_restrict` and
     `net.ipv4.ping_group_range`, as `sysctl.…` parameters. The kernel applies them before it starts `/init`, so there
     is no moment without them and no service that can fail. They are the same in Live, in the installer and on the disk.
  2. The partition table has a fixed identifier, and the boot entry says `root=PARTUUID=51090151-02`.
  3. The service `terminals` mounts `/dev/pts`, on the disk and in Live, before the first shell or login. In Live only
     the script for the graphics modules did that, so a desktop started from text mode had no terminal.
  4. `/etc/hosts` has `localhost`, so that no name server decides what it is (RFC 6761).
  5. `core-repository` takes away a `core` whose address is `/media/core`. After a power cut in the last moments of
     the installation it could still be there, and then the official one was never added. This completes D-291.
  6. The installer has the same partition table for USB as Live.
- **Alternatives:** a service that writes to `/proc/sys`: later than the first service, and it can fail. These settings and
  `/dev/pts` in slopinit: possible later, but a distribution decides them, and not every image needs them. An identifier
  from the file system (`UUID=`): the kernel alone cannot use it.
- **Limits:** two disks from these images in one computer have the same identifier, and the kernel takes the first. The
  installer has to write a random one before it can offer other disks than `vda` (Slopinux/slopinstall). An existing
  system keeps its boot entry, because no package owns that partition.

## D-293 — Ordinary users may make user namespaces, because `spam build` needs them

- **Date:** 2026-12-31 · **Status:** ZBager agreed on 2026-12-31 (#629).
- **Problem:** the kernel of the images lets every user make a user namespace. Inside of it the user has all
  capabilities, but only over what belongs to the namespace. That opens parts of the kernel that otherwise only root
  reaches, and errors in these parts have led to root on other distributions. Some of them restrict it for this reason.
- **Choice:** it stays as it is. `spam build` runs as an ordinary user and never as root (D-112). Its sandbox needs a user
  namespace: without one there is no build, because an unsandboxed one does not exist.
- **What protects the system:** the namespaces and network parts that the kernel is built with, and its updates. The
  build inside of the sandbox cannot make another user namespace.
- **Alternatives:**
  1. `user.max_user_namespaces=0`: nobody could build any more. The setting that leaves it to root alone is a patch of other
     distributions, and root may not build (D-112).
  2. A small limit such as `user.max_user_namespaces=64`: it does not close anything, because one namespace is enough.
  3. Only `spam` may make them, as with AppArmor on other systems: that needs a security module, which our kernel does not
     start, and rules that somebody maintains.
  4. A service that runs as root and prepares the sandbox: more code with root's rights than the problem that it solves.
- **When to look at it again:** if other people than the owner of a computer get accounts on it, or if `spam build` gets
  another sandbox.

## D-294 — The images have the licence of everything in them (completes D-289)

- **Date:** 2026-12-31 · **Status:** ZBager agreed to put the texts on the download page and into the next images
  (#641). How is proposed for review.
- **Problem:** the first ISOs have the kernel's licence, but no other. Slopinux is under the MIT licence, whose text has to be in
  every copy. `spam` contains parts of Rust's libraries `core` and `alloc`. They are not ours, and they are under the
  MIT licence too, with tables under the licence of Unicode.
- **Choice:**
  1. The boot partition of every medium and disk has `licenses/README.txt`, which says what is under which licence,
     `slopinux/LICENSE`, and `rust/LICENSE-MIT` and `rust/Unicode-3.0.txt`, beside the kernel's `linux/` (D-289).
  2. The texts of Rust are in `config/slop/licenses/rust/`, as they are in Rust 1.96.0, which `spam` 0.2.2 is built
     with. Rust offers its libraries under the MIT licence or the Apache licence 2.0, and the shorter one is enough.
  3. The locks name these files, and `locked-image-test` refuses a committed lock without them.
  4. `mkfs.fat` writes a small program into the boot sector of the partition and into its copy. It says that the disk is
     not bootable. UEFI never starts it, and `mkfs.fat` is under the GPL. `stage10.py` overwrites it with zeros, so there
     is no question about its licence.
- **How to see what is in a program:** the linker map of `spam` names the objects that stay in it. They are from `core` and
  `alloc`. `compiler_builtins`, which has other licences too, leaves nothing in it.
- **Alternatives:** the texts only on the website: whoever gets a copy of an ISO would not have them. In each package:
  right for `spam`, with its next release, but the loader and the settings are in no package, and Live has only
  programs of the packages.
- **Limits:** a new Rust in CI, or a second program in Rust in the images, needs a look at these texts again. SlopBoot
  in Rust (Slopinux/slopboot#2) would be one.

## D-295 — Network and official channel catalog on the installer medium (completes D-284 and D-291)

- **Date:** 2027-01-01 · **Status:** ZBager requested optional repository selection and extra package installs in the
  installer together with `spam repo enable` / `disable` (`Slopinux/spam#28`, `Slopinux/slopinstall#13`, `#648`).
- **Problem:** until now the installer medium had no network and neither the installer nor the installed disk shipped
  a channel catalog. Users could only install `core` offline and had to manually type the full HTTPS URL, CA path, and
  64-character root fingerprint to enable `extra`, `community`, or `dev` after booting.
- **Choice:**
  1. Ship `/etc/spam/channels.toml` (`config/slop/installed/channels.toml`) in both the installed disk template
     (`INSTALLED`) and the installer medium (`INSTALLER`), listing `core`, `extra`, `community`, and `dev` in fixed
     priority order with their root-v1 SHA-256 digests, `/etc/slop/gts-root-r4.pem`, descriptions, and warnings for
     `community` and `dev`.
  2. Add `slopnet`, `/etc/hosts`, `/etc/slop/network`, `/etc/slop/slopnet/eth0.conf`, `/etc/slop/gts-root-r4.pem`, and
     the background service `config/slop/medium/network.conf` to `INSTALLER`, so the medium brings up DHCP at boot and
     `slopinstall` can enable selected channels and install extra packages during installation with offline `core`-only
     fallback.
  3. Preserve D-291 point 4 for development and custom media (`make iso`): `slopinstall` compares `/media/core.sha256`
     with `[core].root_sha256` in `/etc/spam/channels.toml` and disables official online channels when they differ, and
     `add-core` likewise exits without adding `core` when the trusted root differs.
  4. Keep `config/slop/installed/add-core` for offline installations and first-boot setup, matching the exact repository
     name and non-disabled status in `spam repo list` so disabled catalog rows or unrelated custom repositories with
     similar names never suppress configuring `core`.
- **Alternatives:**
  - Starting DHCP only on demand when the user selects *Network* or an online option in `slopinstall`: avoids running
    the DHCP client during purely offline installations, but requires `slopinstall` to own interface discovery and DHCP
    lifecycle instead of reusing the `network` service (`D-291`) and adds wait time in the interactive flow.
  - Shipping `/etc/spam/channels.toml` inside the `spam` package: would update existing systems automatically on `spam
    upgrade`, but would couple the distribution's server URLs and channel root fingerprints to `spam` package releases
    rather than system image configuration.
- **Limits:**
  - **DHCP at boot on the installer medium:** as on an installed system (`D-291`), the installer medium now runs
    `slopnet dhcp` as root at every start before the user chooses anything, including offline installations. It parses
    packets from the local network and has automated tests but no independent security review.
  - **Already-installed systems:** `/etc/spam/channels.toml` lives in the disk template and in no package. Systems
    installed before this change receive the new `spam` through `spam upgrade`, but do not automatically get
    `/etc/spam/channels.toml` (`spam repo enable` reports that the catalog is missing). To add it by hand on an
    existing system, create `/etc/spam/channels.toml` owned by `root:root` with mode `0644` containing the text of
    `config/slop/installed/channels.toml` (matching the four root fingerprints in `docs/spam/LIVE-REPO.md`).
