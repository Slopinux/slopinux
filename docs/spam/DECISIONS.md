# SPAM decisions

Decisions that apply only to SPAM. Numbers are shared with every other
decision file; the rules and the index of all decisions are in
[docs/DECISIONS.md](../DECISIONS.md).

---

## D-067 — SPAM's formats, version order and constraints; `bcmp` in sloplibc

- **Date:** 2026-12-05 · **Status:** accepted (agent, within D-064; open to the owners'
  review in the Stage 8 #3 PR).
- **Problem:** D-064 chose a TOML subset and JSON and the specification asks for
  SemVer comparison "when packages follow SemVer", but neither says which subset,
  how non-SemVer versions order, or what `xyz@1.2` and dependency constraints mean.
  Separately, the first Rust code that compares slices failed to link: rustc emits
  calls to `bcmp`, which sloplibc did not have.
- **Choices** (full rules in docs/spam/README.md, "Formats and versions"):
  - TOML subset: strings, 64-bit integers, booleans, arrays, inline tables, tables,
    arrays of tables, dotted keys. Floats, dates and times, multi-line strings and
    non-decimal integers are rejected as unsupported: nothing SPAM reads needs them,
    and an error is better than a guess. Every redefinition is an error.
  - JSON: RFC 8259 with duplicate keys rejected (two readers could otherwise see
    different values), numbers kept as text (sizes are 64-bit integers; no rounding
    through floating point), and sorted keys on output so the same metadata always
    gives the same bytes to sign.
  - Versions: SemVer 2.0.0 precedence for SemVer versions; the Debian/RPM convention
    for the rest (letters after a number sort later, `~` starts a pre-release), with
    both kinds placed in one element order so the order stays total and transitive
    across them. The first draft let letters sort before the end of a version, which
    put `9.6p1` before `9.6` and was inconsistent with SemVer's pre-release rule; the
    unit and fuzz tests now check sequences of both kinds.
  - Constraints: a bare version is a prefix (`1.2` = the 1.2 series, what the
    specification's `xyz@1.2` needs); `=` is exact; `>`, `>=`, `<`, `<=`; `^` and `~`
    for SemVer as in common package managers. Pre-releases match only constraints that
    name a pre-release of the same MAJOR.MINOR.PATCH.
  - Limits on hostile input: JSON depth 64, TOML depth and key parts 32, versions and
    constraints 128 characters, 16 comparators.
  - `bcmp` is added to C sloplibc (`string.c`) with a libc-test case. It is a compiler
    helper like `memcpy`: the audit's check 7 already requires it to come from
    `build/`, and `compiler_builtins` must not supply it.
- **Review of #77 (2026-12-05):** three version bugs fixed, each with regression
  cases that the old code failed (checked with a probe against the old library):
  pre-releases were excluded from constraints only in SemVer form, so `*` and
  `>=1.0` matched `2.0~rc1` (now any `~` version is a pre-release); malformed SemVer
  such as `1.0.0-rc_1` fell back to a generic version that sorts after `1.0.0` (now
  an error, `BadSemver`); `=1.2` matched no SemVer version (now a short SemVer bound
  is filled with zeros for `=`, so `=1.2` is `=1.2.0`; an error was considered but
  would make exact pins of generic versions such as `=9.6` impossible, and series
  semantics would duplicate the prefix form). Also: JSON numbers are a validated
  type, so the writer cannot emit invalid JSON; JSON error columns count characters
  like TOML's; signatures cover written bytes only; `bcmp` relies on `-fno-builtin`.
- **Consequences:** a recipe that needs a float or a date cannot be written in
  `package.toml` until the subset grows (a new decision). `^` and `~` match only
  SemVer versions (three-part), as bound and as candidate.

## D-089 — Resolve signed local candidates as one profile transaction

- **Date:** 2026-12-06. **Status:** implemented on `codex/spam-dependencies`;
  validation is recorded in STATUS.md.
- **Problem:** item #6 needs real dependency candidates before repositories (#9),
  a metadata grammar, complete graphs for safe removal, and compatibility with #5.
- **Owner choices:** repeatable `--with FILE.slpkg` candidates, all verified with
  the explicit `--key`, preferring installed packages; dependency strings `name`
  or `name@CONSTRAINT`; `[package] provides = ['capability@VERSION']` and
  `conflicts = ['name@CONSTRAINT']`; optional dependencies enabled with
  `--with-optional`; build dependencies stay separate until the build system.
- **Implementation:** bounded backtracking using the existing Version/VersionReq,
  one active version per name, exact requested archive, all other installed names
  retained. Existing candidates precede supplied versions (descending Version,
  then name/digest). Choose an acyclic provider for every runtime/selected-optional
  edge, detect conflicts in either direction, and reject unsatisfiable graphs.
  Stage every chosen object and publish one complete generation. Preview all
  changes; preserve existing reasons/protection and explicit promotion semantics.
- **Compatibility:** reconstruct edges from signed retained archives under the
  state lock rather than duplicating dependency metadata into the database.
  Version 2 adds only a per-record `with_optional` boolean. Read version 1 as false;
  reads never rewrite it, real mutations publish v2 while keeping old generations.
  Optional selection survives reinstall/replacement; build arrays are validated
  but never treated as runtime dependencies. No runtime or build dependency added.
- **Removal:** validate the remaining complete graph before explicit removal.
  Autoremove retains the transitive closure of all explicit/protected roots in
  this state/profile, then publishes all unreachable dependency removals once.
  Neither operation deletes store data, historical generations or unmanaged files.
- **Bounds:** at most 128 MiB supplied archive bytes per invocation, 512 candidates,
  4,096 combined metadata entries, 256 active packages, and 100,000 search/provider
  attempts shared across the solver's graph checks. A limit is an explicit error,
  never a reason to publish a partial solution. Unsupported named/system profiles
  still fail; multiple versions, repositories and build environments remain later
  work. The resolver is original Rust in the existing no_std runtime (D-065).
- **Regression coverage:** recursive/diamond graphs, a separate exhaustive version
  constraint oracle, missing/transitive/incompatible dependencies, cycles and
  alternate virtual providers, bidirectional conflicts, installed-version preference
  and replacement, optional persistence, explicit promotion, protected reachability,
  independent state, v1/v2 parsing, and generated dependency metadata/argument inputs.
  Expanded CLI interruption tests cover all 24 three-package-install and 9 autoremove
  checkpoints, both error and self-SIGKILL, followed by check and normal retry.
  A new CLI regression first observed `--with` consuming `--json` as its filename;
  option values now refuse a following long option with a usage error.
  Validation: `make check` PASS (2,952 unit checks, nine 12,000-input fuzz
  families, 1,046 CLI/fixture commands, 186 C/12 Rust analysis, ELF audits and
  two-clean-build reproducibility); full `make run-tests` PASS, all 20 suites,
  including 39 core ordinary-user checks and the final UBSan persistent root.
  The isolated version-check mutant failed 19 unit checks; disabling alternate
  provider expansion failed its dedicated regression (one check). No working
  source was changed by the mutation experiments. Logs are listed in STATUS.md.

## D-090 — Several installed versions, automatic aliases, use and pin

- **Date:** 2026-12-06. **Status:** the owner answered the item #7 questions on
  2026-12-06 (owner-approved choices below); implemented for Stage 8 #7 on
  `stage8-7-versions`. Validation is recorded in STATUS.md.
- **Problem:** specification §5 requires several versions of one package side by
  side, automatic aliases, `use`/`current`/`versions`/`pin`/`unpin` and
  `install NAME@SERIES`. Items #5/#6 kept one active version per name: install
  replaced it, the database keyed records by name and the resolver allowed one
  version per name. Item #7 needs an explicit active-version model, an on-disk
  alias view, dependency rules for several versions and a new database schema.
- **Options the owner chose between:** whether an explicit install changes the
  default or only `use` does; aliases as a per-profile symlink directory or a
  restructured `store/NAME/VERSION/`; whether dependencies may use non-default
  versions; what `pin` holds; how a bare `remove NAME` behaves with several
  versions; whether pre-releases enter partial aliases; whether `install xyz@1`
  works before repositories; whether a package may conflict with its own name's
  versions; and whether the development database formats 1/2 stay readable.
- **Owner decisions (approved 2026-12-06):**
  1. A version the user explicitly installs becomes that name's default unless the
     name is pinned. Versions installed only as dependencies never change an
     existing default. The first installed version of a name is its default.
  2. A per-generation `aliases/` directory holds only symlinks to whole version
     roots, e.g. `STATE/current/aliases/xyz@1/bin/prog`. Only the default
     version's files are merged into `tree/`; other versions stay installed
     (records, audited store objects) and are reached through aliases.
  3. The content-addressed `store/<archive SHA-256>/` objects of D-097 stay;
     aliases provide the name/version view (no `store/xyz/1.2.3/` layout).
  4. A requirement is satisfied by any installed matching version, default or
     not. The resolver adds a second version instead of replacing an installed one.
  5. `pin NAME@VERSION` selects that version and holds it: installs do not switch
     the default, `use` to another version is refused, and `remove`/`autoremove`
     of the pinned version are refused/skipped until `unpin`. `pin NAME` pins the
     current default. `unpin NAME` only clears the hold.
  6. `remove xyz` with several versions installed is refused as ambiguous; the
     user writes `xyz@VERSION`. *Recommended default, the owner answered 6.a
     without commenting on it:* when the default version is removed and others
     remain, the newest remaining version (a release preferred over
     pre-releases) becomes the default, and the plan says so.
  7. `xyz@1` / `xyz@1.2` point at a pre-release only when that series has no
     release version.
  8. `spam install xyz@1` / `xyz@1.2` works now over the installed versions plus
     `--with FILE` candidates, picking the newest match. Repository lookup joins
     in #9; nothing else is searched.
  9. A package may declare a conflict with other versions of its own name
     (`conflicts = ['xyz@<2']` in xyz 2.0); such versions are never installed
     together.
  10. Nothing has been released, so database formats 1 and 2 need not stay
      readable. Format 3 is the only one read and written; an old or unknown
      format gives one explicit error, never a silent reinterpretation or an
      automatic rewrite. This **supersedes D-089's "v1 stays readable"**: the old
      read paths are removed and the tests that encoded v1/v2 readability were
      changed deliberately to require the refusal.
- **Assumptions shown to the owner without objection (treated as agreed):**
  reason, protection and `with_optional` are tracked per installed version (per
  record); a bare `NAME` in queries and marks means the default version; `deps`,
  `rdeps` and `graph` always print `name@version` in human and JSON output (a
  format change from #6); `list xyz` shows that name's versions with reason,
  default and pin markers, and `versions xyz` adds the alias table (available
  repository versions join in #9); a different archive with an already installed
  name@version replaces that one record; the 256-package bound counts every
  installed version.
- **Implementation choices (agent, within the decisions above):**
  - Database format 3: records unique and sorted by (name, Version order);
    a `selections` array, sorted by name, holds exactly one
    `{name, default, pinned}` per installed name, and `default` must be an
    installed version. The format number is checked before the object shape.
    `name@version` must fit one 255-byte path component (NAME_MAX); longer
    identities are refused at parse and install time.
  - Alias table (`spam/src/versions.rs`, pure): `name` -> the default's exact
    entry; `name@V` -> `STATE/store/<digest>/root` for every installed V;
    `name@M` and `name@M.m` for SemVer versions -> the exact entry of the newest
    member of that series, a release preferred. Generic (non-SemVer) versions get
    only their exact entry. An installed exact version whose text equals a series
    key (generic `1` beside SemVer `1.2.3`) wins over the series, following §5.1
    "fully qualified versions identify exact versions". Build metadata is not a
    pre-release; equal-precedence versions order by text (D-067).
  - `aliases/` is built, synced and published inside the generation directory
    with the one `current` rename (new checkpoint `aliases-written`); `check`,
    `verify` and every pre-mutation audit compare it exactly (mode 0700, owner,
    no missing/extra entry, exact link text), like `tree/`.
  - The default-version policy is one pure function, `versions::reselect`, used by
    install, remove and autoremove; `use`/`pin`/`unpin` edit the selection and
    validate the new merged tree (file conflicts and the merged link graph) before
    anything is staged. Autoremove roots are explicit, protected and pinned records.
  - Resolver: an identity is name plus exact version text; installed records are
    fixed members of the selection; candidates are added by identity. Graph
    reconstruction chooses, among versions of one name that satisfy a requirement,
    the newest (after real names before virtual providers), independent of the
    default; autoremove therefore removes an older dependency version once a newer
    matching one serves the same requirement.
  - Commands: `install FILE|NAME[@SPEC]` (an argument containing `/` or ending in
    `.slpkg` is an archive; `--key` is required exactly when an archive is
    supplied), `list [NAME]`, `versions NAME`, `current NAME`, `use NAME@SPEC`,
    `pin NAME[@SPEC]`, `unpin NAME`; every NAME argument of the existing commands
    also accepts `NAME@SPEC`. New error codes `ambiguous` and `pinned` (exit 1).
    Plans add `default` (`from`/`to`), `pin` and `unpin` actions and a `default`
    flag on install/replace entries.
- **Why:** these follow the owner's answers. Symlink aliases keep D-097's single
  commit point and audits; a per-name selection table makes the invariants
  (one default per name, default installed) checkable at parse time; isolating the
  policy and alias rules in pure functions lets them be tested exhaustively.
- **Regression coverage:** unit cases for alias tables (specification example,
  pre-releases, build metadata, gaps, single and generic versions, exact-over-series),
  the default policy and pins, format-3 round trips, malformed selections, old
  formats refused with the defined error, multi-version and self-conflict
  resolution. Three new 12,000-input fuzz families: `NAME@SPEC`, alias selection
  against a brute-force oracle with its own order key, and the multi-version
  resolver against a subset-enumeration oracle; the database family now proves no
  format-1/2 input is ever accepted. Real-CLI fixture tests and a fault matrix with
  an error and a self-SIGKILL at all 15 checkpoints of installing a second version
  and all 10 of `use`, `pin` and removing one of two versions; the QEMU selftest
  runs two versions through alias paths as uid/gid 1000.
- **Review fixes (2026-12-06, PR #106 review):**
  - Decision 5 is enforced for the last version of a name too: `reselect` refuses
    any change that drops a pinned selection's version, so `remove xyz` /
    `remove xyz@VERSION` of a pinned only version fail `pinned` with no change
    (before, the name and its pin silently disappeared). `autoremove` cannot reach
    it because pinned records are roots.
  - Mutations of installed records (`remove`, `use`, `pin`, `unpin`, `mark-*`,
    `protect`, `unprotect`, `autoremove`, and `install NAME[@SPEC]` without
    archives) open the state with `store::Access::Write`: a missing or inactive
    state is not created, but an existing one is locked and a stale pending
    pointer is recovered before planning. Only installs of archives create state.
  - Paths shown by `versions`, `current`, `files` and transaction output use the
    normalised state path (`store::normal`), the text the alias links contain;
    `owns` accepts the normalised and the given active-tree prefix.
- **Confirmed by the owner on 2026-12-06** (asked as follow-up questions after the
  implementation; each answer keeps the behaviour as implemented):
  - D. An `install` argument containing `/` or ending in `.slpkg` is an archive,
    anything else a package name; no flag is required for archives.
  - F. Non-SemVer versions (`2024.1`, `9.6p1`) get exact aliases only, no series
    aliases.
  - G. `pin xyz@2` while xyz is pinned to another version is refused until
    `unpin`.
  - H. When several installed versions satisfy one dependency, the edge counts as
    using the newest match, so `autoremove` drops an older version nothing else
    needs.
  - A. A default chosen with `use` keeps its reason: only explicit, protected and
    pinned records are `autoremove` roots, so `autoremove` may remove a default
    that is an unreachable dependency (the newest remaining version then becomes
    the default). Kept as implemented.
  - C. Bare `install NAME` picks the newest installed or `--with` version, marks
    it explicit and makes it the default (unless pinned). Kept as implemented.
  - E. An installed exact version whose text equals a series key (generic `1`
    beside `1.2.3`) wins over the series ("exact beats series"), for aliases and
    for every `NAME@SPEC` argument, `remove` included. Kept as implemented.
- **Decided by the owner on 2026-12-06** (changes the implementation):
  - B. `remove NAME@SERIES` whose series matches more than one installed version is
    refused as ambiguous, like a bare `remove NAME` with several versions: error
    code `ambiguous`, exit 1, the message lists the matching installed versions,
    nothing changes (also under `--dry-run`). A series matching exactly one
    installed version removes it; an exact version removes it (by E, an exact
    match beats the series). Only `remove` changes: `use`, `pin`, `install`,
    queries and marks still resolve a series to its alias target. Before, `remove
    xyz@1` with 1.1.0 and 1.2.3 installed removed 1.2.3. Implemented in
    `versions::find` (`Bare::Unique`); regression cases in `versions-cases.rs` and
    `spam-versions-test.py`.
- **Owner-approved amendment: alias trees (2026-12-06, PR #106 review).**
  - *Before:* decision 2 and the implementation choice above made each exact
    alias `NAME@VERSION` one symlink to its store object's root
    (`STATE/store/<digest>/root`).
  - *Review finding* (changes requested at `4cf2e8e`, `spam/src/aliases.rs:19`):
    an exact alias reached only that package's own files, so a valid relative
    link into a dependency failed. With `engine` providing `lib/engine` and
    `launch` depending on it and providing `bin/launch -> ../lib/engine`,
    `current/tree/bin/launch` ran but `current/aliases/launch/bin/launch` and
    `launch@1.0.0/bin/launch` failed with ENOENT, while `check` reported PASS.
    Reproduced locally on `4cf2e8e` by the new regression test (`FileNotFoundError:
    [Errno 2]` on `current/aliases/launch/bin/launch`).
  - *New rule (the owner's decision, relayed by the project member who forwards
    them):* each alias is its own small tree of links: the version's files plus
    the files of the packages it depends on. No package file is copied; aliases
    contain no package files and only reference immutable versioned
    installations. This replaces the part of decision 2 that made an exact alias a
    single symlink. `NAME`, `NAME@M` and `NAME@M.m` stay symlinks to the exact
    entry chosen by the alias rules.
  - *Implementation (agent, within that rule):*
    - Closure: the version plus every record reached through the dependency
      graph's edges (`resolver::graph`, rebuilt from the signed archives and each
      record's `with_optional`), each edge resolved to the version the graph
      uses (the newest installed match, real names before virtual providers;
      answer H). It is computed, not stored: the database stays format 3.
    - `aliases/NAME@VERSION/` (mode 0700) is built like `tree/` by the same
      function: real directories with their package modes, regular files as
      links to `STATE/store/<digest>/root/PATH`, package symlinks with their
      relative targets.
    - Validation reuses the active tree's code (`database::merge`: conflicts,
      shared directories only with equal modes, no file above another path, safe
      merged link graph); alias trees additionally require every link to resolve
      to an entry of the tree (`package::dangling`, the same resolver). It runs in
      `aliases::layout` at planning time (`install` before staging; `use`, `pin`,
      `remove`, `autoremove` in `Store::validated`) and again in `publish` before
      the generation directory exists. A failing alias tree refuses the operation
      with error code `conflict`, exit 1, a message naming
      `aliases/NAME@VERSION/PATH` and the packages involved, and no change on disk.
    - One commit point: the trees are built and synced inside the new generation
      (new checkpoint `alias-tree-written` once per exact alias, before
      `aliases-written`) before the single `current` rename.
    - `check` and the audit before every mutation first recompute the expected
      layout, so a link that would not resolve in its alias tree fails `check`
      (code `conflict`) even when the files on disk match, then compare every
      alias tree exactly like `tree/` (entries, type, link text, mode, owner,
      nothing extra, at every depth). `verify NAME@SPEC` checks that version's own
      tree completely, its own paths in every other alias tree containing it, and
      the partial aliases naming it.
    - Bounds, checked for all trees before any link validation and before
      staging: 4,096 entries below one exact alias (`an alias tree exceeds 4,096
      entries`; implied by the 4,096 manifest entries) and 65,536 filesystem
      entries in one generation's `aliases/` (`alias trees exceed 65,536 entries
      in one generation`), both error code `invalid`. *Measurement* (2026-12-06,
      this Mac's test VM under TCG with other VMs running, so absolute times are
      far slower than native and only the ratios matter; the same sets with the
      `4cf2e8e` binary as baseline; old generations pruned between steps by the
      measurement script): a realistic set of 8 libraries (30 files) and 32
      applications (20 files, closures of 3-5 packages) ends with 3,756 alias
      entries (baseline 160 symlinks); its 40th install took 64.1 s (baseline
      58.1 s), all 40 installs 1,118 s (893 s), `check` 13.5 s (10.1 s), a
      republish-only `mark-dependency` 49.2 s (40.7 s). A heavy set, one package
      of 1,000 files with 15 dependents, ends with 16,126 alias entries: last
      install 115.8 s (75.7 s), `check` 30.9 s (18.3 s), `mark-dependency` 90.3 s
      (55.4 s). The extra cost grows about linearly, roughly 2.5 ms per alias
      entry per operation under TCG. 65,536 is therefore about 17 times the
      realistic set and 4 times the heavy one, where an install would cost about
      2.5 minutes more under TCG than without alias trees; it still allows, for
      example, a 3,000-file library with 20 dependents. A 3,900-file package with
      15 dependents (about 62,000 entries) was not measurable here: its first
      install alone took 717 s under contention (no baseline run).
    - Link validation borrows paths instead of copying them (`package::View`):
      sloplibc's first-fit `malloc` walks every block, so copying each path of a
      65,536-entry layout made planning and the unit cases quadratic.
  - *Confirmed by the owner on 2026-12-06* (asked after the implementation; each
    answer keeps the behaviour as implemented):
    1. Two members of one version's dependency closure that provide the same path
       (other than a directory with equal modes) refuse the operation, for example
       an application whose two dependencies need different versions of a third
       package with the same file paths. Building that alias tree without the
       conflicting dependency files and reporting it was the alternative. Code:
       `aliases::refused`, called from `aliases::layout`.
    2. A link that does not resolve inside its own alias tree is refused, also
       when it dangles inside its own package or points into a package that is
       not a dependency (the active tree still permits such links). Before, such
       packages installed. This is what makes `check` fail on the finding's
       situation. Refusing only unsafe links (escapes, loops) in alias trees and
       accepting dangling ones was the alternative; `check` could then not detect
       a missing dependency path.
    3. Disk use: every retained generation now holds full alias trees, and old
       generations are kept until cleanup (#12). Each mutation therefore keeps up to
       65,536 alias entries plus the `tree/` entries (inodes) per generation; the
       realistic set above keeps about 4,700 per generation, against about 1,100
       before. A first, deeper-chained 40-package measurement set ran out of the
       test VM's 185,658 tmpfs inodes at its 36th install while every old
       generation was kept (the measurements above prune them). Accepted as it
       is until cleanup arrives with #12; scheduling #12 earlier was the
       alternative.
  - *Kept as before:* `versions NAME` still shows an exact entry as
    `NAME@VERSION -> STATE/store/<digest>/root` (the store object its own files
    link into) and its JSON `path` as `STATE/current/aliases/NAME@VERSION`;
    `files` of a non-default version lists paths under its alias tree.
- Open questions for item #7: none; the owner confirmed the three points of the
  alias tree amendment above on 2026-12-06.

## D-092 — SPAM's HTTP/1.1 client: redirects, mirrors and parallel downloads in one process

- **Date:** 2026-12-06. **Status:** implemented as a library (Stage 8 #10 part 1,
  PR #111); no `spam` command uses it yet. Local evidence is in STATUS.md; the
  full-suite evidence comes from CI.
- **Problem:** HTTP repositories (#10) need a download client. D-064/D-074 and
  docs/spam/README.md already fixed: part of SPAM, Rust `no_std` without crates, name lookup and
  TCP through sloplibc, its own read/write time limits, the 64 KiB resolver buffer
  on the heap, plain HTTP before HTTPS (#13). Trust never comes from the transport.
- **Owner decisions (owner-approved, 2026-12-06):**
  1. Redirects are followed, at most **5** per request.
  2. Mirrors are tried **in the configured order** when one fails.
  3. Parallel downloads run **in one process with non-blocking sockets**, like
     pacman: no worker processes or threads. The number of simultaneous downloads
     is a library parameter with a validated bound (1–16); the product default is
     **5** (as in pacman), applied by the integration PR.
- **Owner answers after the first review (owner-approved, 2026-12-06):**
  4. A redirect to `https://` fails **that mirror only** ("HTTPS is not supported
     yet"); the next mirror is tried.
  5. Redirects may go to **any host and port**, including loopback and private
     addresses (trust comes from signatures; docs/spam/README.md states it for the integration).
  6. Name lookup is **synchronous** for now (sloplibc has no asynchronous
     resolver); it pauses the other transfers for at most the time it may use.
  7. After a **cut connection**, the next mirror **continues from the bytes already
     received** (`Range`).
  8. **Wrong content from a mirror:** the library is given the expected size and
     SHA-256 (the caller has them from signed metadata) and verifies the whole file
     before reporting success; a mismatch counts as **that mirror failing**, the
     sink is emptied and **the next mirror starts again from zero**. With 7 this
     means a mixed or wrong file is caught and can never be reported as success,
     and every mirror is tried at most once.
  9. **Time limits stay per attempt**; there is no overall limit per download.
  10. A response with **no stated length** that ends when the server closes is
      accepted; with 8 the digest catches a short file.
- **Design (agent's, inside those decisions; RFC 9110/9112, RFC 3986):**
  - Modules: `url.rs` (strict `http://` URLs, RFC 3986 reference resolution),
    `http_response.rs` (incremental response parser, no I/O), `net.rs` (clock,
    resolver with the heap buffer, non-blocking connect), `http.rs` (request bytes,
    errors, limits, one transfer with redirects and verification), `download.rs`
    (jobs, mirrors, the `poll` scheduler). The C declarations live in
    `sloplibc::net` and `sloplibc::ffi` (streaming SHA-256 of slopcrypto, `fcntl`),
    identical to the headers. sloplibc's C code is unchanged; the non-blocking
    connect is done in Rust over `socket`/`connect`/`getsockopt(SO_ERROR)` with
    `slop_tcp_connect`'s rules: every address in order, each with an equal share of
    the connect time left; a `socket()` failure other than descriptor or memory
    exhaustion (`EMFILE`, `ENFILE`, `ENOBUFS`, `ENOMEM`, which end the job) fails
    only that address, for example `EAFNOSUPPORT` on a kernel without IPv6.
  - Numbers from the network are never used in unchecked arithmetic: lengths,
    chunk sizes and `Content-Range` values are parsed with overflow checks (any
    number of leading zeros, refused above 2^64-1), the range end and length are
    derived with checked operations, writes check `written + n` against the bound,
    and deadlines use saturating additions; a value that cannot be represented ends
    that attempt with a protocol error, never an abort or a wrap.
  - Sinks: a regular file each (pipes, devices and sockets are refused: they cannot
    be truncated, resumed or verified), and no two jobs may write the same file:
    the same descriptor or distinct descriptors with the same device and inode
    (opened twice, a hard link, a `dup`) refuse the whole run before any sink is
    truncated or written (review of PR #111).
  - Jobs: `Content::Known { size, sha256 }` for everything signed metadata
    describes (packages, every file a snapshot lists); the sink must be open
    read-write so the file can be hashed. `Content::Bounded { max_size }` exists
    for a file whose size and digest nobody can know beforehand (TUF-style
    timestamp metadata, which the repository client bounds and verifies itself).
  - Requests: `GET` only, origin-form target, `Host`, a fixed `User-Agent: spam`
    (no user, machine or version data), `Accept-Encoding: identity`, `Range:
    bytes=N-` when resuming, `Connection: close`. One connection per request.
  - Responses are hostile input. Bounds: head 16 KiB, 64 fields, 4 interim 1xx
    responses, chunk line 1 KiB, trailer 4 KiB / 16 fields, URLs 4 KiB. CRLF only;
    a bare CR/LF, obs-fold, whitespace before a colon, `Content-Length` together
    with `Transfer-Encoding`, repeated or list-valued `Content-Length` (even with
    equal values), any transfer coding other than a single `chunked`, `chunked` in
    HTTP/1.0 and 101 each have their own error. Empty list elements, leading zeros
    in lengths and chunk sizes, and an empty port are accepted as RFC 9110/3986
    require. No body for 1xx/204/304. Bytes after a complete message are not read.
    A `Content-Encoding` other than identity is refused.
  - Time limits per attempt from the monotonic clock: connect (lookup plus all
    addresses), idle (no byte sent or received) and total (the attempt with its
    redirects, lookups included: a lookup gets the smaller of the connect and the
    total time left), each 1 ms–24 h; defaults 15 s, 30 s and 1 h. The total limit
    is checked on every readiness event, so a peer that keeps the socket busy
    cannot outlive it. The clock is read again before each transfer is handled.
  - Redirects: 301/302/303/307/308 with exactly one `Location`, resolved against
    the current URL per RFC 3986 §5.2; a URL already visited in the chain is a
    loop; the 6th redirect fails; `Range` is carried to the target.
  - Success: the sink never exceeds the size bound (a stated length above it fails
    before any body byte is written; otherwise the first byte past it fails). A
    `Content-Length` body succeeds only when complete, a chunked body only after its
    last chunk, a 206 only when it reaches its `Content-Range` end; a
    close-delimited body ends when the server closes (answer 10). For
    `Content::Known` every success is then checked against the size and SHA-256
    of the whole sink, including bytes kept from an earlier attempt and the `416`
    and `200`-restart paths; `Content::Bounded` relies on the caller's check.
  - Resume: the sink's present length N is requested with `Range: bytes=N-`. A 206
    must have one `Content-Range: bytes N-L/C` with `L+1 = C` (or `C = *`) and a
    matching `Content-Length`; `L+1` must fit in 64 bits (review of PR #111: `L =
    2^64-1` with `C = *` used to overflow and abort the program). A 200 restarts the file from zero. A 416 with `bytes
    */N` equal to the sink's length completes the download (verified as above);
    any other 416 fetches the whole file once. A sink longer than the bound is
    truncated first. There is no `If-Range`; verification catches mixed content.
  - After a failed attempt the sink holds: nothing after a mismatch; the received
    prefix after a cut (I/O error, idle or total time-out, the server closing
    early, including a close-delimited 206 that stops short); its own previous
    content unchanged after a sink error (it cannot be trusted to truncate); its
    length before the attempt after any other failure (including local ones). The
    observer gets that length as a progress event. If `run` itself fails (`poll`
    or the clock), the sinks of the running transfers keep what they held, never
    above their bound and never reported complete.
  - Mirrors: a job has 1–16 URLs (`Url::child` builds them from base URLs). Every
    failure that belongs to the mirror moves on to the next URL; a local failure
    (sink I/O, socket exhaustion, `poll`, clock, an unusable hosts file or
    resolv.conf, invalid arguments) ends the job at once. A job therefore takes at
    most mirrors × total limit (plus hashing the file), and a run with J jobs and
    concurrency C at most ⌈J/C⌉ times that in the worst case.
  - Scheduler: up to N transfers; one `poll` over all sockets; ready descriptors are
    handled before expired deadlines. Events report attempts, redirects, progress,
    mirror failures and completion; hashing a finished file and a lookup block the
    loop while they run.
- **Not implemented (not asked for by the specification):** HTTPS (#13), proxies,
  cookies, authentication, content codings, keep-alive and connection pooling,
  pipelining, HTTP/2, `If-Range`/conditional requests, retries on the same mirror,
  IDNs, IPv6 zone identifiers, host names with a trailing dot, and bare-LF line
  ends (RFC 9112 allows accepting them; refused as a deliberate limit). URLs with
  user information are refused.
- **Why:** the smallest client that meets the owner's decisions and the
  specification's download features (§11, §14) while treating every byte from the
  network as hostile; the parser has no I/O so it can be tested exhaustively.
- **Consequences:** the integration PR adds repository use (passing size and
  SHA-256 from signed metadata), the cache paths and `.part` file policy, the
  concurrency default of 5, progress rendering, and the QEMU end-to-end test of
  criterion 7. No open owner question remains.

## D-093 — SPAM scopes, named profiles and executable integration

- **Date:** 2026-12-06. **Status:** the owner answered the item #8 questions on
  2026-12-06 (owner-approved choices 1–13 below); implemented for Stage 8 #8 on
  `stage8-8-profiles`. Answers to the open and review questions were relayed later
  that day (see their provenance below) and are implemented with the PR #110
  review fixes. Validation is recorded in STATUS.md.
- **Problem:** specification §4.1, §4.2 and §15 require a user scope that never
  needs root, a system scope for every user, independent profiles with their own
  dependency graphs, reasons and version selections, and executables reachable on
  `PATH`. Items #5–#7 had one private state directory with a single `current`
  pointer at its top, no profiles, no system scope and no `PATH` integration.
- **Options the owner chose between:** one store per scope or per profile; keeping
  or migrating the pre-profile layout; `/var/lib/spam` or `/var/lib/slop/spam` for
  system state; symlinks in `~/.local/bin` versus only printing the profile's bin
  directory; how system executables reach `PATH` (per-file links in `/bin` or
  `/usr/local/bin`, or the profile's bin directory itself); what root without a
  scope flag means; whether scopes see each other's packages; profile commands; how
  `profile remove` of a non-empty profile is confirmed; which sessions get the
  system profile on `PATH`.
- **Owner decisions (approved 2026-12-06):**
  1. One store per scope, shared by that scope's profiles, plus
     `profiles/NAME/{generations,current}` per profile; each profile keeps its own
     database, default versions, pins, reasons and `aliases/`.
  2. No compatibility with the layout of #5–#7 (`STATE/current`,
     `STATE/generations`): nothing was released. It is neither read nor migrated;
     it gives one explicit error.
  3. System state lives in `/var/lib/spam/` (SPAM should also run on other
     distributions), an exception to ARCHITECTURE.md's `/var/lib/slop/<component>/`
     rule, noted there.
  4. User executables: SPAM manages symlinks in `~/.local/bin` and touches only links
     it created. *Recommended default, the owner answered 4.a without commenting on
     it:* if a foreign file or link with the same name already exists there, the
     install is refused.
  5. `login`'s default `PATH` changes so installed programs are found.
  6. System executables: the system `default` profile's `current/tree/bin` is on
     everyone's `PATH`, so it switches atomically with the generation; no per-file
     links in `/bin` or `/usr/local/bin`.
  7. Root running `spam` with no scope flag uses the system scope; an ordinary user
     uses their user scope. `--user`/`--system` select explicitly; `--system` as a
     non-root user is refused with a clear message; `spam` never escalates and is
     never setuid.
  8. Scopes are fully independent for dependencies: a user-scope install never
     counts a system package as satisfying a requirement, and no operation modifies
     another scope or profile to satisfy a dependency.
  9. `spam profile list`, `spam profile create NAME`, `spam profile remove NAME` and
     `--profile NAME` on every command. `default` is always the active profile and
     the only one linked into `~/.local/bin` (user scope) or on `PATH` (system
     scope). There is no "switch active profile" command; `spam env` (#12) will be
     a named profile plus a shell and is not built now.
  10. System-scope packages whose files are not world-readable are refused (the
      counterpart of D-097's owner-readable rule).
  11. `PATH` order: the user's `~/.local/bin`, then the system profile's bin
      directory, then `/bin`.
  12. `spam profile remove NAME` of a profile that still has packages needs `--yes`;
      without it the removal is refused.
  13. Only login sessions get the system profile on `PATH`; services started by
      slopinit keep their `PATH` (`/bin`).
- **Implementation choices (agent, within the decisions above):**
  - Layout: `STATE/.lock`, `STATE/store/<archive SHA-256>/` (shared, unchanged),
    `STATE/profiles/NAME/{current, current.next, generations/g-HEX/}`; the default
    user profile also has `links.json`. Generations, aliases and store links are as
    in D-097/D-090, with store paths still `STATE/store/...`: since the D-090
    amendment each exact alias `aliases/NAME@VERSION/` is a tree of links (the
    version's files plus its dependency closure) inside the profile's generation,
    and its file links point into the scope's shared store with the same
    normalised state path as `tree/`. The exact alias directories get the scope's
    directory mode (0700 user, 0755 system) and owner, and every audit (`check`,
    `verify`, pre-mutation, and an ordinary user's read-only system query, which
    reads them without the lock) compares them against the scope's owner and
    modes; the alias limits (4,096 entries per tree, 65,536 per generation) apply
    per profile generation. `~/.local/bin` links go through `current/tree/bin`
    and never into `aliases/`. `STATE/current`,
    `STATE/current.next` or `STATE/generations` at the top give the error code
    `unsupported-layout` (exit 1) for every command, before anything is created.
  - Scope selection is one pure function (`scope::select`). `--user` and `--system`
    together are a usage error (exit 2); `--system` as non-root is error code
    `permission` (exit 1; before #8 it was a usage error). `--root DIR` keeps
    selecting an independent state directory (same layout) and never links into
    `~/.local/bin`; only the user scope's default profile at its default state
    directory does.
  - Profile names: 1–64 ASCII letters, digits, `.`, `_`, `-`, starting with a letter
    or digit. A named profile must be created first (`not-found` otherwise, nothing
    created); `default` is created on first install. `profile create` stages
    `profiles/.create-HEX/` (with `generations/`) and renames it to `NAME`;
    `profile remove` audits the profile like every mutation, refuses `default`
    (`invalid`), needs `--yes` while packages remain (`confirm`), and renames it to
    `profiles/.removed-NAME-HEX/`. Each rename is the single commit point; nothing
    is deleted recursively (cleanup is #12). Entries starting with `.` are never
    profiles. New error codes: `exists`, `permission`, `confirm`,
    `unsupported-layout`, `links-incomplete`.
  - Locking: one nonblocking scope-wide lock (`STATE/.lock`) for every profile and
    the shared store, so two profiles of one scope are never changed concurrently
    (the second gets `busy`). Store objects stay immutable once published and are
    reused by digest after an audit, so one profile's operation never modifies an
    object another profile uses; the pre-mutation audit, `verify` and `check` keep
    their per-profile meaning.
  - Executable links: `~/.local/bin/NAME -> STATE/profiles/default/current/tree/bin/NAME`
    for every NAME whose lookup `tree/bin/NAME` ends at a regular file (revised by
    the PR #110 re-review fix below). Because the
    text goes through `current`, only added and removed names are relinked. The
    pure planner `links::decide` classifies each entry as missing, SPAM's (a symlink
    of the caller with exactly that text) or other; the rule it applies and the
    record format were revised by the PR #110 review fixes (below). The plan is
    computed before staging, so a refusal changes nothing. The record is written
    ahead (checkpoint `links-intent`); after the rename SPAM removes and adds
    links (`links-removed`, `links-added`) and then records exactly the linked
    names (`links-recorded`). A failure after the commit is `links-incomplete`
    (exit 1). `check` (which opens the state for writing for the owner of the
    scope) and the next mutation repair the links from the record; `check`
    reports what it repaired (`repaired`). `~/.local/bin` is created 0700 when
    missing. Plans show `link`/`unlink`/`adopt`/`release` actions.
  - System scope (`Policy::Shared`): state root, profiles, generations, trees,
    aliases and store objects are owned by root with mode exactly 0755, files 0644,
    the lock 0600 (root only, so no user can hold it). Missing ancestors are
    created 0755, and every component of `/var/lib/spam` itself must be
    searchable by everyone (its programs are on every `PATH`); an explicit
    `--root` under the system scope is not on anyone's `PATH` and is exempt, so
    test states under a private build directory (CI's root job builds in
    `/root/slopinux`) work. An extracted
    store root is set to 0755. Decision 10 is enforced at install time, before
    staging: files must be readable by all (0444), directories readable and
    searchable by all (0555), and nothing may be group- or other-writable (system
    files are on every user's `PATH`). The user-scope rules of D-097/D-088 are
    unchanged.
  - `login` builds `PATH` with `auth_login_path` (slopuser/auth.c):
    `HOME/.local/bin:/var/lib/spam/profiles/default/current/tree/bin:/bin`; the user
    entry is left out for a home that is not absolute or contains `:` or a control
    character, and (answer d) for a home of `/` or one that is not a directory
    owned by the account. slopinit's service `PATH` is unchanged.
- **Why:** these follow the owner's answers. The scope lock is the simplest correct
  choice with a shared store and future cleanup; the write-ahead record is what
  lets SPAM tell its own links from foreign ones after any crash without a second
  commit point.
- **Regression coverage:** unit cases for scope selection, profile names, paths,
  link planning, the link record and the old layout; three new 12,000-input fuzz
  families (profile names and HOME paths, link planning against a set-based oracle
  with an applied-state check, link records) and new argument invariants;
  real-CLI fixture tests and fault matrices (install into a named profile,
  install adding a link, remove deleting a link, profile create, profile remove,
  each with an error and a self-SIGKILL at every checkpoint); the QEMU selftest
  runs the system scope as root and uses it as uid/gid 1000 through `login`'s
  `PATH`. Host suites must never touch `/var/lib/spam`, also as uid 0 (CI's
  `make check (root)` job): as root every host invocation must pass its own
  `--root` or `--user` (root's own user scope under the test `HOME`, answer J;
  the runner raises otherwise), and `/var/lib/spam` is compared by lstat metadata
  before and after `spam-core` (so a non-root run beside a real, root-owned
  `/var/lib/spam` works). The PR #110 review fixes added: a deterministic
  remove/install interleaving held at a checkpoint (`SPAM_TEST_HOLD` in the fault
  CLI), a matrix where the user creates a file with the pending name or an
  unrelated name after an error or SIGKILL at every link checkpoint, released,
  adopted and damaged-record cases, unusable `~/.local/bin` cases, the first
  install refusal, record-limit unit cases and an encode/parse property in the
  record fuzz family; in QEMU: read-only system queries as uid 1000, root's
  `--user`, setuid and setgid copies, a `~/.local/bin` owned by another user, a
  `HOME` in another user's home and a group-writable system directory.
- **Answers to the open questions I–N and the review questions (a)–(h), dated
  2026-12-06.** Provenance: these answers reached the implementing agent from the
  managing agent, which attributed them to the owner through the project member
  who forwards the owner's decisions (the same route as decisions 1–13). The
  implementing agent did not see the owner's own message; the owner should
  confirm this list when reviewing PR #110. Recorded as relayed:
  - I. Ordinary users may run read-only queries against the system scope (`list`,
    `info`, `files`, `owns`, `versions`, `current`, `deps`, `rdeps`, `graph`,
    `verify`, `check`, `profile list`); every change stays refused (`permission`).
    Implemented: `scope::select` allows `--system` for an ordinary user only for
    commands that change nothing. Such a reader opens the state without the
    root-only lock, never recovers or writes, and reads the `current` pointer
    once, working from that generation's immutable files, so it sees root's state
    before or after a commit and is never `busy`; state ownership is checked
    against root (`Policy::owner`). `check` as such a reader audits and reports
    `read_only` and `pending_pointer` without repairing. QEMU proves it as uid 1000
    while root holds the lock with a pending pointer and after root installs.
  - J. `--user` for root means root's own user scope under root's `HOME`, with
    every user-scope rule. Implemented; the host suites as root now run the HOME
    cases through `--user` instead of skipping them.
  - K. The `default` profile can never be removed (as implemented).
  - L. System state is root-owned with directories 0755 and files 0644 (as
    implemented).
  - M. A state chosen with `--root DIR` never creates links in `~/.local/bin` (as
    implemented).
  - N. System-scope packages with files or directories writable by group or
    others are refused (as implemented; a QEMU case for a directory was added).
  - Named profiles in the system scope are fine (they follow from decision 9).
  - (a) When a user replaces or changes a link SPAM created, SPAM forgets that
    name, leaves the user's entry alone and continues; plans and `check` say which
    names were released and why; the name is linked again only once it is free and
    an operation wants it (an occupied name refuses only an operation that newly
    wants it, decision 4). Implemented with review item 2 as the one rule below.
  - (b) SPAM's exact link (owned by the caller, a symlink whose text is byte for
    byte SPAM's, for a name the current generation provides) missing from the
    record is adopted by `check`; a mutation that wants that name may adopt it on
    the same condition. Implementation choice within this answer: "wants" is read
    as "the generation the mutation makes current provides the name", so an
    install also adopts such a link for a name it adds (before, a `conflict`); a
    link with any other owner or text stays foreign.
  - (c) An unsafe (group/other-writable, wrong owner) or symlinked `~/.local/bin`
    refuses only operations that would add or remove a link there; others and
    `check` proceed, `check` reporting the condition. Implemented: an operation
    "would add or remove a link" when it changes the set of names the default
    profile provides in `bin/`; while the directory is unusable nothing in it is
    observed, created, removed or recorded.
  - (d) `login` does not put `<home>/.local/bin` on `PATH` when the home is `/` or
    is not owned by the account (no-follow stat of the home itself at login).
    A home that does not exist or cannot be examined counts as not owned, and so
    does a home that is a symbolic link or not a directory (first implemented as
    the conservative reading of the answer; confirmed by the owner on 2026-12-07,
    relayed by the project member who forwards the owner's decisions).
    Implemented in `auth_login_path`.
  - (e) Profile names stay case-sensitive (as implemented).
  - (f) `--root DIR` stays a state selector that never touches `~/.local/bin`,
    also when DIR is the default user state (as implemented; documented in
    docs/spam/README.md as a testing option).
  - (h) `spam check` may keep repairing the leftovers of an interrupted operation
    for the owner of a scope (as implemented), consistent with the read-only
    `check` of answer I.
  - No open questions remain for item #8.
- **PR #110 re-review fix (2026-12-07, implementation; the owner's rules are
  unchanged):** the names "directly in the merged tree's `bin/`" were taken from
  literal manifest paths starting with `bin/`, so a merged tree whose `bin` is a
  symlink (`toolpayload` provides `sbin/mytool`, `tool-layout` provides
  `bin -> sbin`) ran `tree/bin/mytool` but got no `~/.local/bin/mytool`, and
  `check` saw nothing wrong. Now `links::desired`, the one definition used by the
  link plan, the unusable-directory rule (answer c), `check`'s repair and adoption
  and the foreign-entry refusal, takes NAME when a lookup of `tree/bin/NAME`,
  resolved through the merged tree's links by the pure `database::resolve`
  (manifests only, the bounds of the link check every merged tree already passes:
  40 links, 8,192 components, no escape above the tree root), ends at a regular
  file. Consequences for literal entries, chosen for consistency with that lookup:
  a `bin/` link to a directory or a dangling `bin/` link is no longer a name (a
  link in `~/.local/bin` to it would not run anything); a `bin/` link to a file
  elsewhere still is. The owner confirmed this change for literal entries on
  2026-12-07 (relayed the same way). Alias trees derive no `bin/` names. A `bin` provided
  differently by two packages (a directory and a link, or two links) was and is a
  path conflict refused by the merge. No checkpoint count changed.
- **PR #110 second re-review fix (2026-12-07, P3, implementation; the owner's
  rules are unchanged):** the lookup above resolved `bin` and then the expanded
  prefix plus NAME, each with a fresh budget of 40 links, so a chain within the
  limit in each segment but over it end to end was linked and the link then
  failed with ELOOP. Starting a program as `~/.local/bin/NAME` is one kernel
  lookup with one budget of 40 links (Linux `MAXSYMLINKS`), and it follows
  exactly: (1) the generated link `~/.local/bin/NAME`; (2) the profile's
  `current -> generations/g-HEX`; (3) every link of the merged tree from
  `tree/bin` to the file (`bin` and any chain it starts, NAME and any chain it
  starts); (4) the tree's entry for a regular file, a link into
  `STATE/store/DIGEST/root/PATH`. No other link is on the path: SPAM refuses
  symbolic links in every component of `~/.local/bin` and of the state path, and
  generations, `tree/`, its directories and store objects are real directories
  with regular files. So `links::desired` now checks each name with one lookup of
  `bin/NAME` from the tree root (`database::resolve_within`) allowing at most
  40 − 3 = 37 links in the tree; a longer lookup is not a name, like any lookup
  that does not end at a regular file. Verified in the test VM: 37 links in the
  tree (40 in all) are linked and execute; 38 (41 in all, 20 + 18 per segment)
  are not linked, and a link with SPAM's text to them fails with ELOOP. The
  bound applies to `~/.local/bin` names only; programs run through
  `current/tree/bin` or alias trees are not linked by SPAM. No checkpoint count
  changed.
- **PR #110 review fixes (implementation, within the decisions above):**
  - One rule for `~/.local/bin` (review items 2, 3, 5; answers a–c). `links.json`
    (format 1, never released before) holds `directory`, sorted `links` (names
    SPAM linked or adopted) and `pending` (names it is about to link), at most
    4,096 names together and 1 MiB. `links::decide` sees the record, the names the
    active generation provides (C) and those the resulting generation provides
    (D): another entry at a name in D \ C refuses the operation as `conflict`; a
    recorded or pending name occupied by another entry is released (`replaced` or
    `occupied`) and the operation continues; SPAM's exact unrecorded link for a
    name in D is adopted (recorded as linked before the commit only when C
    provides it, otherwise as pending); a pending name counts as SPAM's only when
    C provides it and the entry is SPAM's link, so an interrupted operation never
    makes a name SPAM did not create look like its changed link. Before the
    pointer rename the record holds SPAM's kept and to-be-removed links in `links`
    and the names to create in `pending` (`links-intent`); afterwards exactly the
    linked names. The intent and final records are encoded at planning time, so a
    record SPAM could not read back is refused before staging. A damaged record
    refuses mutations (pointing at `check`) and `check` rebuilds it. An unusable
    `~/.local/bin` (a symlink or non-directory in its path, another owner,
    group/other writable, not examinable) refuses only operations with D ≠ C, with
    a message naming the directory and the reason; other operations proceed
    (`links-skipped`) and `check` warns. A state path with a symbolic link
    component is refused with a clear message instead of a raw errno.
  - A first install plans everything, including the link plan, before any state
    exists (review item 4): planning opens a missing profile without creating it;
    `commit` creates it and fails `busy` if another process installed in between.
  - `profile remove` takes the scope lock before it looks at the profile and
    decides existence, database, audit, package count and `--yes` under it
    (review item 1; maintainer review on PR #110). `profile create` and every
    other mutation already re-read their state under the lock.
  - `spam` refuses to run, before looking at any argument or environment
    variable, when the real and effective uid or gid differ (review item 6).

## D-096 — SPAM's native indexed `.slpkg` v1 container and bounded gzip

- Renumbered from D-086 on 2026-12-06: `main` had taken that number for a different decision.
- **Date:** 2026-12-06. **Status:** container architecture accepted by the owner in
  this session; encoding details chosen by the agent within Stage 8 #4 (D-064).
- **Problem:** packages need compression, random access, signatures over everything
  extracted, and a hostile-input parser that cannot write before verification.
- **Options:** gzip-compressed tar, or a native index with separate gzip streams.
  The owner chose the native indexed container after being shown both options.
- **Choice:** a fixed 32-byte little-endian header, bounded JSON index (including
  original TOML metadata and file checksums), contiguous per-file gzip streams, and
  a final Ed25519 signature. The exact v1 layout is in docs/spam/README.md. The signature covers
  a domain separator and SHA-256 of every preceding byte, including the header,
  index and compressed payload. Trust comes from an externally supplied public key;
  packages cannot grant trust to themselves. Unknown versions/flags, unknown index
  fields, unused payload bytes and trailing data are errors.
- **Compression:** original Rust implementations of [RFC 1951](https://www.rfc-editor.org/rfc/rfc1951)
  and [RFC 1952](https://www.rfc-editor.org/rfc/rfc1952), no
  dependencies. The decoder handles stored/fixed/dynamic DEFLATE, optional gzip
  fields (including FHCRC), and concatenated members. It bounds total output before
  appending/copying; ISIZE never authorises allocation. The deterministic writer
  uses fixed Huffman coding with a single previous candidate per three-byte hash
  (32 KiB window, 258-byte maximum match), or stored blocks if smaller. Dynamic
  Huffman *encoding* is unnecessary for compatibility; it is supported in decoding.
- **Extraction:** `verify` has no filesystem effects and returns an immutable
  `VerifiedPackage` only after all decompression and file checksums succeed. This
  initial implementation holds the package and verified file bytes in memory,
  bounded by 128 MiB compressed, 256 MiB unpacked, 1 MiB index and 4,096 entries.
  Extraction creates a new private root below a caller-controlled parent fd. All
  path components are opened with `O_DIRECTORY|O_NOFOLLOW`; regular files use
  `O_CREAT|O_EXCL|O_NOFOLLOW`. Explicit directory parents are required. Symlinks are
  created after regular files, and their graph is resolved (before handling `..`)
  to reject escapes and cycles. Directory modes are applied children-first at the
  end. Hard links, device nodes, FIFOs, sockets, set-ID/sticky bits, ownership and
  xattrs are not restored. Regular files, directories and safe relative symlinks
  are the complete v1 entry types.
- **Boundary:** an invalid/tampered archive cannot create even its destination root.
  A filesystem error during extraction can leave a private, unpublished staging
  directory. This is not a transaction or an install command. Stage 8 #5 must add
  atomic database/profile publication and recovery; #12 adds history/rollback.
  Parent directory selection and protection from hostile same-uid concurrent
  mutation are the caller's responsibility. Restrictive umasks may prevent opening
  a newly created directory; extraction reports that error rather than widening
  the process umask. File and final directory modes are explicitly set with fchmod.
- **Shared APIs:** C sloplibc adds openat/mkdirat/fstatat/unlinkat/renameat/symlinkat/
  readlinkat from the Linux ABI/man-pages, with no reuse of closed PR #78's code.
  SHA-256's existing streaming context/init/update/final become public without an
  ABI or algorithm change. Rust declares the C crypto APIs and filesystem calls it
  actually uses. The Rust-program Makefile macro accepts additional C archives;
  the ELF audit is unchanged. Crypto remains C (D-066).
- **Testing:** hand-made malformed gzip and signed archive cases, independent
  Python zlib/gzip/hashlib/JSON cross-checks, every-byte tampering through the full
  extraction path, generated signed/unsigned archive and gzip inputs, and the
  existing `spam-unit` QEMU image. Test probes are not the `spam` CLI and their
  fixed signing seed is test data only.

  The complete `spam-unit` boot took about 82 s under TCG (2,848 checks), so it has
  a dedicated `SPAM_UNIT_TIMEOUT` budget of 180 s; other suites retain `TIMEOUT`.
  This retains the exhaustive tampering tests in QEMU as well as on the host.

## D-097 — SPAM core uses a store and one atomic generation pointer

- Renumbered from D-087 on 2026-12-06: `main` had taken that number for a different decision.
- **Date:** 2026-12-06. **Status:** the owner accepted store-plus-generations and
  initially rejecting unreadable entries; remaining details are agent choices
  within Stage 8 #5 (D-064).
- **Problem:** local install/remove must publish a consistent file tree and package
  database from the first CLI milestone. A later rollback feature cannot repair an
  unsafe in-place database or a profile that changes before its transaction commits.
- **Options:** an in-place installation with an undo/recovery journal, or separate
  store objects and prepared generations switched by a single pointer rename.
  The owner chose the latter.
- **Layout:** the default user state is `$HOME/.local/share/spam`, or an explicit
  absolute `--root DIR`. `store/SHA256/` contains the exact signed `package.slpkg`
  and its extracted `root/`. `generations/g-HEX/` contains `database.json` and a
  complete `tree/`; `HEX` is 16 random bytes rendered as 32 lowercase hex digits.
  `current -> generations/g-HEX` is the only activation pointer. Regular active
  files are symlinks to the package's store root; package symlinks retain their
  relative targets; directories are merged only with identical permissions.
  SPAM never changes a published store object's contents. The owner can still
  modify them; audits detect this rather than describing the filesystem as immutable.
- **Atomicity:** under a nonblocking exclusive flock on a checked `.lock` file,
  validate the old state and plan the change. New package objects first occupy
  random `stage-HEX` directories, and are renamed to their content hash only after
  extraction and archive writing are complete and synced. Build and validate the
  complete new database/tree, sync files and directories, create `current.next`,
  sync its parent, then rename it over `current` and sync the parent again.
  The pointer rename is the commit point. A failure after it returns a distinct
  `commit-uncertain` error, never a claim that nothing changed. Both old and new
  generations are complete. Retry reads the actual pointer; a stale checked
  `current.next` is removed under the lock. Abandoned prepared directories and old
  generations/objects remain inactive and are retained, not recursively deleted.
  History, rollback UI and garbage collection are still #12.
- **Database:** version 1 JSON records the generation ID and sorted, unique package
  names, versions, archive SHA-256, accepted public key, base reason (explicit or
  dependency), a separate protected flag, and complete file/type/mode/size/hash/link
  manifests. Protection survives reason changes and replacement. Bounds: 8 MiB
  database, 256 active packages, 4,096 manifest entries across them, plus D-096's
  per-package bounds. Parsing validates schema, topology and the combined symlink
  graph; merging separately valid packages must not create an escape or cycle.
  Publication validates the serialised database and re-audits referenced store
  objects before creating its generation.
- **Trust and paths:** local install requires an explicit `--key FILE`, raw 32-byte
  Ed25519 public key or 64 lowercase hex characters with optional LF. No package
  grants trust to itself. Persist the accepted public key with its archive record
  so later checks verify the original signature. Keyrings, revocation and repository
  trust metadata remain #9. Key files must be bounded, single-link regular files,
  owned by root or the caller and not group/world writable. Their ancestors are
  opened one component at a time with no-follow directory descriptors and must
  belong to root or the caller without group/other write permission, except
  root-owned sticky ancestors such as /tmp. State roots and managed directories
  must be private and owned by the caller. Archives are opened nonblocking with
  no-follow and checked as bounded regular files before reading; FIFOs cannot hang.
  Arguments/state paths must be UTF-8. State paths reject dot components; trusted
  key paths allow `.` but reject `..`. Same-uid hostile concurrent mutation is
  outside the private-state boundary; foreign users and package bytes are not.
- **Preservation:** mutations audit stored bytes, modes, links and both trees first.
  Modified, missing or unmanaged active/store paths cause a refusal, with no
  replacement of the active generation. This initially refuses rather than
  merging user changes. Remove deactivates owned files; old data/generations remain
  on disk. A package cannot overwrite another package's file, and unknown user
  files are never deleted or silently hidden by a new generation.
- **Permission policy:** the owner accepted initially refusing regular files lacking
  owner-read and directories lacking owner-read/search. An ordinary user cannot
  checksum those after reopening without changing their permissions or gaining
  privilege. Refusal preserves package modes and meaningful verification; design
  support for those modes separately before widening this initial installation
  subset. The archive format itself is unchanged.
- **Milestone boundary:** one active version per name and one default user profile.
  Reinstalling an explicitly requested package promotes its base reason to explicit;
  installing a newer local archive replaces its active version atomically and
  preserves protection. `mark-dependency` records manual changes, but packages with
  runtime dependencies are refused until #6 implements resolution. Build/optional
  dependency metadata is preserved in the archive. Version aliases/multiple active
  versions are #7, named/system scopes and ~/.local/bin integration are #8. The
  core exposes executables through `STATE/current/tree/bin/` and prints that root.
  Root does not silently select system scope. There are no installation scripts.
- **Shared/build changes:** original C fdopendir adopts a readable directory fd on
  success and leaves it with the caller on error. Rust declares the exact C stat,
  dirent, directory, process and identity APIs it uses; ABI sizes/offsets are checked
  at compile time. Directory records are read within their variable d_reclen,
  never as a speculative 256-byte array beyond the kernel's returned record.
  The `spam` binary and library have separate dep-info/log/Clippy paths and explicit
  build-directory dependency lookup, avoiding target-name collisions and missing
  transitive rlibs; the ELF audit remains unchanged.
- **Testing:** the separately audited test-only CLI injects errors or self-SIGKILL
  at every checkpoint (14 install, 9 remove, 9 reason changes); production `spam`
  does not read those test environment variables. A successful retry must recover
  each cut while `check` accepts only a complete old or new generation. Test an
  actual EFBIG write failure too. The QEMU PID 1 integration drops children to
  uid/gid 1000, uses the real CLI and executes an installed original Slopinux ELF.
  Every new external parser (database and arguments) gets at least 12,000 generated
  inputs. Regression tests first detected malformed random IDs (an inferred i32
  array at a void-pointer FFI), then passed after using explicit u8 bytes; a
  writable-key-directory test first observed acceptance, then requires refusal.

  Validation 2026-12-06: full `make check` PASS (2,875 unit checks; 12,000 inputs
  each for eight parsers; 535 core fixture/CLI commands; 186 C sources and 12 Rust
  crates analysed), two clean builds byte-identical, and all 20 QEMU suites PASS
  including 24 real-CLI checks as uid/gid 1000. An isolated mutant that switched
  current immediately after generation mkdir was caught by the fault matrix when
  `check` found the incomplete generation; the working implementation was unchanged.
  The directory-fd and durability choices follow [fdopendir(3)](https://man7.org/linux/man-pages/man3/fdopendir.3.html),
  [rename(2)](https://man7.org/linux/man-pages/man2/rename.2.html) and
  [fsync(2)](https://man7.org/linux/man-pages/man2/fsync.2.html); no implementation
  source from another userspace was copied.

## D-119 — HTTPS in SPAM's HTTP client and download library (Stage 8 #13 part 5)

- **Date:** 2026-12-07 · **Status:** implemented as a library (branch
  `stage8-13e-https-download`, stacked on PR #125 with PR #111 merged in); no `spam`
  command uses it yet (part 6, D-120). The owners' decisions and answers below are
  binding; the implementation choices are the agent's, inside them; the owners
  answered the open questions on 2026-12-07 (below; question 1 changed the
  behaviour) and the remaining points on 2026-12-11 (questions 138, 139 and 144–146:
  ALPN changed back to a refusal, the alert before a reset built, the rest confirmed).
  Fix round 3 (2026-12-11): the maintainer's P2 of 2026-12-07 on `d2617c3`. The
  agent's choices awaiting the owners are marked as such. (D-110 to D-139 are
  reserved for Stage 8 #13; this entry is D-119.)
- **Problem:** `https://` URLs in the download library of D-092, using the TLS 1.3
  client of D-117 (sans-I/O) under the one-process, non-blocking `poll` loop, without
  ever fetching an `https://` URL in plaintext or from an unverified server, and with
  the limits of D-092 still holding at both layers.
- **Owners' decisions in force:** D-094 (TLS 1.3 only; suites, groups, certificate
  signatures; no CA certificates shipped: trust anchors come only from a file the user
  names, in the library a `TrustAnchors` value the caller passes; no revocation),
  D-110, D-115 and D-117 (key and certificate policy; the server name is always sent
  for DNS names and always verified against the host of the URL being fetched), D-092
  (at most 5 redirects to any host and port; mirrors in order; resume across mirrors;
  expected size and SHA-256 enforced; per-attempt limits only; one process,
  non-blocking). D-092 answer 4 ("a redirect to `https://` fails that mirror") was for
  the time before HTTPS existed: an `https://` redirect target is now followed like any
  other, with full certificate verification for the new host name. Trust in package
  content never comes from the transport (signatures and hashes); TLS is defence in
  depth and privacy and must still be correct.
- **Owners' answers of 2026-12-07** (relayed by the project member who forwards the
  owners' decisions):
  1. **The server drops the TCP connection without close_notify: an error only if the
     HTTP response was not complete by its own stated length; a complete response is
     accepted.** Precisely: with `Content-Length`, that many body bytes delivered by the
     TLS client as authenticated plaintext; chunked, the last chunk and the end of the
     trailer section seen. In every other case it is an error: a close-delimited body
     that ends without close_notify is a truncation, as is a transport end in the head,
     in a `Content-Length` body or in a chunk.
     *The agent's reading (recorded as such):* the answer covers a missing
     close_notify, not an authentication failure. A fatal TLS error after a complete
     response (a record that fails authentication, a fatal alert, any protocol error)
     still fails the attempt. To see such an error regardless of how TCP splits the
     server's last bytes, the client reads on after the complete response (below).
     **Confirmed 2026-12-11** (question 139, answer (b), relayed by the project member who forwards the owners' decisions, 2026-12-11).
  2. **A server that does not confirm ALPN "http/1.1" is refused** (question 138,
     answer (a), relayed by the project member who forwards the owners' decisions, 2026-12-11; "the code has to be changed back"). The
     refusal lives in the TLS client (PR #125, D-117 T-3: no_application_protocol,
     `Reason::NoApplicationProtocol`) and came to this branch with the merge of
     `stage8-13d-tls13`; the HTTP layer still never looks at the ALPN result. The
     handshake fails with `Error::Tls { error: TlsError::Fatal(Reason::NoApplicationProtocol), handshake: true }`
     (code `tls`; "TLS error: the server did not agree to http/1.1 (ALPN) (alert
     no_application_protocol sent)"): a mirror failure like every other TLS handshake
     refusal (a TLS 1.2-only server, a protocol error), so the next mirror is tried
     and nothing of the attempt is kept. *Earlier answer, 2026-12-07, replaced:* such
     a server was accepted and used for HTTP/1.1 (`Alpn::NotConfirmed`).
  3. Where the CA file is given: `spam repo add NAME URL --ca FILE`, stored for that
     repository; mirrors as `--mirror URL` (repeatable). Part 6's business (D-120).
- **Implementation choices (agent's), each with its reason:**
  - **Transport** (`spam/src/transport.rs`): a `Socket` trait (non-blocking `send` and
    `recv` with would-block as `None`; `Fd` implements it, the tests use a fake) and
    `TlsStream<S>` that owns the socket and the `sloptls::Client`. `flush` sends queued
    TLS output until the socket would block; `fill` does at most one `recv` and passes
    the bytes to the client; `read` returns decrypted data, `Wait` or `End`
    (close_notify) and never touches the socket; `handshake` is flush, one fill, flush.
    Bytes the client does not take (its back-pressure while decrypted data waits) stay
    in a `pending` buffer, and no `recv` happens while they wait, so it never holds more
    than one `recv`. `Stream` is `Plain(Fd)` or `Tls(Box<TlsStream<Fd>>)`.
    *When `pending` is used (fix round 1 after the review):* the client refuses bytes
    only while decrypted data waits and its input buffer (one record, 16,645 bytes) is
    full. `download::run` passes a 32 KiB buffer, so each `recv` is at most 16,384
    bytes, and the transfer reads every decrypted byte before the next `fill`: then
    the record that completes first frees at least as many bytes as were buffered
    before the `recv`, and the client always takes all of it. So with `download::run`
    the buffer stays empty; it is kept because `Transfer::on_ready` takes any buffer
    size (a public function; the seam fuzz uses up to 64 KiB) and the client's
    contract allows a partial take. The unit test "back-pressure" fills it with one
    64 KiB `recv` of several full records.
    Reason: one `recv` per readiness keeps every transfer's step bounded (fairness, and
    the total limit is checked between steps); reading everything the client holds
    before going back to `poll` means a readable socket that yields no plaintext gives
    `Wait`, and `poll` wakes the transfer again only when bytes arrive: no spin, no
    stall. The trait makes the transport testable with short reads and writes,
    would-block at every call and the end of the stream after every byte.
  - **Readiness:** handshake and receiving wait for POLLOUT while TLS output is queued
    and for POLLIN while input can help; while the request is sent, POLLOUT only (the
    server's tickets wait in the kernel, so a readable socket cannot wake the transfer
    in vain). After the request is sent, the transfer reads once at once, because data
    the TLS client already holds would not wake `poll`: a server may send its response
    with its Finished, before the request (TLS 1.3 allows server application data
    then); it arrives in the handshake's `recv` and nothing more comes on the socket
    (tested by the fixed fuzz cases "early response …"). Fix round 1 audited every
    phase change that follows a `recv` for records left in the client: Connecting →
    Handshaking (nothing received yet); Handshaking → Sending (records after the
    server's Finished stay in the client: the immediate read takes them); Receiving →
    Closing (the server's close_notify or alert may already be buffered behind the last
    data: the transfer now reads what the client holds when the response completes,
    before it waits, so a close_notify sent with the last data ends the connection at
    once instead of after the 2 s wait); a redirect or a restart (the old connection is
    dropped, its buffered bytes no longer matter); Closing (each step reads until
    `Wait`). Within a step, the receive loop reads until `Wait` or the end of the
    response.
  - **Order:** the request is passed to `Client::write` only in the `Sending` phase,
    which the transfer enters only when `handshake` reports the client `Connected`
    (chain validated for the URL's host, CertificateVerify and Finished verified);
    `Client::write` refuses before that anyway. Every `https://` request opens a new
    TCP connection and runs a full handshake (no reuse, no resumption: D-094).
  - **Host name:** `ServerName::parse(url.host())`, set in `begin_request` for the URL
    being fetched, so after a redirect it is the target's. The URL parser lower-cases
    the host and refuses a trailing dot and empty labels; sloptls compares
    case-insensitively and also refuses a trailing dot. An IP literal is a
    `ServerName::Ipv4`/`Ipv6`: no server_name is sent (RFC 6066) and the certificate
    needs an iPAddress entry (D-115 answer 1).
  - **No fallback:** any TLS failure fails the attempt with `Error::Tls`; nothing
    reconnects in plaintext, and a TLS failure is not a reason to try the next address
    of the same name either.
  - **Ends of responses, one decision** (`http::judge_tls_end(complete, end)`):
    close_notify is a proper end (the response parser then judges the framing, as at a
    plain EOF); a transport end without it or a reset are accepted only when the
    response is complete by its framing (answer 1); any other TLS failure is an error
    even then. Silence is not judged there: before a complete response the idle limit
    applies, and after it the closing wait just runs out (fix round 1 removed the
    `TlsEnd::Quiet` variant, whose "incomplete" row could not occur). A `Content-Length` or chunked response that completes moves the
    transfer to `Closing`: it queues close_notify, reads on and drops plaintext for at
    most `TLS_CLOSE_WAIT_MS` = 2 s (and at most the idle limit and the total limit),
    and then judges the end. Reason: the outcome does not depend on how TCP splits the
    server's last bytes, a server that keeps the connection open costs at most 2 s, and
    the decision lives in one function that a future answer changes in one place.
  - **What the sink keeps:** only plaintext the TLS client delivered. A transport end
    without close_notify before the response was complete (`tls-truncated`) keeps the
    received prefix for `Range` like any cut (D-092 answer 7); every other TLS failure
    cuts the sink back to its length before the attempt. Reason: conservative; those
    bytes were authenticated but the connection ended in a failure.
  - **Module:** the TLS side of the transfer (`tls_text`, `TlsEnd`, `judge_tls_end`,
    receiving over TLS, the closing wait) is in `spam/src/http_tls.rs`, a child module
    of `http` whose public items are re-exported from `crate::http` (fix round 1; the
    move changed no behaviour).
  - **Trust anchors and clock:** `download::Options::anchors: Option<Rc<TrustAnchors>>`,
    shared by every connection (the library never reads a CA file). The certificate
    time is read from `CLOCK_REALTIME` (new `net::unix_time`) when each TLS connection
    starts, as the library already reads the monotonic clock for its limits. Reason:
    the check uses the time of the handshake, also in a long run, and callers cannot
    pass a stale time.
  - **Time limits:** the connect limit covers the lookup, the TCP connect over all
    addresses and the TLS handshake (`tls-handshake-timeout`), and the idle limit
    applies to the handshake too. Reason: a server that keeps the handshake alive
    (change_cipher_spec records are allowed before its Finished and reset the idle
    timer) is stopped by the connect limit, not only by the total limit.
  - **Errors** (`http::Error`): `NoTrustAnchors`, `Downgrade`, `TlsName`,
    `HandshakeTimeout`, `Tls { error: TlsError, handshake }`; codes `no-trust-anchors`,
    `https-downgrade`, `tls-name`, `tls-handshake-timeout`, `tls-certificate`,
    `tls-truncated`, `tls`. `http::tls_text` words the ones a user can act on:
    "unknown CA … (check the CA file)", "does not match the host name", "has expired",
    "is not yet valid (check the system clock)", "does not support TLS 1.3",
    "ended the TLS connection with the alert NAME (CODE)", the truncation; other
    certificate refusals name sloptls's reason (SHA-1, key size, …).
  - **Build:** the `spam` rlib links the production `sloptls` rlib (`--extern sloptls`,
    found by every spam program through `-L dependency`); never the test-hooks rlib.
    Every spam program already links slopcrypto. Binaries grow only where the HTTPS
    code is reachable: `spam-http-test` 144,840 → 320,904 bytes (with its new `--ca`),
    `spam-unit` 742,608 → 778,760, `spam-fuzz` 591,608 → 596,048; `spam` 524,312 →
    524,464 and the other spam programs within ±4,100 bytes (no command uses the
    download library yet); the new `spam-https-test` is 370,808 bytes and its UBSan
    twin 391,768. Every binary passes the ELF audit with no new finding.
  - **Memory and descriptors:** one socket per transfer and nothing else (TLS adds no
    descriptor): at most 5 sockets with 5 transfers. Per TLS connection at most about
    0.6 MiB: the client's handshake buffer (at most 524,332 bytes, a Certificate of 8
    certificates of 64 KiB; its capacity can stay allocated after the handshake), its
    record input and scratch buffers (2 × 16,645), decrypted data (one record,
    16,385), queued output (the request and alerts, under 5 KiB), the transport's
    pending bytes (at most one `recv`, 16,384) and about 1.4 KiB of state; with 5
    transfers at most about 3.1 MiB, plus the shared 32 KiB receive buffer and the
    caller's trust anchors (at most the 4 MiB file limit of sloptls).
  - **Secrets and resources:** dropping a `TlsStream` queues close_notify (or
    user_canceled during the handshake), sends what the socket takes without blocking,
    closes the socket and drops the client, which wipes its buffers and keys; the
    transfer drops its stream on every path (completion, failure, redirect, restart).
    A failing kernel random source is `TlsError::Random`: a final, local error.
- **Owners' answers of 2026-12-07 to the open questions** (relayed by the project
  member who forwards the owners' decisions; costs from the independent review of PR
  #127):
  1. and 9. A refused server certificate, on a mirror or on a server a mirror
     redirects to: **changed: only that mirror fails; the next one is tried** (was:
     the whole download stops). The refusal is still never transient: it is not
     retried on that server for that file, it is never relabelled as a socket error
     (see the fixes below), and it is what the report names for that mirror; when
     every mirror fails, each mirror's own reason is listed. Implemented:
     `Error::is_final` no longer includes `TlsError::Certificate`. *Not covered by the
     answer, kept as for every other permanent per-mirror failure (404, a refused
     redirect): for the next file of the same run the mirror is tried again; there is
     no memory of bad mirrors across jobs.* **Confirmed 2026-12-11** (question 144,
     answer (a), relayed by the project member who forwards the owners' decisions, 2026-12-11). Within one job the refused server is
     remembered since fix round 3 (below). Cost of the old behaviour, for the record:
     an attacker on the path to one mirror, or one expired certificate, blocked every
     mirror.
  2. A mirror list that mixes `http://` and `https://`: **refused (as built).** Cost:
     no `http://` fallback next to `https://` mirrors. Pinned by loopback "a mirror
     list mixing http:// and https:// is refused".
  3. A redirect from `https://` to `http://`: **refused (as built)**, a mirror
     failure, on every hop. Cost: mirrors that redirect to plain-HTTP CDNs fail.
     Pinned by loopback "redirect https -> http" and the two-hop cases.
  4. `Range` resume across an `https://` and an `http://` attempt: **kept (as
     built)**: allowed; size and SHA-256 decide.
  5. `https://` without trust anchors: **kept (as built)**: refused before any
     connection. Pinned by loopback "https without trust anchors: refused before any
     connection" and "… redirect … the target saw no connection".
  6. A fatal TLS error after a complete response: **kept (as built)**: that attempt
     fails. Cost: the next attempt starts from byte 0. Pinned by loopback "a damaged
     record after a complete response" and the fuzz GarbageAfter cases.
  7. Connection reuse and session resumption: **kept (as built)**: none; every file
     uses a fresh connection and a full handshake.
  8. What the user sees for each alert (the alert's RFC name and number): not part
     of the answers; still open, implemented as described.
- **Fix round 2 (the maintainer's two P2 findings of 2026-12-07)**, each with a test
  committed before its fix that failed on `75fc1d5`:
  - *The connect limit on the ready path.* `download::run` handles a ready descriptor
    before an expired deadline, and `on_ready` checked only the total limit, so a
    server that keeps the handshake's socket readable (for example with
    change_cipher_spec records, which the TLS client drops without a count before the
    server's Finished) outlived the connect limit. Now `on_ready` ends the attempt
    with `ConnectTimeout` (TCP connect) or `HandshakeTimeout` once the connect limit
    has passed. Tests: the seam harness reports readiness at the limit
    (deterministic; failed before with `Ok`), and the loopback CCS flood (ended at
    2.26 s before, at 1.51 s now with a 1.5 s limit; tolerance 0.5 s for one receive
    step and process start-up under emulation). The deadlines audited, one row each:
    | Deadline | Before | Now |
    |---|---|---|
    | connect limit, handshake, ready socket | timer path only | both paths |
    | connect limit, TCP connect, ready socket | timer path only (a connect completes in one readiness event, so it could only be late, never prolonged) | both paths |
    | handshake write side (server never reads) | the ClientHello and Finished (< 1 KiB) never fill the send buffer; if they did, POLLOUT is not ready and the timer path runs | both paths |
    | after a HelloRetryRequest | same phase as the handshake | both paths |
    | idle limit while sending or receiving, plain and TLS | "no byte for idle_ms" (D-092): a ready socket brings bytes, so it is right that it resets the limit | unchanged |
    | total limit, every phase, plain and TLS | both paths | unchanged |
    | closing wait after a complete response | both paths (`closing_step` checks it first) | unchanged |
  - *A certificate failure must survive a failed alert.* After the TLS client refused
    the certificate, `TlsStream::handshake` flushed the queued alert with `?`; a reset
    from the server turned the refusal into `Error::Io`. Now the TLS failure the
    client recorded wins over every socket error of the same step, and sending the
    alert is best effort; the same ordering now holds when receiving (a step's socket
    error is reported only after what the client already holds was read) and in the
    closing wait (a fatal alert or failed record received before the error wins).
    Tests: a fake socket whose send fails after the ClientHello (unit; failed before
    with `Io(32)`), and a server that sends its certificate and resets at once, for
    each certificate class reported differently (expired, wrong name, unknown issuer,
    bad signature; loopback; failed before with `io:104`). The other places where a
    later socket error could replace an earlier, more specific error: other handshake
    failures and a fatal alert received during the handshake (same path, fixed); a
    fatal alert or `Truncated` while receiving (read before the socket error, fixed);
    errors while sending close_notify (best effort, fixed); a fatal alert the server
    sent just before resetting while the request is being written: still `io`, since
    nothing reads it before the write fails (a mirror failure either way; changed by
    the owners' answer 145.b in fix round 3, below); dropping a stream (errors
    ignored).
  - *`KeyExhausted` while receiving* (new in the TLS client: 2^24 records under one
    AES-128-GCM key): `read` returns `TlsError::Fatal(Reason::KeyExhausted)`, which
    the transfer reports as `tls` ("the connection's key usage limit was reached",
    internal_error sent): a mirror failure that keeps nothing, so the next mirror
    starts again from the attempt's start. Reachable with full records only after
    about 256 GiB, but a server that sends 1-byte records reaches it after 16 MiB of
    body. Not tested at this layer (only the TLS client's test hook can reach it).
    **Confirmed 2026-12-11** (question 146, answer (a), relayed by the project member who forwards the owners' decisions, 2026-12-11):
    nothing is kept; the next mirror starts the file from the beginning.
- **Points put to the owners, answered 2026-12-11** (relayed by the project member who forwards the owners' decisions, 2026-12-11):
  - The next file of the same run after a refused certificate (question 144): **(a)**,
    the mirror is tried again, as for every other per-mirror failure (as built).
  - A fatal alert sent by the server just before a reset, while the request is being
    written (question 145): **(b)**, read what was received and report the alert
    (built in fix round 3; was (a), reported as `io`).
  - `KeyExhausted` while receiving (question 146): **(a)**, a failure that keeps
    nothing (as built).
- **Fix round 3 (2026-12-11)**, each change with its tests committed first and failing
  on the code before it (TESTING.md):
  - *The maintainer's P2 of 2026-12-07 on `d2617c3`: remember certificate-rejected
    authorities for the duration of a download.* Before, a refused server was not
    retried within one attempt, but the runner advanced by mirror index and redirect
    history belonged to one attempt, so a later mirror naming the same host and port
    at another path, or a later mirror redirecting there, contacted it again for the
    same file, contrary to this decision. Now `download::run` keeps, per job, the
    servers whose certificate was refused (`http::Refused`: the name TLS verified,
    as `ServerName`, and the port) with the refusal, and passes them to every later
    attempt of that job (`Transfer::start(.., refused, ..)`); `Transfer::begin_request`,
    which every mirror URL, redirect target and 416 restart goes through, fails
    before the lookup and the connection when the URL's name and port are in the
    set. The set is per job and dropped with it: the next file tries the server
    again (answer 144.a). Bound: one entry per attempt at most, so at most
    `MAX_MIRRORS` (16) per job, also enforced when adding; each entry is about
    260 bytes, a copy per running transfer. *The agent's choices, awaiting the
    owners:* (1) the attempt that skips a remembered server fails with the same
    error as the refusal (`Error::Tls { error: TlsError::Certificate(_), handshake:
    true }`, code `tls-certificate`, the same text), not with a new error saying
    that it was not contacted; this keeps `Error` unchanged for its callers, and the
    events show it as that mirror's failure; (2) only certificate refusals
    (`TlsError::Certificate`, which includes a CertificateVerify that does not
    verify) are remembered, as the finding and this decision name them; other TLS
    handshake refusals (no ALPN confirmation, TLS 1.2 only, a protocol error) are
    not, and a later mirror on that server is contacted again; (3) the authority is
    the name as TLS verifies it (lower case; an IP literal by its address) and the
    port; the scheme is always `https://` (a refused certificate exists only there).
  - *Answer 145.b: the server's alert before a reset while the request is sent.*
    After a socket error while the request is written over TLS, the transfer now
    reads once before reporting (`http_tls::send_failure`): one `recv` into the
    receive path's half of the buffer (at most 16 KiB with `download::run`), passed
    to the TLS client, which authenticates it as usual; if the client then holds a
    TLS failure, that is the error (the server's alert: "the server ended the TLS
    connection with the alert internal_error (80)"), otherwise the socket error as
    before. Bounded: one `recv` per failure, nothing else is read; the handshake is
    complete here, so no certificate failure can arise or be replaced (no
    certificate failure becomes a retryable one); `Error::Tls` and `Error::Io` are
    both mirror failures, and nothing of the attempt is in the sink while the
    request is sent, so a hostile server gains nothing but its own error text.
    *The agent's choices, awaiting the owners:* (1) any TLS failure the received
    bytes produce wins over the socket error, not only an alert (a record that
    fails authentication too), as in the handshake and the receive path; (2) the
    end of the stream (`TlsError::Truncated`) does not: the socket error is
    reported then.
- **A known property of D-092, not of this decision** (recorded after the review): a
  body cut on one mirror and resumed with `Range` from another mirror that serves
  different content is accepted when the caller gives no expected hash
  (`Content::Bounded`): there is no `If-Range` or validator check. On the
  HTTP-repositories branch (`stage8-10b-http-repos`, read at its head on 2026-12-07,
  another agent's work in progress): `HttpRepository` fetches files listed in signed
  metadata with `fetch_listed` (`Content::Known`: size and SHA-256 enforced), and
  `fetch` (`Content::Bounded`) is used for the root and timestamp metadata
  (`repo_trust.rs`, `publish_repo.rs`), whose signatures are verified before use, and
  for archives in `repo_install.rs`, whose length and hash `check_package` checks
  against the signed targets entry. Every job starts with `resume: false`, but within
  one job a cut on one mirror is still resumed from the next (D-092 answer 7), so a
  bounded file can be mixed from two mirrors; the signature or hash check after the
  download refuses it, so mixed content does not reach trusted data.
- **Not implemented:** HTTPS proxies, client certificates, revocation, session
  resumption and keep-alive, pinning, a system CA store, and the `spam repo` commands
  (part 6, D-120).
- **Tests:** `make spam-https-run` (in `make check`): `spam-https-test unit` and its
  UBSan-trap twin (the transport over a fake socket against the scripted TLS server of
  `tests/spam/https-server.rs`, built from `tests/sloptls/tls-proto.rs`), `spam-https-test
  fuzz` (the real `Transfer` over loopback TCP against that server under random
  schedules), and `scripts/tests/spam-https-test.py` (against `openssl s_server` and
  Python's `ssl`); `spam-unit` checks URL parsing, the error classes and every row of
  `judge_tls_end`. The QEMU HTTPS system test belongs to part 6 with the commands.
  Evidence and mutants: STATUS.md and TESTING.md.
- **Consequences:** like all Slopinux crypto, HTTPS has had no independent review and
  is not described as secure or production-ready (AGENTS.md §8a). Part 6 (D-120) calls
  `download::run` with `Options::anchors` read from the repository's `--ca` file.
