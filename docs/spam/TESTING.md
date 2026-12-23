# spam tests

Shared rules, deadlines and quality gates: [TESTING.md](../TESTING.md). Statements that cite
STATUS.md for a result from before 2026-12-22 mean [STATUS-ARCHIVE.md](../STATUS-ARCHIVE.md).

- `make spam-unit-run` (part of `make check`) — Stage 8 #3 (D-067): 578 hand-made
  checks of SPAM's JSON, TOML-subset, version and constraint parsers: valid documents
  (including the specification's `package.toml`), every malformed case with its exact
  error kind, line and column, depth limits at the limit, one past it and 100,000 deep,
  the writer's exact compact and pretty output and round trips, version order over
  SemVer, generic and mixed sequences, and constraints with matching and non-matching
  versions. `make run-test-spam-unit` (part of `run-tests`) runs the same program as
  `/init` in QEMU.
- `make spam-fuzz-run` (part of `make check`) — Stage 8 criterion 3 for these parsers:
  12,000 generated inputs each for JSON, TOML, versions and constraints (seed `0x5a3`,
  half grammar-built, half mutated), failing on a crash, panic or timeout, a JSON
  value whose compact or pretty output does not parse back to it, a non-deterministic
  TOML parse, a version order that is not antisymmetric, transitive or consistent with
  equality, `>=`/`<` constraints that disagree with the order, and a pre-release
  (SemVer `-pre` or generic `~`) that matches `*`. On 2026-12-05 it
  also ran 20 seeds x 200,000 inputs per parser with no failure, and a deliberately
  broken JSON writer made it fail.
- `make httpfixture-test` (part of `make check`) — unit tests of
  `answered_status()` in `tests/spam/httpfixture.py`, which the SPAM HTTP suites use to
  tell whether an error message reports an HTTP status ("server answered 404", "the
  server answered HTTP status 404", stale short "HTTP 404"). Messages also carry
  addresses, so a port or another number that contains the code (`127.0.0.1:40487`,
  `.../404/...`) must not count, nor must a longer code (4040). It also scans every
  Python test under `scripts/tests/` and `tests/` and fails on a bare substring test of
  a registered HTTP status code (`"404" in message`, `"404" not in message`); counts
  such as `"256"` are not status codes and pass.
- Stage 8 #4 adds `make spam-codec-run` (audited no_std probe against Python's
  zlib/gzip, including stored/fixed/dynamic and multi-block DEFLATE, optional gzip
  headers, checksums and output limits) and `make spam-package-run` (independent
  JSON/gzip/SHA-256 layout checks, every-byte tampering through extraction with no
  disk changes, exact modes under umask 000/077, existing/symlink destination
  refusal). Both join `make check`, and their binaries join `repro-check` and
  Clippy. `spam-unit` now also checks signed malformed archives, unsafe symlinks,
  traversal, types, permissions, bounds and actual extraction, on the host in its
  scratch directory and as PID 1 in QEMU. `spam-fuzz` includes gzip/DEFLATE and
  signed/unsigned `.slpkg` inputs (12,000 each by default); signed mutations reach
  the index and decompressor rather than only testing signature rejection.
  The exhaustive signature cases take about 82 s under TCG on the native host;
  `run-test-spam-unit` therefore uses `SPAM_UNIT_TIMEOUT=180` by default, separate
  from other suites' `TIMEOUT`. Override it explicitly to select another budget.
  Never execute these extraction probes directly in an arbitrary host directory;
  use the runners, which confine their writes to `build/test/`.
- Stage 8 #5 adds `make spam-core-run` (part of `make check`). It runs the real
  CLI only under its BUILD scratch directory: local install/update/remove,
  manifests/ownership, reasons/protection, independent roots, dry-run, executable
  launch, tampering, malformed state, unsafe keys/locks/paths, nonblocking FIFOs,
  dirty/user-data preservation, merged symlink attacks, and a real EFBIG write
  failure. A separate audited `spam-fault` program injects errors and SIGKILL at
  14 fresh-install and 9 remove/reason checkpoints; after every cut, `check` must
  accept a complete old/new state and a normal retry must recover safely. The
  baseline is rebuilt fresh and the suite asserts all store-creation checkpoints
  were reached. A deliberately broken isolated build that published a generation
  before writing its database was rejected by the fault matrix. Production does not read the test fault environment variables.
  The versioned database and argument parsers join `spam-fuzz` (12,000 inputs each).
  Ancestor regressions retain refusal of group/other-writable paths above private
  state leaves, including a non-root caller's own sticky directory (D-088).
- `make run-test-spam-core` boots a QEMU-only PID 1 selftest that creates a test
  home/key/package, drops CLI children to uid/gid 1000, installs a signed package,
  executes an installed original ELF, checks queries, reasons, protection, dry-run,
  tampering and removal, refuses system scope, and asserts no system package state
  exists. It joins all earlier suites in `make run-tests` (20 suites total) and uses
  a 180-second budget. The CLI, fixture, fault and selftest binaries plus their
  initramfs join the ELF audits, Clippy and two-clean-build comparisons. The host
  never runs the PID 1 selftest or changes account IDs; that happens only in QEMU.
  The QEMU suite also recreates PR #100's foreign uid-1001, mode-0755 workspace
  ancestor above a uid-1000 private leaf: state and key reads must be refused,
  no state may be created, and ordinary installs on a trusted path must succeed.
- Stage 8 #6 extends `spam-unit` with dependency grammar, constraints, virtual
  providers, conflicts/cycles, graph closure and a separate exhaustive oracle.
  `spam-fuzz` has a ninth 12,000-input family: dependency metadata/requirements
  and small resolver catalogues checked against direct numeric constraints.
  Database fuzzing includes v1/v2 migration and argument fuzzing covers the new
  commands/options. `spam-core-run` additionally exercises recursive installs,
  candidate trust (including unused archives), version preference/replacement,
  graph queries, optional persistence, protected/explicit autoremove reachability,
  v1 migration and dirty-state refusal. Its additional fault matrices have 24
  dependency-install and 9 autoremove checkpoints, errors and SIGKILL at each,
  requiring complete old/new state and safe retry. The ordinary-user core QEMU
  image also tests recursive install, deps/rdeps/graph, removal refusal, retained
  dependency verification, and dry-run/real autoremove.
- Stage 8 #7 (D-090) adds `versions-cases` to `spam-unit` (alias tables, the
  default-version policy and pins, `NAME@SPEC`, record lookup) and format-3
  database cases, including the defined refusal of formats 1 and 2. `spam-fuzz`
  has three more 12,000-input families: `NAME@SPEC` arguments, alias selection
  against a brute-force oracle with its own order key, and the multi-version
  resolver against a subset-enumeration oracle; database inputs converted to an
  old format must never be accepted. `spam-core-run` runs
  `scripts/tests/spam-versions-test.py`: versions side by side, aliases on disk and
  executed through alias paths, `use`/`current`/`versions`/`pin`/`unpin` with
  success, usage-error and failure cases in human and JSON output, dry runs,
  file-conflict refusal of a default switch, alias tampering, old databases and
  fault matrices (error and SIGKILL) at all 15 checkpoints of installing a second
  version and all 10 of `use`, `pin` and removing one of two versions. Every
  earlier generation-publishing matrix gained the `aliases-written` checkpoint
  (install 15, dependency install 25, autoremove/remove/reason 10). The core QEMU
  image installs two versions of an original ELF as uid/gid 1000, runs both
  through alias paths, switches with `use`, pins and removes both.; it also checks
  that a pinned only version cannot be removed. The PR #106 review added
  regression cases for removing a pinned only version (unit, CLI and QEMU),
  refused mutations on a missing state creating nothing, normalised displayed
  paths with `--root DIR//state/`, `autoremove` of a default with the reported
  default change, `use`/`pin` refused by an unsafe new merged link graph, alias
  directory mode tampering, and exact remove/reason checkpoint counts (10 each).
  Local results: `spam-unit` 3,041 checks, `spam-core` 2,548 commands,
  `run-test-spam-core` 64 checks.
- Stage 8 #8 (D-093) adds `scope-cases` to `spam-unit` (scope selection by uid
  and flags, profile names, state/profile/`~/.local/bin` paths, link planning:
  add, remove, unchanged, foreign, tampered, repair; the link record; the
  pre-profile layout refused as `unsupported-layout`). `spam-fuzz` has three more
  12,000-input families: profile names and HOME-derived paths against an
  independent rule, link planning against a set-based oracle that also applies
  the plan to a model directory, and the link record parser; the argument family
  gained `profile`/`--profile`/`--yes` tokens and the invariants "never `--user`
  with `--system`" and "every accepted `--profile` value is valid".
  `spam-core-run` runs `scripts/tests/spam-profiles-test.py` (HOME always under
  `build/test/spam-core`): the new layout, the old layout refused with no change,
  every `profile` subcommand and the new flags with success, usage errors and
  failures in human and JSON output, dry runs, two profiles with different
  versions, defaults, pins, reasons and dependency graphs (criterion 6), decision
  8 (another profile's package never satisfies a requirement), the scope-wide
  lock, `profile remove` with and without `--yes`, `~/.local/bin` links created,
  relinked on a default switch, removed, foreign files refusing installs with no
  change and never deleted, `check` repairs, and fault matrices
  with an error and a self-SIGKILL at every checkpoint of installing into a named
  profile (17, two `alias-tree-written`), an install adding a link (24, five), a
  remove deleting a link (18, four), each count and its alias count asserted,
  `profile create` (6) and `profile remove` (5). PR #110 review additions
  (module-level functions in `spam-profiles-test.py`): a deterministic
  remove/install interleaving (`concurrent_profile_remove`: the fault CLI's
  `SPAM_TEST_HOLD=LABEL` holds `profile remove` at `checked` or an install at
  `locked` while the other process runs), a first install refused with no state
  created, released links (D-093 a), adopted links and a missing, truncated,
  unsorted and hand-edited `links.json` (b), a symlinked, group/other-writable or
  (as root) foreign `~/.local/bin` and a symlinked `~/.local` (c), and a matrix
  where, after an error or SIGKILL at every link checkpoint, the user creates a
  file with the pending name or an unrelated name (item 2). The re-review added
  `linked_bin_shapes`: the reviewer's `bin -> sbin` shape (install links and runs
  `~/.local/bin/mytool`, `check` clean, repairs and adopts it, removing the layout
  package unlinks it, a foreign entry refuses a new install), `bin -> usr/bin`, a
  chain `bin -> a -> sbin`, a link to a directory inside `bin/` (no names), a `bin/`
  link to a file elsewhere (linked), and a link that dangles only while another
  version is the default (unlinked by `use`, linked again); `scope-cases` checks
  the same derivation on constructed databases, plus `bin -> .`, a file or missing
  target for `bin`, and escaping, looping and through-a-file links refused with the
  tree. The tests that encoded the old
  layout use `STATE/profiles/default/...` now; `list --profile other` and
  `--system` as a user changed deliberately from usage errors to `not-found` and
  `permission` (exit 1). The core QEMU image also runs the system scope as root
  (`--system` and no flag, modes of `/var/lib/spam`, decision-10 refusals including
  a group-writable directory, a named system profile, root's own `--user` scope
  under its `HOME`) and as uid/gid 1000 runs the system program through `login`'s
  `PATH`, runs every read-only query against the system scope (also while root
  holds the lock with a pending pointer, and after root installs) while every
  change is refused, cannot write system state, installs its own copy that
  shadows the system one in `~/.local/bin`, and changes nothing under
  `/var/lib/spam`; setuid-root and setgid-root copies of `spam` refuse to run; a
  `~/.local/bin` owned by another user and a `HOME` inside another user's home
  are refused with nothing created.
  `slopuser-auth-test` checks `auth_login_path`; `run-test-login` checks the
  session's `PATH` (in the console initramfs alice owns her home, so her
  `PATH` starts with `/home/alice/.local/bin`; `slopuser-auth-test` covers a
  home owned by someone else, D-093 answer d). As uid 0 (CI's root job) every
  host `spam` invocation must name its own `--root` or use `--user` (root's own
  user scope under the test `HOME`, D-093 answer J; the runner fails otherwise),
  and `spam-core` fails if `/var/lib/spam` changed (compared by lstat metadata,
  so a non-root run beside a real, root-owned `/var/lib/spam` works).
- The D-090 amendment (2026-12-06, PR #106 review: each exact alias is a tree of
  its version's files plus its dependency closure) adds `alias-cases` to
  `spam-unit` (closure with no dependencies, a chain, a diamond, a virtual
  provider, several installed versions of a dependency and a package in several
  closures; tree contents and partial links; refusal of a file conflict, of
  disagreeing directory modes, of a file above another member's path, of an
  escaping, looping or dangling link, and both bounds at and above their limit).
  `spam-fuzz` has a thirteenth 12,000-input family: generated package sets with
  dependencies and several versions planned by `aliases::layout` against a
  separately written brute-force oracle (closure, paths and owners of every tree,
  where every link resolves, which alias is refused for which reason).
  `spam-core-run` runs `scripts/tests/spam-alias-test.py`: the reviewer's
  reproduction (`engine` provides `lib/engine`; `launch` depends on it and
  provides `bin/launch -> ../lib/engine`) executed through `current/tree`, every
  alias, a non-default `launch` version and two `engine` versions reached by the
  edge each `launch` version names; the new refusals with no change on disk;
  tampering (missing, extra, changed link text, changed mode) at several depths
  inside alias trees refusing `check`, `verify` and mutations; `check` failing on
  a link that does not resolve in its expected alias tree; and fault matrices
  with an error and a self-SIGKILL at every checkpoint of installing a package
  with its dependency (22, two alias trees), installing a second version (18,
  three), `use` (13, three) and removing one of two versions (12, two). The
  existing matrices now count one `alias-tree-written` per exact alias: install
  17, remove 10, reason 11, dependency install 28, autoremove 11, and in the
  versions suite 17, 12, 12 and 11. The core QEMU image runs the reviewer's shape
  as uid/gid 1000 through every alias with two versions of each package.
  With Stage 8 #8 (D-093) the alias suite runs twice, in the `default` profile and
  in a named profile (`STATE/profiles/NAME/...`, the same counts: 22, 18, 13, 12);
  as uid 0 its explicit `--root` follows the system rules, so the exact alias
  directories are checked as 0755. The profiles suite checks that a retired
  profile keeps its alias trees. In QEMU root installs the reviewer's shape into
  the system scope: the exact alias directories are root-owned 0755 and link into
  `/var/lib/spam/store/`, and uid 1000 runs `bin/launch` through every alias and
  runs `verify`, `versions` and `check --system` read-only with nothing changed.
- Stage 8 #10 part 1 (D-092, HTTP client library). `spam-unit` adds URL parsing and
  RFC 3986 joins, exact request bytes, the response parser over valid and malformed
  inputs (each with its `ParseError`, parsed whole and byte by byte with identical
  results), the head/field/interim/chunk-line/trailer bounds at and one past each
  limit, and `Content-Range`. `spam-fuzz` adds two 12,000-input families: URLs
  (round trip, no injected CR/LF/space in the request) and HTTP responses (whole,
  bytewise and randomly split inputs must agree; unmutated generated responses must
  yield exactly the framed body; oversized heads end in `HeadTooLarge`).
  `make spam-http-run` (part of `make check`) runs the audited `spam-http-test`
  program against `tests/spam/httpfixture.py`, a Python standard-library server on
  127.0.0.1 with scripted responses: plain, chunked and close-delimited downloads,
  the size bound exactly and one byte over (nothing kept), wrong `Content-Length`,
  truncated chunked bodies, malformed chunks, oversized headers, `Content-Length`
  with `chunked`, stalled/silent/dripping servers (idle and total limits), 5 and 6
  redirects in all `Location` forms, loops, `https://` and missing `Location`, 404
  and 500 then a second mirror, all mirrors failing, resume after a cut connection
  on the next mirror (206), resume of a partial file, a 200 answer to `Range`, a
  bad `Content-Range`, 416 for complete and too-long files, 8 downloads 3 at a time
  and 3 one at a time (the server's observed peak must equal the limit), a hosts-file
  name with its `Host` field, invalid concurrency, and no descriptor left open after
  any run. Delayed loopback DNS tests cover a queued job and a second mirror
  after another job expires, including job versus connect timeout priority (#191).
  It needs only loopback, no root and no external network.
  Report in `build/reports/spam-http-*.txt`. Isolated mutants that ignore the size
  bound or accept `Content-Length` with `chunked` make it (and `spam-unit`) fail.
  After PR #111's review it also covers: jobs with a known size and SHA-256 (correct
  plain and chunked files; a wrong prefix resumed by an honest mirror, caught and
  refetched from zero by a third; a wrong file under `Content-Length: size+1`; a
  wrong complete file answered with `416`; a wrong file outright; every mirror
  wrong, ending with an empty sink; a verified `200` restart; a write-only sink
  refused); a server flooding 1-byte chunks (the total limit fires); a lookup
  against a silent nameserver (bounded by the total limit); an unsafe hosts file (one
  final local error); the progress event after a rollback; close-delimited,
  chunked, over-long and wrong-total 206 answers and `bytes N-L/*`;
  `Content-Encoding`; a 206 without `Range`; `Range` carried over a redirect; a
  redirect to another port; a connect time-out and the per-address share (a
  listener with a full accept queue on 127.0.0.3); an IPv6 literal on `::1`;
  concurrency 16; 16 and 17 mirrors; 4,097 jobs; a shared and a non-regular sink;
  the descriptor count during a run. A case the machine cannot provide (no `::1`, or
  SYNs to a full accept queue not dropped) prints a SKIP line with the reason. It
  also passes as root (CI's `make check (root)`). A hang of the test program ends
  as a failure line after 60 s. The `spam-unit` and `spam-fuzz` runners allow
  300 s and 2,400 s (with PR #109's repository cases and families); the scripts
  give the emulated timings these are derived from.
  After the maintainer's review of PR #111: `spam-unit` checks `Content-Range`
  values at the 64-bit edges (`bytes N-18446744073709551615/*` refused, ...614
  accepted); the HTTP response fuzz family puts edge values (0, 1, 2^63-1, 2^63,
  2^64-2, 2^64-1, 2^64, 20+ digits, long leading zeros; the same in hex for chunk
  sizes) into `Content-Length`, chunk sizes and a generated `Content-Range`, which
  it checks against a 128-bit oracle; the loopback suite sends those ranges,
  `Content-Length: 18446744073709551615` and maximal chunk sizes through the real
  downloader (which must end the attempt with an error, not abort), and refuses
  two jobs writing one file through one path opened twice, a hard link, a `dup`,
  and a first and third job, leaving every file's old content untouched.
  Stage 8 #13 part 5 (D-119) changed two of its checks by the owners' decision that
  an `https://` redirect target is now followed: "redirect to https" now expects
  `no-trust-anchors` (the suite passes no CA file, so the target is still refused
  and only that mirror fails), and "all mirrors failing" expects
  `2:no-trust-anchors` for the same mirror.

## Build sandbox suites (Stage 8 #11 part 1, D-112)

- `make spam-sandbox-run` (part of `make check`; `scripts/tests/spam-sandbox-test.sh`,
  program `spam-sandbox-test`) prepares `build/test/spam-sandbox` (`bin/` with copies of
  slopsh, slopbox with command links and `sandbox-probe`, `src/`, `build/`, a secret)
  and runs: named specification cases (every refusal reason of `sandbox_spec::check`,
  neighbours that must pass such as `/srcx` next to `/src` and `/procx`, unique stable
  step codes); 12,000 generated specifications, each a valid one with every field
  replaced by a generated value with probability 1/12, compared with an independent
  oracle written over component vectors (accept/reject must agree; between 20 % and
  80 % must be accepted), and 12,000 generated paths against the same oracle. As root
  it checks that `run` returns `Root` and that the script did not run, and prints SKIP
  for the ordinary-user runs. As an ordinary user it first runs one real sandbox; if
  the host refuses user namespaces (`UserNamespaces`), covers part of `/proc` (a
  container: `proc` setup EPERM) or cannot verify isolation, every real case prints
  SKIP with that reason and none counts as passed. Otherwise: output, exit status,
  exact environment, writes outside the build area (`/`, `/bin`, an input, `/tmp`,
  `/proc/self/root`, `..`, the host path of the secret), reading the secret, a down
  loopback only and ENETUNREACH, no capabilities, mount EPERM, nested user namespace
  EPERM and a separate read of `0` from `/proc/sys/user/max_user_namespaces`
  inside the sandbox, no leaked descriptor, the time limit, and no sandbox process
  left after a double fork. The report lists every SKIP line.
  Both sandbox suites check filter mode, `unshare(0)`, namespace `clone`, x32
  `getpid` and blocked calls with invalid arguments (including `open_tree_attr`)
  for EPERM, `clone3` for ENOSYS and filter inheritance across fork and exec.
  The QEMU suite also requires EPERM for i386 `getpid` via `int 0x80` on the
  guest kernel with IA32 emulation. `spam-unit` evaluates the generated BPF
  directly for both ABIs, each namespace flag, blocked numbers and ordinary
  native calls, without relying on the kernel's own permission checks.
  Whether the real runs are skipped is decided once, before any sandbox runs, by an
  independent probe of the host (`restricted_host`): `unshare(0)` failing with EPERM
  (a system-call filter), `user.max_user_namespaces` or
  `kernel.unprivileged_userns_clone` set to 0, or mounts covering parts of `/proc` (a
  container). The real cases are skipped only when such a restriction is detected
  and the first run fails exactly as it makes it fail (`UserNamespaces`, or `proc`
  EPERM for a covered `/proc`); every other failure is a FAIL, and each SKIP line
  names the detected restriction and the first run's result. Checked in the test VM:
  normally 0 skips; with `user.max_user_namespaces=0` 8 SKIPs naming that sysctl; as
  root the uid-0 refusal and 1 SKIP. Refusals that need no namespace run everywhere,
  also in CI's container: a directory, `O_PATH` or read-only output, a 0755 build
  area, a symbolic link in a host path, the base `/bin` rule on the suite's own `bin/`
  (refused at "." for an ordinary user, who owns it; accepted as root, whose copy of
  regular files and local links it is); and the mapping of setgroups/uid_map/gid_map
  EPERM/EACCES to `UserNamespaces` (and of nothing else) is checked as a table. The
  generated specifications also name a base `/bin` index (sometimes out of range);
  3,848 of 12,000 are accepted.
  Pure-code tables (second review round): the mountinfo parser of the overlap check
  (`sandbox_mounts`: the proc(5) example line with `\040`, optional fields, twelve
  malformed lines refused, a path over 4,096 bytes, over 64 fields, one malformed line
  refusing the whole text, unrelated `nsfs` handles before and after a bind mount,
  malformed and requested handles refused, a duplicate mount id, text over 1 MiB, `mnt_id` from
  fdinfo, the in-filesystem path of a directory below a bind of a subdirectory,
  `/aliasx` not below `/alias`, nesting both ways) and `sandbox::conclude`, which turns
  the init's reports and the wait result into the run's result (the script's status
  counts even when the wait failed with ECHILD; a setup failure wins, then an output
  failure, then the time limit, then a lost wait).
- `make run-test-spam-sandbox` (part of `make run-tests`) boots
  `spam-sandbox-selftest` as PID 1 with the real `/bin/slopsh`, slopbox and
  `sandbox-probe` (`scripts/make-spam-sandbox-initramfs.py`). It first runs a build
  while `/tmp` does not exist (setup must stop at `stage-root`, the script must not
  run), then moves the root onto a tmpfs as an installed system has it, mounts
  `/proc`, `/dev` and `/tmp`, brings the host's loopback up, starts a process of the
  user outside, and runs every check as uid/gid 1000 through `spam::sandbox::run`,
  each a named PASS/FAIL line: output and exit status; exact environment; `/dev` and
  `/` contents; no `/sys`; host name; only the sandbox's processes in `/proc`; only
  descriptors 0-2, stdin `/dev/null`, with an inheritable secret descriptor open in
  the caller; writes to `/`, `/bin`, `/tmp`, the home directory, an input, through
  `..`, `/proc/self/root`, `/proc/1/root`, a host-planted and a script-planted
  symlink, `/dev`, and nothing appearing outside; hard link to an input (EXDEV),
  mknod, remount and umount refused; the secret unreadable directly and through
  `/proc/self/root` and `/proc/1/root`; inputs read-only (EROFS also on a directory
  the user owns); only a down loopback, ENETUNREACH outside and on the loopback,
  no new network namespace; not root, no capabilities, set-user-ID and set-group-ID
  root binaries gain nothing, mount/chroot/setuid/setgid/sethostname refused, no
  nested user namespace; the outside process invisible to `kill` and surviving
  `kill(-1, SIGKILL)` inside; nothing left after `&` and a double fork; a script
  ignoring every signal ended at a 3 s limit; the file-size limit; and the refusals
  and injected failures, none of which runs the script: uid 0, a terminal as output,
  a non-dumpable caller, an input with a submount (`bind` EINVAL), a symlink in an
  input path (`Unsafe`, before any namespace exists), a build area the user does not
  own (`Unsafe`), a missing program (`exec` ENOENT), and user namespaces disabled with
  `max_user_namespaces=0` (`UserNamespaces`). Deadline 180 s (rule above).
- Mutation evidence (2026-12-07, isolated copies outside the repository, never
  committed): without `CLONE_NEWNET` the suite fails the loopback and connection
  checks; without the capability drop it fails the capability check; with inputs not
  remounted read-only it fails the five user-owned-input checks (it first passed,
  which exposed that the read-only checks only used a root-owned input; the
  user-owned input was added). The PR #121 review round's mutants are listed below.
- PR #121 review round (2026-12-07): the suite grew to 154 checks. Each finding has a
  check that fails against the previous library (`4db9e2f`/`1440a94` plus only the
  new enum variants the checks name): a directory, `O_PATH`, read-only or terminal
  output refused, and the reviewer's directory-output script writes and reads
  nothing; the script's stdout is the sandbox's pipe (the caller's earlier output
  cannot be read back, its file keeps content and mode 0600); a pipe as output works;
  a 0755 build area refused; a set-user-ID file the script leaves in a mode-0700
  area is unreachable for another user (and its bit pinned as hostile data); the
  script starts with no ignored or blocked signal although the caller ignores and
  blocks several; a caller ignoring SIGCHLD is refused before the script runs; inputs
  below another user's or a group-writable directory refused, below root's sticky
  `/tmp` accepted; an input that is, or contains, the build area under another path
  (host bind mounts) refused at `overlap`; a symbolic link in a host path refused
  before any namespace exists. Properties that had no check of their own: mount
  flags of `/bin`, an input, the build area, `/` and `/proc/sys`; a device node in an
  input cannot be opened (`nodev`); securebits; separate ipc, uts, net, mnt, pid and
  user namespaces (and, pinned as a residual, the host's cgroup namespace); no
  controlling terminal although the caller has one; no sandbox process survives the
  caller's SIGKILL, SIGTERM or SIGINT; RLIMIT_CORE 0; the CPU, open-files,
  address-space and process limits enforced (the process limit counts only the
  sandbox's processes: 8 forks with 20 more processes of the user outside);
  supplementary group 0, differing IDs, a build area on a read-only mount and a host
  `/dev/null` that is not a character device refused; a Unix socket in an input
  reachable (pinned residual) and the host's abstract sockets unreachable.
  Mutants of the fixed library, each failing at least one check: without `nosuid` on the binds (mount flags; and the `/tmp` input, whose host mount
  locks `nosuid`), without `nodev` (mount flags, the device node in an input), without
  `no_new_privs` (capability check), without `PR_SET_PDEATHSIG` (no process may
  survive the caller: all three signals), without `setsid` (controlling terminal),
  without the IPC namespace (namespace links), with `/proc/sys` writable (mount
  flags), without securebits, without the signal reset (signal state), without the
  relay pipe (the three output-file checks), without the host-path rule (other
  user's and group-writable ancestors, the symbolic link), without the overlap check
  (both alias cases). Twelve mutants, twelve caught.
- Second PR #121 review round (2026-12-07): the suite grew to 173 checks. Against the
  previous library (`76865f2` plus only an unused `Error::Output` variant so the
  checks compile) these failed and now pass: a script under a 100,000-byte file-size
  limit writing 200,000 bytes to stdout delivers the whole log (the limit binds the
  script, not the init that writes the log); the caller's own `RLIMIT_FSIZE`, a full
  64 KiB tmpfs and a pipe whose reader has gone each end the run with
  `Output(EFBIG|ENOSPC|EPIPE)` (before: `Exited(0)` with the log silently cut) and
  leave no sandbox process; a non-blocking pipe read 3 s late receives every byte;
  40 orphans 50 ms apart under a process limit of 20 are reaped while a blocking pipe
  is stalled for 3 s (before: 25 forks failed); an output opened with access mode 3
  is refused (`Unsafe`); an open-files limit of 4 runs the script with one descriptor
  to spare (before: `Setup { relay, EMFILE }`; 3 is refused by the specification
  check, host suite); an input that is a bind of a subdirectory of the build area, and
  a build area that is a bind of a subdirectory of an input, are refused at `overlap`
  (before: both ran). Added without a failing "before" because the property already
  held: the script cannot list or open `/proc/1/fd` (the init's descriptors, the
  caller's output among them); the caller-death checks now first see the script
  running (`/proc/N/cmdline`) before killing the caller (positive control). Mutants
  (same method): the specification's limits back on the init (file-size log and
  open-files 4 checks), no limits on the script (the six limit checks and open-files
  4), output write errors ignored (the three `Output` checks), writing without waiting
  for `POLLOUT` (the stalled-orphans check), that plus EAGAIN treated as fatal (the
  late non-blocking pipe and the stalled orphans), access mode 3 accepted, the init
  left dumpable (its environment and its descriptors readable), the mountinfo check
  removed (both nested-bind cases), both overlap checks removed (all four alias
  cases), and again the relay removed and `PR_SET_PDEATHSIG` removed: all caught. In
  the host suite (run in the test VM): a failed wait overriding the reported status,
  escapes not decoded, the mount-point prefix not compared, malformed lines skipped,
  the 1 MiB bound removed: all caught. Two survive, both equivalent here: the ".."
  lineage overlap check removed (the mountinfo check refuses the same cases on tmpfs;
  the lineage check stays for trees mountinfo cannot see, such as btrfs subvolumes
  reached through ".."), and EAGAIN treated as fatal while writes still wait for
  `POLLOUT` (a pipe that polls writable takes a 4,096-byte write).
- Owner's answers (2026-12-07, D-112): the suite grew to 205 checks; every run now
  names the image's real `/bin` as the base `/bin`. Fixed build ID: against the
  library before it (`f24dce5` plus only the two constants) 8 checks fail and now pass:
  real, effective and saved uid and gid are 7000 (`sandbox-probe: ids 1000 1000 1000 /
  1000 1000 1000` before); `Uid:`/`Gid:` in `/proc/self/status` and `/proc/1/status`
  show only 7000; `setuid`/`setgid` to the caller's 1000 fail with EINVAL (before:
  succeeded); a file the script creates is 7000:7000 inside (`1000:1000` before) and
  1000:1000 on the host; the caller's own input file shows as 7000; the pinned
  residual that `uid_map`/`gid_map` read `7000 1000 1`. Root's and another user's
  files show as 65534 (held before too). Base `/bin` rule: against the library before
  it (`32b249f` plus only the new field, error variant and an accept-everything
  `check_base_bin`) 14 checks fail (`got Ok(Exited(0)), want Err(BaseBin { ... })`)
  and now pass: an entry the user owns, a group-writable and an other-writable entry,
  a hard link to the user's file, a symbolic link with an absolute target, one leading
  out with "..", a dangling one, a subdirectory, a FIFO, a root-owned sticky `/bin`
  writable by everyone, a `/bin` the user owns, the first offending entry in byte
  order named, a command replaced by a user's file between runs (and accepted again
  once restored), and no refused run started the script. A group-writable `/bin` is
  refused by the host-path rule already (checked). The cost is printed: 0.16 ms per
  check on the image's `/bin` (15 entries) and 0.46-0.52 ms on a `/bin` shaped like
  the real image's (43 entries), under TCG. Mutants: the caller's IDs mapped instead
  of 7000 (the 8 build-ID checks), the `/bin` check removed (all 14), any symbolic
  link target accepted (the three link checks and "no refused run"): all caught.
- Not testable as an ordinary user in QEMU, so covered otherwise: a security module
  refusing the ID-map writes (no AppArmor/SELinux in the images; the mapping is a
  table check in the host suite); the caller dying in the short window between the
  clone and `PR_SET_PDEATHSIG` (the lifeline pipe; not reproducible on demand); a
  system-call filter (the CI container, recorded in STATUS.md). Set-ID files cannot
  show an effect inside even without `nosuid` and `no_new_privs`, because only the
  build ID is mapped; those two are checked directly (mount flags, the
  `no_new_privs` flag). Not tested at all (no such filesystem in the images): the
  overlap check on btrfs subvolumes, FUSE or network filesystems and the refusal of
  overlayfs (D-112 residuals); a caller's SIGCHLD handler reaping the init
  (`conclude`'s ECHILD case is a table check); the
  child's re-check that the base `/bin` it opened is the one the caller checked (a
  rename at the right moment cannot be produced on demand).
- The new sloplibc calls (`unshare`, `slop_clone`, `pivot_root`, `chroot`,
  `sethostname`, `prctl`, `capget`, `capset`, `getrlimit`, `setrlimit`,
  `close_range`, `O_PATH`) are covered by `tests/sloplibc/libc-test-sandbox.c` in all
  four libc builds on the host (harmless paths only: invalid arguments, missing paths,
  namespace changes inside a child) and in the QEMU images as root (a private mount
  namespace, tmpfs, `MS_MOVE`, `chroot`, `pivot_root` and `umount2` in a child).
  Failure lines print the returned value and errno (or the failed step of a child).
- Containers: Docker's default seccomp profile refuses `unshare` with EPERM for every
  flag set, `unshare(0)` included, although the kernel returns 0 for no flags without
  any check (kernel/fork.c, `ksys_unshare`); PR #121's first CI run failed on this. So a
  host run that sees `unshare(0)` fail with EPERM skips exactly the three `unshare`
  checks and records the reason in `libc-test-skips` in its working directory;
  `scripts/tests/libc-test.sh` prints each distinct reason once as `libc-test: SKIP:`
  and lists it under `skipped:` in its report (stdout stays byte-identical). Any other
  result of `unshare(0)` is checked as before, and as PID 1 (QEMU) EPERM is a FAIL, so
  `run-test-libc` and `run-test-libc-ubsan` always run the three checks. The other new
  calls behave the same in a container: `slop_clone` with namespace flags fails
  (EPERM, accepted as "refused"), `pivot_root` EPERM (accepted), `chroot` and
  `sethostname` get the kernel's own answers, `prctl`, `capget`/`capset`,
  `setrlimit` and `close_range` are not filtered. `libc-test slop-sandbox` (host only)
  runs just these cases. Locally under Rosetta `close_range` is ENOSYS (not
  implemented by the translator, also with seccomp disabled), so those checks fail
  there; use the test VM.

## Source archives and patches (Stage 8 #11 part 2, D-129)

- `spam-unit` (also `run-test-spam-unit` in QEMU) adds 216 checks (`tests/spam/
  tar-cases.rs`, `patch-cases.rs`): hand-made archives built by the test-only writer
  `tests/spam/tar-fixture.rs` (every header, pax, long-name, path, type, mode, link,
  duplicate, parent and framing refusal with its `tar::Error`; a valid archive with
  every accepted form), pax records (each `tar_pax::Error`) and patches (each
  `patch::ErrorKind` with its line; exact, offset, fuzz, CR LF, no-newline, creation
  and deletion applied in memory). No filesystem access; about 0.8 s more under
  emulation (3,654 → 3,870 checks).
- `spam-fuzz` adds four 12,000-input families. `tests/spam/archive-fuzz.rs`: tar
  archives (generated valid ones must parse to exactly the generated entries;
  wild ones with hostile names, kinds and modes; half mutated, half of those by
  header edits with the checksum fixed; accepted archives must satisfy the D-096
  invariants, have every parent as a directory entry and only links that the
  reference resolver of `link-fuzz.rs` resolves inside the tree), pax records
  (records written back parse to the same records) and patches (an LCS diff writer
  with 0–3 context lines, creations, deletions and `\ No newline` markers;
  unmutated patches must apply to exactly the new text). `tests/spam/link-fuzz.rs`
  (`links`): the shared link check of packages, alias trees and archives
  (`database::check_links`) against the previous implementation, kept as a
  test-only reference, on random trees near every bound (40 links, 8,192 steps, 128
  levels, 4,096 bytes; cycles, escapes, files used as directories, malformed
  targets); both must agree on refusal and on the first dangling link. The tar
  families' oracle is still structural for everything else the reader checks
  (names, types, modes, hard links): those rules are pinned by the hand-made
  `spam-unit` cases.
- `make spam-archive-run` (part of `make check`; `scripts/tests/spam-archive-test.py`,
  program `spam-archive`, scratch `build/test/spam-archive`): cleanup of a
  simulated previous run removes a populated 0500 directory without changing
  the surviving targets of hard and symbolic links. Archives written by
  Python's `tarfile` (GNU, pax, ustar; plain and gzip) unpacked and compared entry by
  entry (types, permission bits, bytes, link targets, the fixed time, a 0700 root,
  umask 000 and 077); hostile archives each refused with their error and nothing
  created; 150 random multi-file `difflib` patches applied exactly; refused patches
  leave every entry's kind, permission bits, bytes or link target and modification
  time as they were, with no temporary file (access times are not compared: reading
  a target may update them). Link validation of a worst-case archive at every limit
  (4,096 entries, paths near 4,095 bytes, five chained 4 KiB `a/../` links and 4,075
  links to them, or to a short target; `spam-archive check`) must finish within 60 s:
  7.1 s in the emulated container, more than 56 minutes before D-129's fix. The
  unwritable-directory staging cases (a changed file and a deleted one) print one
  `SKIP` where directory permissions are not enforced (root, or Docker Desktop's
  shared folders on macOS; with `BUILD` on the container's own `/tmp` they run); the
  file-size-limit staging case always runs. About 25 s in the emulated development
  container (739 checks, 743 where permissions are enforced). Report in
  `build/reports/spam-archive-*.txt`.

## Recipes, `spam build` and `spam package` (Stage 8 #11 part 3, D-133)

- `spam-unit` (also `run-test-spam-unit` in QEMU) adds the `recipe` cases
  (`tests/spam/recipe-cases.rs`): valid recipes with one and several sources, every
  refusal of `Recipe::parse` with its exact error (tables, keys, sources, URLs,
  `https://`, file names, checksums, duplicates, patches, script, options, metadata,
  dependencies, architecture), every limit at and over its bound (16/17 sources,
  64/65 patches, 64/65 options, option names of 64/65 bytes, 64 KiB), `--option`
  parsing, the built metadata and that every input of the cache key changes it
  (3,954 checks).
- `spam-fuzz` adds three families (`tests/spam/recipe-fuzz.rs`): generated and
  mutated recipes (deterministic parsing; an accepted recipe obeys every bound and
  rule by independent oracles; its built metadata is valid package metadata that
  carries the target and options back and is itself refused as a recipe; its cache
  key changes with the target and every option), `--option` arguments (accepted
  exactly when an independent oracle accepts; values survive the metadata's
  quoting) and recipe file names (`valid_file_name` and `compression` against
  oracles; never `.`, `..`, empty, over 255 bytes or a path).
- `make spam-build-run` (part of `make check`; `scripts/tests/spam-build-test.py`,
  programs `spam` and `spam-build-fixture`, scratch `build/test/spam-build`):
  `spam-build-fixture` is the real `spam` command with a stand-in for the sandbox
  that never executes anything: it reports the script name, time limit, environment
  and the visible inputs, and follows a `fake-install` file in each unpacked source
  (create files, directories and links in `$DESTDIR`, log text, exit, signal, time
  out). Checked: usage errors; every refusal of a recipe, option, source (wrong
  SHA-256 local and downloaded, 404, nothing listening), patch (missing, wrong
  order), archive (two top directories, the same top directory twice, an escaping
  link, mislabelled compression), key (format, size, group-readable, symbolic link,
  the generated 97-byte keyfile accepted by `spam package` and `spam build`, a
  corrupt 97-byte file refused, a 32-byte header-only file refused as truncated, a
  `.pub` path refused, a key inside a repository or SPAM state directory refused
  and a missing key parent directory naming the path)
  and output (already there), each with its message, with nothing run, nothing
  written to the output directory and no build directory left; `http://` sources
  from a loopback server; patch order; the fixed environment; byte-identical builds;
  the cache (reused, `--no-cache` neither reads nor writes, every input of the key;
  a damaged entry, another build's validly signed entry with other metadata, a
  symbolic link, a hard link and a directory at the entry's name each refused with
  its exact message and code, nothing removed, `--no-cache` building past it; the
  swapped entry with the same metadata but other patches pinned as accepted, a
  known limit of D-133 B9); plain messages for refused archives, gzip data and
  patches and for an unreadable recipe directory or `package.toml`; the key file changed while the build is held (refused before signing,
  nothing written); hostile `$DESTDIR` contents planted while the build is
  held at its `build-run` checkpoint (hard link, FIFO, socket, set-group-ID,
  non-UTF-8 and control-character names, names with a terminal escape sequence
  shown escaped with no ESC or BEL byte on standard error (also in `payload/` and
  in `package.toml` keys), unreadable directory and file, `destdir`
  replaced by a link, 4,097 entries, 129 levels); removal of a 400-level tree with
  unreadable, read-only and non-UTF-8 directories; `--install` (also with
  `--profile`), recorded as built locally in the stored package; `spam package`
  and its refusals; an injected error and a kill at every checkpoint of a build with
  `--install` (the package and cache entry are absent or complete, no temporary
  file after an error, `spam check` passes, all or nothing installed); as root,
  that `build` and `package` are refused, and that `spam build` run as an ordinary
  user whose group, or a supplementary group, is 0 is refused before anything is
  read or written (the other cases need an ordinary user). Under Docker Desktop on macOS run it with `BUILD` on the container's own
  storage: the shared folder reports symbolic links as mode 0755, which makes the
  installed package fail `spam check`'s comparison (Linux symbolic links are always
  0777). Metadata with the `[local-build]` table over 65,536 bytes is refused
  before anything runs; exactly 65,536 bytes builds. 2,391 checks as an ordinary
  user (2026-12-16); the root-only cases are skipped as an ordinary user and run in
  the root CI job. Report in `build/reports/spam-build-*.txt`.
- `make run-test-spam-build` (part of `make run-tests`) boots `spam-build-selftest`
  as PID 1 (`scripts/make-spam-build-initramfs.py`: the real `spam`, slopsh,
  slopbox and `sandbox-probe` in `/bin`, three recipes in `/fixtures`), moves the
  root onto a tmpfs and runs `/bin/spam` as uid 1000 with its default state
  directory: a real build through the sandbox with a patch and an option, installed
  with `--install`; the script's probes show it could not write `/recipe`, `/bin` or
  `/`, read the signing key, connect or become uid 0 (the network: PID 1 brings
  the host's loopback up, where a connection to port 9 gets ECONNREFUSED; inside
  the same connection must get ENETUNREACH); the log holds no key; two
  `--no-cache` builds and two cache hits are byte-identical; refused: a set-user-ID
  file in `$DESTDIR`, a script past `--time-limit 2` (stopped before its 30 s sleep),
  `spam build` as root and a system with `max_user_namespaces` 0; no build directory
  is left. 32 checks since the PR #171 review (30 checks, 14 s under TCG on the
  Mac before it, 2026-12-12); deadline 60 s.

## Build dependencies from repositories (Stage 8 #11 part 4, D-139)

- `spam-unit` `recipe` cases add the cache key over build dependencies: a set of
  digests in any order gives one key; a changed, added, removed or one-bit-different
  digest changes it; no dependencies keeps D-133's key. Two expected keys were
  computed independently (Python's `hashlib` over the documented encoding)
  (5,677 checks with the merged repository stack).
- The `recipe` fuzz family also checks, for every accepted recipe, the cache key
  over a random set of up to 7 digests: shuffled gives the same key; one flipped
  bit, a dropped or an added digest gives another.
- `make spam-build-run` now also needs `spam-core-fixture` (it crafts one archive
  that `spam package` would refuse). Dependency packages are made with the real
  `spam package`, repositories with the real `key generate`, `repo create` and `repo
  publish`, and added with `repo add` (local directories, and the same repository
  behind the suite's loopback HTTP server). Checked: the declared dependency and its
  runtime dependency are shown from their store objects, kept in the package cache,
  read by the stand-in (`depcopy`), listed in the answer, and no profile is created;
  a cache hit fetches nothing; a newer dependency version rebuilds and the same set
  again is cached; a constraint picks its version; an installed version neither
  counts nor changes (the generation stays), and `verify`, `check`, `remove`,
  `autoremove` and `install` work with the build's store objects; HTTP repositories;
  the first repository listing a name wins; 62 shown, 63 refused; refused with
  nothing unpacked, nothing run and nothing written: no repository, a removed
  repository, an unknown name, invalid syntax and constraints, no matching version,
  a recipe naming itself, a dependency that needs the package being built (also
  when a repository lists that name, with or without a version requirement, and not
  looked up: a later repository with unknown names does not block it), a package
  listed only as pre-releases (a plain dependency refused with a message saying
  why; a constraint that allows it builds; `install NAME` installs it), two
  versions of one name, another architecture, an unavailable repository (also with
  a cache entry), a later repository with unknown names only for names it could
  list, an archive that differs from its signed entry, another validly signed
  archive of the same name, version and length in its place (only the signed
  SHA-256 tells it apart), a dependency with a file its owner cannot read (the
  install permission rules), a modified store object (the message names it and the
  package; after it is removed the next build unpacks it again; a name with an
  escape sequence planted there reaches no terminal); another package's `provides`
  never stands in for the package being built (`needsapp` requires `app` or
  `app@>=2.0`, `appfork` provides `app@2.0`: refused, naming `needsapp`), and a
  `provides` entry without a version cannot be packaged; a
  dangling link in a dependency is unpacked as a link and never followed (and a link
  above the package root cannot be packaged); the scope lock refuses a second build
  and an install while a build holds it, and is released afterwards; an injected
  error and a kill at every checkpoint of a build with dependencies from an HTTP
  repository (the package is absent or complete, every published store object is
  complete, then `check`, `list`, `verify`, `install`, `autoremove`, `check` and the
  same build pass and give the same package). 2,176 checks as uid 1000 and 11 as
  root, about 35 s in the emulated container; 2,272 as uid 1000 with part 3's
  review fixes merged and the maintainer's review of this part (2026-12-12; the
  root branch was not rerun). After the merge with `main` (branch
  `stage8-11-build`): dependencies from an `https://` repository added with `repo
  add --ca FILE` (a loopback TLS 1.3 server whose CA and certificate for 127.0.0.1
  the suite makes with `openssl`): built, handshakes seen, the dependency and its
  runtime dependency in the store and in the answer. The source tests now use
  a separate TLS server: explicit source CA, malformed or missing CA before
  connection, unrelated CA, downgrade and cross-port refusal, digest mismatch
  before the runner, same-origin redirect and packaged output. A local-only
  recipe refuses an unused CA.
- `make run-test-spam-build` publishes a signed `hello` recipe and binary
  inside QEMU. `build hello@1.0` must reproduce the local package byte for
  byte in the real sandbox. `install --build` changes an option visible
  in the active tree, then `install --binary` restores the published bytes
  for the same version. Both private build directories must be gone.
- `spam-build-run` checks named builds with a stand-in runner: source
  patches, cache reuse, damaged and missing recipes, build and runtime
  dependencies, locked profiles, binary dry runs, explicit HTTPS source
  CA and incompatible flags. A signed HTTP-only recipe built by name
  without `--ca` follows a same-origin redirect and rejects a different
  port before opening a TCP connection to it.
- `fetch-recipe`: `spam-build-run` checks HTTP and TLS repositories,
  exact bytes, one mirror request after primary shutdown or certificate
  refusal, and no request for an older recipe when the newest package
  has none. `spam-core-run` checks local tampering, symlinks, exclusive
  output creation, SIGXFSZ halfway through the write followed by a retry, mode 0600
  and withdrawal.
- `make spam-core-run` includes `paired_recipes` in the non-root publisher
  suite: separate publisher keys, a mixed pending release, tamper detection
  before cosigning, client discovery, binary installation and withdrawal.
  `repo clean` preserves recipes with truncated history, an invalid signature
  or a signature from a key authorized only for snapshots in this repository.
  With two published versions, withdrawing 1.0.0 removes only its two files
  and preserves both 2.0.0 archives byte for byte.
- `make spam-unit-run` covers `.slrecipe` signature, target binding, framing
  and local source checks. With two required targets signatures, `pending_recipes`
  checks that the second signer rejects changes to existing recipes on targets
  renewal, additions or drops on root renewal, and recipe withdrawals that
  disagree with binary withdrawals. Each corrected release must commit.
  `make spam-build-run` exercises `package --recipe`
  as an ordinary user, including reproducibility, declared inputs, an
  unreachable remote URL, a script symlink, accidental inclusion of the
  signing key and a changed local source.
- `make run-test-spam-build` adds the recipe `deps` and, as uid 1000 inside the VM,
  `spam package` of a dependency (`greeter`) and of its runtime dependency
  (`greetlib`), `key generate` (four roles), `repo create`, `repo publish`, `repo
  add` and `build --install` of a recipe that declares only `greeter`: the script
  read `/deps/greeter/share/greeter/data` and `/deps/greetlib/share/greetlib/data`,
  ran `/deps/greeter/bin/greet` with slopsh, saw exactly `greeter` and `greetlib` in
  `/deps`, and could not create, overwrite, chmod or unlink anything in
  `/deps/greeter`, create or overwrite anything in `/deps/greetlib`, create
  `/deps/planted` or read SPAM's repository list; both are unpacked in the store,
  absent from `spam list`, and `check` and `verify` pass. 60 checks in all, 15 s
  under TCG on the Mac (2026-12-12); 62 with part 3's network check merged (not
  booted locally).
- Stage 8 #9 part 1 (repository metadata library, D-091) adds to `spam-unit` named
  cases for every role document, envelopes and thresholds, each criterion 9 result,
  hash bootstrap, persisted partial progress followed by a replay (also after a
  reload), equal-version timestamps, fast-forward recovery on key removal only, root
  walks (expired intermediates, the 1,024-root bound), selection and the local
  transport (FIFO, hard link, symlink, bounds). `spam-fuzz` gains four 12,000-input
  repository families: role documents, serialised trusted states (including partial
  progress), a multi-update workflow oracle (generated root chains with key
  additions/removals and thresholds above 1, duplicate/corrupt/unknown signers,
  three releases with equal and lower versions, a failure injected after any step,
  replays and reloads, update times at every expiry and `issued` boundary; the oracle
  follows TUF's numbered client steps and must match the result and the exact
  persisted state after every call), a selection oracle of the owner's rules
  (which also asserts that no selection holds two entries of one version), a
  targets-architecture family (several entries per version, `any`, overlapping and
  disjoint sets, build-metadata twins, skipped entries; the reader must accept
  exactly what a pairwise reading of the rule allows);
  plus single-bit mutation of every byte of every signed role file, and of snapshot
  and targets again with the listings above re-signed.

  Runner limits (hang guards, derived from measurements on the documented local
  setup, arm64 Mac, test VM under QEMU TCG with other agents' VMs sharing Docker's
  CPUs, same VM job, 2026-12-06): `spam-fuzz 0x5a3 12000` took 992 s with these
  families and 538 s for the families before the review fixes (the new oracle signs
  and verifies far more per input; run directly under Rosetta it is the other way
  round, 95-106 s against 198 s, because the old families' cache dominated there),
  so `spam-fuzz-test.sh` allows 2,400 s
  (`SPAM_FUZZ_TIMEOUT` overrides); `spam-unit` took 98 s (71 s before, already above
  the former 60 s), so `spam-unit-test.sh` allows 300 s (`SPAM_UNIT_HOST_TIMEOUT`
  overrides). The repository fuzz families now keep no cache across scenarios:
  D-013's first-fit allocator (replaced by D-121) slowed down as long-lived blocks
  accumulated, and a cache over all scenarios made the run superlinear (2,000 inputs: 1,114 s before,
  19 s after, same results).
  Child references (PR #109 review, TUF 5.4.3.2/5.5.5) have named cases for an
  update interrupted after accepting a timestamp or a snapshot (child missing,
  unreadable, failing its hash, failing its signature threshold), the state saved
  and reloaded, then a replay naming the older snapshot or targets (refused); a
  newer reference (accepted); the same reference again (accepted, child fetched
  again); the same version naming another file (refused); an expired retained
  parent (still refuses); a root adding a timestamp key (still refuses) or removing
  it (recovery reset, accepted). The multi-update fuzz oracle models the rule from
  the specification over the scenario parameters, releases reuse files of any
  earlier release, and an interruption is injected after the timestamp or snapshot
  step in one update of three; that oracle failed the unfixed library at scenario
  1,314.
  The architecture rule (PR #109 re-review) has named cases for both orders of
  `any` against a concrete architecture, `any` twice, the first and third of three
  entries overlapping, `any` with others inside one entry, an architecture twice in
  one entry, build-metadata twins, disjoint variants that stay accepted, a skipped
  recipe twin, the writer and `repo_sign::sign` refusing, 256-entry documents and
  the check itself over 16,384 entries within 1,000 ms (18 ms under Rosetta; a
  correct but pairwise check took 9,055 ms). A whole 16,384-entry document is not
  parsed in the unit suite: D-013's allocator walked every heap block on each
  allocation, so building and parsing a targets document was quadratic in its
  entries (1,024 entries parsed in 8.5 s and 2,048 in 38 s under Rosetta), whatever
  the overlap check does. D-121 bounds every allocator call; the unit suite has not
  been extended to a whole document since (STATUS.md, *Known issues*).
- Stage 8 #9 part 2 (repository commands, D-114) adds to `spam-unit`
  `repo-config-cases`: the repository list format (valid, every field malformed,
  duplicates, 16/17 repositories, the 64 KiB bound, truncation, trailing data), every
  result code reading back to its error and malformed codes refused, repository URLs
  (http/https refused as not available yet, relative, dotted, control characters,
  the 4,095-byte bound), root digests, discovery over several repositories (first
  wins, architecture, `any`, installed packages satisfying a requirement, an
  unavailable repository that listed the name or whose names are unknown, one that
  did not list it, recipe-only names, optional dependencies, capabilities never
  looked up, invalid requirements, the 512-candidate bound) and the on-disk list,
  state and cache files (an injected failure before the commit, `.tmp-` removal by
  `check`, damaged or foreign-mode files, symlinks, a tampered or longer cached
  archive refused and left in place). `spam-fuzz` gains three 12,000-input families:
  repository lists (generated, mutated, truncated and edited; an accepted list must
  keep every invariant and re-encode to the same list), result codes (an accepted
  code must be canonical) and repository command lines (`--root-sha256` only with
  `repo add` and valid, a refused URL never accepted, no `--profile`/`--dry-run`).
  `spam-core` runs `scripts/tests/spam-repo-test.py` (repositories written by the
  test-only `spam-repo-fixture` from test seeds): every repository command's
  success, usage-error and failure cases; the user scope with `~/.local/bin` and a
  named profile; every acceptance criterion 9 case through the commands (tampered
  package, package signed by an unnamed key, tampered metadata with the accepted
  timestamp and snapshot persisted and a later replay refused, expired metadata at
  add, at update and at install without update, a wrong clock, an older snapshot,
  an unknown key, a key rotation, a revoked key, a root rotation without the old
  threshold), each with nothing installed or changed when it must fail; selection
  across repositories (first wins, architecture, `any`, an unavailable repository
  blocking only its names, unknown names blocking every name, recipes); removal
  with local providers, later claims and damaged state or list, and upgrade of a
  still-needed capability provider (D-197); error and
  self-SIGKILL at every checkpoint of `repo add` (6), `repo remove` (5), `repo
  update` (6) and install from a repository (24, with two `cache-written`), each
  followed by `check` (no `.tmp-` left) and a retry; and the scope lock held at a
  checkpoint (`SPAM_TEST_HOLD`) in both orders: install against `repo update`,
  `repo remove` and another install, `repo update` against install, update and
  remove, `repo remove` against install, and lockless `repo list`/`search` during a
  held update. `make run-test-spam-repo` (part of `run-tests`) boots a PID 1
  selftest: root writes a signed repository with `repo_sign`; uid 1000 with no root
  runs `repo add`, `update`, `search`, `info`, installs `hello@1` with its
  dependency by name, runs it through `~/.local/bin`, installs 2.0.0 beside it,
  switches, runs the other version through its alias, removes both and
  autoremoves, and the whole filesystem outside `/home/guest` (except the console
  device's timestamps) is unchanged; root then uses the same repository in the
  system scope (modes checked), uid 1000 runs the program through the system profile,
  reads `repo list`, `search` and `info` with `--system` and is refused `repo add`,
  `repo remove`, `repo update` and `install` there with `/var/lib/spam` unchanged.
  Review round 1 adds to `repo-config-cases` the claimed-name rule (an installed
  package or a later repository providing a name a repository lists), an installed
  version counted toward the bound, and missing, symlinked and hash-mismatched state
  files; and to `spam-core` `scripts/tests/spam-repo-rules-test.py`, every case
  through the real `spam` binary: the `provides` rule on seven routes (requested
  name, dependency, a provider in a later repository, in the same repository, an
  installed provider, a version constraint, a local `--with` archive unchanged);
  dependency-level selection (`dep_first_wins`, `dep_unavailable`); a package
  whose own metadata differs from its targets entry in each of nine fields; the
  cache (a different archive from the same publisher with identical metadata
  under the cached name refused and left, then a correct one used); damaged states
  (missing, symlinked, replaced by the repository's own older state, garbage) for
  `repo list`, `search`, install of an earlier and a later repository's name,
  `repo update`, `check` and `repo remove`, and `.tmp-` entries (a plain file
  removed and reported under "removed interrupted writes", a symlink and a
  directory reported and left); the 512-candidate bound at 513 entries, 512 plus
  an installed version and 511 plus one; control, format, bidirectional and
  separator characters in names, descriptions and errors, human and `--json`; the
  remove-then-add rollback (open question B, current behaviour pinned); and a
  format 3 database written by the previous release (`tests/spam/data/`) read by
  `list`, `info` and `check`, then upgraded to format 4 by an install from a
  repository. Each new rule has a mutant that the case kills (claimed rule off, an
  installed provider stopping the lookup, the bound ignoring installed versions,
  the state SHA-256 unchecked, controls-only escaping, no manifest comparison, the
  cache trusting any archive of the publisher, dependencies taken from the last
  repository, an unavailable repository skipped for dependencies). After PR #109's
  architecture rule, `arch_variants` installs `hello 1.0.0` published for three
  disjoint architectures with a dependency published for two, and checks that only
  the x86_64 archives are fetched and cached.
  Round 2 (PR #124, 2026-12-07) adds, each committed before its change and failing
  on the previous head: `version_discovery` (maintainer finding P2: an unavailable
  repository holding a dependency only of a version that cannot be chosen, for an
  exact version, a series, the newest pick and one level down, each with and
  without `--dry-run`, must not block; the chosen version's own dependency and an
  admitted dependency version still block; `info` unaffected); the owners'
  answers of 2026-12-07 through the CLI: `cache_rules` (another archive, a longer
  and a shorter file in the cache are deleted and fetched again, a dry run changes
  nothing, the repository's copy failing too is the ordinary refusal with the
  cached file gone, unsafe entries still refused and left), `readd` (remove keeps
  the state; a replayed older release is refused at the add; a newer one resumes;
  another root fingerprint starts fresh and keeps the retained state; a retained
  state that cannot be used fails `check` and makes the add start fresh with a
  note), `state_cleanup` (one state file after each successful update, two after
  a failed update that saved progress, a foreign symbolic link never removed, one
  kept after remove) and `owner_answers` (local archives never consult
  repositories, release preferred over pre-release, remove and add again after a
  damaged state). The repository matrices gain `repo add of a removed repository`
  (7 checkpoints) and `repo update` becomes 7 (`repo-state-removed`); after every
  injected error or kill and the retry, the state files are a superset of what the
  list names, and after one more successful update exactly those. Unit cases cover
  discovery from a chosen version (another version's dependency, one level down,
  a later admitting requirement, a cycle back to the requested name), list format
  2 (`retained`; format 1 still read; every collision refused), retained state
  loading, `remove_unnamed` and the cache's `Lookup`; the list fuzz family also
  generates retained states, colliding ones and format 1 files. Rounds 3 and 4
  (2026-12-11), each failing on the previous head: `exact_selection` and
  `version_first` (a malformed dependency or `provides` string in the entry of a
  version that is not chosen refuses nothing, for an exact version, a series and a
  bare NAME, with and without `--dry-run`; the chosen version's own malformed entry
  still refuses) and `forget` (`repo remove --forget` of a remembered and of a
  configured repository, a re-add after a restored old release, `not-found`, usage
  errors); the matrices gain `repo remove --forget of a removed repository` (6
  checkpoints), and the command-line fuzz family generates `--forget`. Mutants, each
  killed: discovery following every version; a stale cached file not deleted;
  never resuming; a retained state found by name alone; no cleanup; cleanup of
  named states; cleanup of foreign entries; a damaged state retained; cleanup after
  a failed update.
- Stage 8 #9 part 3 (repository publishing, D-116) adds to `spam-unit`
  `publish-cases` (with `publish-fixture.rs`, shared with `spam-fuzz`): the date
  format (known values both ways, 23 malformed forms, leap years, the year-9999
  bound), both key file formats (round trips, uppercase, missing LF, wrong header or
  length, raw bytes refused, public and private never mistaken for each other), the
  pending plan (round trips, 15 malformed forms), 9 valid and 37 invalid publisher
  command lines (each also through `cli::validate_arguments`), the release model
  (rotate-key's one-key change, renewals, threshold or two-role changes refused,
  shared keys, clashes including `any`), key files on disk (generate's modes and
  exclusive creation, an existing `FILE.pub`, group-readable, symbolic-link, short,
  public-as-private, inside a repository, inside a SPAM state directory, a directory
  others can write, the repository a command writes, and no key byte in any error),
  flows checked by the client workflow (create, publish two archives, duplicates,
  keys that sign nothing, a wrong fingerprint, timestamp renewal, an expiry in the
  past, a targets rotation followed by old and new clients, a root rotation that
  stays pending with the new key alone and completes with the old key, the first
  fingerprint after two rotations), thresholds met by holders who sign separately
  (1 of 2 reported, clients unaffected, other commands refused, snapshot only after
  targets is complete, a holder signing twice refused, the commit) and hostile
  directories (tampered targets, an unreferenced newer targets file, a forged next
  root, a symbolic link for `repository.json`, a pending targets file signed by no
  targets key). `spam-fuzz` gains four 12,000-input families (dates must read back
  canonically; accepted key files must be canonical and a public key never reads
  as private; accepted plans must re-encode and stay closed; accepted publisher
  command lines must keep every per-command rule) and a sequence oracle: COUNT/4
  publisher operations (publish of a new name or of an architecture variant of a
  published one, renewals of random roles, rotations of random roles; a variant the
  targets architecture rule forbids must be refused with the code an independent
  oracle predicts, before any checkpoint), six per freshly created repository, each with an injected failure at a
  random checkpoint in 60 % of the operations; after each, a client that keeps its
  trusted state across the sequence must accept the repository and see exactly the
  old or the new release (packages and root keys), `spam repo sign` with no options
  must finish the release or refuse with `usage`, and no `pending/` may remain. The
  quarter count keeps the run near its previous length: one operation costs about
  0.04 s under Rosetta (file I/O and up to a dozen signatures). The fuzz runner now
  runs the program in `BUILD/test/spam-fuzz`.
  `spam-core` runs `scripts/tests/spam-publish-test.py` through the real binary:
  `key generate` (modes, never replacing, relative paths, refusals in a fake
  repository, a fake state directory, a world-writable directory and through a
  symbolic link, usage errors); 17 usage errors and 6 operational refusals that
  change nothing; create, publish of a program and its dependency, a client that
  adds the repository by fingerprint, installs by name and runs the program
  (criterion 7's local half with no fixture writing metadata), duplicates,
  archives not signed by the given key, unsafe signing keys, an upgrade; holders
  signing separately (`incomplete` with "1 of 2", pending refusals, the status
  shown by `repo sign`, completion); acceptance criterion 9 built only with the
  commands and checked by the client commands: a tampered archive (`untrusted`), a
  tampered targets file (refused by a new client and by the publisher), expired
  metadata (a timestamp dated 3 s ahead, refused after 4 s, install `unavailable`,
  repaired by `repo sign`), an older `repository.json` (rollback), metadata signed by
  unknown keys (another repository's `repository.json`), a targets key rotation
  (root 2, clients follow, the old key signs nothing) and its revocation (targets
  signed with the removed key in a copy that still trusts it, copied in: refused),
  a root rotation that stays pending with the new key alone, whose half-signed root
  file put in place is refused (`root-rotation`), completed with the old key, and a
  client added with the first fingerprint walking to root 3; the repository lock
  held at `pending-written` and `timestamp-written` (`busy` even after replacing
  `.lock`, a client reads meanwhile); refusal of group/other writable repositories;
  error and self-SIGKILL at every checkpoint of `publish` (7),
  `sign` of three roles (6), `rotate-key` of the snapshot key (6) and `create` (7),
  each followed by a client update (old or new release accepted), `repo sign`
  (finishes or `usage`), no `pending/` left, the publish visible after a retry, and
  a further command that removes every leftover; and finally a search of every
  publisher command's output for each private key in hex and raw.
  `make run-test-spam-publish` (part of `run-tests`) boots a PID 1 selftest in which
  root prepares two homes and three signed archives and checks that even root
  cannot publish into another user's repository; uid 1000 generates keys,
  creates a repository in its home, publishes a program and its dependency, rotates
  the targets key and publishes a second version; uid 1001 adds the repository by
  fingerprint, installs, runs the program, updates through the rotation and upgrades;
  then expired metadata, an older `repository.json`, a tampered targets file, a
  tampered archive and unknown keys are each refused, and nothing outside the homes
  and /srv changes (46 checks). Its deadline is 120 s by D-081's rule (slowest Mac TCG
  run 23 s, see the deadline list). Eleven single-change mutants
  aimed at the security properties are each caught by named cases (STATUS.md).
  Review round 2 (D-116) adds: `tampered_plans` (a pending timestamp, snapshot and
  targets rotation whose plan is cut to root alone with its other files removed:
  refused by the plan-shape check, no root 2, a fresh client still adds and an
  existing client still updates), `pending_changes` (`repository.json` replaced under
  a pending release; a pending targets file that expires before the last holder
  signs: refused with code `expired` naming targets, nothing in place),
  `lost_keys` (for timestamp, snapshot and targets: no root key refused with
  nothing written; with the root and new keys root 2 commits; an existing client
  updates across it, a fresh client adds the repository, and metadata signed later
  with the lost key is refused by both), `answered` (the owners' answers kept as
  built: one key per role, giving up a release by removing `pending/`, versions +1,
  and the seed container's fixed capacity) and each of the six group/other bits on
  a private key file. The sequence oracle adds lost-key rotations (root without its
  old key must stay pending), edits of a pending release left by an interruption
  just after `pending-written` (plan roles, base, a removed file, a flipped byte;
  `repo sign` must commit an acceptable release, refuse, or keep waiting) and a
  fresh client after every step. The host publisher test `recipe_preservation`
  verifies that `repo sign` refuses signed unpaired additions, replacements and removals
  of recipe references without changing the repository. A fresh client reads the
  recipe and installs the binary after each refusal and after a normal renewal.
  The host suite adds a failed `key generate` under
  a zero file-size limit (no file left, retry works), a targets key replaced
  without the lost key through the CLI (install afterwards, a fresh client, a
  release signed in a copy with the lost key refused) and `--signing-key` from
  `/dev/stdin` or `-` refused.
  Review round 3 adds two interaction cases. `lost_key_references` (spam-unit, for
  timestamp, snapshot and targets): before a lost-key rotation one client is
  interrupted after accepting the new timestamp and another after the new snapshot;
  the rotation stops at `timestamp-written` (new `repository.json`, no root 2); in
  that moment the existing, both interrupted and a fresh client are refused with a
  signature error of the rotated role (never a rollback) and persist what they
  accepted; after `repo sign` finishes, each continues from its persisted state to
  root 2 with both releases, and its version floors are reset exactly when a
  timestamp or snapshot key was removed. `retained` (host suite): a client removes
  the repository and adds it again, resuming its retained state, across a release,
  a targets key rotation and a lost timestamp key rotation (each `resumed`, no
  warning, update ok, the new package seen); the resumed state refuses an older
  `repository.json` (rollback); during a lost snapshot key rotation held at
  `timestamp-written` the update and the re-add are refused cleanly, and once the
  rotation finishes the retained state resumes at root 4.
  Review round 4 adds `expired_after_publication` (spam-unit: lost-key rotations of
  timestamp, snapshot and targets stopped at `pending-written`, `timestamp-written`
  and `root-written`, plus one seamless rotation, then expired and resumed: the
  untouched release is still given up; a published one is put in place, clients see
  an expired repository, and after the renewal an existing and a fresh client are
  accepted), `expired_resume` (host suite: the same stopped at `timestamp-written` by
  an error and by SIGKILL) and `exhausted_versions` (spam-unit: targets, snapshot or
  timestamp at version 2^64−1; renewals that do not advance it work, the others and
  `publish` fail `invalid` with nothing changed). Its follow-up adds stops at
  `targets-written` and `snapshot-written` (the message names the versioned files;
  removing them with `pending/` makes the rotation work again), a root rotation
  stopped at `root-written` (put in place, renewed, a fresh client accepted) and
  `expired_base_renewal` (running exactly the suggested renewal commits).
- Stage 8 #9 part 4 (removing packages from a repository, D-130) adds to `spam-unit`
  `unpublish-cases`: the targets `removed` member (absent when there is no record,
  read back unchanged, precedence lookups, an empty array, unknown fields, empty or
  control-character reasons, overlapping records and a package entry beside its own
  record refused), the removal model (`split_kept`, one version on every
  architecture, every version, operands covered by another, unknown names and
  earlier removals, the dependents rule through runtime, build, optional and
  provided requirements, `--ignore-dependents`), 5 valid and 19 invalid unpublish
  command lines and 7 invalid `repo clean` lines (each also through
  `cli::validate_arguments`, the 64-operand bound), flows checked by the client
  workflow (one version removed, the archive kept, a fresh client reading the
  record, republishing refused as the same archive, a build-metadata twin and
  another architecture, dependents refused and overridden, records accumulating,
  removing again refused with the earlier reason), the threshold-2 waiting flow, an
  interruption at each of five checkpoints finished by `repo sign`, six forged
  pending targets files signed by one real targets key (an entry dropped without a
  record, a record for an entry never there, a record that does not match, a
  removal and an addition together, an earlier record dropped, an earlier record's
  reason changed; each refused `repository`, clients unaffected), records kept by
  a later publish and a targets renewal, and `repo clean` (nothing to delete, the
  removed archive deleted, a directory in its place left alone, a second run
  deleting nothing, a wrong fingerprint, refused while pending). `spam-fuzz`: the repository family
  adds a `removed` member to 40 % of generated targets documents (with invalid
  reasons sometimes) under an independent oracle (nonempty, the architecture rule
  among records, no equal-precedence package entry), and the publisher sequence
  oracle adds unpublish operations (a removed version must then be refused
  `exists`, a second removal `not-found`). `spam-core` runs
  `scripts/tests/spam-unpublish-test.py` after the publishing suite: 10 usage
  errors that change nothing; a client that installed the package before the
  removal; the JSON record and the kept archive; a reason with U+202E escaped in
  human output; `update`'s `disappeared` exactly once; `search` empty and `install`
  `not-found` for a fresh client; `check`'s `unpublished` and warning (plain output
  escaped); `info`'s `removal` and the not-found message naming the removal;
  republishing refused three ways; the dependents rule and `--ignore-dependents`;
  `repo clean` through the binary (usage, wrong fingerprint, the four removed
  archives deleted and a current one kept, a second run, clients unaffected, refused
  while pending); `repo remove --forget` and `repo add` of the repository (no
  `disappeared` warning invented from the forgotten state, `check` reporting the
  removals from the fresh one); install by name against removed versions (exact
  versions and series that only removed versions match are `not-found` without the
  reason, a series and a bare name choose the remaining version); a two-key
  targets removal finished by `repo sign`; error and
  self-SIGKILL at each of the six unpublish checkpoints followed by a client update,
  `repo sign` and a check that no `pending/` remains; and the private-key search
  over every output. Eight single-change mutants aimed at the new rules are each
  caught by named cases (STATUS.md).
  Review round of PR #166 (2026-12-12) adds: `cosigning` (spam-unit: a holder's
  pending removal completed by a co-signer, a removal planted in a pending targets
  renewal, an entry added to one; the co-signer's report, also of `repo sign`
  without keys, names each with its reason), `root_plans` (a renewal with root and
  a targets key rotation, each turned into a removal and into an addition by one
  targets holder: refused `repository`, clients unaffected; the honest forms
  commit), `selection` (removal records keep the name from a later repository,
  also records on another architecture; remaining versions still chosen; an
  unavailable repository's records do not block, open question 3),
  `clean_choice` (an archive a skipped entry mentions, or a current entry has, is
  kept), a pending record differing only in architecture, the dependents rule
  for a provider whose relation lists do not parse, and the 4,095-byte reason
  bound. The selection fuzz oracle follows the new rule (its targets already carry
  removal records). The host suite adds: the co-signer's JSON and human output
  for an honest removal and for the reviewer's swapped renewal file (identical
  plans), the reviewer's two-repository case (install by bare name, exact
  version, series and as a dependency, info and search, all naming the first
  repository's reason; another repository's reasons not shown), an installed
  version left only for another architecture by fixture-made metadata (reported
  with no reason), and error and self-SIGKILL at both checkpoints of `repo clean`.
- Stage 8 #10 part 2 (D-118, HTTP repositories in the commands). `spam-unit`
  (`http-repo-cases`): repository URL rules (stored forms, 33 refusals, the 4,095-byte
  bound), `https://` accepted (D-120; the command line requires `--ca`), publisher
  directories still local-only, mirror rules (order, normalisation, local and
  `https://` mirrors refused, duplicates, 8 and 9), list format 1 unchanged for
  local-only lists and format 2 with `mirrors` and the reserved `"ca":null` (16
  refused edits, a CA file refused by name, the 64 KiB bound), every network result
  code reading back, the classification of failed downloads (404/410 on any server is
  "missing", the last attempt otherwise) and their messages naming every server,
  archive sources (a relative path below the URL then each mirror in order, a local
  relative path, full `http://` and `https://` URLs unsupported in HTTP and local
  repositories with no request from a local one, and a path that is no URL path
  unsupported over HTTP), the progress renderer against exact
  bytes (cut to the width less one column, escaped names, a one-column terminal), an
  unreachable server, and signature-before-parse (a badly signed, malformed
  `repository.json` is a signature error). The existing `repo-config-cases` changed in
  two checks that encoded the old refusal: `http://` is now accepted, and "format 2 is
  refused" became "format 3 is refused"; their error lists gained the network codes.
  `spam-fuzz` adds a COUNT/24-scenario family: a forked child serves a repository on
  127.0.0.1 with a scripted behaviour per file (the file, chunked, close-delimited,
  404/410/403/500, truncated, a shorter close-delimited body, a flipped byte, extra
  bytes, a redirect, a loop, `https://`, garbage, no answer, a huge length); a
  bootstrap or update through the real HTTP transport must give the same trusted
  state and result (a transfer failure may differ only in detail) as the in-memory
  local transport given exactly the bytes each behaviour delivers. The list and
  command-line families now generate `http://` URLs, mirrors, format 2 and
  `--mirror`. `make spam-http-repo-run` (part of `make check`) runs
  `scripts/tests/spam-http-repo-test.py`: the real `spam` (and the test-only
  `spam-fault` for short time limits, `SPAM_TEST_HTTP_LIMITS`) against
  `RepoServer` in `tests/spam/httpfixture.py`, a standard-library server on
  127.0.0.1 that serves repository directories and misbehaves on request. Cases:
  add/list/search/info/install/run/two versions/use/remove over HTTP with the TUF
  request order checked; read-only commands and a cached install send no request,
  then work with the server stopped; download failures name the server; the user
  scope through HOME; progress on a pseudo-terminal of 40 columns (lines cut, both
  archives shown) and none on a pipe or with `--json` (standard output identical);
  ten misbehaving answers to `repository.json` (500, 404, 403, a loop, `https://`,
  truncation, a reset, a long `Content-Length`, gzip, an endless body cut within
  15 s), 5 redirects followed and 6 refused, close-delimited/chunked/short
  snapshot answers, a drip and a silent server under 1.5/4 s limits, seven
  misbehaving archive answers with nothing changed anywhere in the test directory,
  an archive signed by a key the metadata does not name kept out of an existing
  cache; mirrors (a dead primary, a wrong archive and a wrong targets file on one
  mirror, resume with `Range` on the next, a wrong range, an ignored range, every
  mirror wrong); stale mirrors (never used after a fresh one, a rollback when first,
  a freeze until expiry); 10 archives with at most 5 and more than 1 at once, one
  failure failing all; selection across an HTTP and a local repository in both
  orders; Stage 8 #9's criterion 9, selection and architecture-variant cases with
  every repository given by URL; error and SIGKILL at each of the 28 checkpoints of
  an install over HTTP (`download-started`/`download-finished` twice each). The
  existing `spam-repo-test.py` changed in one place: its usage case no longer expects
  `http://` to be refused (it would now contact the host); `https://` still is.
  `make run-test-spam-http` (part of `run-tests`) is criterion 7's HTTP half:
  `scripts/tests/spam-http-qemu-test.py` makes a repository with the publisher
  commands, serves it on 127.0.0.1 and boots a PID 1 selftest that loads the virtio
  network modules, configures eth0 with slopnet and reaches the server as 10.0.2.2
  over QEMU user networking (as `run-test-slopnet` does: a listener on loopback for
  the duration of the run, no internet); an ordinary user adds the repository by URL
  and fingerprint, updates, installs a program with its dependency, runs it, installs
  a second version, switches, removes both, with nothing outside the home changed;
  with eth0 down repo list, search, info, check and an install from the cache work
  and a download fails; then root uses the system scope (39 checks). Its deadline,
  60 s, is D-081's minimum: the Mac under TCG took 11 s (2026-12-07). Twelve
  single-change mutants aimed at the security properties are each caught by a named
  test (STATUS.md).
- Stage 8 #13 part 5 (D-119, HTTPS in the download library). `make spam-https-run`
  (part of `make check`; loopback only, no root):
  - `spam-https-test unit` and `spam-https-test-ubsan unit` (42 checks each):
    `spam::transport::TlsStream` over a fake socket against the scripted TLS 1.3
    server of `tests/spam/https-server.rs` (built only from the sloptls test server's
    independent `sloptls/testing/tls-proto.rs` and the Ed25519 chain of `tls-certs.rs`; the client is
    the production `Client` with kernel randomness). The reference exchange, ALPN
    confirmed, a server without ALPN refused in the handshake with
    no_application_protocol and no request sent (D-117 T-3 as answered on 2026-12-11;
    until then this case expected the server to be used), 1-byte reads of many small records with empty records and
    tickets (decrypted data waits in the client; the transport's own buffer is not
    used, since each 8 KiB `recv` is taken whole); 20 socket behaviours (recv and send limits of 1 to 4,096
    bytes, four would-block masks) each giving exactly the reference; would-block at
    each single call in turn (all identical to the reference); EPIPE at each of 12
    send calls (`Io(32)`, no stall); the end of the stream after every byte count of
    the server's output, with close_notify and without it: inside the handshake
    `Truncated` and nothing delivered, otherwise exactly the response bytes of the
    records complete before the cut, then `Truncated` (or the clean end); no request
    before the handshake for a server that stops before ServerHello, after it, or
    before Finished, and `user_canceled` then close_notify when such a stream is
    dropped; a wrong host name and an unknown CA refused with nothing sent after;
    close_notify when a connected stream is dropped; back-pressure (fix round 1):
    one 64 KiB `recv` of several full records while nothing is read makes the
    client refuse bytes, a second `fill` must not receive (the server's count of sent
    bytes is unchanged although more is queued), and the 150,000-byte response
    arrives whole and in order, then close_notify. `download::run`'s 16 KiB `recv`
    never makes the client refuse bytes (D-119 says why).
  - `spam-https-test fuzz` (400 cases, seed 0x5119) and its UBSan twin (100 cases,
    seed 0x5120): the real `spam::http::Transfer` over a TCP connection on
    127.0.0.1 to the scripted server in the same process. Each case draws the body
    (0 to 66,000 bytes), the framing (`Content-Length`, chunked with random chunk
    sizes and trailers, close-delimited), the record sizes (1 byte to 2^14), empty
    records, tickets, ALPN, suite, how the flight is split, the TCP write sizes, the
    `recv` buffer of each step (2 to 65,536 bytes), the order of server and client
    steps, false readiness reports, and time jumps to the next deadline when nothing
    can happen (after waiting 3 × 20 ms for bytes in flight). Half the cases are
    valid with every ending the owners accept (close_notify with and without the TCP
    close, a TCP close without close_notify after a complete response, a server that
    keeps the connection open): each must give exactly the body and success. The
    other half are hostile, each with its exact expected error and sink: a
    close-delimited body cut without close_notify (`tls-truncated`, body kept) or left
    open (`idle-timeout`), a response cut and closed without (`tls-truncated`) or with
    close_notify (`protocol:Truncated`/`NoResponse`), a damaged record after the
    response or inside it (`BadRecordMac`, nothing kept), a fatal alert after it,
    70 empty records, 17 tickets, a server that stops before ServerHello, after it or
    before Finished (`tls-handshake-timeout`, no request seen), no response
    (`idle-timeout`), the wrong host name (`HostNameMismatch`), a server without ALPN
    (`tls:Fatal(NoApplicationProtocol)`, no request seen; since 2026-12-11 the valid
    cases always confirm ALPN, before 30% of all cases had no ALPN and were expected to
    succeed). Every case: no
    application data before the client's Finished, no non-TLS byte from the client,
    the request seen exactly when the handshake completed, no hang (a step budget).
    Seeds 1 to 6 and 0xdead with 600 cases each passed locally. The cases depend
    on the seed and also on socket timing (the driver's random choices follow
    readiness), so two runs with one seed need not draw the same mix. Before them,
    three fixed cases (fix round 1): the server sends its whole response, in one
    write, with its handshake flight before the request arrives, and keeps the
    connection open (`Content-Length` with close_notify, chunked without it,
    close-delimited with it): each must succeed, which needs the read right after
    the request is sent. Then two deterministic seam cases: readiness at the connect
    limit (fix round 2) and, since fix round 3, a server that answers the client's
    Finished with a fatal alert (internal_error) and a reset (SO_LINGER 0) before the
    transfer's next step writes the request; once the reset has arrived that write
    fails, and the result must be `tls:PeerAlert(80)` (answer 145.b).
  - `scripts/tests/spam-https-test.py` drives `spam-http-test --ca FILE` (266
    checks). Certificates are made with the `openssl` command (a P-256 CA in the
    anchor file, an unrelated CA, leaves for mirror.test, second.test, wrong.test and
    the IP 127.0.0.1, an expired leaf, a chain whose intermediate is signed with
    SHA-1, a 1,024-bit RSA leaf). Against `openssl s_server -HTTP` (TLS 1.3): a plain
    download, a 20 MiB + 12,345-byte body with size and SHA-256 checked, a server
    without ALPN (refused: `tls:Fatal(NoApplicationProtocol):handshake`, "did not
    agree to http/1.1 (ALPN)", next mirror used; used until 2026-12-11), a TLS 1.2-only server (`tls:PeerAlert(70)`, "does not
    support TLS 1.3", next mirror used), and each certificate failure (wrong name,
    unknown CA, expired, SHA-1, small RSA key, a bad signature: the stated error and
    message for the first mirror, and since the owners' answer of 2026-12-07 the file
    from the second mirror). Against the plain suite's
    fixture behind Python's `ssl` (TLS 1.3 only; paths under `/nonotify/` end without
    close_notify): the exact request bytes, a host name in capitals, a trailing dot
    refused; every end of a response (`Content-Length` and chunked with and without
    close_notify: success; one byte short with a TCP close: `tls-truncated`, with
    close_notify: `protocol:Truncated`; a chunked body cut; close-delimited with
    close_notify: success, without: `tls-truncated` with the body kept and resumed by
    the next mirror through a 416); a server that keeps the connection open after a
    complete response (done after the idle limit of 1 s, not 5 s; with an idle limit
    of 10 s, after the 2 s cap: 2.06 s measured); resume after a cut
    with and without close_notify (`Range` checked); 10 downloads 5 at a time (the
    server's peak is 5; at most 5 sockets); redirects http → https (followed and
    verified; refused without a CA file), https → https to another name (its
    certificate is checked; the old name's certificate is refused), https → http
    (`https-downgrade`, next mirror used, nothing fetched over http), and on the
    second hop of https → https → http and http → https → http (refused; the final
    http server sees no connection); 5 redirects whose first goes from http to https
    succeed and a 6th is `too-many-redirects`; a loop after http → https is
    `redirect-loop`; `https://` without a CA file, as the mirror and as a redirect
    target, refused with no connection to the target, and a mixed mirror list
    refused before any connection; an IP
    literal with an iPAddress certificate (accepted) and with a DNS one (refused);
    stalls after the handshake and in the body (idle limit) and a server that keeps
    the socket readable (total limit). Against a raw TLS server on `ssl.MemoryBIO`
    that controls every TCP write: response, close_notify and the TCP end in one
    write (`Content-Length` and close-delimited: success), the same with the
    connection left open and unread (success at once, 0.03 s measured, idle limit
    10 s: the close_notify already received ends it), a damaged record after a
    complete response (`BadRecordMac`, nothing kept), silence after the ClientHello
    and a handshake kept alive by change_cipher_spec records every 100 ms (both end
    at the connect limit). Every stall also checks that the client's CPU time stays
    under a third of the time it waited (measured: 0.01 s over 1 to 2 s).
  - Mutants (single changes in a scratch copy, 2026-12-07; each run against
    `spam-unit`, `spam-https-test unit`, 200 fuzz cases and the loopback suite; all
    13 caught): the request written raw while the handshake runs (transport "no request
    before the handshake", 3 checks, the server sees non-TLS bytes); the TLS name kept
    from the previous URL after a redirect (loopback "redirect https -> https to another
    name" and "the new name must match"); a plaintext fallback after a failed handshake
    (transport "host name: handshake refused", fuzz WrongHost, loopback "TLS 1.2-only
    server"); unauthenticated bytes handed on after a TLS failure (fuzz TooManyEmpty
    gives `protocol:BadLineEnding`); `receive_eof` not called (transport end-of-stream
    cases, fuzz CutThenClose, loopback "end: …" truncation cases); a close-delimited
    body accepted without close_notify (`judge_tls_end` table, fuzz, loopback end and
    resume cases); an https → http redirect followed (loopback "redirect https ->
    http", 2 checks); trust anchors optional (loopback "https without trust anchors"
    and "redirect http -> https without trust anchors"); POLLOUT always wanted, a busy
    loop (loopback "no busy loop": CPU 5.0 s over 5.0 s, and the stall limits; fuzz
    total-timeout); a refused certificate trying the next mirror (loopback certificate
    cases "job stopped", "nothing written"); the handshake not bounded by the connect
    limit (loopback change_cipher_spec case: 8.1 s); the closing wait unbounded
    (loopback "server keeps the connection open": 5.02 s); an authentication failure
    after a complete response accepted (fuzz GarbageAfter, loopback damaged record).
  - Fix round 2 (the maintainer's P2 findings and the owners' answers of
    2026-12-07), each test committed before its fix (`82d69a5`) and failing on
    `75fc1d5`: the seam harness reports readiness at the connect limit during the
    handshake and expects `tls-handshake-timeout` (before: `Ok`; deterministic); the
    loopback CCS flood keeps the handshake's socket readable and must end within 0.5 s
    of a 1.5 s connect limit (before: 2.26 s, now 1.51 s; not deterministic alone,
    since the timer path also runs whenever the socket is momentarily empty); a fake
    socket whose send fails after the ClientHello must give the certificate failure,
    not `Io(32)` (unit, wrong name and unknown CA); a raw server that sends its
    certificate and resets at once, for expired, wrong name, unknown issuer and bad
    signature, must give `tls-certificate:KIND` (before: `io:104`), then the second
    mirror, with one connection to the refused server; the owners' answer: a refused
    certificate on the first mirror, on a redirect target, and on every mirror (each
    mirror's own failure listed), with one connection to the refused server; PR
    #111's 64-bit edge cases (`Content-Range` at 2^64−1, `Content-Length:
    18446744073709551615`, maximal chunk sizes) and two jobs writing one file, over
    TLS. `spam-unit`: a refused certificate is no longer final.
  - Fix round 3 (2026-12-11: the owners' answers 138.a and 145.b and the maintainer's
    P2 of 2026-12-07 on `d2617c3`), tests committed before each change:
    - ALPN (commit `7ae139d`, after the merge of `stage8-13d-tls13` brought the
      refusal): the expectations changed in the transport unit case, the fuzz (new
      hostile kind `NoAlpn`) and the s_server case. With the old expectations on the
      merged code: unit FAIL "transport: a server without ALPN is used None" (1 of 41),
      fuzz FAIL on its first fixed case (`tls:Fatal(NoApplicationProtocol)`), loopback
      FAIL "s_server without ALPN: used for HTTP/1.1" (1 of 246); with the new ones:
      42, PASS, 247.
    - Refused authorities (commit `0505541`, failing on `7ae139d`): four loopback
      cases with a server whose certificate has expired, each with two good mirrors:
      two mirrors on that server at different paths; two mirrors that redirect to it;
      a mirror on it, then a mirror that redirects back to the same URL; a mirror that
      redirects to it, then a mirror on it. Each must contact it once (before: twice,
      FAIL 4 of 266), fail the first two mirrors with `tls-certificate:Expired` and
      use the third. A fifth case pins answer 144.a: two files of one run each
      contact it once (passed before and after).
    - Alert before a reset while sending (commit `a2a4d55`): the seam case above.
      Before: `Err("io")` in 3 of 3 runs; after: PASS. Also run with seeds 0x77,
      0xdead and 0x1234 (400 cases each): PASS.
  - Mutants of fix round 1 (the independent review's survivors, rebuilt from its
    descriptions in a scratch copy; all 8 now caught): the downgrade refused only on
    the first hop (loopback "redirect https -> https -> http" and "http -> https ->
    http": refused on the second hop, the http server saw no connection); the visited
    list cleared when the scheme changes (loopback "6 redirects, the first from http to
    https: too-many-redirects"); the anchors check only after the connect (loopback
    "redirect http -> https without trust anchors: the target saw no connection");
    the closing cap replaced by the idle limit (loopback "the closing wait is capped
    at 2 s with idle 10 s": 5.02 s); no read of what the client holds when the
    response completes (loopback "data and close_notify in one write, connection left
    open": 2.02 s); pending bytes never given back (unit "back-pressure: every byte in
    order", fuzz fixed case "early response, close-delimited"); `fill` receiving
    while refused bytes wait (unit "back-pressure: no recv while refused bytes
    wait"); no read right after the request (fuzz fixed case "early response,
    Content-Length").
  - No QEMU suite in this part, like the HTTP library of D-092 (its QEMU end-to-end
    test belongs to the integration): the library has no command a booted image could
    run, and the host suites run the same static binaries a VM would. The HTTPS system
    test (ROADMAP criterion 11, a server on the test host with a test CA) comes with
    the `spam repo` commands in part 6 (D-120).
- Stage 8 #10 part 2, review of PR #129 and the owners' answers of 2026-12-07
  (D-118). The download library suite (`make spam-http-run`) changed in five checks
  of PR #111 that encoded the old resume rules, each now pinning D-118's rule: a cut
  file with a known SHA-256 still continues with `Range` on the next mirror, an
  unpinned one starts there from zero (and a cut on the last mirror keeps that
  mirror's own bytes); a continued file that does not match makes that same mirror
  fetch it again from zero (the wrong-prefix case now succeeds on the second
  mirror, the 416 case on the first), only once (`wrong-range` fixture kind), and a
  200 answer to `Range` is not retried. New: `--stop-after-failure` (one and two at
  a time: no job starts after a failure, the running one finishes, queued sinks
  untouched; a control without the option) and `--job-limit` (a stalled then a
  dripping mirror, each within its own limits, end in `job-timeout` at the job's
  1.5 s, the third mirror never asked); `0x7f.1`, `2130706433` and
  `127.000.000.001` are looked up in DNS (the silent nameserver receives the query)
  and nothing connects to 127.0.0.1. `spam-unit` adds the URL forms (escaped
  unreserved characters and dot segments refused, `%2f` kept upper-cased, RFC 5952
  IPv6, IPv4-mapped and zone ids refused, number-like names kept as names), the
  next-server table (15 classes), the per-file limit's arithmetic and the
  test-only concurrency's clamp; two checks that encoded refused rules changed
  (archives at a full URL are now refused in both kinds of repository; a download
  never started is `ECANCELED`). `spam-fuzz`'s HTTP transport family now runs
  COUNT/16 scenarios (750 by default; the count, how many had 2 to 4 servers and
  how many were accepted are printed) on 1 to 4 forked servers, each with its own
  release (stale, fresh, rotated) and its own behaviour per file (adding junk then
  a closed connection, silence at most once per scenario under 1.5 s limits, and
  empty servers), honest answers honouring `Range`, through `repo_cli::update_over`
  and the pinned bootstrap, against an in-memory model that states the rules
  separately (which server's copy each file comes from, how failures are classed,
  which failures start a pass on the next server). The host suite adds
  `scripts/tests/spam-http-repo-servers.py` (loaded by `spam-http-repo-test.py`):
  a junk prefix and two honest releases of `repository.json` with a cut, and a junk
  archive prefix continued by the last server; no download after a failed archive
  for 1, 2 and 5 at a time with the failing archive first, in the middle and last
  (requests counted exactly by the server, duration bounded; the test-only
  `SPAM_TEST_CONCURRENCY`); 2 × 70 MiB of signed lengths refused before any
  request; no stale 404 detail, the 1,024-version probe bound, each server's own
  reason; each next-server row (rollback, expired, signature, malformed: next
  server; transport, missing, binding: the update ends) and a rotation with a stale
  mirror; the next root (main URL's 404 final, 503 asks the mirror) and the freeze
  bound (503 + 404, 503 + 503, expiry); the pinned root on a later server, after an
  endless body, and on none; the per-file limit (three servers dripping within every
  per-attempt limit, with redirects, end at 11 s); full archive URLs (`location`;
  no request from a local repository); `repo set-mirrors` (validation, state kept,
  error and SIGKILL at its 5 checkpoints); and the "as built" answers by name
  (`lock`, `redirects-not-remembered`, `dry-run-downloads`, `proxies-ignored`,
  `sequential-update`, `redirect-to-private`, `no-metadata-progress`). For #216
  the loopback redirect is refused until configured. The HTTP repository suite
  checks metadata and archive refusals without a request to the other port,
  a root probe redirected to a mirror and a second hop refused with fallback.
  The HTTPS suite checks that a trusted certificate cannot authorize an
  unconfigured server, then accepts it as a mirror and still refuses downgrades.
  An HTTP primary redirecting to an unconfigured HTTPS server must fetch the
  timestamp from a configured mirror with zero connections to the HTTPS server.
  A multi-hop downgrade still refuses HTTP and permits another attempt over
  configured HTTPS, including when both attempts refuse a downgrade. The
  existing host-suite cases changed where they encoded answered questions (the
  mirrors are not asked for the next root; a stale first mirror now moves on; at
  most 10 archive requests after a failure); the timestamp misbehaviour cases also
  assert the trusted versions. The libc test of `memfd_create` deliberately has no
  container skip: Docker's default seccomp profile allows the call, and a failure
  there would be a real signal (the project's rule: skip only on positive
  detection). After merging #126 with #124's round 2 (2026-12-07): `spam-unit`'s
  list cases check format 2 (#124's `retained`) for local-only lists and format 3
  for lists with an HTTP repository (retained states kept, without mirrors), format
  1 and 2 with an `http://` URL refused, format 3 without one refused, format 4
  unknown; the host suite checks that `repo set-mirrors` keeps `retained` and works
  without touching a state that does not load, that a repository removed and added
  again resumes its state and takes only the newly given mirrors (this test found a
  merge bug: `repo add`'s pre-write size check still counted the retained entry,
  so every resumed add failed as "damaged"; fixed in the merge), and that a stale
  cached archive is left by a dry run and deleted and fetched again over HTTP by an
  install (a 503 then fails it with nothing installed). The per-file limit's
  host-suite test (`root_limits`) also drives the root files asked of one server
  at a time and a timestamp fetched again in each pass: limits 1/1/6 s, so 10 s
  over 3 servers; a root file dripped and cut after 5.5 s on each server (at
  `repo add` and for the next root), and three servers each delivering a stale
  timestamp in 4.5 s (the `dripall` fixture kind); each must end within 12.5 s.
- Stage 8 #13 part 6 (D-120): `https://` repositories in the commands. What
  terminates TLS on the server side is Python's `ssl` module (OpenSSL) on the test
  host, in front of `tests/spam/httpfixture.py`'s `RepoServer` (`tls=` an
  `ssl.SSLContext`, replaceable while it runs; `accepted`, `handshakes`, `refused` and
  `plaintext` count connections); the client side is always sloptls inside the real
  `spam`. Test certificates are made with the `openssl` command at test time.
  - `spam-unit` (`tests/spam/https-repo-cases.rs`): `https://` URL and mirror rules
    (mixed schemes refused; hosts TLS cannot check a certificate for, such as
    `1.2.3.4.5`, `127.000.000.001`, `0x7f.0.0.1`, `example.123`, refused as URL, as
    mirror and in a stored list, naming the host, while `http://` keeps them), the list's `ca` field (exact shape, only on `https://`
    entries, unique files; format 2 only since D-118's answer 175.b: a list with `ca`
    values in format 3 is refused as unsupported and an `https://` URL in #124's old
    format 2 shape is refused), every `net-tls-*`
    code reads back with its own words, how each library TLS error is classified
    (an expired CA of the CA file apart from an expired server certificate; a refused
    certificate is a mirror failure), full archive URLs refused in every repository,
    `HttpRepository`/`RepoTransport::open` require CA certificates exactly for
    `https://`, and the CA file's error text with its line. `precedence` (owners'
    answer 187.a): `classify` and `combine` over a refused certificate and each other
    network failure in both orders give the refusal; a 404 or 410, a wrong file, a
    file over its bound and a local failure as the last attempt keep their class; of
    two refusals the later one; `combine` joins the messages with "; ".
  - `spam-fuzz`'s repository-list family generates entries with `ca` values (valid,
    missing, on `http://` or local entries, shared, hostile names and digests) and
    hand-written files with hostile `ca` values; every accepted list must keep the CA
    invariants.
  - `make spam-https-run`'s `deadline_cases` (`scripts/tests/spam-https-test.py`,
    after the merge of PR #129's per-job limit): a TLS server that never answers the
    handshake and one that floods it with ChangeCipherSpec records each end with
    `job-timeout` at a 1 s job limit (under 2.5 s; the connect limit is 6 s), and a
    complete response whose server neither sends close_notify nor closes is
    delivered whole at a 1.5 s job limit (with and without its SHA-256), not failed. The
    fixture's `RawTls.close()` shuts its listener down and joins its accept thread
    first: a closed server's thread otherwise took connections meant for a server
    opened later (seen as a "silent" server answering with another's response).
    `spam-https-run`: 258 checks (2026-12-11); 278 after the merge of PR #127's
    `a1713a9`, which brought its own new checks.
  - `make spam-https-repo-run` (`scripts/tests/spam-https-repo-test.py`, part of `make
    check`): the real `spam` against TLS servers on 127.0.0.1; its sections are listed in
    the file's docstring. Each rule of the owners' answers has a named check: no
    connection at all without `--ca` (`accepted == 0`), each certificate failure class
    (another CA, expired, not yet valid, wrong name) on the first server moving to the
    mirror with one connection per file to the refused server and one warning naming
    it per command (`repo add`, `update` and `install`, counted in text and `--json`),
    all servers refused listing each one's error, mixed schemes at `repo add` and `repo
    set-mirrors`, https → http refused on one hop and on a multi-hop chain (the plain
    server never contacted), a stale first server moving the update on, the first
    server's root 404 final, no archive download after a failed one, a stale cached
    archive fetched again, remove and add resuming the trusted state with the new CA
    copy, the stored copy surviving the deleted original, damaged copies (changed,
    another CA, missing, mode, symbolic link: damaged, no connection, remove + add
    repairs, the state is kept), a CA file with a skipped certificate (warning at add,
    silent later) and with no usable one (refused), two `https://` repositories with
    different CAs in one install, and the same two with every archive answering 500
    (one archive request in all: no second repository's run after a failed archive),
    hosts TLS cannot check refused at `repo add` and `repo set-mirrors`. Error and
    SIGKILL at every checkpoint of `repo add` (7, with `repo-ca-written`), `repo remove`
    (6, with `repo-ca-removed`) and the re-add of a removed `https://` repository (8:
    `locked repo-state-written repo-ca-written repo-list-written before-commit
    committed commit-synced repo-state-removed`): the list loads and names only files
    that exist, at most one CA copy no list names, and one more successful command
    (the add again, or an update where it was committed) leaves exactly the named files
    besides `.tmp-` files of interrupted writes; `spam check` then leaves exactly the
    named files (also after a remove). Section `root_limits` runs PR #129's three
    cases of one limit per metadata file over every server and pass over `https://`
    (limits 3 s connect, which also bounds the handshake, 1 s idle, 8 s total: 16 s
    per file over 3 servers, each attempt 6.5 s, so 19.5 s without the limit): the
    pinned root at `repo add`, the next root and the timestamp over passes each end
    with "overall limit" between 15 and 19 s (after the merge of PR #129's `3633e08`
    170.b ends a fetch at a main URL that fails slowly, so for the two root files the
    main URL answers at once with a root over its bound and the two mirrors fail
    slowly, at 3 s connect, 1 s idle and 10 s total: 18 s per file, "overall limit"
    between 17 and 21 s, 19 s without the per-file limit). Since that merge
    (170.b) a main URL whose certificate is refused ends `repo add` and `update` with
    that reason and no mirror asked (`mirror_moves`; the moves to a mirror start from a
    main URL that answers 404). Section `certificate_precedence` (owners' answer
    187.a): the stored code is `transport:timestamp:net-tls-unknown-ca` with a
    refused mirror before and after an unreachable one, `missing:timestamp` with a 404,
    and an install whose main URL and mirror fail by a refusal and a stopped server in
    either order names the certificate. Section `set_ca` (answer 178.b): after the
    server's certificate moves to another CA, `repo set-ca NAME FILE` replaces the copy
    with no connection, everything else in the row unchanged, the old copy gone and the
    next update passing; skipped certificates warned once; refusals (no certificate,
    a symbolic link, an unknown name, usage errors, `http://` and local repositories
    unchanged); a missing or symlinked copy repaired; and error and SIGKILL at its 7
    checkpoints in the fault matrix. `install --json` carries `tls_warnings` (empty
    without a refusal, one `secure: SERVER: … (another server was used)` item after
    one, no `warning:` line on standard error; answer 184.b), and `repo remove
    --forget` of an `https://` repository deletes its CA copy and says so. After the
    merge of PR #127's `a1713a9`: the suite's TLS servers, and the server of
    `run-test-spam-https` (not run locally), confirm ALPN `http/1.1` (138.a), and
    `refusals` has a server that does not; a CA file whose oversized
    block (1,400 base64 lines) has an incomplete final quartet is refused at its END
    line by `repo add --ca` and `repo set-ca`, and one with valid base64 is skipped
    with a warning; `mirror_moves` has two mirrors on one refused server (one
    connection per file, one warning; the pinned root lookup, which asks each
    server in its own run, asks it once more, D-120 S). `spam-unit` adds the class
    and precedence of an alert after a reset while sending and of a missing ALPN
    confirmation (`net-tls-other`, outranked by a refusal). Acceptance criterion 9 runs from a local directory, over
    `http://` and over `https://` with every command's exit status, error code and
    stored result fields recorded; the three records must be equal (40 commands). No
    TLS port ever receives plain HTTP. `SPAM_HTTPS_REPO_SECTIONS=a,b` runs only those
    sections (mutation runs). On the Mac it runs in the test VM (it runs installed
    programs): 520 commands as uid 1000 (2026-12-07); 610 commands as uid 1000 after fix
    round 1 of PR #130 (2026-12-07); after the owners' answers of 2026-12-11 and the merge of
    PR #129's `3633e08` every section passed in the container, one section per run,
    with installed programs' runs stubbed (Rosetta cannot run them; not yet in the
    test VM).
  - `make run-test-spam-https` (part of `run-tests`; criterion 11): see
    `tests/spam/spam-https-selftest.rs`. The test host makes a private CA, a server
    certificate for `DNS:repo.test` and `IP:10.0.2.2`, one from another CA, one for
    another name and an expired one (all but the expired one valid from a day before
    now, so the guest's RTC clock is after their start), publishes a repository with
    the real publisher commands and serves it over TLS 1.3 on four ports of 127.0.0.1.
    The guest gets the CA certificate over a plain control port (nothing generated is
    in the image, so `repro-check` compares an image without it), names 10.0.2.2
    `repo.test` in its own `/etc/hosts`, and as uid 1000 adds the repository by that
    DNS name with `--ca`, updates, installs a program with a dependency, runs it,
    upgrades through a second release published on request, and checks the refusals
    (another CA, wrong name, expired, tampered archive) by their messages with its
    state unchanged; offline commands; then root adds it in the system scope by the IP
    literal. 41 checks, 12 s under TCG on the Mac. A wrong guest clock is not booted
    (the host suite covers a server certificate not yet valid, which is what a clock
    behind the certificates gives: `net-tls-not-yet-valid`, "check the system clock").
  - Cost of a large CA file (2026-12-07, container, Rosetta): a file of 1,024
    certificates (1,153,151 bytes, RSA-2048) against one certificate: `repo add`
    0.30 s vs 0.27 s, `repo update` 0.15 s vs 0.11 s, `repo list` 0.02 s vs 0.01 s;
    peak RSS about 14 MiB either way.
  - Mutants (D-120, in a scratch copy, each a single change, each killed by the named
    check): 17 of 17 killed (2026-12-07; the host sections ran in the container with installed programs' runs stubbed, as for iteration; the full suite runs in the test VM). Fix round 1 of PR #130: M18 and M21 killed; M19 and M20 are the code before
    their fixes, on which the new checks were committed failing (55 `spam-unit` checks;
    the host check of four identical warnings). After the owners' answers of 2026-12-11 and the merge
    of PR #129's `3633e08` (container, host sections stubbed as above): M22 and M24
    are the code before their fixes, on which the new checks were committed failing;
    M23 killed.

    | # | Mutant | Killed by |
    |---|---|---|
    | M1 | `--ca` not required for `https://` at the command line | host `refusals` (`--ca` missing: usage error, no connection) |
    | M2 | the first `https://` repository's CA used for every download run | host `two_cas` |
    | M3 | an `https://` URL stored as `http://` | `spam-unit` (`https repo:` URL forms) |
    | M4 | the CA copy's SHA-256 not compared with the list | host `damaged_ca` (changed copy) |
    | M5 | `--ca` accepted and ignored for `http://` | host `refusals` (`--ca with http://`) |
    | M6 | the CA file read without the `--key` path rules | host `refusals` (unsafe paths) |
    | M7 | an unreadable CA copy treated as "no CA" | host `damaged_ca` (missing copy) |
    | M8 | an `http://` mirror of an `https://` repository accepted | `spam-unit` (`https mirrors:`) |
    | M9 | the CA copy left behind by `repo remove` | host `lifecycle` |
    | M10 | a refused certificate final again (no next mirror) | host `mirror_moves` |
    | M11 | no warning for a refused server when another served | host `mirror_moves` |
    | M12 | skipped CA certificates not reported at `repo add` | host `skipped_certificates` |
    | M13 | the CA copy written after the list commit | host `basics` |
    | M14 | an unknown CA stored as another TLS failure | `spam-unit` (`tls class:`) |
    | M15 | `repo remove` drops the trusted state when the CA copy is damaged | host `damaged_ca` (resumed after remove and add) |
    | M16 | `spam check` keeps a CA copy no list names | host `damaged_ca` (stray copy) |
    | M17 | a full archive URL followed in an `https://` repository | `spam-unit` (`archive source:`) |
    | M18 | a second repository's download run started after a failed archive (`repo_install.rs`, the `results…any(is_err)` condition removed) | host `two_cas` (both servers saw an archive request) |
    | M19 | an `https://` host checked by the URL rules only (no `ServerName::parse`) | `spam-unit` (`https host:`), host `refusals`, `lifecycle` |
    | M20 | a refused server warned once per file | host `mirror_moves` (four identical warnings at `repo add`) |
    | M21 | time already spent on a metadata file ignored (`left = limit`, after the merge of PR #129's `19cef90`) | host `root_limits` (pinned root: 18.2 s, no "overall limit") |
| M22 | a refused certificate outranks nothing (`ranked` keeps the last class; the code before answer 187.a) | `spam-unit` (`precedence`, 17 checks), host `certificate_precedence` (`net-connect` stored) |
| M23 | the job's deadline left out of a TLS transfer's wake-up time (`.min(self.job_deadline)` removed, after the merge of PR #129's `3633e08`) | `spam-https-run` `deadline_cases` (silent handshake: 6.02 s) |
| M24 | a complete TLS response awaiting close_notify failed at the job's deadline (the merged code before the scheduler's `awaiting_close` rule) | `spam-https-run` `deadline_cases` (`job-timeout` at 1.51 s, twice) |
| M25 | an oversized PEM block's padding and final quartet not checked (`sloptls::anchors` `Base64Check::valid` without `filled == 0`, after the merge of PR #127's `a1713a9`) | host `refusals` and `set_ca` (the file accepted) |
- Stage 8 #10 part 2, the owners' batch 7 of 2026-12-11 (D-118 decisions 14–19).
  `make spam-http-run`: `spam-http-test.py`'s `deadline_cases` (from the second
  and third review rounds: an always-readable socket, a lookup, a lookup after a
  redirect, bytes in time, one read past the deadline, a silent server and a mixed
  batch with per-job limits, through the `--repo-batch` and `--limit` options of
  `spam-http-test`) gained "lookup cut at another file's limit" (192.b): a file
  with a 1.5 s limit beside another file's lookup at a silent name server ends at
  1.5 s with `job-timeout`, not when the server closes (5.8 s before the fix), and
  the other file's lookup fails as unanswered. `spam-unit`: two-server fetches with
  the main address unreachable name only the main address (170.b); the list
  format (175.b): every list is format 2 with `mirrors` and `ca`, #124's format 2
  without them reads as no mirrors and is written back with them, mixed entries and
  `http://` in old-shape entries refused, format 1 read, format 3 refused as
  unsupported; `repo-config-cases`' `http://` field case now edits an old-shape
  list. `spam-fuzz`: the HTTP transport model states 170.b on its own (the main
  address's failure that is no answer ends the fetch); the list family checks that
  no accepted list has a format other than 1 or 2. Host suite
  (`spam-http-repo-servers.py`): `main_down()` (the main URL stopped, 503 for
  `repository.json` and for a listed file, silent: the update fails, the mirror is
  not asked; a 404 and a wrong copy ask the mirror; `repo add` with the main URL
  stopped adds nothing; archives at install still come from the mirror);
  `root_lookup()`'s freeze case now expects the update to fail; `own_servers()`
  (171.b: `repo add` and the update succeed, `search`/`info` show the package,
  install fails `unsupported` with no request). Cases that stopped the main URL only
  to reach the mirrors now let it answer instead (a 404, a junk `repository.json`,
  a root file over its bound): `splice()`, `next_server()` with its rotation case,
  `root_lookup()`, `root_limits()`, `set_mirrors()` and `mirrors()` in
  `spam-http-repo-test.py`, whose primary-down rollback case now expects the
  update to fail.
- After merging the base with #124's `repo remove --forget` (2026-12-11):
  `forget_http()` in `spam-http-repo-servers.py` forgets a configured HTTP
  repository with a mirror next to a local one (the list keeps only the local
  entry and its state file, no server is asked, a new `repo add` starts fresh with
  only its own mirror) and then a remembered one (its retained state and file
  go). `deadline_cases`' "one read past the deadline" again reaches its scenario
  under 192.b: another file of 32 MiB with a known SHA-256 (fixture kind
  `held/N/MS`, its last byte after MS) completes in the same loop pass after the
  deadline, so a file kept for one more pass would end only after that file's
  hash; the check compares the two finish times.
- Stage 8 #12 part 1 (D-131, history, rollback and clean). `spam-unit` adds
  `history-cases` (both `previous.json` encodings byte for byte, the round trip, 22
  malformed records refused, the 256-byte bound, the keep rule). `spam-fuzz` adds a
  nineteenth 12,000-input family, "history records" (no panic; an accepted record
  names a well-formed generation or none, fits the bound and survives SPAM's own
  encoding); the arguments family includes the new commands. `spam-core-run` runs
  `scripts/tests/spam-history-test.py`: the record in every new generation, the
  history newest first with its changes, `transaction list` equal to it (JSON and
  human), usage errors, one-step and ID rollbacks (pins, reasons and defaults
  restored exactly; a second rollback undoes the first; rollback to the current
  state publishes nothing), every refusal with the state byte for byte unchanged
  (unknown ID, a generation an interrupted install abandoned, a dirty tree, a
  missing or modified store object of the target, the held lock, malformed,
  looping and symlinked records, an unrecorded previous state, a first state,
  `--system` as an ordinary user), independent profiles, `~/.local/bin` following a
  rollback and a foreign entry refusing it, `clean` (`--yes` required, dry run,
  4 states kept, `unlisted` generations and the store untouched, the list ending in
  `removed`), hostile trees for `clean` (a regular file, a FIFO, a hard-linked
  database, unexpected entries at both levels, a generation or `tree/` replaced by
  a link or a file, foreign owners as root: all refused with nothing removed;
  links to other directories and read-only package directories removed without
  touching what they point to; an interrupted removal finished) and fault matrices
  with an error and a SIGKILL at each of rollback's 12 and clean's 8 checkpoints
  (after every cut `check` passes, the history is a chain of the kept states plus
  an unbroken newer part of the removed ones, and a retry reaches the new state).
  After the independent review (2026-12-12): the symbolic-link cases check
  `invalid` and the path; a listed generation replaced by a link to an identical
  copy; a damaged listed state (database missing, garbage, or another state's)
  refused by `history`, `transaction list`, `rollback` (default, older, newer,
  `--dry-run`), `clean` and `clean --dry-run` with nothing changed; "no longer
  exists" in the human history and in the rollback refusal when the previous
  generation directory is gone; clean's matrix has 11 checkpoints with
  `generation-emptying` inside each removal and checks after every cut that every
  listed state is complete; `oversized()` puts one entry above the 32,768 bound in
  `generations/` (`clean` and its dry run refused with the limit named, `history`
  and `check` still work). `run-test-spam-core` checks that root's `clean` reduced
  the system scope's generations. Mutants killed: removal without the rename (the
  review's M8), listed databases left unchecked, a link to a listed generation
  reported as `io`. Issue #197 adds `clean_finish_matrix`: a state with a partly
  emptied `.clean-g-...` directory (aliases and database removed, directories
  already 0700, previous.json and tree left) and two older listed states; an
  error and SIGKILL at each of the 10 checkpoints, including the finish loop's
  `generation-emptying` and `generation-removed`, leave `check` passing, the
  history a chain and every listed state complete, and the next `clean --yes`
  leaves exactly the kept generations. Mutant killed: removing the fault hook
  from the finish loop.
  `run-test-spam-core` adds the system scope: uid 1000 reads the history and is
  refused `rollback` and `clean`; root rolls back, undoes it and cleans.
  Local results (2026-12-12, emulated x86_64): `spam-unit` 3,689 checks, `spam-fuzz`
  19 families × 12,000, the history suite 494 commands; the full `spam-core` and
  `run-test-spam-core` run on CI.
- Stage 8 #12 part 2 (D-134): `outdated`, `upgrade [NAME]` and recommendations.
  `spam-unit` (`tests/spam/upgrade-cases.rs`, 19 checks): `upgrade::newer` (a newer
  release, the same version, an older one, nothing offered, a major version, a
  newer pre-release while a release is offered, a release never replaced by a
  pre-release, a pre-release by a newer pre-release or the release, the release
  rule picking a version older than an installed pre-release, every installed
  version compared, a patch release), `upgrade::compare` without repositories and
  with a damaged first repository (every name `unavailable`, never a later
  repository), the metadata ages and the status codes. `spam-fuzz`'s repository
  command lines also generate `upgrade`, `outdated`, `--with-optional` and
  `--yes`: an accepted `outdated` has no operand and no `--dry-run`, an accepted
  `upgrade` at most one NAME without `@` and none of `--with`, `--key`,
  `--with-optional`, `--forget`. `spam-core` runs
  `scripts/tests/spam-upgrade-test.py` (from `spam-repo-test.py`): dry-run and
  committed `remove` and `upgrade` with a provider cycle (D-197), checking the
  published graph, both beta aliases and `check`; usage errors and an empty
  state (nothing created); `update` refreshing
  what `outdated` compares while `outdated`/`upgrade` never fetch metadata (they
  report each repository's last update); a dry run's complete plan with nothing
  changed; an upgrade of an application and its library with both old versions
  removed, reasons and the default kept, `check` passing and a second upgrade a no
  change; no downgrade and no pre-release (repository newest older than installed,
  a newer pre-release only); a pinned name held (`upgrade NAME` is `pinned`, the
  pin and default unchanged); a version still needed by another package kept with
  a `keep` plan entry; a protected old version kept beside the new default; several
  installed versions (the newest replaced, a `use` default kept, a major version
  crossed); a named profile upgraded alone; the first-repository rule (a later
  repository's newer version never considered), a package from a local archive or
  from a removed repository held (`unsupported` for `upgrade NAME`), an unavailable
  first repository making `outdated` say `unavailable` and `upgrade` refuse with
  nothing changed, a name no repository lists; a newer archive swapped on the
  server refused `untrusted` with nothing changed; recommendations at install by
  name and from an archive, in a dry run, for a package already installed
  (`installed: true`), none with `--with-optional`, at upgrade, and an optional
  selection kept by the upgraded version; error and self-SIGKILL at every one of
  the upgrade's 24 checkpoints (two `cache-written`, two `store-published`), each
  followed by `check`, a state with either the old or the new versions, and a
  retry. Two mutants were caught: `newer` without the not-older check (5 unit
  checks and the host basics case fail) and removal ignoring protection (the
  protected-version case fails).
  After the independent review (510 commands): the recommendation line in its
  three cases (a local archive, a dependency recommender, a newer version in the
  repository), neutral with `installed`/`not installed`; the limits (two names of
  257 versions each upgraded in one run under the per-name 512-candidate count; 129
  names above the 256-version package limit refused with the limit, the counts and
  `spam upgrade NAME`, nothing changed, `outdated` saying so, and `upgrade NAME`
  working; issue #301: one outdated name at 256 installed versions gives no
  `spam upgrade NAME` advice in `outdated` or the refusal, while the 129-name case
  still does); a replaced version another package requires by name kept although a
  different name provides that version; a stuck pre-release (`available` the
  newest listed, never older than installed, and the reason); version order
  (1.9.0 → 1.10.0, a release not replaced by a pre-release, a pre-release by a
  newer pre-release and then by the release, a release with only a newer
  pre-release listed); the first repository dropping a name (`other-source`, the
  later repository's version never taken) and expiring (`unavailable`, upgrade
  refused); conflicts (a swapped archive `untrusted`, a conflict with an
  installed package and a self-conflict refused with nothing changed); a pinned
  dependency (upgrading `pa` installs `pb` 2.0.0 beside the pinned 1.0.0). The
  review's mutants M7 (versions compared as text; `multi9` stays current) and M2
  (the pre-release rule removed; `prer` becomes outdated) fail the host suite.
- Stage 8 #12 part 3 (D-135): `lock`, `unlock`, `export FILE`, `import FILE`.
  `spam-unit` (`tests/spam/lock-cases.rs`, 66 checks): the lockfile's canonical
  bytes from a profile (every record, version order, the same profile giving the
  same bytes) and its strict parser (another format, unknown or missing fields, a
  name that is not a package name, invalid or empty versions, uppercase, short or
  non-hex digests, no final LF, non-canonical spacing, duplicates, unsorted names
  or versions, more than 256 entries, larger than its bound, duplicate keys); the
  lock rule (`allows` on name, version and digest; `check` passing removals and
  unchanged records and refusing another version or archive with a message naming
  the locked versions and the file); the export file's lines (explicit records
  only, version order), canonical bytes and strict parser (no header, another
  format, blank lines, comments, CR, spaces, invalid names and versions, two `@`,
  duplicates, unsorted, more than 256 lines, larger than its bound). `spam-fuzz` has
  two new families (lockfiles and export files: generated from random profiles,
  hand-built with hostile fields, mutated; an accepted input must be canonical,
  within every bound, sorted, unique and valid) and command lines with the four
  commands (`lock`/`unlock` take no operand, `export`/`import` exactly one FILE,
  `export` no `--dry-run`, none of them install's or the repository commands'
  options). `spam-core` runs `scripts/tests/spam-lock-test.py` (from
  `spam-repo-test.py`): usage errors and an empty state;
  `RLIMIT_FSIZE` interrupts export halfway through the header with `SIGXFSZ`
  (D-232); the directory stays empty, retry succeeds and another attempt
  preserves the existing inode and bytes;
  `lock` (dry run, exact bytes and mode, `exists` on a second lock); with a newer
  release, every path that picks a version held to the lock: `outdated`
  (`locked`), `upgrade` of all (held), `upgrade NAME`, `install NAME` (the locked
  version), `install NAME@SPEC`, a local archive, `--with`, another archive of a
  locked version, dry runs, a dependency pulled in (the locked version, not the
  newest) and a dependency only an unlocked version satisfies (`locked`); remove,
  autoremove, pin and unpin unaffected; `unlock` then compared with a twin profile
  that was never locked (`outdated`, dry runs and the upgrade give the same
  answers); hostile lockfiles (non-canonical, another format, no LF, a bad name,
  duplicates, huge, empty, another mode, a symbolic link, a hard link, a directory,
  another owner as root) refusing additions, `upgrade` and `check` while removals
  work, `unlock` removing only a plain file of the scope's owner, `check` removing
  an interrupted write; `export` (exact bytes and mode, never replacing, never
  through a link, refused under a group-writable or missing directory or with `..`)
  and `import` (dry run, the same records and reasons, the same file exported
  again, `exists` for a profile with packages, all or nothing for a missing name,
  a version not offered and `1.0` against `1.0.0`, no repository, the first
  repository deciding a name, hostile files: group- or other-writable, duplicates,
  unsorted, a bad name, no LF, no header, huge, a symbolic link, a hard link, a
  FIFO, a group-writable directory) and import into a locked profile; error and
  self-SIGKILL at every checkpoint of `lock`, `unlock` and `import`, each followed by
  a passing `check`, the old or the new state, and a successful retry.
  After the independent review (`spam-unit` 71 checks in `lock-cases.rs`; the host
  suite 756 commands): the largest export file (256 lines of the longest
  `NAME@VERSION`, 65,552 bytes) reads back and one byte more is refused, in the
  unit cases and through `import`, and the largest lockfile (91,162 bytes) reads
  back; a lockfile placed while `spam-fault` is held after the commit step's check
  (`SPAM_TEST_HOLD` at `cache-written` for an install by name, at `locked` for a
  local archive) is still refused `locked` by `Store::publish`, with nothing
  installed; hostile `.tmp-` entries in the profile directory (a symbolic link, a
  hard link, a directory, a FIFO, another owner as root) are reported by `check`
  and left alone; a lockfile in a profile without a generation refuses a dry run,
  a local archive and `import`, is validated by `check` (its interrupted writes
  removed) and removed by `unlock` (a link left alone); a header-only import into a
  profile with packages is refused `exists`; a dependency no repository offers
  gives the same `dependency` error as a twin that was never locked (install, dry
  run, import, `upgrade NAME`, `upgrade`) while one only an unlocked version
  satisfies stays `locked`; two names with 257 listed versions each are imported
  together, and 129 listed packages with 129 dependencies are refused with the
  package limit and the numbers, nothing changed. The review's surviving mutants
  (no check in `Store::publish`; no check there or at the commit step; `check`
  removing any `.tmp-` entry) fail the host suite; `spam-unit` does not notice
  them. Removing only the commit step's check is not caught: no checkpoint lies
  between planning and that check for a local repository, and `Store::publish`
  refuses everything it would.
- Stage 8 #12 part 5 (D-136, `spam doctor` and `spam env shell`). `spam-unit`
  adds `env-cases`: the shell's environment (the profile's directory in front of
  PATH, followed by `/bin:/usr/bin` when PATH is unset or empty, every other
  variable kept, duplicate PATH entries, `SPAM_ENV`,
  nesting refused, hostile profile names and directories refused, a PATH that is
  not UTF-8), the shell (`$SHELL`, `/bin/slopsh`, unsafe values refused) and the
  accepted and refused `doctor`/`env` command lines; `repo-config-cases` now sees a
  read-only directory check report a `.tmp-` file without removing it. `spam-core`
  runs `scripts/tests/spam-doctor-test.py`: usage errors; a clean scope (exact JSON,
  `--fix --yes` changes nothing, a missing state is not created); pending pointers
  in an active and an inactive profile (reported, `confirm` without `--yes`, removed
  with nothing else changed) and hostile ones (a link out of the state, a regular
  file: reported, kept, not followed); five profiles damaged in five ways plus
  unmanaged `profiles/` entries, all reported in one run, none changed; the state
  root's mode and the old layout; every `~/.local/bin` repair (add, adopt,
  release, rebuild, a lost record) and the notes (an occupied name, a symlinked
  `~/.local/bin` nothing is written through, a dirty default profile whose links
  are not checked); `.tmp-` leftovers in `repositories/` and `cache/` removed and
  hostile ones (a link to a file outside, a directory) kept, and no repair in a
  directory with another problem; repository availability (a failed update, a
  damaged state reported once, an unusable retained state) with nothing fetched;
  the scope lock both ways; error and self-SIGKILL at each of the 9 checkpoints of a
  `--fix --yes` run that makes every kind of repair, after which the next run
  passes with the same final tree; and `env shell` through a real exec of a test
  `SHELL` that records its argv, environment and exit status (PATH, `SPAM_ENV`,
  every other variable, no PATH, the exit status, the dry run, refusals running
  nothing, a damaged profile, a state path with `:`, the `exec` checkpoint).
  `run-test-spam-core` (now with `/bin/slopsh` in its image) runs `env shell` as
  uid 1000 with the real slopsh reading a script: the profile's program is found
  through PATH, `SPAM_ENV` and PATH are as documented, the shell's exit status is
  spam's, and a nested call is refused (202 checks, 19 s under TCG).
  After the independent review the doctor suite also covers: a default profile whose
  `current.next` is not SPAM's (a link with another text, a directory, a file) next
  to a missing link, where `--fix --yes` leaves `~/.local/bin` as it is; as root, a
  pointer `lchown`ed to another uid, reported `foreign pending pointer` and kept
  (printed SKIP when not root); state names with a line break that try to forge
  `doctor: PASS`, `fixed:` and `note:` lines; as root, an ordinary user's read-only
  `doctor --system` hedging on a `.tmp-` file with root's remedy (needs the
  container's own storage: a macOS bind mount shows every file as owned by the
  caller; SKIP when uid 1000 cannot reach the scratch directory); two problems
  whose errors read the same (a symlinked profile, a symlinked `cache/`), both
  reported, each naming its path; and in `env shell`, the three hostile
  `current.next` forms refused (dry run too) while a valid pending pointer starts
  the shell, the shell's open descriptors (none in the state, not the lock) and a
  shell that cannot start (`SHELL` missing or not executable, the default
  `/bin/slopsh` absent) named with its source.
- Stage 8 #12 part 6 (D-137, completion and metapackages). `spam-unit` adds
  `completion-cases` (389 checks): every word of `spam --help` and the command
  words of specification §14/§15 that the parser accepts as a command or a
  `repo`/`profile`/`key` subcommand must be in `COMMANDS`; each table command has
  a sample line the parser accepts, and each of its options (with a valid value)
  keeps it accepted; a value option without its value is refused for that reason;
  the candidates at every position (commands, subcommands, options before and after
  the command, installed/profile/repository names, `--profile` values, the scope
  words before the cursor, `--`, unknown commands, second operands) through a fake
  name reader; names with a newline, space, tab, DEL, non-ASCII, NUL, an escape or
  over 255 bytes dropped; usage errors. `make spam-core-run` runs two new modules:
  `spam-completion-test.py` (the real `spam completion` against a real state:
  installed, profile and repository names; the same answers while another process
  holds the state lock, when `spam list` reports `busy`; the state's metadata
  unchanged; a missing state not created; an unsafe state root gives no names;
  a missing word exits 2) and `spam-meta-test.py` (a package with no files and no
  payload: install with its dependencies as dependencies, `info`/`files`/`verify`/
  `owns`/`deps`/`rdeps`/`graph`/`check`, removal refused while needed, `remove`
  then `autoremove`, explicit and protected dependencies kept, a metapackage of
  metapackages, one without dependencies, two versions with `use`, the user
  scope's `~/.local/bin`, and `repo create|publish` then `install NAME` from that
  repository). `make slopsh-test` (and `-ubsan`) adds twelve hook tests: eleven
  with a fake `spam` (`/bin/sh`) and one with the real `spam`. The first version
  had five of them (four fake, one real); the other seven came after the
  independent review. They cover:
  - arguments and unescaping, and common prefixes;
  - a session of the helper's own, without a controlling terminal: a helper
    writing to `/dev/tty` does not reach the screen, and one that cannot start
    its session does not run;
  - hostile output, output without a final newline, and a failing helper;
  - a helper that never ends and one that floods, each killed and reaped, with
    Tab answering within 4 s;
  - the 64 KiB limit at exactly 65,536 and 65,537 bytes;
  - a child of the helper killed with it;
  - descriptors: none of the shell's own reaches the helper (executable files
    that an emulator keeps open are not counted);
  - a `CHLD` trap that runs once;
  - a silent `fork` failure;
  - the cases where nothing may run, including a line with an earlier command.

  The fault-test shell gains `SLOPSH_TEST_SETSID_ERROR` and
  `SLOPSH_TEST_FORK_ERROR` (`--wrap=setsid,fork`). `slopsh-test` now also needs
  `build/bin/spam`. `completion-cases` checks that `profile remove` never offers
  `default`.

  Mutants, first version:
  - a `rdeps` line removed from `COMMANDS`, and `offerable()` accepting any
    name: each failed `spam-unit` (2 of 5,748 checks);
  - the installed-name reader taking the state lock: failed
    `spam-completion-test.py` (the lock-held case);
  - the hook accepting control bytes: failed the hostile-output test;
  - the hook without its time limit: failed the bounded test.

  After the review, its three surviving faults each fail one of the new tests:
  - no 64 KiB check: the output-limit test;
  - no kill of the helper's group: the children test;
  - the pipe without close-on-exec: the descriptor test.
- Stage 8 #12 part 7 (`spam cache clean`, D-138). `spam-unit` gains
  `cache-clean-cases` (both policies: an archive and an interrupted write accepted,
  one with its creation mode; 15 refused names; symbolic links, directories, FIFOs,
  devices and sockets under both names; hard links, other owners, archives of
  other modes). `spam-fuzz`'s argument family gains the tokens `cache` and `clean`
  and the property that an accepted `cache` command line has no `--profile`.
  `spam-core` runs `scripts/tests/spam-cache-clean-test.py` from
  `spam-repo-test.py`: usage errors; an absent state (an empty cache, nothing
  created); `confirm` without `--yes`, also for the dry run; the dry run's plan
  (two archives and a `.tmp-` file, sizes) with nothing changed; the real run with
  every entry outside `cache/` unchanged (type, mode, owner, links, content), then
  `check`, the installed packages, a refill by the next install, and the human
  output; the user scope with two profiles sharing the cache, and `--system`
  refused for an ordinary user; 19 hostile cache trees (22 as root: another owner
  for an archive, a `.tmp-` file and the directory; one links the cache directory
  to another state's cache holding only sound archives), each refused with `modified`
  for `--yes`, `--dry-run --yes` and no option, with nothing changed inside the
  state or in the directory a link points to; the scope lock: an install held at
  `cache-written` makes `cache clean` busy while its dry run answers, and `cache
  clean` held at `checked` makes install, `repo update`, `repo remove` and a
  second `cache clean` busy; a dry run held at `cache-listed` while a name is
  deleted leaves it out, a real run held there fails (`io`) with nothing removed;
  a cache of 32,769 entries refused (`invalid`, the message naming the directory,
  the limit, that nothing was removed and what to do), then cleaned once entries
  are moved out; error and self-SIGKILL at each of the 7 checkpoints (`locked`,
  `cache-listed`, `checked`, 3 × `cache-file-removed`, `cache-synced`), each followed by
  the expected subset of files, `check`, a retry that empties the cache, and the
  installed packages. `run-test-spam-repo` adds, as uid 1000, `cache clean --yes`
  (three archives before, none after, read by the root self-test without spam's
  state-path rule, which refuses the guest's home for root: a check pins that)
  and `check` after it; in the system scope, the user's `--system cache clean`
  refused with `/var/lib/spam` unchanged, root's `cache clean` without `--yes`
  refused, its dry run removing nothing, the real run leaving `cache/` empty
  (root 0755) and the list in place, `check`, and an install fetching into the
  cache again. Mutants killed: entries that are not regular files accepted
  (unit cases and hostile trees), a real run without the scope lock (the
  concurrency case).
- Stage 8 #12 part 4 (D-132, configuration files and `spam config`). `spam-unit`
  adds `config-cases` (212 checks; 5,580 in all, 5,368 before): the line of every
  TOML statement (`toml::parse_located`), the file parser with every refusal and
  its line (unknown tables and keys, wrong types, 0, negative, above 24 h, above
  32 and 63 bits, arrays of tables, syntax errors with their column, the first
  problem in document order), command-line values, precedence, which files a
  command reads (user scope, system scope, `--root`, no usable `HOME`), the
  faithful rewrite (in place, inserted, appended, CRLF, dotted keys; inline
  tables, quoted keys and headers and invalid files refused), files on disk
  (missing, modes of file and directory, size, a directory, symbolic links to the
  file and in the path, the system file's owner), `config::set` in a scratch home
  (directory and file modes, no change, leftovers removed, a foreign leftover
  kept, an injected failure at each of its four checkpoints, the lock, refusals)
  and `apply` (only configured keys change the limits in use; a broken file
  changes nothing). `spam-fuzz` adds two 12,000-input families: configuration
  files generated from a model (four spellings of the table, valid and invalid
  values, unknown keys, comments, CRLF) that knows the values or the line of the
  first problem, then mutated bytes (no panic, deterministic, values in range,
  problem lines inside the file); for every accepted file `set_text` must succeed
  exactly where the model says a faithful rewrite exists, give the expected
  settings and keep every comment in order; and `spam config [set KEY VALUE]`
  command lines against a model of their rules. `make spam-config-run` (part of
  `make check`, `scripts/tests/spam-config-test.py`): `spam config` in text and
  JSON with no file, both files (the user file wins) and `--system`; the real
  `spam` only with `--root` (no file read, also a broken one; `config set --root`
  is a usage error); `config set` creating `~/.config/spam` (0700) and the file
  (0600), the system file (0644 in a 0755 directory, as root; `permission` as an
  ordinary user), no change, comments kept, unfaithful and invalid files refused
  unchanged; 23 refused command lines (exit 2); files refused with the reason
  (syntax, unknown key, type, range with `FILE:LINE`; a symbolic link, a link in
  the path, a hard link, a FIFO, a directory, group- and world-writable files, a
  group-writable directory, 65,537 bytes, another owner as root or an unreadable
  file as an ordinary user, where the file system enforces modes); a broken file
  refuses `install NAME`, `update`, `repo update` and `repo add` before anything is
  created, but not `list`, `repo list`, `search`, `profile list` or `--root`;
  error and self-SIGKILL at each of `config set`'s four checkpoints (the file is
  the old or the new one, a retry removes the leftover); two `config set` at once
  (the second is `busy`). It runs `spam-fault` with `SPAM_TEST_SYSTEM_CONFIG` in
  place of `/etc/spam/config.toml` and checks that `/etc/spam` is unchanged.
  `make spam-http-repo-run`: `configured_limits()` in `spam-http-repo-servers.py`
  (owners' answer 174.b) runs without `--root` in the user scope of a test `HOME`
  (`--user`, also as root) and without `SPAM_TEST_HTTP_LIMITS`: the first request
  held back 1.5 s passes with no file (default 30 s), fails at 0.5 s with
  `idle_timeout_ms = 500` in the system file, passes with 3000 in the user file
  over it, passes with `--root` while the files say 500, fails with 500 in the user
  file; one file sent in 20 pieces over 2 s fails at 0.8 s with
  `attempt_timeout_ms = 800` and passes with 6000; `update` and `install` fail and
  pass the same way; a broken file refuses `update`, `install` and `repo add`
  before any request.
  After the independent review (2026-12-12): `config-cases` has 271 checks (5,639
  in all): `set_text` at the 64 KiB read limit (a result of 65,536 bytes written,
  65,537 refused), the line of the first problem in large files (line 6,003 after
  6,000 comment lines; out of key order among 3,000 keys, headers and dotted
  keys), and every command line spam accepts classified by
  `cli::reads_configuration` (true exactly for `repo add`, `repo update`,
  `update`, `install NAME`; this checks the classification, not which commands
  open a transport, and not that the limits stay applied until a download
  starts, which only `configured_limits()` measures). `make spam-config-run`
  adds a `set` refused because the result would exceed 64 KiB (file unchanged)
  and one that keeps it at exactly 65,536 bytes, and a `HOME` with a line break
  and an escape character (each human output line stays one line; `--json` keeps
  the exact path): 105 commands as uid 1000 and 106 as root with the state on the
  container's own storage (where the unreadable-file case runs as uid 1000).
  After the maintainer's review (P2, D-132 question 8), `make spam-config-run`
  adds eleven cases of a directory on the path that spam does not trust: a
  symbolic link `~/.config`, a group-writable (0775) `~/.config`, a dangling
  link `~/.config`, and a group-writable or symlinked parent of the system file,
  each with no `spam` directory below it, set nothing (`spam config` shows both
  files `missing` and exits 0; `install NAME`, `update`, `repo update` and `repo
  add` are not refused, `repo update` exits 0); a symlinked `~/.config` with
  `spam/config.toml` or an empty `spam` directory behind it, a group-writable
  `~/.config` with `spam/config.toml` or a dangling link named `spam`, and the
  system file's group-writable or symlinked parent with `spam/config.toml` are
  still refused by `spam config` and the four commands, with the ancestor reason
  and no "no such file", before any state is created. In every case `config set`
  is refused with the ancestor reason (`permission` for an ordinary user's
  `--system`) and writes nothing anywhere under the scratch directory, and
  `config get` is a usage error. 186 commands as uid 1000 with the scratch
  directory on the macOS bind mount.
- Stage 8 #12 combined (`stage8-12-management`, 2026-12-12): the seven parts merged
  onto `main`; each point where they meet has a case committed before its fix.
  `spam-unit`: the completion cases sample every command and option of the seven
  parts and of `repo set-ca`/`unpublish`/`clean` (`combined`), and the guard checks
  the table against the parser for the groups `repo`, `profile`, `key`,
  `transaction`, `cache`, `env` and `config` (it failed 17 checks after the merges);
  `config commands` classifies `upgrade` and `import` (with `--dry-run` and
  `--profile`) as reading the configuration and 14 more command lines of the parts
  (`outdated`, `lock`, `unlock`, `export`, `history`, `transaction list`,
  `rollback`, `clean`, `cache clean`, `doctor`, `doctor --fix`, `env shell`,
  `repo set-ca`, `repo clean`) as not reading it. `configured_limits()` adds
  `upgrade` and `import` (into a new profile after `cache clean`): a first archive
  request held back 1.5 s fails `fetch` under `idle_timeout_ms = 500` and passes
  under 3000, and a broken file refuses both before any request.
  `spam-unpublish-test.py` `basics()`: after every version of an installed
  package is removed, `outdated` names the repository and the removal (status
  `not-offered`), `upgrade NAME` refuses `not-found` with it, and a full
  `upgrade --dry-run` plans only the other name. `spam-lock-test.py`
  `rollback_locked()`: in a locked profile a rollback that removes records or
  brings back locked versions is done, one that brings back unlocked versions is
  refused `locked` with and without `--dry-run` and changes nothing, and after
  `unlock` it is done. `spam-doctor-test.py` `other_parts()`: history records
  after a rollback and a clean, a lockfile, an exported file and a user
  configuration file give no finding, and `--fix --yes` changes nothing.
- Stage 8 #11 and #12 joined (`stage8-11-12-spam`, 2026-12-12), each case committed
  before its fix where there was one. `spam-unit`: completion samples `build` and
  `package` for the guard and checks their options (`--sign-key`, `--output`,
  `--option`, `--time-limit` take a value; `package` offers no scope option);
  `config commands` classifies `build` as reading the configuration and `package`
  as not. `make spam-build-run`: `configured_limits()` runs the build fixture in
  the user scope of a test `HOME` against a server that holds every answer back
  1.5 s: a source and a build dependency's archive stop at `idle_timeout_ms =
  500` (nothing written, no build directory left) and download under 3000;
  `--time-limit 1` still reaches the runner and the download does not count
  against it; `--root` reads no file; a broken file refuses the build before any
  request. `management()`: a package from `build --install` is `not-offered` in
  `outdated`, refused by `upgrade NAME` and by `import` (`not-found`), listed by
  `export`, kept by history and rollback, and a lockfile refuses `build
  --install` of a new version (`locked`); with build-dependency store objects,
  cached archives, a build-cache entry, a leftover build directory and a
  `.spam-build-` temporary file, `doctor` (also `--fix --yes`) reports and changes
  nothing, `clean` leaves them, `cache clean` empties both cache directories, and
  `clean` and `cache clean` during a held build leave its objects and the build
  finishes. `cache_contention()` holds a writer at publication, checks cleanup
  returns `busy` and a second build waits at lookup or publication, and separately
  locks the directory after `build-run` to check publication resumes.
  `cache_replacement()` swaps a file at `checked` and verifies the diagnostic
  names the retained replacement. `install_answer()`: `build --install` of a recipe with an optional
  dependency gives `install.recommendations` (not installed, then installed),
  `install.tls_warnings == []` and the text recommendation line. Review of the
  joint PR: `dependency_refusals()` checks both damaged-store-object messages in
  full; `spam-unpublish-test.py` checks `upgrade NAME`'s whole refusal for a
  package its repository removed; `spam-unit` checks that completion offers
  `build --profile` only after `--install`.

## In spam's own repository

`make check` there runs all host suites above, Clippy for every program, GCC's analyzer for
`sandbox-probe`, a second build of `spam` and `spam-https-test-ubsan`, and the check that the
latter has traps and links the UBSan libraries. `spam-http-run` and `spam-https-run` run last
and alone, as here. `make run-tests` boots the eight images above and `tests/spam/boot.sl`, which
makes keys and a repository and uses the system scope as root in the SDK's test image. The images
take `slopsh`, `slopbox` and `slopnet` from that image, `slophello` is built there from a copy of
its source, and the network modules come from `KERNEL` (D-254).

`httpfixture-test` scans the Python tests of the repository it runs in, so there it scans
only those of `spam`.

Here, `make split-test-spam` writes that repository, runs quick suites and `make release` there,
and `make run-test-sdk` boots `boot.sl`.

## Suites that stay in Slopinux/slopinux

They need other components or whole images. After the move they run with the pinned `spam`
package.

| Suite | Needs |
|---|---|
| `run-test-slopcc-package` (`tests/spam/slopcc-package.rs`) | the packages of `slopcc` that this repository builds, and the source of `spam`'s library: [what to change first](../DECENTRALIZATION.md#moving-a-component) |
| `slopsh-test`, `slopsh-test-ubsan` and their `slopcc` builds (`slopsh-spam-path-test.py`) | `slopsh` |
| `run-test-stage6-packages`, `stage6-packages-test`, `locked-image-test`, the Stage 10 suites | the base packages and images |
| `release-test`, `sdk-test`, `run-test-sdk`, `split-test` | the SDK |
| the Rust package's suite (`rust-port/`) | that package |
