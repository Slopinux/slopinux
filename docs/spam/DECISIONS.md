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

## D-112 — SPAM's isolated build sandbox (Stage 8 #11 part 1)

- **Date:** 2026-12-07 · **Status:** implemented on `stage8-11a-sandbox` (library and
  tests only; no `spam build` yet). Owner-approved answers 1–8 below (2026-12-06) and
  the owner's answers to every question this part raised (2026-12-07, "Owner answers"
  below); the design inside them is the implementing agent's, recorded here. Numbered
  D-112 because D-100–D-111 were taken on other branches.
- **Problem:** build scripts are untrusted code (SPAM specification §7, §18). Item #11
  needs a way to run one with only its declared inputs visible, without root, without
  network and without any way to keep running or regain privilege afterwards.
- **Owner decisions (2026-12-06, approved):**
  1. A build script sees the base system's `/bin` read-only, the declared build
     dependencies read-only, its sources, and one writable build/output area; nothing
     else of the host filesystem.
  2. On a kernel without unprivileged user namespaces the build fails with a clear
     error. There is no `--no-sandbox` or other way to run a script unsandboxed.
  3. `spam build` as root is refused.
  4. Patches are applied by an original unified-diff applier inside SPAM, exact match
     only (later part).
  5. `.tar` and `.tar.gz` sources are unpacked by SPAM itself (later part).
  6. `spam build`/`spam package` need `--sign-key FILE` (later part).
  7. Repositories can carry signed recipes (later part).
  8. Recipes declare a target; only x86_64 is tested (later part).
  Agreed assumptions: sources are fetched and checksum-verified before the sandbox
  starts; there is no network inside; builds use a fixed environment and fixed
  timestamps so that two builds of a recipe are byte-identical.
- **Owner answers (2026-12-07; relayed by the project member who forwards the owner's
  decisions, through the managing agent) to the questions this part raised.** They
  replace every "open owner question" earlier versions of this record listed.
  - *Changing this part (implemented, below):* A. The script runs as **a fixed
    unprivileged build ID, the same on every machine**, for reproducible builds, not
    as the caller's uid/gid. B. The base system's `/bin` is **bound read-only as it is,
    but the build is refused if any entry in it is not root-owned or is writable by
    group or others**.
  - *Confirming what is implemented:* the build area is a directory on disk;
    supplementary groups are accepted (only declared inputs are visible, group 0 is
    refused); no `/tmp` inside, only the build area is writable; the output is a
    regular file or a pipe only; every component of every host path must be owned by
    root or the caller and not writable by others (the state-path rule); when the
    build log cannot be written the build fails with a clear error (`Output(errno)`);
    the build log does not count against the build's file-size limit (the limits
    apply to the script only); the overlap check's documented limits are accepted (a
    build on overlayfs is refused outright; one directory reached through two
    separate FUSE or network mounts is not detected).
  - *For the later `spam build` parts (not implemented here):* the default limit is 1
    hour wall clock, with a flag to change it, and no other default limits; the
    environment is a fixed minimal set: `PATH`, `HOME` and `TMPDIR` inside the build
    area, `SOURCE_DATE_EPOCH`, `LANG=C`, `TZ=UTC`, with no pass-through of user
    variables; `spam build` always uses a fresh private build area and copies out only
    the declared outputs, and the sandbox does no sweep of the area; a minimal seccomp
    filter is added in a later part, not now. Together with decisions 1–8 above.
- **Options considered for the isolation mechanism:**
  - `chroot` or `MS_MOVE` + `chroot` into a prepared tree. Rejected as the only
    barrier: the host's mount tree stays reachable from a process that gains
    `CAP_SYS_CHROOT` in a nested user namespace.
  - A setuid helper (as `newuidmap` does) to map more IDs or drop supplementary groups.
    Rejected: `spam` is never setuid (D-064).
  - seccomp filters. Not used: they need a BPF program generator; the namespace,
    capability and mount barriers below are enough for the stated threats, and a
    nested user namespace is blocked by the per-namespace limit instead.
  - Unprivileged user namespace + `pivot_root` into a fresh tmpfs, the old root
    detached. Chosen.
- **Choice (`spam/src/sandbox*.rs`, entry point `sandbox::run(&Spec)`):** in order,
  each step checked; any failure is reported as `Setup { step, errno }`, and a `Setup`
  error is only ever sent before the script is started, so it always means the script
  did not run. Nothing falls back to weaker isolation. (Amended 2026-12-07 after the
  PR #121 review; the review's findings and evidence are listed below.)
  1. The parent refuses, before anything is created: an invalid specification
     (`sandbox_spec::check`: normalised absolute paths, no bind of `/`, `/proc`, `/sys`
     or `/dev`, no bind over or in `/proc` or `/dev` inside, no nested or equal
     targets, the build directory does not textually overlap an input, the program
     lies inside a bind, environment `NAME=value` with unique valid names, bounded
     counts and sizes, a time limit of 1 s to 7 days, no zero or infinite resource
     limit); uid/gid 0 in any real, effective or saved ID or among the supplementary
     groups (`Root`); differing real/effective/saved IDs, a non-dumpable caller, a
     `/proc` that is not procfs, or a caller that ignores SIGCHLD or sets
     SA_NOCLDWAIT (`Unverifiable`: the kernel would reap the sandbox and the result
     would be lost); an output descriptor that is not a regular file or a pipe, is an
     `O_PATH` descriptor or is not open with `O_WRONLY` or `O_RDWR` (Linux's access
     mode 3 is refused) (`Unsafe`); a host path (every
     input and the build area) with a symbolic link anywhere, or with any component
     that is not owned by root or the caller, or that is writable by group or others
     unless it is a root-owned sticky directory such as `/tmp` (`Unsafe`; SPAM's
     state-path rule, `fs::absolute_with`, applied with the caller's real IDs before any
     namespace exists, when root's files are still distinguishable); a build directory
     that is not the caller's own with mode 0700 exactly (`Unsafe`). Then, when the
     specification names one input as the base system's `/bin` (`Spec::base_bin`;
     owner's answer B), `sandbox::check_base_bin` opens it without following symbolic
     links and refuses the run (`BaseBin { entry, problem }`, naming the first
     offending entry in byte order, "." for the directory) unless the directory is
     root's and not writable by group or others and every entry, examined with
     `lstat` through that open directory, is: a regular file owned by root without
     group/other write (set-ID bits allowed: every bind is `nosuid`; a hard link is
     judged by its inode, so a link to a user's file fails as that file); or a
     symbolic link owned by root whose target is the bare name of another entry of
     the same directory (no "/", ".", ".."; a dangling or absolute link is refused, so
     no link leads out of the checked set); anything else, a subdirectory included,
     is refused (the base `/bin` is flat; nothing is recursed into). At most 4,096
     entries, UTF-8 names of at most 255 bytes. It runs here, with real IDs, because
     inside the user namespace root's files cannot be told from anyone else's
     (all show as 65534). It returns the directory's device and inode.
  2. `slop_clone(CLONE_NEWUSER | CLONE_NEWPID)`: the child is PID 1 of a new PID
     namespace. If it fails, a throwaway child tries `unshare(CLONE_NEWUSER)`; when
     that fails too the error is `UserNamespaces(errno)` (owner decision 2).
  3. The child sets `PR_SET_PDEATHSIG`=SIGKILL and stops if the parent is already
     gone (a pipe whose write end only the parent holds); puts every signal back to
     its default action with an empty mask (so neither it nor the script depends on
     the caller's signal state); moves the report pipe and the output above 0-2;
     writes `deny` to `/proc/self/setgroups` and maps the caller's uid and gid, and
     nothing else, to the fixed build ID 7000 (owner's answer A; below) (EPERM or EACCES on these three writes, as a security module that
     lets the namespace be created but not used gives, is reported as
     `UserNamespaces`; `sandbox::user_namespace_refusal`); writes 0 to its user
     namespace's `max_user_namespaces`; `unshare(CLONE_NEWNS | CLONE_NEWNET |
     CLONE_NEWUTS | CLONE_NEWIPC)`; makes every mount private.
  4. It opens each source (inputs, the build directory, `/dev/{null,zero,full,
     random,urandom}`) from `/` component by component with `O_PATH | O_NOFOLLOW`
     in its own mount namespace (a bind source must belong to it). The build
     directory must still be the caller's with mode 0700 and not on a read-only mount.
     The build directory may not be an input, lie inside one or contain one by any
     path. The input named as the base `/bin` must have the device and inode the
     parent checked (step `base-bin`, ESTALE otherwise: a caller-owned ancestor was
     renamed in between); since that directory is root's and not writable by others,
     only root can change its entries between the check and the bind, so what is
     checked is what is mounted. The build area may not overlap an input (step
     `overlap`, EEXIST), by two independent checks on the opened
     directories: (a) the (device, inode) of each directory and of its ancestors,
     walked through ".."; (b) since the second PR #121 review, each directory's path
     inside its filesystem: the mount id from `/proc/self/fdinfo/N`, that mount's
     device and root from `/proc/self/mountinfo`, and the directory's path below the
     mount point (readlink of `/proc/self/fd/N`) give (device, path in the
     filesystem); two directories on the same device whose paths are equal or nested
     are refused. (a) alone missed a bind mount of a *subdirectory* (".." of a mount's
     root leads to the mount point, not to the real parent); (b) sees through binds
     at any depth and through the same filesystem mounted twice. mountinfo is parsed
     as untrusted input (`sandbox_mounts.rs`: at most 1 MiB, 64 fields and 4,096-byte
     paths, `\ooo` escapes decoded and checked, a malformed line or a duplicate mount
     id refuses the whole text); anything unexpected, including a deleted directory,
     refuses the build (`overlap` EINVAL). A directory on overlayfs is refused
     (`overlap` EOPNOTSUPP): its layers can alias other paths in ways mountinfo does
     not show. Not covered (residuals): the same tree reached through two separate
     FUSE or network-filesystem mounts (each has its own device); btrfs subvolumes are
     expected to work (mountinfo's root names the subvolume path; ".." crosses nested
     subvolumes) but are untested; a same-user rename during the check is outside the
     same-uid model. The claim is therefore: no overlap through any path on local
     filesystems other than overlayfs, tested on tmpfs.
  5. A fresh tmpfs is mounted over `/tmp` (only in the private namespace; the host's
     `/tmp` is untouched and must exist). Each bind is made from `/proc/self/fd/N` of
     the opened source (no path is resolved again), then remounted `nosuid,nodev`,
     inputs also `ro`, keeping the source's locked `ro`/`noexec`/`nodev` flags.
     `/dev` is a read-only tmpfs with the five device binds (read-only, `nosuid`,
     `noexec`) and the links `fd`, `stdin`, `stdout`, `stderr` into `/proc/self/fd`.
     `/proc` is a new proc instance (only the sandbox's PID namespace) with `/proc/sys`
     bound read-only. There is no `/sys`, no `/tmp` and nothing else.
  6. `pivot_root(".", ".")` into the tmpfs and `umount2(".", MNT_DETACH)` of the old
     root; the root is remounted read-only, `nosuid,nodev,noexec`. The sandbox's init
     then replaces its own descriptors 0-2 (the caller's, possibly a terminal) with
     the sandbox's `/dev/null`.
  7. Host name `spam-build`; working directory = the build directory's path inside;
     `setsid()` (no controlling terminal, so no terminal input injection); core dumps
     0 (inherited by the script); every descriptor except 0-2 (`/dev/null`), the
     report pipe and the output is closed. The specification's resource limits are
     not set here but in the script's process (step 9), since the second PR #121
     review; per limit, for the init: `RLIMIT_FSIZE` would apply to the init's writes
     into the caller's output and cut the log (the review's finding), so it binds the
     script only; `RLIMIT_NOFILE` would count the init's descriptors (0-2, the report
     pipe, the output and both ends of the relay pipe) and made `open_files = 4` fail
     at `relay` with EMFILE, so it binds the script only (4 = 0-2 plus one file; 3
     would be the bare minimum to start, the specification keeps 4); `RLIMIT_CPU` and `RLIMIT_AS` would let a long or large build's output
     kill the init, which only copies bytes and reaps with a fixed 4 KiB buffer and no
     allocation after the fork, bounded by the time limit; `RLIMIT_NPROC` is checked
     at each fork against the forking process's limit and counts every process of
     the sandbox's user namespace, the init included, so setting it on the script
     bounds the whole sandbox (checked again in QEMU: 8 forks under a limit of 10).
  8. Irreversible lockdown: `no_new_privs`, the whole bounding set dropped, ambient
     set cleared, securebits `NOROOT`, `NO_SETUID_FIXUP`, `NO_CAP_AMBIENT_RAISE` and
     all locks, every capability set emptied with `capset`, and the init made
     non-dumpable (the script cannot ptrace it or read its memory).
  9. It creates a pipe, makes its read end non-blocking (the init's last setup
     step, before the fork) and forks the script: stdout and stderr are that pipe,
     stdin the sandbox's `/dev/null`, all other descriptors closed, the
     specification's resource limits set (soft = hard), `execve` with exactly the
     specification's argv and environment. The init then runs one `poll` loop (at
     most 100 ms a round): each round it reaps every finished process of the
     namespace (so a stalled output never stops reaping), reads the pipe when its
     buffer is empty, and writes at most 4,096 bytes to the caller's output only after
     `POLLOUT`; EAGAIN and EINTR wait for the next round, so a non-blocking output
     loses nothing and its flags are never changed. Any other write error (EFBIG,
     ENOSPC, EPIPE, EIO, ...) is reported as `Output(errno)` and the init exits at
     once, so the kernel kills the script and everything else; output is never
     dropped silently. (The init ignores SIGPIPE and SIGXFSZ as a PID-namespace init
     ignores every signal it has no handler for, so those arrive as EPIPE and EFBIG.)
     When the script has ended the init kills every other process of the namespace
     at once (`kill(-1, SIGKILL)`, as at the time limit), copies only the bytes the
     pipe holds at that moment (`FIONREAD`), reports the script's wait status and
     exits; the kernel then kills anything still dying. The parent waits for reports with `poll` until the time limit; at the
     limit it sends SIGKILL to the sandbox's PID 1, which ends the whole namespace.
     `run` returns only after reaping it, so no process of the sandbox is left
     (`Outcome::Exited`, `Signaled`, `TimedOut`, or `Error::Output`). The result is
     decided by `sandbox::conclude` from the reports: a setup failure wins, then an
     output failure, then the time limit, then a lost wait inside, then the script's
     reported status, which counts even if the parent's own wait failed (ECHILD when
     something else reaped the init). Without a status report the result is `Lost`
     (the script may have run), never `Setup`.
- **What the script can do with its descriptors:** stdin is the sandbox's own
  `/dev/null`, never a descriptor of the caller. stdout and stderr are a pipe the
  sandbox created: reopening `/proc/self/fd/1` reaches only that pipe, so the script
  cannot read back, truncate, `chmod` or otherwise touch the caller's output file or
  pipe, nor the init's descriptors through `/proc/1/fd` (the init is non-dumpable;
  checked); it can only produce output, which the init copies in order. The caller's
  output is therefore required to be something writing to is safe for (regular file
  or pipe); if it cannot be written (a pipe whose reader has gone, a full filesystem,
  the caller's own file-size limit) the build stops with `Output(errno)`.
- **The fixed build ID (owner's answer A).** uid and gid 7000 (`sandbox::BUILD_UID`,
  `BUILD_GID`), fixed forever (changing it changes any build output that records
  owners). Not 0 (root), not 65534 (the kernel's overflow ID, which every unmapped
  owner shows as), not 1000 (the usual first user, so it is never mistaken for the
  caller's own ID; the QEMU suite's user is 1000). Only this uid and gid exist inside,
  each mapped to the caller's real uid and gid. How it shows: `id` and every
  `get*id` call give 7000 for the real, effective and saved IDs; supplementary groups
  show as 65534; in `/proc/N/status` `Uid:` and `Gid:` read 7000 four times;
  files the script creates in the build area are 7000:7000 inside and the caller's
  uid:gid on the host; the caller's own files in inputs show as 7000, root's and
  other users' as 65534 (as before, with a different number); `setuid`/`setgid` to the
  caller's real IDs fail with EINVAL (they do not exist inside). What still reveals
  the caller's real IDs or identity to the script (residuals, not cheap to prevent):
  `/proc/self/uid_map` and `gid_map` show the mapping by design (pinned by a check);
  the descriptions of inherited keys and keyrings (for example a session keyring
  named after the uid) where the script can read them; `/proc/self/mountinfo` shows the
  host paths of the binds (a home directory's name, not a number); `/proc/1/cmdline`
  shows the caller's command line.
- **Implementation choices worth knowing:** inside the sandbox set-ID files have no
  effect: only the build ID exists there (a set-ID file owned by the caller shows as
  7000 and can at most switch to it; one owned by root or anyone else has an unmapped
  owner, which the kernel ignores for set-ID), every bind is `nosuid` and
  `no_new_privs` is set. The first is why a test
  cannot observe the other two through a set-ID file; the suite checks the `nosuid`
  mount flags and `no_new_privs` directly instead. Outside the sandbox nothing
  removes set-ID bits the script leaves on files in the build area (below). The
  script is not uid 0 even inside its namespace; `setuid(0)` fails with EINVAL
  because uid 0 does not exist there. The uid-0 refusal happens before any namespace
  exists. `pivot_root` from an initramfs root fails on kernels before about 6.18
  (EINVAL at `pivot-root`); the QEMU suite runs from a tmpfs root as an installed
  system would. An input with anything mounted beneath it is refused at `bind`
  (EINVAL): the binds are not recursive, and the kernel refuses a non-recursive bind
  of a tree with locked submounts. With soft = hard, the CPU limit ends a process
  with SIGKILL (the hard limit is checked first), not SIGXCPU.
- **The build area after a run is hostile data.** The script can leave there, as the
  caller's own files: set-user-ID and set-group-ID files (`chmod` works; `nosuid`
  only affects execution inside), symbolic links to anywhere, FIFOs, Unix sockets,
  hard links between files of the build area, huge or sparse files (only bounded by
  the file-size limit), deep trees and arbitrary names. It cannot create device nodes
  (no CAP_MKNOD in the initial namespace) or files owned by anyone else. The mode-0700
  rule keeps other users from reaching any of it; the later `spam build` parts must
  treat the area as untrusted input (no following links, no executing, no trusting
  modes) when they collect outputs. Owner's answer: `spam build` always uses a fresh
  private area and copies out only the declared outputs; the sandbox sweeps nothing.
- **Limits of this part (honest residuals):**
  - Supplementary groups cannot be dropped by an unprivileged process (`setgroups` is
    denied in the namespace); they still count for permission checks on the declared
    inputs and the build directory, which are all the script can see. Group 0 is
    refused.
  - Without cgroups (Slopinux has none yet) there is no total memory bound for the
    sandbox: `RLIMIT_AS` is per process. `RLIMIT_NPROC` is counted per user namespace
    since Linux 5.14 ("ucounts: Move RLIMIT_NPROC into ucounts"; kernel/ucount.c,
    `is_rlimit_overlimit`), so here it bounds the sandbox's own processes: checked in
    QEMU, a limit of 10 allows 8 forks (the init and the script count) while 20 other
    processes of the same user run outside. The wall-clock limit always applies.
  - No disk quota: the build area and the caller's output file can fill the caller's
    filesystem (only the per-file size limit applies).
  - "No network" means no access to any network namespace's interfaces or abstract
    Unix sockets (the host's abstract sockets are unreachable; checked). A Unix socket
    file inside a declared input can still be connected to: a read-only mount does
    not stop `connect()` (checked and named as a residual in the QEMU suite). `spam
    build` must not put socket files into the inputs it assembles.
  - `/proc/1/cmdline` inside shows the caller's command line (the sandbox's init is
    a fork of the caller, with no exec; changing it needs privilege in the initial
    namespace, so it is documented, not prevented). `/proc/self/cgroup` shows the
    host's cgroup path (no cgroup namespace; pinned by a check). The caller's session
    keyring is inherited. `/proc/self/uid_map` and `gid_map` show which real IDs the
    build ID stands for (by design; see "The fixed build ID").
  - The base `/bin` check reads every entry on every run: on the QEMU image's `/bin`
    (15 entries) about 0.16 ms, on one shaped like the real image's (11 programs and
    32 links, 43 entries) about 0.5 ms, under TCG emulation; native is faster. The
    re-check of its device and inode in the child is not tested by a race (a rename
    at the right moment cannot be produced on demand).
  - Same-user processes outside the sandbox may change the declared directories
    concurrently; that is outside SPAM's same-uid model (as for state directories).
    The path rule above keeps every other user except root from doing so.
  - The caller blocks in `run` until the sandbox ends; the output is a file or a pipe
    another process drains.
  - The caller must not reap children it did not create while `run` runs (a
    `waitpid(-1)` elsewhere, or a SIGCHLD handler that reaps): the result then still
    comes from the init's report, but the time-limit kill could in theory reach a
    reused PID in the moment between the init's end and the report pipe's end of
    file. sloplibc's `sigaction` installs no handlers, so a Slopinux caller cannot do
    this by accident; only the robustness is tested (`conclude`, host suite).
- **Tests:** `libc-test` cases for every new sloplibc call (all four host builds and
  the QEMU images); `make spam-sandbox-run` (host: named specification cases, 12,000
  generated specifications and 12,000 paths against an independent oracle, the uid-0
  refusal as root, real runs where user namespaces exist, otherwise SKIP with the
  reason); `make run-test-spam-sandbox` (QEMU PID 1, the user 1000, real `/bin/slopsh`,
  Slopbox and the `sandbox-probe` helper; every property above as a named check).
  Evidence and mutants: STATUS.md.
- **CI containers (2026-12-07, PR #121's first CI run):** Docker's default seccomp
  profile refuses `unshare` (any flags, `unshare(0)` included) and namespace `clone`
  with EPERM. The sandbox reports that as `UserNamespaces(EPERM)`, the host suite
  prints SKIP for its real runs, and `libc-test` skips its three `unshare` checks with
  a named SKIP only when `unshare(0)` returns EPERM, which the kernel never does by
  itself; never as PID 1 in QEMU, where every check runs (TESTING.md). The host
  suite's real runs are skipped only when an independent probe, run first, positively
  detects such a restriction (`unshare(0)` EPERM, `user.max_user_namespaces` or
  `kernel.unprivileged_userns_clone` 0, or mounts covering parts of `/proc`) and the
  first run fails exactly as that restriction makes it fail; any other failure fails.
- **PR #121 review (2026-12-07):** an independent review of `4db9e2f` reproduced in
  QEMU: (1) any descriptor was accepted as output, and a directory descriptor let the
  script write and read the caller's home through `/proc/self/fd`; (2) set-ID files
  left in a 0755 build area were usable by others on the host; (3) a caller ignoring
  SIGCHLD got `Setup { step: Wait }` although the script had run, and the script
  inherited ignored signals and the mask; (4) Unix sockets inside inputs are
  reachable; (5) input paths ignored who owns their parent directories; plus missing
  or weak tests and documentation the code did not bear out. Fixed as described in the
  steps above (output check and relay pipe, mode 0700 and the path rule, signal reset,
  SIGCHLD refusal, `Lost` for post-start errors, the overlap check, the
  user-namespace mapping of map-write failures); (4) and the other residuals are
  documented and pinned. Before/after evidence and mutants: STATUS.md and TESTING.md.
- **Second PR #121 review (2026-12-07, of `76865f2`), each reproduced in QEMU first:**
  (F1) the specification's `RLIMIT_FSIZE` applied to the init's writes into the
  caller's output, and EFBIG/ENOSPC were dropped, so the log was silently cut and the
  build succeeded; (F2) the overlap check missed an input or build area that is a bind
  mount of a subdirectory of the other; (F3) EAGAIN on a non-blocking output dropped
  data; (F4) a setup failure could be reported after the script started; (F6)
  `open_files = 4` always failed (`relay` EMFILE, the init's descriptors counted);
  (F8) an output opened with access mode 3 was accepted; plus the reviewer's
  suspicions that the init stops reaping while blocked on the output and that a
  caller reaping the init loses the result. Fixed as in steps 4, 7 and 9 above; the
  two questions it raised (an unwritable log, the log and the file-size limit) were
  answered by the owner as implemented. Before/after evidence and mutants: TESTING.md.
- **Owner answers implemented (2026-12-07):** A (fixed build ID 7000) and B (the base
  `/bin` rule), each with QEMU checks that fail against the library before it (8 for
  A, 14 for B) and a mutant that the suite catches (TESTING.md).
- **Maintainer review of PR #121 (2026-12-07, P2, of `c6521e2`; implemented
  2026-12-11):** after reaping the script the init waited for an empty read, so a
  background process that kept writing turned a finished build into `TimedOut`.
  Now, at the script's exit, the init ends every remaining process with SIGKILL at
  once, the same signal and lack of grace period as the time limit, then copies what
  the pipe holds at that moment and returns the saved status (step 9). The copy is
  bounded by that byte count, so neither a process that cannot be ended nor a pipe
  that never reports end of file can hold it; only writing into a stalled caller
  output still waits, bounded by the time limit as before. A failed `kill` (other
  than ESRCH) or `FIONREAD` ends the run as `Lost`, like a failed wait. *Agent's
  choice awaiting the owners* (the strictest reading of the review): no grace period
  before SIGKILL, and output that background processes write after the script's exit
  is dropped. Alternatives: SIGTERM first with a short grace period, or keep reading
  for a fixed short time after the kill. QEMU checks: five runs with a 10 s limit
  (writing, failing, silent and signal-ignoring background processes; the script's
  own output just before its exit kept in full).

## D-129 — Source archives and patches for the build system (Stage 8 #11 part 2)

- **Date:** 2026-12-11 · **Status:** implemented on `stage8-11b-archives` (stacked on
  `stage8-11a-sandbox`): library and tests only, no `spam` command or flag. The owners'
  answers below are decided; every item marked **agent's choice** is the implementing
  agent's most conservative reading, **awaiting the owners**.
- **Problem:** a recipe names source archives (`.tar`, `.tar.gz`, each SHA-256-checked
  before SPAM reads it) and an ordered list of patches. SPAM must unpack the archives
  into a fresh private build directory and apply the patches before the build script
  runs in the sandbox (D-112). Archives and patches come from the network or a recipe
  author: hostile input whose result is a tree an unprivileged build will run in.
- **Owners' answers.** 2026-12-06 (D-112 decisions 4 and 5, and the agreed
  assumptions): patches are applied by an original unified-diff applier inside SPAM,
  exact match only; `.tar` and `.tar.gz` are unpacked by SPAM itself, no xz for now;
  sources need a SHA-256 and are fetched before the sandbox starts; builds use fixed
  timestamps and environment. 2026-12-07, questions 50–55, relayed by the project
  member who forwards the owners' decisions:
  - 50: tar variants read: ustar, pax extended headers and GNU long names.
  - 51: entry types: files, directories, and symbolic and hard links that stay
    inside the unpacked tree; devices and FIFOs refuse the archive.
  - 52: a hunk applies at its stated line numbers with every context line equal: no
    offset, no fuzz.
  - 53: a patch may change, create and delete text files; renames, mode changes and
    binary patches are refused.
  - 54: exactly one leading path component is stripped from every name.
  - 55: a recipe's patches are applied in the order `package.toml` lists them. Here:
    the applier takes one patch at a time, in the caller's order.
- **Shape (follows D-096):** reading is a separate phase with no filesystem access.
  `tar::Archive::parse` checks the whole archive (headers, names, types, links, modes,
  limits) and returns borrowed, sorted entries; `unpack_at` creates a NEW directory
  and extracts with `extract.rs`, the same code that extracts `.slpkg` packages (now
  over borrowed entries, with an optional time; packages pass none and behave as
  before). `patch::parse` checks the whole patch; `patch_apply::apply` reads every
  target and computes every result in memory before writing anything. The names,
  path, link, mode and limit rules are D-096's, through `package::validate_views`.
- **Shared change:** the Rust FFI declares C sloplibc's existing `utimensat` and
  `AT_SYMLINK_NOFOLLOW` (no C change).
- **Shared change (review of this PR, P2-1, 2026-12-12):** D-096's link check
  (`package::validate_views`, also used for signed packages and alias trees)
  resolved every link from scratch over joined path strings: up to 8,192 steps
  per link, each building a path of up to 4 KiB and looking it up, with no bound
  over all links. A 20 MB archive inside every limit (4,091 entries: five chained
  links of 4 KiB `a/../` targets and 4,070 links to the first, 16 directories of
  240-byte names) ran for more than 56 minutes. The check now walks a tree of
  entry numbers (parents by binary search, children in one sorted list) and
  resolves each link once, reusing a link's result wherever another link reaches
  it; it allocates nothing per link. Its work is linear in the size of the targets
  (times a binary search). The rules and limits are unchanged (40 links and 8,192
  steps per link, 128 levels, 4,096 bytes, links expanded before `..`), and so is
  which packages, alias trees and archives are accepted, and which link is
  reported as dangling: a new `spam-fuzz` family compares the check with the
  previous code, kept as a test-only reference. No new limit or error.

**Tar: agent's choices (alternatives; recommendation).**

- T1 *Destination:* each archive is unpacked into its own new directory (a single name
  below a caller's directory fd, created 0700, never an existing directory, never
  followed); several archives are never merged into one tree. D-096's rule.
  (Unpack into an existing build directory; merge archives.) Keep.
- T2 *Top level:* the tree is unpacked exactly as stored; a single top-level
  directory such as `xyz-1.2.3/` is not stripped. (Strip it.) Keep; the build
  command decides where the build runs.
- T3 *Compression:* the caller says `.tar` or `.tar.gz` (from the file name); the
  content is never used to guess. A mismatch is refused (`Compression(Header)`, or a
  tar error). (Detect by the gzip magic bytes.) Keep.
- T4 *Names:* D-096's canonical relative UTF-8 paths (`valid_path`): refused are
  absolute names, `..`, `.` (so a leading `./`, as `tar -C dir .` writes), empty
  components, control characters, non-UTF-8 bytes, components over 255 bytes, paths
  over 4,095 bytes or 128 components; no component is stripped or rewritten. One
  trailing `/` is allowed on a directory only. Names are compared byte for byte (no
  case folding, no Unicode normalisation). (Strip a leading `./` and ignore an entry
  that is only `./`.) **Recommend allowing the `./` prefix**: archives made with
  `tar -C dir .` are common and it adds no risk.
- T5 *Parents:* every parent must be a directory entry of the archive (D-096's
  explicit parents); a missing one, or a parent that is a file or symbolic link,
  refuses the archive (`Parent`), so nothing is ever written through a link. Order
  in the archive does not matter (entries are sorted before extraction). (Create
  missing parents, e.g. 0755.) **Recommend creating missing parents with 0755**:
  archives made from a list of files have no directory entries.
- T6 *Duplicates:* the same path twice (also a file and a directory, or a directory
  twice) refuses the archive (`Duplicate`, D-096). (Last one wins, as appending tools
  intend.) Keep.
- T7 *Types:* regular files (`0` and NUL), directories (`5`), symbolic links (`2`),
  hard links (`1`) and the meta headers `x`, `g`, `L`, `K`. Everything else is
  `EntryType`: devices and FIFOs (owners), and also contiguous files (`7`, which
  POSIX allows reading as regular files) and every GNU or vendor type (sparse `S`,
  multi-volume `M`, volume label `V`, incremental `D`, `N`, Solaris `A`, …).
  (Read `7` as a regular file.) Keep.
- T8 *Modes:* permission bits 0–0o777 are restored exactly (D-096), whatever the
  umask; world-writable bits are kept (the tree is inside a 0700 root). Set-user-ID,
  set-group-ID, sticky or file-type bits in the mode field refuse the archive
  (`Mode`, D-096). A symbolic link's mode field is ignored (Linux keeps none; D-096
  records 0o777). Owners (uid, gid, names) are never restored: files belong to the
  caller. (Clear set-ID/sticky bits instead of refusing; normalise every mode to
  0644/0755.) **Recommend clearing set-ID/sticky bits instead of refusing**: an
  archive made inside a set-group-ID directory carries 02755 directories and is
  harmless once the bit is gone.
- T9 *Times:* every entry and the new root get the caller's time (whole seconds
  since the epoch; the build command is expected to pass `SOURCE_DATE_EPOCH`) as
  access and modification time when they are unpacked (reading a file later may
  update its access time, as with any file); the archive's own times are ignored.
  (The archive's times: also reproducible, since the archive is checksum-pinned, and
  they keep generated files newer than their sources, which some `make` rules rely
  on.) Keep, unless real recipes show the ordering matters.
- T10 *Symbolic links:* D-096's rules: the target is relative, not empty, without
  empty components; it is resolved as the kernel would (links expanded before `..`)
  against the archive's own entries and may not leave the tree at any step (also
  through other links); at most 40 hops. A target that does not exist is allowed
  if its path stays inside (source trees contain links to files the build creates).
  (Refuse dangling links.) Keep.
- T11 *Hard links:* the target is an earlier regular file of the archive, named by
  its archive path exactly (also through an earlier hard link); a later, missing,
  directory, symbolic-link or outside target is `HardLink`. It is unpacked as an
  independent copy with the target's bytes and mode, and the copy counts towards the
  unpacked limit. (A real hard link: needs `linkat` in sloplibc.) Keep.
- T12 *Headers:* the checksum is the unsigned byte sum (POSIX); a signed sum is
  refused. Magic `ustar\0` + `00` (POSIX) or `ustar  \0` (GNU); a v7 header without
  magic is `Magic`. The fields SPAM uses (mode, size, checksum) must be octal digits
  followed only by NUL or space: leading spaces, signs and base-256 (GNU's encoding
  for large numbers) are `Number`. Fields SPAM does not use (uid, gid, mtime, device
  numbers, user and group names, GNU's fields in the prefix area) are not checked.
  The ustar prefix is joined to the name with `/`; GNU headers have no prefix. A
  directory or link entry with a non-zero size is `Size`. Keep.
- T13 *pax records:* `LENGTH SP KEY=VALUE LF`, length decimal without leading zero,
  at most 6 digits, exactly reaching the record's line feed; keys printable ASCII
  without `=`; no bytes after the last record; at most 64 KiB per header. Honoured:
  `path`, `linkpath`, `size` (a plain decimal; non-empty UTF-8 without NUL for the
  names; an empty value, POSIX's "delete", is refused). Ignored: `atime`, `ctime`,
  `mtime`, `uid`, `gid`, `uname`, `gname`, `comment`, `charset`, and extended
  attributes `SCHILY.xattr.*`, `LIBARCHIVE.xattr.*` (never restored, D-096).
  `hdrcharset` only with the UTF-8 value. Any other key refuses the archive
  (`Pax(Key)`: `GNU.sparse.*`, ACLs, `SCHILY.dev`, …); a key twice in one header is
  `Pax(Duplicate)`. (Ignore unknown keys, which POSIX permits.) Keep: an unknown key
  may change what the entry means (sparse maps do).
- T14 *Global headers (`g`):* accepted with ignored keys only (`git archive` writes a
  `comment` with the commit id); `path`, `linkpath` or `size` in one is `Pax(Key)`.
  Keep.
- T15 *Meta headers:* at most one `x`, one `L` and one `K` before an entry, and they
  must be followed by an entry (`Meta`); a pax `path` together with an `L` name, or a
  `linkpath` with a `K` name, is `Meta`; so is a link name on a file or directory.
  GNU long names: the name and exactly one NUL, at most 4,096 bytes (`LongName`,
  `Limit`); the `L`/`K` header's own name field is ignored. Keep.
- T16 *End:* two zero blocks are required; after them only zero bytes (tools pad to
  10,240 bytes); the length is a whole number of 512-byte blocks; a single zero block
  followed by a header is `Truncated`; other bytes after the end are `TrailingData`.
  The gzip layer is SPAM's (concatenated members allowed, trailing bytes refused).
  Keep.
- T17 *Limits:* D-096's: at most 4,096 entries (after hard links), 256 MiB unpacked
  (files, hard-link copies and link targets together), the path limits above; plus
  320 MiB for the compressed input and for the tar stream (`MAX_ARCHIVE`), 16,384
  header blocks, 64 KiB per pax header, 4,096 bytes per long name. Everything is
  held in memory (input plus decompressed stream). (Larger limits for big sources:
  GCC or LLVM have far more than 4,096 files.) **Recommend raising the entry limit for
  source archives** (for example 65,536 entries and 1 GiB) when the first real recipe
  needs it; memory then grows with it.

**Patches: agent's choices (alternatives; recommendation).**

- P1 *Format:* unified diffs as POSIX `diff -u`, GNU diffutils and git write them:
  `--- OLD` / `+++ NEW` (a name ends at the first TAB; a timestamp after it is
  ignored), hunks `@@ -l[,s] +l[,s] @@` (an omitted count is 1; text after the second
  `@@` is ignored), lines ` `, `-`, `+`. Every byte must belong to a file section.
- P2 *Text:* the patch is UTF-8 without NUL, ends with a line feed and has lines of
  at most 64 KiB. A target file must be UTF-8 without NUL (`Binary`, `Encoding`).
  Bytes are compared exactly: a carriage return is part of its line (no CR LF
  conversion). (Accept any bytes except NUL in patches and targets.) **Recommend
  accepting any bytes except NUL**: older sources contain Latin-1 files.
- P3 *Text outside files:* refused (`Garbage`): an e-mail header or description
  before the first file (`git format-patch`, Debian DEP-3 headers), text between
  files and a trailer such as `-- ` + version. Named case (review, P3-3): the
  output of `diff -r` / `diff -ruN` is refused too, because GNU diff writes a
  command line such as `diff -ruN a/f b/f` before **every** file (`Garbage` at
  line 1), and `Only in DIR: NAME` lines for files without `-N`. (Ignore text
  before the first `diff --git` or `---` line; also accept the `diff …` line
  before each file section when it names that section's two files; ignore or
  keep refusing `Only in` lines.) **Recommend ignoring a leading description**:
  most distributions' patches carry one; other text between files stays refused.
  **Recommend also accepting `diff -r`'s per-file `diff …` line** (a common shape
  of distribution patches; ignoring a leading description alone does not cover it,
  as it also appears between files), **and keeping `Only in` lines refused**: they
  mean the patch leaves out files that differ.
- P4 *Empty context lines:* a hunk line that is empty (a context line whose leading
  space was lost in e-mail) is `Hunk`. (Read it as an empty context line.) Keep.
- P5 *Names:* quoted names (`"a/b c"`) and names ending in a space are `Header`;
  after one component is stripped the rest must be a D-096 canonical path (`Path`;
  an absolute name is refused, not made relative). Different old and new paths are a
  rename (`Rename`); both `/dev/null` is `DevNull`. Keep.
- P6 *Creation:* `--- /dev/null`, exactly one hunk `-0,0 +1,N`; nothing may exist at
  the path (not even a symbolic link: `Exists`); its directory must exist
  (`Missing`; directories are never created). Mode 0644, or git's `new file mode`
  100644/100755. (Create missing directories, as `git apply` does.) **Recommend
  creating missing directories with 0755**: patches that add a file in a new
  directory exist.
- P7 *Deletion:* `+++ /dev/null`; hunks may only remove lines, every line must match
  and the whole file must be removed (`NotEmpty` otherwise). Directories left empty
  stay. (Remove them.) Keep.
- P8 *git headers:* a `diff --git a/P b/P` section must name the same path as its
  `--- a/P` and `+++ b/P` lines (git's `a/`/`b/` prefixes). `index HASH..HASH[ MODE]`
  (lowercase hex) is checked and ignored; `new file mode` and `deleted file mode`
  must match a creation or deletion. `old mode`/`new mode`, `similarity index`,
  `rename …`, `copy …`, `GIT binary patch`, `Binary files … differ` and modes other
  than 100644/100755 (120000 symbolic link, 160000 submodule) are `Unsupported`. A
  git section without `---`/`+++` lines (an empty file created or deleted, a mode-only
  change) is `GitHeader`. (Accept creating and deleting empty files.) Keep.
- P9 *Hunks:* in order, not overlapping, never two at one position; the new line
  numbers must equal the old ones plus the earlier hunks' net change (owners' answer
  52, also for the second line number); a hunk that changes nothing (`-l,0 +l,0`) is
  `HunkHeader`; numbers have at most 9 digits and no leading zeros. A line after the
  stated count belongs to the next section and is refused there. Keep.
- P10 *No newline:* `\ No newline at end of file` exactly (git and GNU diff in the C
  locale), once per line; after it no further line on that side of the file.
  (Accept translated markers.) Keep.
- P11 *Same file twice* in one patch is `Duplicate`. (Apply the sections in order.)
  Keep.
- P12 *Targets:* reached one component at a time without following symbolic links (a
  linked or non-directory component is `NotDirectory`); the target must be a regular
  file (`NotRegular`: symbolic links, FIFOs, devices; opened non-blocking) with one
  link (`Linked`) and at most 64 MiB (`TooLarge`). A changed file keeps its
  permission bits. Changed and created files, and each directory whose entries
  changed, get the caller's time (as T9); untouched files keep theirs. Keep.
- P13 *All or nothing:* parse, read and compute every file first (each result at
  most 64 MiB, all results together at most 256 MiB, D-096's unpacked limit); any
  refusal so far changes no file's content, permissions or modification time
  (reading a target may update its access time). Then everything is staged: each
  new content is written to a temporary file `.spam-patch-` + 32 random hex digits
  beside its target (created 0600, then its mode and time, synced), and each file
  to delete is moved aside to such a name in its directory (an empty file is
  created exclusively and the target renamed over it, so nothing else is
  replaced), which finds a directory that forbids the deletion before anything is
  replaced (review, P3-1). A staging failure removes the temporary files and moves
  the set-aside files back: file contents, permissions and modification times are
  as before; the directories written in get a new modification time. Only then is
  each new content renamed over its target and each set-aside file unlinked. This
  last step can still leave part of the patch applied, in exactly these cases: an
  I/O error (for example from the disk), or a target that this user may not
  replace although its directory is writable: a file of another user in a sticky
  directory, an immutable file, or a mount point. A tree unpacked by `tar`
  contains none of them (T8 refuses sticky bits; owners and attributes are never
  restored), so they arise only in a tree the caller made otherwise. The caller
  discards the build directory on any error (D-096's boundary). (Also move every
  changed target aside while staging, which closes the sticky and immutable cases
  too; copy the whole tree first and swap it.) Keep.
- P14 *Limits:* 4 MiB per patch, 64 KiB per line, 1,024 files and 65,536 hunks per
  patch, 9-digit line numbers, 64 MiB per target, 256 MiB of results.

**Errors.** `tar::Error`: `Limit`, `Compression(gzip::Error)`, `Truncated`, `Checksum`,
`Magic`, `Number`, `EntryType`, `Pax(tar_pax::Error)` (`Limit`, `Length`, `Syntax`,
`Duplicate`, `Key`, `Value`), `LongName`, `Meta`, `Path`, `Size`, `Mode`, `HardLink`,
`Symlink`, `Duplicate`, `Parent`, `TrailingData`, `Destination` (bad leaf or time),
`Io(errno)`. `patch::Error { kind, line }` with `kind` one of `Limit`, `Binary`,
`Encoding`, `Unterminated`, `Empty`, `Garbage`, `Header`, `Path`, `Rename`, `DevNull`,
`Unsupported`, `GitHeader`, `HunkHeader`, `Hunk`, `NoNewline`, `Order`, `Change`,
`Duplicate`, `NoHunks` and the 1-based patch line. `patch_apply::Error`:
`Patch(patch::Error)`, `File { path, problem }` with `problem` one of `Missing`,
`Exists`, `NotDirectory`, `NotRegular`, `Linked`, `TooLarge`, `Binary`, `Encoding`,
`Mismatch(hunk)`, `NotEmpty`, `Io(errno)`; `Limit`, `Time`, `Io(errno)`. How a
command shows them is not decided here.

**Testing.** Written from POSIX.1-2008 `pax` (ustar and pax formats), the GNU tar
manual's format chapter, POSIX `diff`, the GNU diffutils manual and git's diff
documentation; no implementation's source was read. Inputs come from independent
writers: Python's `tarfile` (ustar, GNU, pax; gzip from Python's `gzip`) and
`difflib.unified_diff`, plus a test-only tar writer and LCS diff writer in Rust.
- `spam-unit` (also in QEMU): 216 new checks, every hand-made malformed archive, pax
  header and patch with its defined error (and line); exact, offset, fuzz, no-newline,
  creation and deletion cases in memory; since the review also a second marker after
  a longer line, two hunks at one position and a correctly sized pax record with a
  leading zero, each of which a surviving mutant accepted. 3,654 → 3,870 checks,
  about +0.8 s of 34 s under emulation on the development Mac.
- `spam-fuzz`: four new families of 12,000 inputs each: tar archives with
  checksum-preserving header mutations (an accepted archive must also have every
  parent as a directory entry and only links the reference below resolves inside
  the tree), pax records, patches with apply-to-new-text checks, and `links`: random
  trees with chains around 40 links, `./` walks around 8,192 steps, one link
  followed up to 44 times in a row, cycles, escapes, missing and over-long
  resolutions and malformed targets, where the link check must agree with the
  previous implementation, kept as a test-only reference, on refusal and on the
  first dangling link. Seed 0x5a3 accepts 4,521 archives, 6,484 pax headers, 6,071
  patches and 5,442 trees; the whole program takes about 19 s.
- `spam-archive-run` (new host suite, `make check`): 739 checks in 210 cases (743
  where directory permissions are enforced). Validating the review's worst case at
  every limit (4,096 entries, 16 directories of 240-byte names, five chained links
  of 4 KiB `a/../` targets and 4,075 links to the first, or to a short target) must
  finish within 60 s; it took 7.1 s here under emulation and did not finish in 60 s
  before the fix (the review's series 100/200/400/800 links: 4.4/12.2/49.0/241 s
  before, 0.04/0.06/0.08/0.21 s after; the full archive more than 56 minutes before,
  6.9 s after; the control with links to a short target 26.9 s before, 6.9 s after).
  Most of the remaining 7 s is spent in sloplibc's allocator, which walks every heap
  block on each allocation and free: parsing 4,000 entries costs about 4 times as
  much as 2,000 whatever the entries are (reported separately, not changed here).
  Archives
  from `tarfile` in GNU, pax (also with a global header) and ustar formats, plain and
  gzip: trees equal the archive (types, bits, bytes, link targets) with the fixed time
  everywhere and a 0700 root, under umask 000 and 077; 600 files; 60 levels; hostile
  archives each give their error and create nothing (absolute, `..`, `./`, link
  escapes direct and through chains, writing through a link, hard links out of the
  tree, devices, FIFO, contiguous, set-ID and sticky bits, duplicates, missing
  parent, non-UTF-8 name, a sparse pax key, 4,097 entries, 257 MiB through hard
  links, an entry claiming 8 GiB, trailing data, truncation, mislabelled
  compression, bad checksum, an existing or linked destination). 150 random
  multi-file `difflib` patches (modify, create, delete, 0–4 context lines) apply
  exactly; modes and times as stated; refused patches (mismatch in a later file,
  offset, fuzz, symbolic-link target, linked directory, hard-linked file, FIFO,
  binary and Latin-1 targets, missing, existing, missing directory, partial
  deletion, `..`, absolute, rename, mode change, NUL) leave every entry's kind,
  permission bits, bytes or link target and modification time as they were, with no
  temporary file (access times are not compared: reading a target may update its
  access time); a staging failure (file-size limit, and where permissions are
  enforced an unwritable directory, for a changed file and for a deleted one)
  removes what it staged and moves set-aside files back.
- Isolated mutants (scratch edits, reverted, not committed): staged temporary files
  not removed on a staging failure (caught by `spam-archive`); new line numbers not
  checked (2 unit checks fail); context lines not compared (4 or more unit checks
  fail); unknown pax keys ignored (unit checks fail); archive times not set (caught
  by `spam-archive`). A hard link allowed to name any earlier entry survived and is
  equivalent: the later conversion refuses a link whose target is not a file.
- Mutants of the review fixes (same method): in the link check, a 41st link
  allowed, nested steps not counted, a file reached through a link used as a
  directory, a dangling link not inherited from the link it reaches, missing
  components left out of the byte or the level count, and `..` at the root
  allowed: each fails `spam-fuzz`. The review's surviving mutants (a second
  no-newline marker, two hunks at one position, a pax length with a leading zero)
  now each fail one `spam-unit` check, and skipping the link check in the tar
  reader now fails `spam-fuzz` (an entry below a missing parent).

## D-133 — Recipes, `spam build` and `spam package` (Stage 8 #11 part 3)

- **Date:** 2026-12-12 · **Status:** implemented on `stage8-11c-build` (stacked on
  `stage8-11b-archives`). The owners' answers below are decided; every item marked
  **agent's choice** is the implementing agent's most conservative reading,
  **awaiting the owners**. **Unfinished:** build dependencies resolved from
  repositories (61.a) and `spam install --build NAME` (signed repository recipes)
  need repositories (#9, #10) and are not implemented: a recipe that declares build
  dependencies is refused with a message saying so, and the cache key has a fixed,
  empty build-dependency field where their archive digests will go. The minimal
  seccomp filter the owners asked for in D-112 ("added in a later part") is not
  implemented either.
- **Problem:** turn a recipe directory (specification §7) into a signed `.slpkg`
  by running its untrusted build script in the sandbox of D-112 over sources and
  patches handled by D-129, and sign a prepared tree without a script (`spam
  package`), with a build cache and local installation (§8).
- **Owners' answers.** 2026-12-06 (D-112 and the agreed assumptions): the script
  sees the base `/bin` read-only plus declared build dependencies; without
  unprivileged user namespaces the build fails with a clear error and there is no
  `--no-sandbox`; `spam build` as root is refused; `--sign-key FILE` is needed for
  build and package and install needs the matching public key; repositories can
  carry signed recipes (`install --build NAME`); recipes declare a target and only
  x86_64 is tested; sources need a SHA-256 and are fetched before the sandbox, with
  no network inside; fixed timestamps and environment, default time limit 1 hour;
  each build uses a fresh private area and only declared outputs are copied out;
  the base system's slopsh runs the script; `https://` is refused until TLS exists.
  2026-12-07, questions 55–66, relayed by the project member who forwards the
  owners' decisions:
  - 55.b: patches are applied in the order `package.toml` lists them.
  - 56.a: the script installs into `$DESTDIR`; everything in it becomes the package.
  - 57.a: checksums live only in `package.toml`.
  - 58.a: several sources, as a list, each with a URL and a SHA-256.
  - 59.a: files in `sources/` are allowed; a SHA-256 is still required.
  - 60.a: named options with defaults; `--option NAME=VALUE`; the script sees
    `SPAM_OPT_NAME`.
  - 61.a: build dependencies are resolved from repositories into the store and shown
    read-only (unfinished, see Status).
  - 62.a: a build cache keyed on recipe, sources, build dependencies and target;
    `--no-cache` forces a rebuild.
  - 63.a: the output is `NAME-VERSION-ARCH.slpkg` in the current directory;
    `--output DIR` changes it.
  - 64.a: `spam package ./xyz` packs a prepared tree into a signed `.slpkg` without
    running any script.
  - 65.a: `--install` installs into the current profile, recorded as built locally.
  - 66.a: the target is passed as `SPAM_TARGET`; SPAM does nothing else with it.
- **Where each answer is in the code.** `recipe.rs` parses and checks
  `package.toml` (58.a, 59.a, 57.a, 60.a, https refused) and computes the cache key
  (62.a) and the built metadata (65.a); `build.rs` runs the steps listed in
  README.md (sources before the sandbox, 55.b order, `SPAM_TARGET`, `SPAM_OPT_*`,
  `SOURCE_DATE_EPOCH`, 3,600 s default, `/bin/slopsh`, base `/bin` read-only, root
  refused, sandbox errors reported and never bypassed, 56.a `$DESTDIR`, 63.a output,
  64.a `package_tree`); `build_tree.rs` collects `$DESTDIR` (and `payload/`) and
  removes the build area; `cli.rs` adds the commands and flags (65.a `--install`
  through the existing local install with the build's public key).
- **Shared changes:** the Rust FFI declares C sloplibc's existing `chmod` and
  `umask` (no C change); `package::metadata` is public; `fs::read_secret` and
  `fs::wipe` read a secret file under the trusted-path rule and clear buffers;
  `cli::run_with` takes the sandbox runner so the host suite can pass a stand-in.

**Agent's choices (alternatives; recommendation).** Each is also a question in the
PR description.

- B1 *Recipe shape:* the specification's example: `[package]`, `[dependencies]`,
  `[source]` or `[[source]]` (keys `url` or `file`, `sha256`, `patches`), `[build]
  script`, and `[options]` NAME = "default". Patches are listed per source and
  applied to that source's tree. Unknown tables and keys are refused. (Patches as a
  top-level list applied to the first source; a `[[patch]]` table with a `source`
  key.) Keep.
- B2 *Target:* the single `architecture` entry is the target; two or more entries,
  or none, are refused. (A `[build] target` key; a `--target` flag that must be
  listed.) Keep until cross-compilation is designed.
- B3 *Options:* names `[A-Z][A-Z0-9_]*`, at most 64 bytes; values printable ASCII,
  at most 256 bytes; at most 64; every value is a string; undeclared or repeated
  `--option` names are refused. (Lower-case names mapped to upper case; typed
  values.) Keep.
- B4 *Sources:* `.tar` and `.tar.gz` only (D-129), named by the file name (for a URL,
  its last path segment); each must hold exactly one top-level directory, which
  becomes `/build/src/NAME`; two sources with the same top-level name are refused;
  at most 16 sources; the same URL, file or checksum twice is refused. (Unpack each
  source as stored into `src/N/`; allow archives without a top directory.) Keep.
- B5 *Patches:* files in `patches/`, at most 64 in all, each at most 4 MiB, no
  checksum of their own (they are part of the recipe, like the script); the same
  patch name twice is refused. Keep.
- B6 *Build area:* `/build` is the working directory and holds `src/`, `destdir/`,
  `home/` and `tmp/`; the script alone is in `/recipe`, read-only; `sources/`,
  `patches/` and `package.toml` are not visible inside. (Show the whole recipe
  directory read-only.) Keep: the script needs nothing else, and less is shown.
- B7 *Environment and time:* exactly `DESTDIR`, `HOME`, `LANG=C`, `PATH=/bin`,
  `SOURCE_DATE_EPOCH=0`, `SPAM_OPT_*`, `SPAM_TARGET`, `TMPDIR`, `TZ=UTC`; umask 022;
  every unpacked and patched file gets time 0. (`SOURCE_DATE_EPOCH` from a recipe
  key; the archives' own times, D-129 T9.) Keep.
- B8 *Log:* the script's output goes to a private log file that is shown on
  standard error after the run, with every byte other than printable ASCII, tab and
  newline written as `\xNN`; it is not kept. (Live output; keep the log next to the
  package.) **Recommend live output** once the sandbox can stream to a pipe the
  caller drains while waiting; the escaping stays.
- B9 *Cache:* `STATE/build-cache/<key>.slpkg`; the key also covers the signing public
  key (a package is cached per key); the base `/bin` is not in the key (a changed
  base system reuses old packages until `--no-cache`); `--no-cache` neither reads
  nor writes, so it also leaves a bad entry in place; nothing removes entries (#12).
  (Key over the base `/bin` too; rebuild over a bad entry; let `--no-cache` replace
  a bad entry.) **Recommend adding the base `/bin`'s digest to the key** when
  repositories pin base packages.
  - *What a hit checks, exactly:* the entry is a single-link regular file of at most
    128 MiB (a symbolic link, a hard link or a directory there is an error); its
    signature verifies with this build's signing key; and its metadata equals this
    recipe's `package.toml` plus `[local-build]` (target and options). An entry
    that fails one of these is an error that names `STATE/build-cache/<key>.slpkg`
    and the reason, and is not removed (agent's choice: the conservative one; today
    every normal build of that recipe then fails until the user removes the file).
  - *What a hit does not check (known limit):* the script and the patch bytes are
    in the key but not in the metadata. A package built from the same `package.toml`
    and options with another script or other patches, placed under this build's
    key, is accepted, copied to the output and installed with `--install`. The
    independent review showed this by renaming one recipe's entry to another's key;
    the host suite pins it as a known limit, so a change is deliberate. Placing such
    a file needs write access to the user's own private state directory (mode 0700),
    which the build script does not have: it takes another program running as the
    user, or a cache copied from somewhere else. The earlier wording here ("an entry
    that is not this recipe's package is an error") claimed more than this.
  - *SPAM's own version is not in the key (known limit):* the only version marker is
    the fixed text `spam build cache 1` at the start of the key. A later SPAM that
    unpacks, patches or runs builds differently reuses entries an older SPAM made;
    one that changes the `[local-build]` format turns every old entry into an error
    instead of a rebuild, unless that text is changed with it.
- B10 *Build directories:* `STATE/build/build-RANDOM`, 0700, removed after every
  run, success or failure (read-only, unreadable and deep trees the script left
  included); a `spam` killed during a build leaves it behind, and `spam check`
  ignores it. A `spam` killed between writing and renaming the cache entry or the
  output also leaves a temporary file `.spam-build-<random>` in `STATE/build-cache/`
  or in the output directory; it is never read or used, and nothing removes it.
  (Remove leftovers at the next build; a `spam clean` in #12.) Keep for now; #12's
  `clean` should remove both kinds, and who removes temporary files in the user's
  output directory is part of the same open choice.
- B11 *Output files:* created 0600 through a temporary file and a rename; an
  existing `NAME-VERSION-ARCH.slpkg` is refused before anything runs. (0644;
  `--force`.) Keep. *Limit:* the name is checked to be free again just before the
  rename, but the rename itself replaces a file that appears in between (another
  program of the same user, or a shared directory without the sticky bit). This is
  suspected from the code, not reproduced. A rename that refuses an existing name
  needs `renameat2` with `RENAME_NOREPLACE`, or `linkat` and `unlinkat`. SPAM's Rust
  FFI has neither: C sloplibc has only a path-based `link`, and SPAM's store and
  profile code rename only to names that may be replaced. A new sloplibc system-call
  wrapper is not added in this part. So "never replaced" holds only when nothing
  races the build for the same name.
- B12 *Built locally:* recorded in the package's own metadata as a `[local-build]`
  table (target, options), so the signature covers it; recipes and `spam package`
  input may not contain that table; `spam info` does not show it yet. (A field in
  the package database; showing it in `info`, which would then have to read the
  archive.) **Recommend showing it in `info`.**
- B13 *`spam package`:* `DIR/package.toml` (used unchanged, no `[local-build]`) and
  `DIR/payload/` (the tree, with the `$DESTDIR` rules); refused as root and with
  `--root`, `--profile`, `--user` and `--system`; no cache. (Use the recipe
  directory's `$DESTDIR` from an earlier build; allow root, since nothing runs.)
  Keep. *Group 0:* `spam package` refuses user ID 0 only; a user whose group or a
  supplementary group is 0 may run it, since it runs nothing (agent's choice;
  alternative: refuse group 0 as `spam build` does). `spam build` refuses group 0
  first, before anything is read (D-112: "group 0 is refused").
- B14 *`$DESTDIR` rules:* besides D-096: refused are an empty tree, entries not owned
  by the user, hard links, set-user-ID, set-group-ID and sticky bits, devices, FIFOs,
  sockets and unreadable entries. (Drop set-ID bits and copy hard links instead of
  refusing.) Keep: a package with set-ID files needs an owners' decision anyway.
- B15 *Signing key file:* 32 raw bytes or 64 lowercase hex digits (and an optional
  newline), a single-link regular file of the user's with no group or other access,
  in a directory that passes the trusted-path rule; read before the build (public
  half only) and again to sign, which fails if it changed. (Keep the seed in memory
  during the build.) Keep: the seed is never in memory while the script runs.
- B16 *Flags:* `--time-limit SECONDS` (1–604,800) names the limit; `--profile` with
  `build` requires `--install`. Keep.
- B17 *Limits:* `package.toml` 64 KiB, script 1 MiB, 16 sources, 64 patches,
  64 options; downloads at most 4 at once, 320 MiB each. Keep. There is no limit on
  all sources together: every source is held in memory at once while sources are
  unpacked. The review measured SPAM's peak memory at 111 MiB for one 40 MiB source
  and 257 MiB for four; at the limits (16 × 320 MiB) that is an estimated 5–6 GiB of
  memory, plus up to 5 GiB of downloads on disk. The 64 KiB bound on `package.toml`
  also bounds parsing time: the TOML parser on `main` grows quadratically for some
  shapes (about 4 s at 64 KiB under emulation; reported to the owners separately).
- B18 *Downloads and the time limit:* `--time-limit` covers the script only. Each
  download attempt may take up to an hour (the HTTP client's default total), four at
  a time, so a recipe with 16 slow sources can spend about 4 hours before the
  script's own limit starts; unpacking and patching are not limited in time either.
  (Count downloads and unpacking against `--time-limit`; a separate total time for
  downloads.) Keep until the owners answer.

**Security.** Recipes, sources, patches and everything the script writes are hostile
input. Before the package is signed, SPAM writes nothing but its state directory,
the empty `build/` and `build-cache/` directories in it and the private build
directory (the cache entry and the output are written only after signing, each
through a temporary file and a rename). The signing key is read by SPAM outside the sandbox and
is never visible inside it (QEMU checks that the script cannot read it, and both
suites that no log or output contains it). The script's output is shown escaped,
and so is every name from the build tree, `payload/`, an archive, a patch or a
recipe (a key of `package.toml`) that a message shows: each byte that is not
printable ASCII becomes `\xNN` (`build_text::shown`; the log keeps tabs and line
feeds, a name does not).
Every size SPAM itself reads is bounded (above, and D-096/D-129). What the script
does is not: its disk use in the build area and the length of its build log have no
limit (the owners' "no other default limits", D-112), so a script can fill the disk,
and its whole log is copied to standard error. `http://` sources are fetched by
SPAM as the user, outside the sandbox: a hostile recipe can make SPAM send requests
to `127.0.0.1` or other private addresses, directly or through a redirect, and
learn from success or failure whether such a URL serves bytes with a given SHA-256
(open question 3 below).

**Testing.** `spam-unit` `recipe` cases (every refusal of `Recipe::parse`, the limits
at and over each bound, options, metadata, the cache key's inputs); `spam-fuzz`
families `recipe`, `option` and `file name` (invariants against independent
oracles); `make spam-build-run` on the host with `spam-build-fixture`, the real
command with a stand-in for the sandbox that never executes a script (it follows a
`fake-install` file of the unpacked source and reports what it saw): usage errors,
every refusal with its message and with nothing written, `http://` sources from a
loopback server, patch order, the fixed environment, byte-identical builds, the
cache and every input of its key, hostile `$DESTDIR` contents planted while the
build is held, removal of hostile build trees, `--install`, `spam package`, and an
injected error and a kill at every checkpoint (no partial package or cache entry;
`spam check` passes); `make run-test-spam-build` in QEMU with the real sandbox: a
build as uid 1000 with a patch and an option, what the script could not reach
(recipe, `/bin`, `/`, the key, the network, uid 0; for the network the suite first
brings the host's loopback up and checks that there a connection to its closed
port 9 gets ECONNREFUSED, so ENETUNREACH inside shows the sandbox's own network
namespace, as in the D-112 suite), byte-identical rebuilds, the
cache, `--install`, a set-user-ID output, a time limit, root and a system without
user namespaces refused, and no build directory left. Added after the review: a cache
entry signed with the right key whose metadata differs (it kills mutant M9, which
deleted the metadata comparison); damaged, symbolic-link, hard-link and directory
entries, each with its exact message and code, nothing removed, and `--no-cache`
building past them; the swapped entry pinned as a known limit; the key file changed
while the build is held (kills mutant M12); plain messages for refused archives, gzip
data, patches, a symbolically linked key and an unreadable recipe directory or
file; and, as root, a user with group 0 or a
supplementary group 0 refused before anything is read or written.

**Independent review (2026-12-12).** A read-only review by another agent found no
P1, one P2 and eleven P3 points; the sandbox boundary, the key handling, source
checking and the copy out of `$DESTDIR` held under every probe. P2: the docs claimed a
cache hit detects "not this recipe's package", but the script and patches are not
checked, and the metadata check had no test. Fixed in this part: the docs (B9), a
test for the metadata check, a test pinning the swapped-entry limit, a test for the
key changed during the build, messages that name the cache entry and the reason, plain
messages instead of Rust debug text, and group 0 refused first. Documented: SPAM's
version not in the key (B9), the check-then-rename window (B11), memory (B17), the
time limit (B18), temporary files (B10), sizes the script controls (Security), and
`spam package` with group 0 (B13).

**Maintainer review of PR #171 (2026-12-12).** Three points, each fixed with its test
first. P2: a name in `$DESTDIR` or `payload/` with a terminal escape sequence reached
standard error unchanged in the refusal message; such names (and the recipe keys,
archive top directories, patch paths and build dependencies a message shows) are now
escaped as above, and the host suite checks that standard error holds no ESC or BEL
byte for `$DESTDIR`, `payload/`, a top-level table key and an option name. P3: a
`package.toml` that passes `Recipe::parse` but whose metadata with the
`[local-build]` table goes over D-096's 65,536 bytes was found only after the
script ran and was reported as "the package would exceed 128 MiB"; it is now
refused while the inputs are read, after the options are resolved, with the real
reason (exactly 65,536 bytes still builds). P3: the QEMU network probe connected to
10.0.2.2 in an image without a network, which fails outside the sandbox too; it now
connects to the host's loopback, brought up first (above). Agent's choices, awaiting
the owners: a name in a message escapes every non-ASCII byte too (a UTF-8 name such
as `café` shows as `caf\xc3\xa9`), tabs and line feeds included, which is stricter
than the log; the size refusal reads "package.toml and the [local-build] table spam
build adds come to N bytes; package metadata is at most 65,536 bytes (D-096)"; the
probe's address and port (127.0.0.1:9).

**Open questions for the owners (this part).**

1. *Should a cache hit be checked against every input?* Today a reused package is
   checked against the recipe's `package.toml` and options, but not against its
   script or patches (B9). Choices:
   (a) SPAM writes the cache key into the signed `[local-build]` table of every
   locally built package, and a hit must carry this build's key. Every input is
   then checked, and the signature protects it. Cost: one more line in the signed
   metadata of locally built packages, which installed packages then show too; old
   cache entries no longer match and are rebuilt (if the key's version text changes
   with it) or become errors.
   (b) A separate small file next to each cache entry that lists what it was built
   from. Nothing signed changes, but the file is not signed, so it protects against
   accidents, not against someone who can write the cache.
   (c) Rebuild whenever in doubt: an entry that fails a check is rebuilt and
   replaced instead of being an error. This changes what happens with a damaged
   entry, but without (a) or (b) it still cannot see a swapped script or patch.
   (d) Leave it as it is, documented.
   **Recommendation: (a)**, since it is the only one that makes the docs' original
   promise true. It changes the contents of signed metadata, which is why it waits
   for you. Related: should a damaged entry stay an error (today) or be rebuilt,
   and should `--no-cache` replace it?
2. *Should SPAM's version be part of the cache key?* Today a newer SPAM reuses
   packages an older one built (B9). Choices: a build-format number in the key that
   is raised whenever building changes; SPAM's full version (every release then
   rebuilds everything); leave it. **Recommendation: the build-format number.**
3. *Should `http://` sources to private addresses be refused?* SPAM fetches sources
   as the user, outside the sandbox, so a hostile recipe can make it contact
   `127.0.0.1` or machines on the local network, directly or by a redirect.
   Choices: refuse loopback, link-local and private addresses (also after a
   redirect); refuse them unless a flag allows it; leave it. Refusing them would
   stop local mirrors (and the host test suite's local server) unless a flag allows
   them.
4. *Should `--time-limit` also cover downloads and unpacking?* Today it covers the
   script only (B18).
5. *Should there be a total memory and disk budget per build for sources?* Today
   only each source is limited (B17).
6. *Group 0:* `spam build` now refuses it before anything is downloaded (D-112
   already says group 0 is refused). Should `spam package`, which runs nothing,
   refuse it too (B13)?
