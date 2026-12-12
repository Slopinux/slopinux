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

## D-091 — Signed repository metadata: TUF roles, embedded signatures, caller-supplied trust

- **Date:** 2026-12-06. **Status:** owner decisions 1–8 below accepted by the owner
  (2026-12-06, owner-approved); decisions 3, 7 and 8 were revised and decisions 9–14
  added by the owner on 2026-12-06 after an independent security review of PR #109
  (relayed by the project member who forwards the owner's decisions). The concrete
  format and library are the agent's design within them and within D-064 (JSON
  metadata; Ed25519 over SHA-256; local directory first, then HTTP). Part 1 of
  Stage 8 #9 is the library only; the `spam repo …` and `search` integration is a
  later PR.
- **Problem:** repositories need signed metadata with key rotation, expiry and
  rollback protection (specification §11, §12; ROADMAP Stage 8 item 9, criterion 9),
  trust that never comes from the transport, and a format HTTP (#10) can reuse.
- **Owner decisions (2026-12-06):**
  1. Roles carry key lists with M-of-N thresholds, as in The Update Framework (TUF),
     with the roles root, targets, snapshot and timestamp.
  2. A package is trusted only if both hold: its SHA-256 and size are in signed
     targets metadata, AND its own `.slpkg` signature verifies with a publisher key
     that this metadata names.
  3. First trust (revised): a repository is added with its expected name and the
     SHA-256 of one specific root metadata file, both obtained by the user from a
     trusted place (a later `spam repo add NAME URL` passes them); no trust on first
     use. This supersedes the first answer, which named a single root key
     (`--key ROOTKEY`): one key, even one since rotated out, could anchor a new client
     to a forged root with its own key list, so M-of-N thresholds did not protect
     first trust. No root key supplied by the caller is involved any more.
  4. Repositories are configured per scope (an integration concern; the library
     assumes no global location).
  5. Signing keys are plain key files the user chooses (mode 0600), never inside state
     or repository directories. The library never generates, stores or looks for
     private keys; signing takes key material from the caller.
  6. Expired metadata or an obviously wrong clock always fails; no override.
  7. With the same package in several repositories, configuration order decides and
     the first repository that has the name wins entirely (versions never mix).
     Revised: a repository "has the name" only if it lists an entry of that name
     usable on the architecture being installed for (the entry lists that
     architecture or `any`); a repository with the name only for other architectures
     is skipped. Only real package names count, never `provides`.
  8. Repositories can also carry signed build recipes (for `spam install --build
     NAME`, #11). Targets entries therefore have an explicit kind: `package` now;
     `recipe` is reserved for #11. Revised: entries of a kind this version does not
     read (`recipe`, unknown kinds) are skipped and the targets file stays usable; an
     error (`TargetKind`) is raised only when such an entry is what was requested.
     They are covered by the file's signatures and hash like everything else and can
     never shadow or change a `package` entry.
  9. Delegated targets roles: none; one targets role signs everything.
  10. The clock tolerance stays 300 seconds.
  11. An earlier repository that is unavailable (its update failed) or whose metadata
      has expired blocks only the names its last trusted targets metadata listed
      (with the architecture rule of decision 7; that metadata is used only to learn
      the names, never to install from); a requested name it listed makes selection
      fail with an explicit "repository X is unavailable" result, other names fall
      through to later repositories.
  12. Hard-linked files in a local repository directory are accepted (their content
      is untrusted and verified anyway). Symlinks, FIFOs, devices and directories in
      place of files stay refused, and reads stay bounded and no-follow.
  13. No maximum validity period for any role: the publisher decides.
  14. (Recorded with 11.) A repository whose last trusted metadata does not exist at
      all (never successfully updated) is the agent's conservative reading of 11:
      its names are unknown, so it blocks every name. **Confirmed by the owner on
      2026-12-07** (D-114 decision 11, relayed by the project member who forwards
      the owner's decisions); it was an assumption until then.
- **Format (agent design, full reference in docs/spam/README.md "Repository metadata"):**
  `repository.json` is the timestamp role (the only unversioned file, the entry
  point); `metadata/root/N.json`, `metadata/snapshot/N.json` and
  `metadata/targets/N.json` are versioned (TUF consistent snapshots, always on).
  Every file is `{"signatures":[{"key","sig"}],"signed":DOCUMENT}`: the document's
  JSON text is carried as a JSON string and its decoded UTF-8 bytes are exactly what
  is signed, so no canonical-JSON step exists. Ed25519 signs the domain
  `Slopinux repository metadata v1`, NUL, the role name, NUL and SHA-256 of those
  bytes, as the `.slpkg` signature signs a domain and a digest (D-096). Keys are raw
  public keys in lowercase hex and are their own identifiers. Documents carry
  `type`, `spec` 1, the repository name, `version`, `issued` and `expires` (integer
  Unix seconds); snapshot and timestamp references fix version, length and SHA-256;
  targets entries carry kind, name, version, description (added by D-114),
  architectures, location (relative path or HTTP(S) URL), length, SHA-256, publisher
  keys and the dependency, provides and conflicts arrays. Unknown fields are errors.
  `spec` stays 1 after D-114 added the required `description`: no repository in
  this format had been published, so no reader has to tell the two apart; package
  entries of the earlier PR #109 form (without `description`) are now refused as
  `malformed:targets`. Signatures are embedded rather than in
  a `signatures/` directory so a file can never be paired with another version's
  signatures; docs/spam/README.md maps the §11 suggested names onto this layout. A reader counts
  each listed key once however many signatures it carries; only the signing tools
  refuse to add a second signature by the same key.
- **Bootstrap (decision 3):** root files are read from version 1 upward and only
  hashed until one has exactly the given SHA-256; that file must be at its own
  version's path, meet its own threshold, name the expected repository
  (`RepositoryName` otherwise) and not be issued in the future. Why this form and not
  "hash plus version number": the hash fixes the whole file, including its version,
  so the place it is served from cannot change what is accepted; the repository can
  only make bootstrap fail (`Anchor`) by hiding or replacing the file. The user needs
  only one value, and files before the match are never parsed. The anchor may be
  expired; the walk to the newest root follows and only that root must be unexpired.
- **Workflow:** TUF's client workflow implemented from the specification text, not
  from any implementation: root chain walk (each new root meets the old and its own
  threshold and is exactly N+1), timestamp → snapshot → targets with version, length
  and hash binding, rollback refusal for every role, expiry of every role, and a
  threshold that counts distinct listed keys once and ignores unlisted ones. Time is
  a parameter. To make decision 6's "obviously wrong clock" checkable, every document
  has an `issued` time and the client fails when `now + 300 s` is earlier than the
  newest `issued` it trusts or accepts (decision 10).
  - *Fast-forward recovery (TUF 5.3.11):* the trusted timestamp, snapshot and targets
    files and version floors are forgotten only when a key that was trusted for the
    timestamp or snapshot role is no longer trusted for that role, and only after the
    final root of the walk has passed its expiry check (TUF orders 5.3.10 before
    5.3.11). Why: recovery exists for keys REMOVED after a compromise; resetting on a
    mere addition (the first implementation reset on any key-set change) let an
    attacker replay older unexpired metadata after a routine key addition. The
    comparison is between the final root and a reference persisted in the state: the
    timestamp and snapshot key lists of the last root that passed an update's expiry
    check (the anchor at first). That is the root trusted before this update unless
    an earlier update accepted new roots and then failed; storing it means such a
    failure (or an expired final root) cannot make a later update miss a removal.
    A key removed and re-added within one walk is therefore no removal.
  - *Child references (TUF 5.4.3.2, 5.5.5; PR #109 review, 2026-12-07):* a new
    timestamp's snapshot reference and a new snapshot's targets reference must not go
    backward from the reference the latest accepted parent named (kept in the state,
    see below), from the stored child or from the child's floor; backward is a lower version or the same version naming
    another file (length or SHA-256 differs). The first implementation compared only
    with the downloaded child's version: after an update kept timestamp 2 (naming
    snapshot 2) but snapshot 2 never arrived, a newer timestamp naming snapshot 1
    again was accepted, so an attacker who can interrupt one refresh could move the
    reference back; the same for targets. The parent's reference counts even if the
    parent expired (TUF uses the trusted file for this check whatever its expiry). The recovery
    reset (key removal) forgets files, floors and references alike, as TUF 5.3.11
    deletes the trusted timestamp and snapshot.
  - *Named references in the trusted state (PR #109 re-review P2, 2026-12-07;
    owner question 193, answered 2026-12-11):* the reference was first read from the
    stored parent file, so a root raising the timestamp or snapshot threshold
    without removing a key (no recovery) dropped that file and its reference while
    the floors stayed, and after an interrupted refresh an older child was accepted
    again. The state now keeps each reference the latest accepted parent named
    (`references`, docs/spam/README.md) through that drop and serialisation; only
    the recovery reset forgets it. Owner answer to question 193, relayed by the
    project member who forwards the owners' decisions on 2026-12-11: "b) Add the
    field and keep format number 1 (state files written by earlier builds are read
    as not having it)" (the other options were a) format number 2 with format 1
    still read, which was built first on a relayed interim answer and is replaced,
    and c) no new field, the rollback floor raised only). So `spec` stays 1 (2 is
    refused like any unknown number), `to_bytes` always writes `references`, and a
    state without it is read with the references its stored parent files name.
    Those derived references pass the same checks as stored ones (review P3-1),
    so a state never loads once and fails after the next save. Agent's choices, the
    stricter reading where there was one, awaiting the owners: a stored reference
    must equal the one a stored parent file names (`null` refused then); a reference
    needs a parent floor; `null` with a child floor and no stored parent is
    accepted, because a state an earlier build wrote after its parent file was
    dropped is exactly that; the two shapes are told apart only by the member's
    presence, and when present it must be complete and valid (`null` or a partial
    object refused), every other member staying required. Consequences for
    repository operators (from rules above, not new decisions): a snapshot
    re-signed in place after thresholds rise (same version, new bytes, named by a
    new timestamp) is refused with `Rollback(Snapshot)` until a new snapshot
    version is published, because one version of a role is one file, so a
    threshold change needs new versions (the project's publisher never changes a
    complete document); and raising a threshold no longer drops a reference planted
    with a compromised timestamp or snapshot key: only removing that key (the
    recovery reset) does, as the maintainer asked.
  - *Equal timestamp version (TUF 5.4.3):* a timestamp with the trusted version is no
    change: the new file is discarded and the trusted one is used (its expiry still
    applies, so an expired trusted timestamp cannot be refreshed under the same
    version). The snapshot and targets it binds are then used without being read
    again when the trusted files are exactly the listed ones. With no trusted
    timestamp file (dropped after a root change) an equal version is accepted as new.
  - *Persisting (TUF 5.3.8, 5.4.5, 5.5.7):* `update` returns `Update { state,
    result }` and both types are `#[must_use]`; `state` is always the state to
    persist. Every step TUF persists at once is in it even if a later step fails:
    each accepted root, the recovery reset, the accepted timestamp, the accepted
    snapshot. The state therefore stores the latest accepted file of each role
    separately; a timestamp and snapshot newer than the targets file (a targets
    failure) is a valid state with no usable targets until the next update completes.
    The first implementation kept only root progress, so a failure at targets lost
    the new timestamp and snapshot floors and a replay of the older release was
    accepted (PR #109 review, P1).
  - *Trusted state on load:* treated as untrusted input. Checked: exact format and
    bounds; the stored root file against its OWN key list and threshold only (no
    older root is kept to chain it to); the recovery key lists; each stored
    timestamp, snapshot and targets file against the stored root's thresholds and
    name, at exactly its floor's version and an `issued` time not above the floor;
    the named references (above). Not checked on load: the clock and expiry (`targets` and `update` check them
    against the time they are given).
- **Remaining deviations from TUF:** repository name and `issued` checks are
  additions; first trust is a root-file hash instead of a root file shipped with the
  client; no delegations (decision 9); consistent snapshots are always on and only
  SHA-256 with an exact length is used; version floors survive when a stored file is
  dropped after a root change, and so do the named references (TUF would lose the
  reference with the file); fast-forward recovery is triggered by key removal (as above), which is how this
  project reads TUF's "keys have been rotated".
- **Packages and selection:** `check_package` enforces decision 2 and also requires
  the package's signed metadata to repeat the entry's name, version, architectures
  and dependency information, so resolution from metadata cannot differ from what is
  installed. `select` takes every configured repository in order as `Verified`
  targets or `Unavailable` (reason and last trusted targets) plus the architecture,
  and returns `Found`, `Absent`, `Unavailable(position, reason)` (decision 11, in the
  one function `unavailable_blocks`) or `Unsupported(position)` (decision 8).
- **Architecture rule (PR #109 re-review, 2026-12-07):** for one package name and
  version (equal precedence, so build-metadata spellings are one version), the
  architecture sets of all `package` entries are pairwise disjoint, `any`
  overlapping every architecture including another `any`; within one entry no
  architecture appears twice and `any` stands alone. The first implementation
  compared literal (name, version, architecture) strings, so `["any"]` next to
  `["x86_64"]` was accepted and `select` returned both entries for one package
  identity. Reader and writer refuse the same documents (`Malformed(Targets)`).
  Skipped entries take no part: decision 8 says they can never shadow or change a
  package entry, and they cannot, because they are never installable and
  `select` prefers any usable package entry over them. The check sorts one vector of
  (name, version, architecture) and compares neighbours: O(n log n), almost no
  allocation. `select` gets no second check of its own: every `Targets` from
  untrusted bytes passes the reader, and adding a defensive result variant would
  change the API a stacked PR builds on; the fuzz oracle asserts that no selection
  holds two entries of one version.
- **Bounds:** files: root 64 KiB, timestamp/snapshot 16 KiB, targets 8 MiB; 32 keys per
  role, 64 signatures per file, 8 publisher keys and 32 architectures per entry,
  16,384 entries, 4,096 strings per array and 131,072 per targets document, 2,048-byte
  URLs, 1,024 root versions per bootstrap or update, 24 MiB trusted state. Every
  violation is a defined error; nothing panics.
- **Transport:** a `Transport` trait returning bytes or `NotFound`/`TooLarge`/
  `Refused`/`Io`, and `LocalDirectory`, which opens every path component without
  following symlinks, opens the file once non-blocking and reads only a bounded
  regular file through that descriptor (decision 12). Repository files need no
  particular owner. HTTP is #10; an absolute URL location is refused with
  `Location` until then.
- **Open questions awaiting the owner:** none. Decision 14 was an assumption until
  the owner confirmed it on 2026-12-07 (D-114). The agent's choices under *Named
  references in the trusted state* are assumptions the owners may still revise.
- **Testing:** see STATUS.md and TESTING.md; hand-made cases for every role,
  thresholds and each criterion 9 result, generated inputs for every parser, a
  multi-update oracle over generated root chains and releases, a selection oracle,
  and exhaustive single-bit mutation of signed metadata (also with re-signed
  listings, so that only the file's own signatures can refuse it).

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

**Merged with main's HTTPS work (2026-12-12, branch `stage8-11-build`).** The owners'
answer "`https://` is refused until TLS exists" no longer settles the question:
main now has TLS (D-119) and `https://` repositories with `repo add --ca FILE`
(D-120), but `spam build` has no option that names CA certificates, and SPAM ships
none (D-094), so an `https://` source could not be verified. Agent's choice,
awaiting the owners: `https://` sources stay refused, and the message now gives
that reason ("https:// sources are refused: spam build has no option yet to name the
CA certificates that verify them (SPAM ships none, D-094); use http:// …") instead of
a TLS client that does not exist yet; the test changed first. Owners' question: should
`spam build` accept `https://` sources, and from where do it take the CA certificates
((a) a `--ca FILE` option on `spam build`; (b) a `ca` file named in `package.toml`'s
source; (c) keep them refused; the SHA-256 already decides what is trusted)? The
download code is ready for either: `download::Options.anchors` is `None` today.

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

## D-114 — SPAM repository commands and install by name from signed local repositories

- **Date:** 2026-12-07. **Status:** the owner answered the questions of Stage 8 #9
  part 2 on 2026-12-07 (decisions 1–11 below, relayed by the project member who
  forwards the owner's decisions); implemented on `stage8-9b-repo-commands`, stacked
  on PR #110 (scopes and profiles) and PR #109 (repository metadata, D-091). The
  owners answered the open questions 1–9 and A–D on 2026-12-07 (relayed by the
  project member who forwards the owners' decisions); three answers changed the
  behaviour (7, B, D: "Round 2" below). The questions at the very end are new and
  await the owners. Validation is recorded in STATUS.md.
- **Problem:** D-091 built the repository metadata library (TUF roles, trust state,
  selection, local transport) with no command using it. Specification §11 and §15
  require `spam repo add|list|remove|update`, `spam update`, `spam search`, `spam
  info` and `spam install NAME` from repositories; ROADMAP Stage 8 criterion 7 needs
  an ordinary user to install from a signed local repository, and criterion 9 the
  repository security cases through the commands.
- **Owner decisions (2026-12-07):**
  1. The trusted root fingerprint is a required flag: `spam repo add NAME URL
     --root-sha256 HEX` (D-091 decision 3: first trust is the expected repository
     name plus the SHA-256 of one specific root metadata file; no trust on first
     use, no root key from the caller).
  2. Repository order is the order in which they were added; the first repository
     that has a name wins entirely (D-091 decisions 7 and 11 define "has the name",
     unavailable and expired repositories). To reorder, remove and add again. No
     priority option.
  3. A scope's repository list and its trusted metadata live inside that scope's
     state directory and are changed only through `spam repo` commands (no
     hand-edited configuration file).
  4. Each scope has only its own repositories: the user scope does not use the
     system scope's repositories, and the reverse.
  5. Repository metadata is refreshed only by `spam repo update` / `spam update`.
     `install` uses the last trusted metadata and fails if it has expired (D-091
     decision 6: expired metadata or an obviously wrong clock always fails, no
     override).
  6. In `spam install ARG`, an argument that contains `/` or ends in `.slpkg` is a
     file (today's local install, still requiring `--key FILE`); anything else is a
     package name looked up in repositories.
  7. Packages fetched from a repository are kept in a cache in the state directory
     until `spam cache clean` (Stage 8 #12).
  8. `spam search TEXT`: case-insensitive match in package names and descriptions,
     across all repositories of the scope.
  9. `spam info NAME` for a package that is not installed shows the repository's
     information.
  10. Assumptions the owner accepted with the list: in this step a repository URL is
      a local directory (`http://` arrives with the HTTP wiring, `https://` with TLS:
      both are refused now with a message saying so, not silently treated as paths);
      install by name picks the newest version that satisfies the request and takes
      dependencies from repositories; removing a repository leaves its installed
      packages in place; the database records which repository a package came from.
  11. Confirmed: an earlier repository that was never successfully updated blocks
      every package name from later repositories, because its names are unknown
      (D-091 decision 14, now confirmed there).
- **Implementation choices (agent, within the decisions above and D-089/D-090/D-091/
  D-093; each with its reason):**
  - *Layout.* `STATE/repositories/list.json` (the ordered list),
    `STATE/repositories/s-<32 hex>.json` (one trusted metadata state, exactly
    `TrustedState::to_bytes`), `STATE/cache/<archive SHA-256>.slpkg`. Directories
    and files take the scope's modes (user 0700/0600, system root 0755/0644). Why:
    the per-scope state directory already has the owner, mode and lock discipline
    (decisions 3 and 4); one file per role of data keeps each format small.
  - *One commit point.* `list.json` is the only file ever replaced (written as a
    `.tmp-` file, synced, renamed, directory synced); a trusted state is written
    once under a new random name before the list that names it. `repo add`,
    `repo remove` and `repo update` therefore each have one commit point, like a
    generation switch (D-097). Why: a kill at any step leaves the old list and the
    states it names or the new ones; no recovery logic is needed. An update that
    changes nothing writes no new state. (Round 2: after a commit that ends a
    successful update, states no list names are deleted; `repo remove` keeps the
    removed repository's state in the list as retained.)
  - *List format 1:* `{"format":1,"repositories":[{"name","url","root_sha256",
    "state","state_sha256","checked","result"}]}` (`state_sha256` since review round
    1), exact fields, at most 16 repositories and 64 KiB (format 2, round 2, adds
    `retained`);
    `result` is `ok` or a stable code of the error that ended the last update
    (`expired:timestamp`, `transport:root:not-found`, …), which reads back to the
    same error. Why: the code lets selection report the real reason and keeps the
    file free of free text.
  - *Persisting updates.* `repo update` persists every repository's resulting
    `Update::state` and result in one list commit, also when an update failed
    (D-091 "Persisting"); it prints the report and then exits 1 with code
    `repository` when any update failed. All states are loaded before anything is
    written: a damaged state ends the command with no change.
  - *`repo add` verifies first.* It bootstraps from the root file with the given
    SHA-256, runs a complete first update and only then creates the state directory,
    takes the lock and commits; a refused `repo add` creates nothing. Why: open
    question 1 (conservative), and nothing is left behind by a mistyped hash.
  - *Locking.* Changes take the scope lock (D-093). `install NAME` consults the
    repositories and keeps the scope lock from planning until its commit, so a
    concurrent `repo update`/`repo remove`/second install gets `busy`. `repo list`
    and `search` never take the lock: they read the list once and the immutable
    states it names, so they see the list before or after a change; `info` first
    reads the installed packages, which takes the lock as every installed query by
    the scope's owner does. An ordinary user's read-only queries of the system
    scope (`repo list`, `search`, `info`) follow D-093 answer I.
  - *Selection and resolution.* A repository is unavailable when its last update
    failed (open question 2), or its trusted metadata is incomplete, expired or from
    the future (`TrustedState::targets`); `repository::select` applies D-091
    decisions 7, 11 and 14. Discovery looks up the requested name and, recursively,
    every runtime (and with `--with-optional` optional) requirement name that no
    installed package satisfies; a stop at an unavailable or recipe-only repository
    ends the install (round 2: it starts from the chosen version and follows only
    admitted versions). The resolver (D-089/D-090) chooses among installed packages
    and the discovered entries from their signed metadata alone
    (`Package::from_lists`, the arrays the package must repeat), so only the chosen
    archives are fetched. Each is accepted only by `repository::check_package`
    (signed length and SHA-256 AND a publisher signature the entry names, and the
    package's own metadata repeating the entry), then the existing permission and
    transaction checks apply. Bounds: 512 candidates (the resolver's), 128 MiB of
    archives per install. The installed architecture is x86_64 (the `install` rule).
  - *Cache.* Content-addressed by the signed SHA-256; only verified archives are
    written, at commit time before staging (checkpoint `cache-written` per archive),
    and a cached file is verified again before every use. A dry run reads archives
    into memory and writes nothing. A cached file that fails was refused and left
    in place (open question 7); round 2: deleted and fetched again.
  - *Database format 4.* Each record has `repository` (the repository name, or
    `null` for a local archive); format 3 databases are still read (their records
    have no repository) and are written back as format 4. `info` shows it.
  - *Targets entries carry `description`.* Decision 8 needs descriptions in signed
    metadata, so `search` works without fetching archives: package entries of D-091's
    targets format gain the required field `description` (the `.slpkg` rule,
    1–4,096 bytes, no control characters), which `describe` copies and
    `check_package` compares like the other repeated fields. This amends PR #109's
    format before any repository was published.
  - *CLI.* `repo add NAME DIRECTORY --root-sha256 HEX` (64 lowercase hex digits);
    `http://` and `https://` are usage errors (exit 2) whose message says the
    transport is not available yet; relative paths, other schemes and `.`/`..`
    components are usage errors; the directory is stored normalised. `--profile` and
    `--dry-run` are refused for repository commands (repositories belong to the
    scope). New error codes: `repository` (metadata verification failed),
    `unavailable` (D-091 decision 11), `untrusted` (an archive or cached archive
    failed its check), `fetch` (reading an archive failed), `unsupported` (a
    recipe-only name, or an archive at an HTTP URL); `exists` and `not-found` are
    reused. Exit statuses stay 0/1/2.
  - *`spam check`.* For the scope's owner it also checks the list, every state it
    names, every state file's and cached file's owner, mode and type, and every
    cached archive against the SHA-256 in its name; it removes `.tmp-` files of
    interrupted writes (reported in `repaired`). Damaged entries fail it; nothing
    else is repaired.
- **Questions answered by the owners on 2026-12-07** (asked as open questions,
  each implemented with the first, most conservative option; the answer, relayed by
  the project member who forwards the owners' decisions, follows each):
  1. `repo add` when the first update fails: (a) nothing is added and nothing is
     created (implemented); (b) add it anyway and record the failed update (it is
     then unavailable and, by decision 11, blocks every name of later
     repositories); (c) register only, without contacting the repository, and let
     the first `repo update` bootstrap it. **Answer: (a), current**; pinned by
     `criterion9` (expired metadata at add: nothing created).
  2. A repository whose last update failed while its previous metadata is still
     complete and unexpired: (a) unavailable until an update succeeds, blocking the
     names its last metadata listed (implemented); (b) keep using the previous
     metadata until it expires, reporting the failed update. **Answer: (a),
     current**; pinned by `criterion9` (unknown key) and `selection`.
  3. `install NAME` when the version it would choose is already installed: (a) no
     change and exit 0, except that an explicit install makes that version the
     default and promotes a dependency to explicit, as for local archives (D-090;
     implemented); (b) an error "already installed". **Answer: (a), current**;
     pinned by `basics` (`install hello@2` twice; the default move).
  4. Repositories together with local archives: (a) `install FILE` and `install NAME
     --with FILE` never consult repositories, exactly as before (implemented);
     (b) take missing dependencies of local archives from repositories; (c) refuse
     `--with` while repositories are configured. **Answer: (a), current**;
     pinned by `owner_answers` (a local archive installs while every repository
     name is blocked).
  5. Pre-release versions in "newest": (a) the existing rule for installed
     versions: a bare NAME takes the newest release, a pre-release only when the
     repository has no release of the name; a series takes the newest member, a
     release preferred; dependency constraints follow `VersionReq` (implemented);
     (b) the newest including pre-releases; (c) pre-releases only when named
     exactly. **Answer: (a), current**; pinned by `owner_answers`.
  6. Which repository `info` shows when several have the name: (a) only the first
     repository that has it, the one install would use, with the entry install
     would choose and the list of its versions (implemented); (b) every
     repository's entries in order, marking the one install would use. **Answer:
     (a), current**; pinned by `selection`.
  7. A cached archive that fails its check: (a) refuse the install, leave the file in
     place, `spam check` reports it; it is fetched again once removed (implemented);
     (b) move it aside and fetch the archive again automatically; (c) delete it and
     fetch it again. **Answer: changed to (c)** ("deleted and fetched again; the
     fetched copy is verified anyway"); implemented in round 2.
  8. `search` and unavailable repositories (failed last update, expired or
     incomplete): (a) skip them and report each as skipped with its reason
     (implemented); (b) also show their last trusted entries, marked stale.
     **Answer: (a), current**; pinned by `criterion9` and `selection`.
  9. A dependency naming a capability (`provides`) that no package of that name
     offers: (a) repositories are searched by package name only (D-091 decision 7:
     `provides` never counts), so the capability must come from an installed package
     or from a package already among the install's candidates, otherwise the
     install fails `dependency` (implemented); (b) also look providers up in the
     repositories (a rule for which repository wins would be needed). **Answer:
     (a), current**; pinned by `provides_rule` (route 6) and the unit discovery
     cases.
- **Review round 1 (PR #124, 2026-12-07; independent review relayed by the managing
  agent; implementation choices, the owner's decisions unchanged):**
  1. *First repository wins against `provides`.* Discovery assigned each name to its
     first repository, but the resolver could then satisfy a requirement with a
     capability (`provides`) of a package from a later repository (reproduced:
     A lists `libgreet 1.0.0` and `hello` requiring `libgreet;libfoo`, B lists
     `libfoo 9.0.0` providing `libgreet@9.0.0`; `install hello` installed no
     `libgreet`). Now discovery returns the names a repository lists as packages
     (`claimed`), and `resolver::solve_claimed` satisfies a requirement on a claimed
     name, made by a package that is not a retained installed record, only with a
     package of that very name (the winning repository's, or an installed one);
     a capability of another package never stands in for it. Discovery skips a
     lookup only when an installed package *of that name* satisfies the
     requirement, so an installed provider no longer hides the name: the winning
     repository's package is installed beside it, and an unavailable winner fails
     the install (open question A, implemented as (a)). Requested names were
     already exact; capabilities no repository lists as a package keep open
     question 9's rule; local installs (`--with`, archives) keep the plain rule.
  2. *`repo remove` then `repo add` forgets rollback protection.* The new
     repository starts from the root file the hash names, with no version floors,
     so whoever controls the repository directory can then serve any older release
     whose metadata has not expired (expiry still bounds it). This is today's
     behaviour, pinned by a test as open question B; `repo remove` and the
     damaged-state message now say so, and "remove and add again" is documented
     with that cost.
  3. *A missing, foreign or replaced state file.* It is now a damaged repository:
     `repo list` shows it (`status: damaged`, reason `state`, the message naming the
     file and what re-adding costs); like a never-updated repository it blocks every
     name after it (`unavailable`, D-091 decision 14); `search` skips it; `repo
     update` updates the others and reports it (exit 1); `repo remove` works; `check`
     fails `invalid` naming it. A state file must be a single-link regular file of
     the scope's owner and file mode, read without following symbolic links. A
     symbolic link or a socket in the cache is refused as `untrusted` and left in
     place, like a tampered cached file. A `.tmp-` entry that is not a plain file of
     the scope's owner is reported (`modified`) and never removed. No Rust debug text
     of an internal error reaches the user any more: system errors are described
     (`fs::errno_text`), archive errors too (`package::Error::text`).
  4. *One candidate bound.* Installed versions and repository entries together are
     at most 512 for one install (the resolver's bound), with one message; before,
     installed versions were not counted and the resolver's terse message appeared.
  5. *Binding of the list to its states (suspicion a).* Each list entry records
     `state_sha256`, the SHA-256 of its state file, checked on every load, so another
     or an older state put under the name is refused as damaged. The list's
     `root_sha256` cannot be checked after `repo add`: it names the first trusted
     root, which later rotations legitimately replace. Neither binding protects
     against someone who can write the state directory (the scope's own user, or
     root): they can rewrite the list too; it protects against mix-ups and stale
     copies.
  6. *Terminal-safe output.* Repository and package text may contain format
     characters (bidirectional overrides, zero-width characters, the byte-order
     mark) and line or paragraph separators that the metadata rules accept. The
     signed format is unchanged; every human-readable line SPAM prints now writes
     each control character (Cc), format character (Cf) and line or paragraph
     separator (Zl, Zp) as `\u{X}`, and `--json` output writes them as JSON `\uXXXX`
     escapes (`display.rs`, `json::to_string_terminal`). Backslashes are not escaped.
  7. *Lockless readers and retired states (suspicion d).* `repo list`, `search` and
     `info` read the list again (up to three times) when a state it names is missing,
     so a later cleanup (#12) that deletes states no list names, under the lock and
     after its list commit, never shows them a damaged repository.
  8. *Measured (suspicions b, c):* loading trusted metadata is quadratic in the number
     of targets entries because sloplibc's first-fit allocator walks every block,
     allocated or free, on each `malloc` and each `free` (`sloplibc/src/stdlib.c`);
     under Rosetta in the dev container a query took 1.3 s with 500 entries, 5 s with
     1,000 and 19 s with 2,000, so the format's bound of 16,384 entries would take
     about 20 minutes. Not changed here (the allocator is another component; SPAM
     cannot avoid one allocation per entry field); recorded as a known issue and a
     task. `spam check` hashes every cached archive: 20.5 MB in 0.1 s, linear.
  9. *Smaller fixes:* `check` reports removed interrupted writes in its own JSON
     field `removed` and human line; comments cite the right open questions; the
     test fixture lost a needless borrow inside `format!`.
- **Further questions of review round 1, answered by the owners on 2026-12-07:**
  - A. (For confirmation; implemented as (a), which decision 7 requires.) May a
    capability (`provides`) from one repository satisfy a requirement on a name an
    earlier repository lists as a package? (a) No: only that repository's package of
    that name; (b) yes. Sub-case: an already *installed* package that provides the
    name: (a) does not satisfy a requirement on a name a repository lists as a
    package (implemented: the repository's package is installed beside it, and an
    unavailable winning repository fails the install); (b) satisfies it, as
    installed packages satisfy requirements elsewhere. Reproduction in
    `scripts/tests/spam-repo-rules-test.py` (`provides_rule`). **Answer: (a)**
    ("only the first repository's package of that name"), pinned by `provides_rule`
    (seven routes) and its mutants.
  - B. `repo add` of a previously removed name: (a) starts fresh, rollback floors
    reset, documented (implemented); (b) reuses the retained floors when the name and
    root hash match; (c) refused unless an explicit flag says to forget the old
    state. Reproduction: `readd` in the same file. **Answer: changed to (b)**
    ("the earlier state is reused when name and root fingerprint match");
    implemented in round 2.
  - C. Recovering from a damaged state file: (a) remove and add again (implemented;
    resets rollback protection); (b) `spam check` falls back to the newest retained
    state of that repository. **Answer: (a), current**; pinned by
    `damaged_states` and `owner_answers`.
  - D. Superseded trusted-state files (each up to 24 MiB, one per changing update):
    (a) kept until the cleanup command of a later item (implemented); (b) deleted
    after each commit; (c) the last N kept. **Answer: changed** ("deleted after
    each successful update"); implemented in round 2.
- **Round 2 (PR #124, 2026-12-07): the maintainer's finding P2 and the owners'
  three changed answers:**
  1. *Discovery follows only versions that can be chosen (finding P2).* Discovery
     received only the requested name and followed the dependencies of every
     version, so an unavailable repository holding a dependency of another version
     (or of a dependency version no requirement admits) blocked a valid install.
     Now `install` selects the requested name's entries (`repo_install::requested`),
     chooses the version first (the existing rule with the installed ones:
     exact, series or newest, a release preferred), and discovery starts from that
     version's requirements; an entry of a required name is followed (becomes a
     candidate and has its own requirements looked up) only when its version
     satisfies a requirement on that name made by the chosen version or by an entry
     already followed. Every required name is still looked up, so an unavailable
     repository that may list it still stops the install (decision 11); a
     dependency of a version that can be chosen still blocks. The bound counts the
     installed versions, all entries of the requested name and the followed
     entries (512, unchanged for the cases `limits` pins). The same path serves
     `--dry-run`; `info` does no dependency discovery; there is no upgrade command
     yet (#12). One consequence: an entry no requirement admits by version is no
     longer a candidate, so it cannot supply a capability (`provides`) either
     (question E below).
  2. *A cached archive that fails its check is deleted and fetched again.* A
     plain single-link regular file of the scope's owner and file mode whose
     length, SHA-256, signature or metadata fails is deleted (one `unlink`, then a
     directory sync) by an install that will commit, under the scope lock, before
     the archive is fetched from the repository and verified as always; a second
     failure is the ordinary refusal (`untrusted`), with no retry. A dry run does
     not delete it and reads the repository's copy. Anything else under the name
     (a symbolic link, a hard link, a device, a socket, another owner or mode) is
     still refused and left in place: it is not spam's file. A concurrent process
     only ever uses a cached file after verifying what it opened. `spam check`
     still reports a bad cached file and does not delete it (question F).
  3. *`repo remove` keeps the state; `repo add` resumes from it.* The list format
     becomes 2: `{"format":2,"repositories":[…],"retained":[{"name","root_sha256",
     "state","state_sha256"}]}` (format 1 is still read, as having none retained;
     at most 16 retained; a retained (name, root) never equals a configured one and
     no state file is named twice). `repo remove` moves the entry's state into
     `retained` in the same list commit when the state loads (owner, mode, SHA-256,
     format, repository name); a damaged state is not kept, since it protects
     nothing and would leave `check` failing after the documented recovery (answer
     C). `repo add NAME URL --root-sha256 HEX` with a retained state of that name
     and root fingerprint loads it (validated like any state) and runs the first
     update from it instead of the root file, so a replayed older release is
     refused (`rollback`); another root fingerprint starts fresh and leaves the
     retained state alone; a retained state that cannot be used never blocks the
     add: the add starts fresh, says why (`warning`, a `note:` line) and drops the
     retained entry. The output says what is kept (`retained`, `resumed`). When a
     17th state would be retained, the oldest is dropped and the output says so
     (question G). `spam check` validates retained states like configured ones
     (question H).
  4. *Superseded states are deleted after each successful update.* After the list
     commit (and its directory sync) of a `repo update`/`update` in which at least
     one repository updated successfully, and of every `repo add`, every
     `s-<32 hex>.json` that the committed list (configured and retained) does not
     name and that is a single-link regular file of the scope's owner and mode is
     deleted (checkpoint `repo-state-removed` per file); anything else is left for
     `check` to report. A kill or error before or during the deletion leaves
     unnamed files, which the next successful update deletes; an error there ends
     the command with code `cleanup` ("the change is committed"). A failed update
     deletes nothing, so a state it persisted and the one before both stay until
     an update succeeds. Lockless readers (`repo list`, `search`, `info`) read the
     list again when a named state is gone (review round 1 point 7).
- **Open questions of round 2, answered** (owners' question page 3, questions
  162–166; relayed by the project member who forwards the owners' decisions, 2026-12-11):
  - E. A capability from a dependency version no requirement admits: (a) such an
    entry is not a candidate (implemented: discovery follows only admitted
    versions); (b) every entry of a looked-up name stays a candidate for
    capabilities, which brings back finding P2's blocking for its dependencies.
    **Answer (162): (a)**, as built.
  - F. `spam check` and a bad cached archive: (a) reports it, deletes nothing; the
    next install deletes and fetches it again (implemented); (b) `check` deletes it
    too. **Answer (163): (a)**, as built.
  - G. Retained states of removed repositories: (a) at most 16, the oldest dropped
    with a message (implemented); (b) no bound beyond the list's 64 KiB; (c) refuse
    `repo remove` when full. **Answer (164): (a)**, as built.
  - H. A retained state that cannot be used: (a) `spam check` fails naming it, and
    `repo add` of that name and root starts fresh and drops it (implemented);
    (b) `check` only reports it as a warning. **Answer (165): (a)**, as built.
  - I. A way to really forget a removed repository (its retained state): (a) none
    (built until round 4); (b) a flag or command for it, e.g. `repo remove
    --forget`. **Answer (166): (b)**, implemented in round 4.
- **Round 3 (PR #124, maintainer finding P2 of 2026-12-07, implemented
  2026-12-11): the requested version is selected before relations are parsed.**
  Every entry of the requested name got resolver metadata before the version was
  chosen, so a malformed dependency or `provides` string in another version's
  entry refused `install NAME@VERSION`. When the requested version is exactly an
  installed or offered one, only that version's entries get metadata now; its own
  malformed entry still refuses. Bare NAME and series requests still built every
  entry of the name, so a malformed entry of any version refused them (owners'
  question 190; changed in round 4). Pinned by `exact_selection`.
- **Round 4 (PR #124, 2026-12-11): the owners' answers 166.b and 190.b** (relayed by the project member who forwards the owners' decisions, 2026-12-11):
  1. *`spam repo remove --forget NAME` (166.b).* The client forgets the
     repository NAME, configured or only remembered, so a client whose
     remembered state can never be satisfied again (the publisher restored an old
     backup) can add it under the same name; `repo add` then starts fresh from the
     root file. Pinned by `forget` and the matrix `repo remove --forget of a
     removed repository` (6 checkpoints). The answer leaves these points open;
     each is **the agent's choice, awaiting the owners** (the strictest reading):
     - (a) A name that is neither configured nor remembered is `not-found` (exit
       1) and changes nothing.
     - (b) A configured NAME is removed and its trusted state is not kept, in the
       same single list commit as a plain `repo remove`.
     - (c) Every remembered state of NAME is forgotten, whatever its root
       fingerprint, not only the one of the configured repository.
     - (d) What is deleted: the list entries; then, right after the commit, every
       state file the list no longer names (the same rule and checkpoint,
       `repo-state-removed`, as after `repo add`; a kill or error there leaves
       the files for the next successful update and ends with code `cleanup`).
       Installed packages, their records (which keep the repository's name) and
       the cache stay.
     - (e) Output: JSON `removed` (NAME was configured), `forgotten` (the number
       of remembered states dropped), `retained: false` and `dropped: null` (the
       keys of a plain `repo remove`); the human line says the rollback
       protection is gone and the next add starts fresh.
     - (f) The limit of 16 remembered states (164): `--forget` never adds one, so
       it never drops another repository's state; other names stay untouched.
     - (g) No confirmation or `--yes`; `--dry-run` is refused as for every
       repository command; `--forget` with anything but `repo remove NAME` is a
       usage error; the option may stand before or after NAME.
  2. *Version first for every install by name (190.b).* `install NAME` and
     `install NAME@SERIES` now choose the version on versions alone (the same rules
     and order as before: installed first, then the entries newest first, equal
     versions by archive digest) and build resolver metadata only for the chosen
     version's entries; the exact-version fix of round 3 is this rule's special
     case. Pinned by `version_first`. Open points, each **the agent's choice,
     awaiting the owners**:
     - (h) When the chosen version's own entry is malformed, the install is
       refused (as before); it does not fall back to the next version.
     - (i) An installed version that is chosen needs no repository entry's
       metadata, so no entry is parsed.
     - (j) The bound of 512 candidates still counts every entry of the requested
       name, also the ones not parsed (unchanged).
- **Testing:** unit cases for the list format (valid, malformed, boundaries), the
  result codes (every error reads back), URLs, discovery over several repositories
  and the list, state and cache files; three fuzz families (lists, result codes,
  repository command lines); the host suite `spam-repo-test.py` (inside
  `spam-core`) through the real CLI: every command's success, usage and failure
  cases, every criterion 9 case with nothing changed when it must fail, selection
  across repositories, user and named-profile scopes, error and self-SIGKILL
  matrices of `repo add` (6 checkpoints), `repo remove` (5), `repo update` (6) and
  install from a repository (24), and the scope lock held at a checkpoint in both
  orders; the QEMU suite `run-test-spam-repo` (criterion 7, signed local repository
  half, as uid 1000 and in the system scope). Review round 1 adds
  `scripts/tests/spam-repo-rules-test.py` (inside the same suite): every route of the
  `provides` rule, dependency-level selection, the manifest comparison for each
  field, the cache re-check, damaged, foreign and replaced state files, the
  candidate bound on both sides with and without installed versions, terminal-safe
  output, re-adding a removed repository, and a database written by the previous
  release (format 3, `tests/spam/data/`), with mutants for each new rule.

## D-116 — Repository publishing: `spam repo create|publish|sign|rotate-key` and `spam key generate`

- **Date:** 2026-12-07. **Status:** the owner answered the three questions of Stage 8
  #9 part 3 on 2026-12-07 (decisions 1–3 below, relayed by the project member who
  forwards the owner's decisions); implemented on `stage8-9c-repo-publish`, stacked on
  `stage8-9b-repo-commands` (PR #124, D-114), which contains PR #110 and PR #109
  (D-091). The owners answered the thirteen open questions on 2026-12-07 (below:
  eleven kept as built, two changed); review round 2 added three questions and
  review round 4 one, all four answered (a), as built (the owners' questions
  149–151 and 194, relayed by the project member who forwards the owners' decisions, 2026-12-11). Validation
  is recorded in STATUS.md.
- **Problem:** D-091 built signed repository metadata and D-114 the consumer commands,
  but a repository could only be written by a test fixture. Specification §11 ("users
  must be able to create and host their own repositories") and §12 (key management,
  key rotation, metadata expiration) and ROADMAP Stage 8 criteria 7 and 9 need
  publisher commands and key generation, with key files that follow D-091 decision 5.
- **Owner decisions (2026-12-07):**
  1. The commands for people who publish a repository live under `spam repo`:
     `create`, `publish`, `sign`, `rotate-key` (create it, add a package, re-sign its
     metadata, rotate keys).
  2. `spam key generate FILE` writes a private key (mode 0600) and `FILE.pub`.
  3. Expiry dates are given explicitly by the publisher whenever metadata is signed;
     there are no defaults.
  Binding from D-091: TUF roles and M-of-N thresholds; keys are plain files the user
  chooses, mode 0600, never inside state or repository directories, and SPAM never
  stores or looks for private keys by itself; a package is trusted only if its hash
  and size are in signed targets metadata AND its own signature verifies with a
  publisher key named there; targets entries have an explicit kind; no delegations;
  no maximum validity period; local directories in this step. From D-114: targets
  entries carry a required `description`.
- **Commands (agent design within the decisions; full reference in docs/spam/README.md
  "Publishing a repository"):**
  - `spam key generate FILE`; `spam repo create DIR --name NAME --role-key ROLE=FILE.pub
    … [--threshold ROLE=M …] --expires ROLE=DATE … --signing-key FILE …`;
    `spam repo publish DIR FILE.slpkg … --root-sha256 HEX --publisher-key FILE.pub …
    --expires targets=DATE [--expires snapshot=DATE --expires timestamp=DATE]
    --signing-key FILE …`; `spam repo sign DIR --root-sha256 HEX [--expires ROLE=DATE
    …] [--signing-key FILE …]`; `spam repo rotate-key DIR --root-sha256 HEX --role ROLE
    --old OLD.pub --new NEW.pub --expires root=DATE [--expires ROLE=DATE …]
    --signing-key FILE …`. Why `ROLE=VALUE` options: one form for four roles instead of
    sixteen option names. `--json`/`--verbose` as everywhere; `--user`, `--system`,
    `--root`, `--profile`, `--dry-run` are usage errors: the commands act on the
    directory and the key files named, never on SPAM's state, take no scope lock and
    behave the same for every user (running them as root means nothing special: files
    are then root's, with the same modes). `spam` still refuses to run when real and
    effective ids differ.
  - Dates are `YYYY-MM-DDTHH:MM:SSZ` only (UTC, `Z` required, seconds, years
    1970–9999). Why: one unambiguous format; no time zones or relative dates to
    misread. A role with several keys needs `--threshold ROLE=M`; one key means 1.
  - Exit statuses 0/1/2 as before; new error codes `incomplete` (a release was kept
    pending; the report on stdout says what is missing), `pending` (another command
    refused because a release is pending), `busy` (the repository lock), `clock`
    (this computer's clock is more than 300 s behind the newest metadata), `expired`
    (review round 2: clients would refuse the result because a role has expired), and the
    existing `usage`, `invalid`, `exists`, `untrusted`, `repository`, `io`.
  - Output: what each role of the release is (version, issued, expires, every
    threshold with the signatures present), the added entries, the SHA-256 and
    version of the newest root file, and the exact `spam repo add NAME DIR
    --root-sha256 HEX` line to hand out (`add_command` in JSON). Why: the fingerprint
    has to reach other machines; printing the full command avoids copying errors.
- **Key files (agent design):** private: the 32 ASCII bytes
  `slopinux-ed25519-private-key-v1` and LF, then the RFC 8032 Ed25519 secret key
  (the 32-byte seed `repo_sign::sign` takes) as 64 lowercase hex digits and LF, 97
  bytes; public (`FILE.pub`): 64 lowercase hex digits and LF, the format `spam
  install --key` already reads. Why text with a header: it can never be mistaken for a
  public key (raw 32 bytes are what `--key` accepts, so a raw secret passed there
  would be treated as a public key), and a public key file is refused as a private
  one; publisher commands read public keys only in the hex form for the same reason.
  `key generate` takes 32 bytes from `slop_getrandom` (getrandom(2), the project's
  only source; any error is fatal), creates `FILE` with `O_CREAT|O_EXCL|O_NOFOLLOW`
  and mode 0600 from creation (`fchmod` to exactly 0600, never widened), then
  `FILE.pub` (0644; refused before anything is written if it exists); it never
  replaces a file; a failure after `FILE` was created removes that file. Seeds live
  in a type that `slop_wipe`s itself when dropped; every buffer that held key-file
  bytes is wiped; copies in registers or stack slots made by the compiler are outside
  the program's control (stated, not claimed away). No key byte reaches an error,
  `--json` or `--verbose` output (tested by searching every output of the host suite
  for each private key in hex and raw).
- **Key file paths (D-091 decision 5):** the path (relative to the working directory
  or absolute, no `..`) is opened component by component without following symbolic
  links under the `--key` rule of the local install (every directory owned by root
  or the caller and not writable by group or others, except a root-owned sticky
  directory such as /tmp). A private key read by a command must also be a
  single-link regular file of exactly 97 bytes, owned by the caller, with no
  permission bit for group or others (0600 or 0400). Refused as "inside a repository
  or SPAM state directory", for reading and for `key generate`: any directory on the
  key's path that contains `repository.json`, `metadata/root/1.json` or
  `pending/plan.json` (a repository), or `.lock` together with `profiles`,
  `repositories`, `store` or `cache` (a SPAM state directory), and for a command the
  repository directory it writes (by device and inode). Not detectable: a directory
  that becomes a repository later, a key copied into a repository afterwards, bind
  mounts, and state or repositories that have none of these files yet.
- **Trust when extending a repository (agent design):** every command except `create`
  needs `--root-sha256`, the fingerprint clients use: root files are hashed from
  version 1 up to it, the chain from it is walked with the client's own rules
  (`repo_trust::next_root`), and `repository.json`, its snapshot and its targets are
  verified under the newest root with the client's rules except expiry (an expired
  repository must stay renewable). Why an anchor and not "whatever the directory
  says": without one, someone who can write the directory could replace the whole
  chain with roots that list the publisher's public keys next to their own, and the
  publisher's next signature would cover their targets entries; with the anchor that
  chain is refused. Nothing is signed on top of metadata that did not verify. A
  versioned targets or snapshot file newer than the one `repository.json` references
  (an interrupted, foreign or rolled-back release) is refused, so a version is never
  reused. Limit: a `repository.json` replaced by an older, validly signed one with no
  newer versioned files left behind cannot be told apart from the real one without
  publisher-side state, which SPAM does not keep (clients still refuse it as a
  rollback).
- **Releases, thresholds and holders who sign separately (agent design):** each
  command makes one *release*: the new files (root N+1, targets, snapshot, timestamp,
  each the base version plus one; version 1 for `create`), closed under references
  (new targets need a new snapshot, a new snapshot a new timestamp). Every file is
  written through `repo_sign` (so the reader accepts it) and must meet its role's
  threshold under the new root; a new root must also meet the old root's root
  threshold (TUF). A rotated timestamp, snapshot or targets role's file needs only
  its new threshold (the root role delegates those keys; owner answer of
  2026-12-07, so a lost key can be replaced); its old keys may sign it too, and
  when they do the transition is seamless (see "Lost keys" below).
  A release whose thresholds are not all met is kept in `DIR/pending/` (`plan.json`
  with exact fields `format`, `repository`, `base` (SHA-256 of the `repository.json`
  it extends, null for `create`), `root` (the root version it extends), `roles`;
  `base.json`, a copy of that `repository.json`; and the role files), and `spam repo
  sign` run by other holders adds their signatures. A document is created by the run
  that is given its expiry date (decision 3) and only once the file it references is
  complete (the reference covers signatures); later runs only add signatures to
  documents that are not complete, so a complete document never changes. Before
  adding anything to a pending release, `sign` re-verifies it against the verified
  base: the plan matches, every file has its role's next version and the repository
  name, a root changes keys only as `rotate-key` does and the plan is exactly the
  one its command makes (a key change of role R: `closure([root, R])`; review round
  2), a targets file keeps every
  base entry unchanged and adds only entries whose archive is in `packages/` and
  passes `check_package`, a snapshot or timestamp references exactly the release's
  complete files, and every file already carries a valid signature of a key of its
  role (made by a holder). `create` needs the whole root threshold in its own run:
  the root file's SHA-256 is the repository's fingerprint and would change with every
  later signature. The fingerprint of an interrupted `create` is that of
  `pending/root.json`.
- **Write order and crash safety (agent design):** every file is written under a
  temporary name, synced, renamed, and its directory synced. Order: archives
  (`packages/<SHA-256>.slpkg`, content-addressed, never replaced, written before
  anything references them); the pending release (a temporary directory renamed to
  `pending`: the write-ahead record); new versioned targets then snapshot files;
  `repository.json`; the new root file `metadata/root/N+1.json`; then `pending/` is
  renamed to `.old-<hex>` and removed. Why this order: clients read file by file (over
  HTTP later). Until `repository.json` is replaced nothing they read has changed; the
  files it then references all exist and, being signed under the old and the new
  keys, verify for a client that has not walked to the new root as well as for one
  that has; the new root comes last because clients find it by existence alone. So
  every intermediate state is the complete old or the complete new release. An
  interrupted command leaves `pending/`; every command then refuses (`pending`) and
  `spam repo sign DIR --root-sha256 HEX` finishes it, repeating the steps and skipping
  files already in place with identical content (different content is refused).
  Leftover temporary and retired files are removed by the next command. Checkpoints:
  `archive-written` (per archive), `pending-written` (or `pending-signed` per
  changed pending file), `targets-written`, `snapshot-written`, `timestamp-written`,
  `root-written`, `pending-retired`, `pending-removed`.
- **Locking:** `DIR/.lock` (0644) with `flock(LOCK_EX|LOCK_NB)` for the whole command;
  a second publisher command fails `busy`. The kernel drops the lock when the process
  ends, also on SIGKILL, so the file is never a stale lock. Clients take no lock.
- **Modes:** repository directories 0755, files 0644 (readable by a web server and
  other users), set explicitly whatever the umask; key files 0600, public key files
  0644. The repository directory needs no particular owner (trust is in signatures);
  it may be writable by others, which can only make commands refuse.
- **Packages:** `publish` reads each archive (bounded, no-follow final component,
  single link), verifies it with the existing package reader against the given
  `--publisher-key`s (1–8), and derives its targets entry from the verified archive
  (`repository::describe`): name, version, description, architectures and
  dependency arrays come from the archive, length and SHA-256 from its bytes, the url
  is `packages/<SHA-256>.slpkg`, and the entry lists only the one publisher key that
  signed it. Several archives may be published in one release (at most 64).
- **Tests:** unit cases (dates, both key formats, plans, command lines, key changes,
  clashes, key files on disk including every refusal, flows checked by the client
  workflow, thresholds met separately, hostile directories), five fuzz families
  (dates, key files, plans and publisher command lines at the full count; COUNT/4
  publisher operations in sequences with an injected failure at a random checkpoint,
  after which a persistent client must accept the old or the new release and `sign`
  must finish or refuse), the host suite `spam-publish-test.py` through the real
  binary (inside `spam-core`), the QEMU suite `run-test-spam-publish`, and eleven
  single-change mutants (STATUS.md).
- **The owners' answers to the thirteen questions (received 2026-12-07, relayed by
  the project member who forwards the owners' decisions):** kept as built: `create`
  writes only into a new or empty directory (1); one key in several roles is
  refused, every role needs its own key (2); publishing a name and version the
  repository already has is refused, even with identical bytes (3); `publish` signs
  snapshot and timestamp in the same run when given their keys and dates, otherwise
  the release waits for `repo sign` (5); `rotate-key` replaces exactly one key and
  cannot change thresholds (6); revoking a key means rotating away from it (7);
  `key generate` never overwrites (9); private keys only from files (10); an expiry
  date must be in the future (11); each version is the previous plus one (12);
  giving up a half-signed release only by deleting `pending` by hand (13). Changed:
  **removing a package from a repository gets a command** (4): decided, its meaning
  still to be decided by the owners, not built in this PR (the owners answered its
  meaning on 2026-12-11, questions 152–161: D-130, `spam repo unpublish`); **replacing a role's key
  when the old key is lost is allowed when the root keys sign the change, as in
  TUF; clients that update follow the new root** (8): built in review round 2.
  Each kept answer is pinned by a named test (STATUS.md, TESTING.md).
  A client offline across several root rotations is not an open question: it walks
  every root in turn (D-091), since root files are never removed; tested.
- **Review round 2 (PR #126, 2026-12-07; an independent reviewer and the
  maintainer; agent design within the answers above):**
  1. *The commit step trusted stored pending state (R1, P1; the maintainer's P2).*
     Someone who can write the directory, with no key, could reduce a pending key
     rotation's plan to `["root"]` and delete its other files; the next holder's
     `repo sign` committed root N+1 alone, the old role file no longer verified, and
     every command and every new client refused the repository from then on. A
     pending release could also expire while waiting and be committed anyway. Two
     independent guards now hold: (a) structural: a pending root that changes the
     keys of role R is accepted only in the plan `closure([root, R])` that
     `rotate-key` makes; a root with unchanged keys only in a closed plan
     containing root (a renewal); (b) final: before anything of a complete release
     is written or put in place (a fresh command's archives and pending files, or a
     pending release's commit), the repository as it will be is read with the
     client's own `repo_trust::update` at the current time by a client that
     trusted the base release (bootstrapped at the base root and updated over the
     base as it was when issued; it walks to the new root, applies recovery and
     every rollback rule, including #109's parent-reference rule) and by a fresh
     client added with the publisher's fingerprint (for `create`, its own root).
     Both must accept it and get usable, unexpired targets; otherwise the command
     refuses and changes nothing. Together with the plan's base binding (a plan
     replayed from another release, or files swapped in from one, do not match the
     base), the version, reference, kept-entry and signer checks, no content of the
     pending area can make a command put in place anything but a complete release
     the reader accepts and that the holders' own invocations made; the other
     outcome is a refusal, or a release that keeps waiting (a deleted document is
     simply still to be created). An expired role is reported as code `expired`,
     naming the role and date; a pending document cannot be re-dated, so the way
     out is the owners' answer 13 (remove `pending/` and run the command again); a
     role the release does not renew must be given a date too.
  2. *A failed key file write left the file (R2).* Every failure after the
     exclusive open (permissions, a short write, no space, a failed sync, close)
     now removes the file the call created, by name in the same directory
     descriptor, so a retry works and no partial key stays on disk. The other files
     the publisher writes are temporary names renamed into place only after a full
     write; leftovers are removed by the next command.
  3. *Seeds in freed heap blocks (R3).* `keyfile::Seeds` holds the signing seeds of
     one command in a vector whose capacity (64, the command-line maximum) is fixed
     before the first seed is read; `push` refuses instead of growing, so no
     reallocation ever copies a seed and frees the old block unwiped. Audit of
     every buffer that holds key material: `Seeds` (the seeds of a command: fixed
     capacity, each `Seed` wipes itself on drop); `Seed` (32 bytes inline, wiped on
     drop; moves are stack copies, outside the program's control, as stated);
     `read_private`'s buffer (98-byte stack array, wiped on every path);
     `generate`'s file image (97-byte stack array, wiped after the write);
     `Seed::random` (fills the `Seed` in place); signatures in progress are public
     data (`repo_sign` passes a reference to the seed to C, whose internal buffers
     slopcrypto wipes, #79). No `Vec`, `String` or other growable container holds
     seed or key-file bytes.
  4. *Lost keys (owner answer 8).* `rotate-key --role R` for timestamp, snapshot or
     targets needs the root threshold (old and new root keys, TUF) and the new
     role key; the old key's signature is optional. With it the rotation is
     seamless as before. Without it, a client that updates in the moment between
     the new `repository.json` and the new root file (or after an interruption
     there, until `repo sign` finishes it) gets a signature error for that role and
     succeeds on its next update: no write order avoids that, since files signed
     only by the new key need the new root and the old root's clients must not
     accept them. A lost root key is replaced only under the threshold of the
     remaining current root keys; a root of threshold 1 whose key is lost cannot be
     recovered (TUF; nothing new is granted).
  5. *Tests that killed surviving mutants:* each of the six group and other mode
     bits on a private key file; `repository.json` replaced under a pending release.
- **Questions for the owners (review round 2), answered:** 1–3 (a), as built
  (the owners' answers 149.a, 150.a and 151.a, relayed by the project member who forwards the owners' decisions, 2026-12-11):
  1. Lost-key rotation: (a) implicit: the old key signs when given, otherwise it is
     not needed (implemented); (b) the old key's absence must be confirmed with an
     explicit option, so that a mistyped key path cannot silently give up the
     seamless transition.
  2. A pending release whose stored document expired: (a) given up by removing
     `pending/` and run again (implemented, from answer 13); (b) a way to re-date
     it, which means collecting every signature again.
  3. Recovering a repository damaged before this fix (root N+1 committed alone
     after a plan edit): today no command recovers it (every command first
     verifies the current metadata, which no longer verifies); (a) leave it
     (re-create the repository and hand out a new fingerprint; implemented); (b) a
     recovery command that accepts targets, snapshot and timestamp verified under
     the previous root when they fail under the newest, and re-signs them with the
     root and new role keys.
- **Review round 4 (PR #126, 2026-12-11; the maintainer's P2 and P3):**
  1. *Expiry after publication started (P2).* A lost-key rotation writes its
     `repository.json` before its root; stopped there (error or kill) and then
     expired, the resumed `repo sign` advised removing `pending/`, though the live
     `repository.json` already needed the unpublished root. A pending release is now
     *published* when clients can read part of it: `repository.json` is its new
     timestamp or its new root file is in place (checkpoints `timestamp-written` and
     `root-written`; unreferenced versioned files from `targets-written` or
     `snapshot-written` are not read by clients). If the readers refuse a published
     release only because it expired, and accept it at the time its newest document
     was created (the largest `issued` of the release's and the base's documents;
     later signatures do not move it), its files are put in place unchanged,
     `pending/` is retired and the command fails `expired`, naming every expired
     role and the `repo sign … --expires ROLE=DATE …` that renews them: the expired
     roles and every role that references one (`closure`), with each role's
     threshold and public keys under the root now in place. An untouched release is
     still given up (answer 13); its message also names the versioned targets and
     snapshot files it already wrote (stopped after `targets-written` or
     `snapshot-written`), which must be removed with `pending/`, since every later
     command refuses an unreferenced newer versioned file.
     Anyone who can write the directory could already complete such a release by
     copying its signed files, so this grants nothing new. The owners chose this
     (answer 194.a, question 4 below).
  2. *Exhausted versions (P3).* Next versions are checked increments; a release that
     must advance a role at version 2^64−1 fails `invalid` naming the role, before
     anything is signed or written; roles it does not advance may be exhausted (a
     timestamp renewal works with targets at the largest version).
- **Question for the owners (review round 4), answered:** 4 (a), as built (the
  owners' answer 194.a, relayed by the project member who forwards the owners' decisions, 2026-12-11):
  4. An expired release whose publication had started: (a) put its signed files in
     place as they are, fail `expired` and ask for a renewal (implemented;
     recommended: it never discards signed recovery state and never writes anything
     unsigned). A consequence of (a): the command ends in the `expired` error, so no
     report is printed (no `removed` leftovers, no new `root_sha256`/`root_version`;
     the message gives the original fingerprint, which is enough to continue).
     (b) keep it pending and refuse until a new option confirms finishing it; (c)
     also renew in the same run when the dates and keys are given.
- **Still the agent's choice, awaiting the owners (review round 4):** when an
  untouched release is given up, the versioned files it wrote are removed by hand
  as the message says (implemented, recommended: consistent with answer 13, giving
  up stays manual); the alternative is that SPAM removes them itself, which would
  be a give-up command the owners have not asked for.

## D-118 — HTTP repositories in the `spam` commands: transport, mirrors, progress

- **Date:** 2026-12-07. **Status:** implemented on `stage8-10b-http-repos` (Stage 8
  #10 part 2), stacked on `stage8-9c-repo-publish` (PR #126, D-116) and containing
  `stage8-10a-http-client` (PR #111, D-092) until that is merged. The owner answered
  two questions of this item on 2026-12-07 (decisions 4 and 5, relayed by the
  project member who forwards the owner's decisions) and the open questions A–O
  later the same day (decisions 7–17, relayed the same way), after the independent
  review of PR #129. The owners answered the questions of this record's open list
  in their batch 7 on 2026-12-11 (questions 167–176, 188, 191 and 192; decisions
  14–19, relayed by the project member who forwards the owners' decisions, 2026-12-11). Where an
  answer leaves a gap, the strictest reading the text supports is built and marked
  "the agent's choice, awaiting the owners" (list at the end). Validation is
  recorded in STATUS.md.
- **Problem:** the HTTP/1.1 download library (D-092) and the repository commands
  (D-114, D-116) existed separately; `repo add` refused `http://` URLs and an
  install refused archives at a URL. Stage 8 work item 10 and acceptance criterion 7
  ("installs … from an HTTP repository served by the test host") need HTTP
  repositories in the commands, without weakening any trust rule.
- **Binding decisions (from D-092, D-091 and D-114):** up to 5 redirects to any host
  and port; a redirect to `https://` fails that server until HTTPS exists; servers
  tried in order, a cut transfer resumed on the next one from the bytes received; the
  library is given the expected size and SHA-256 where known and a mismatch fails
  that server, the next starting from zero; per-attempt time limits only;
  close-delimited bodies accepted; synchronous name lookup; one process with
  non-blocking I/O. Repository rules do not change with the transport: first trust
  by name plus `--root-sha256`; refresh only by `repo update`/`update`; `install`
  uses the last trusted metadata and fails when it has expired; a package is
  installed only if its size and SHA-256 match signed targets metadata and its own
  signature verifies with a publisher key named there; the first repository that
  has a name wins, with the availability rules; scopes have only their own
  repositories; the cache keeps verified archives.
- **Owner decisions:**
  1. (D-092) Default number of parallel downloads: **5**.
  2. (D-114 decision 10, kept) `https://` is refused with a message, now naming the
     HTTPS work item.
  3. (D-092) Trust never comes from the transport.
  4. **Mirrors (2026-12-07):** `spam repo add NAME URL --mirror URL` (repeatable),
     stored with the repository.
  5. **Download progress (2026-12-07):** one updating line per download on a
     terminal; nothing when output is not a terminal; `--json` unaffected.
  6. (2026-12-07, for the HTTPS integration, not implemented here) `spam repo add
     NAME URL --ca FILE` stores a CA file for that repository.
  7. **Changing mirrors (A, 2026-12-07):** a command changes the mirrors and keeps
     the state: `spam repo set-mirrors NAME [--mirror URL …]` (spelling to be
     confirmed: 167.a confirmed it on 2026-12-11).
  8. **A stale copy (E):** the next server is tried (table below).
  9. **The next root (F):** a not-found from the main URL is final; the mirrors are
     not asked.
  10. **An overall limit (review question):** one limit per file across all its
      servers (derivation below).
  11. **Archives named by a full URL in an HTTP repository's metadata (M):**
      refused; archives come only from the repository's own servers. What is
      refused was narrowed by decision 16: only that package, not the update.
  12. **Answered "as built" (each pinned by a named test, `as-built:NAME` in
      `spam-http-repo-servers.py` unless another place is given):** the scope lock
      is held for the whole command (`lock`); the progress display as built
      (`progress()` in the host suite); `install --dry-run` downloads the archives
      to check them (`dry-run-downloads`); a redirect into a loopback or private
      address is followed like any other (`redirect-to-private`).
  13. **Kept (B, C, D, G, H, I, J, K, N, O and two review questions):** mirrors of
      an `http://` repository are `http://` only (`basics()`); duplicate mirrors
      are refused (`basics()`, unit `mirror_rules`); `spam update` contacts
      repositories one after another (`sequential-update`); an interrupted
      download is not kept (`misbehaviour()`: the whole test directory unchanged);
      redirects are not remembered (`redirects-not-remembered`); proxy variables
      are ignored (`proxies-ignored`); numeric addresses are accepted
      (`basics()`, unit `urls`; number-like names such as `2130706433` are DNS
      names, `spam-http-test`); no progress for metadata
      (`no-metadata-progress`); a file without a known SHA-256 is never resumed
      across servers (`splice()`); after a failed archive no further download
      starts (`stop_after_failure()`).
  14. **Confirmed as built (batch 7, 2026-12-11, relayed by the project member who forwards the owners' decisions, 2026-12-11):** 167.a the command is
      `spam repo set-mirrors NAME [--mirror URL …]`; 168.a the main URL cannot be
      changed (remove and add again; the state is kept); 169.a the per-file limit of
      3,960 s with 8 mirrors, no option; 172.a in a later pass the first server's
      404 for the next root ends the search for that pass; 173.a an authentic copy
      equal to the trusted release is "no change" and no further server is asked;
      176.a a repository added again gets only the mirrors given to the new `repo
      add`; 188.a each root version file has its own limit; 191.a the per-file limit
      covers the download, not the SHA-256 computed after the last byte.
  15. **The main address down (170.b, 2026-12-11):** "The update fails whenever the
      main address is down, so mirrors help only while the main address works." What
      "down" covers and how far the rule reaches are the agent's choice (below,
      "The main address down").
  16. **A full archive URL (171.b, 2026-12-11):** only that one package is
      unavailable; the update of the repository no longer fails as a whole. What the
      user sees is the agent's choice (below, "Archives").
  17. **One list format (175.b, 2026-12-11):** the format numbers 2 and 3 are merged
      into one format before release. The reading built is the manager's, recorded
      as the agent's choice (below, "List format").
  18. **Name lookups (192.b, 2026-12-11):** every lookup is cut short at the earliest
      time limit of any running download, so that no file runs over because of a
      lookup (below, "Time limits").
  19. **Per-attempt limits as settings (174.b, 2026-12-11):** the per-attempt limits
      (connect, silence, total) are to become settings the user can change. The
      mechanism is not decided (configuration files are Stage 8 item 12, not
      started), so this is **not built**: the limits stay fixed until the owners
      choose the mechanism (STATUS.md lists it as unfinished).
- **Choices (agent engineering within the decisions; reference in docs/spam/README.md "HTTP
  repositories"):**
  - **One selection point.** `repo_transport.rs` alone turns a stored URL into a
    transport (`RepoTransport::open`: local directory or `repo_http::HttpRepository`)
    and a targets entry into an archive source (`archive_source`). Why: the HTTPS
    integration changes these two functions, `repo_config::location`/`is_http` and
    the list format's `is_http` tests (`List::parse`/`encode`); this round changed
    none of their signatures (`archive_source` now refuses every full URL).
  - **URL rules.** The library's URL rules (D-092: DNS name, dotted IPv4 or bracketed
    IPv6, optional port, no user information) plus: no query or fragment (they could
    not be combined with file paths below the URL), no `.`, `..` or empty segments
    (as for directories, in every spelling: `%2e`, `%2E.` are refused too), no
    %-escape of a letter, digit or `-._~` (RFC 3986 §2.3: equal to the plain
    character; refused rather than decoded), other escapes in upper case, IPv6 in
    its RFC 5952 form, no IPv4-mapped IPv6 address (`::ffff:a.b.c.d` in any
    spelling) and no zone id. Stored as the library writes it (scheme and host lower
    case, port 80 omitted), without a trailing slash except the root path
    (`http://host/`). Why: one stored form per location, so duplicates are found and
    `repo list` is stable (review of PR #129, item 5). Number-like host names
    (`0x7f.1`, `2130706433`, `127.000.000.001`) are DNS names, never addresses.
  - **Metadata over HTTP.** The TUF client workflow of D-091 is unchanged; each file
    is one download with a fixed bound before any byte is parsed:
    `metadata/root/N.json` at most 64 KiB and `repository.json` at most 16 KiB (their
    length is unknown: `Content::Bounded`), `metadata/snapshot/V.json` and
    `metadata/targets/V.json` with exactly the length and SHA-256 their signed listing
    gives (`Content::Known`, through the new `Transport::fetch_listed`; the local
    transport's default reads at most that length). Why: with the expected content
    the library fails a server that serves a wrong file and tries the next mirror; a
    wrong file on every server is `FetchError::Mismatch`, which the workflow reports
    exactly as a wrong file read locally (`binding:ROLE`). Files are fetched one at a
    time, never in parallel: each is read only after the file that lists it.
  - **"Missing".** A file is missing (`NotFound`, which ends the root walk or gives
    `missing:ROLE`) when a server asked for it answered 404 or 410 and no server
    delivered it; otherwise the last attempt's failure decides. Why: a reachable
    server saying a file does not exist is an answer; trust does not depend on it.
  - **The next root (decision 9).** An update asks for `metadata/root/N+1.json`
    from the first server of the pass only (the main URL in the first pass; see
    "passes" below). A 404 or 410 from it is final: the walk ends at N and no
    mirror is asked (in a later pass too: 172.a). When the main URL is down the
    update fails (decision 15, next item). Any other failure of the pass's first
    server (an oversized answer from the main URL; any failure of a mirror that
    starts a later pass) asks the other servers in order; among them the first
    copy wins, and when all fail one 404/410 among them makes the result "not
    found".
  - **The main address down (decision 15; the agent's choice, awaiting the
    owners).** The strictest reading the answer supports: the main URL is *down*
    when its attempt at a file ends in anything that is no answer about the file:
    no connection, a name that does not resolve, a time limit (its own or the
    file's), an HTTP status other than 404/410, a broken, truncated or malformed
    answer, a redirect failure, a redirect to `https://`, or a local failure. A
    404/410 and a copy that is wrong (`Mismatch`) or too large (`TooLarge`) are
    answers: the main URL works, and the mirrors are asked as before. The rule
    covers every metadata file of `repo add` (the pinned root included) and of
    `repo update`/`update`, in every pass that asks the main URL (the first pass;
    later passes start after a server whose copy failed a check, so the main URL
    has answered by then). It does not cover archives at install: with the main
    URL down they still come from the mirrors (the answer speaks of the update;
    archives are checked against the signed targets). The update fails with the
    main URL's own reason (`transport:ROLE:…` or `io`), and the message adds
    "mirrors are not asked while the main address is down". Code:
    `repo_http::down` and `HttpRepository::get`; tests `main_down()` in
    `spam-http-repo-servers.py`, the unit check "the main address down" and the
    fuzz model (`tests/spam/http-repo-fuzz.rs`, which states the rule on its own).
  - **The pinned root at `repo add` (maintainer's finding, review of PR #129).**
    Bootstrap asks every server in turn for each root version until one copy has
    the given SHA-256; a different copy, an error or a body above 64 KiB (cut at the
    bound) moves on to the next server for the same version; when no server has a
    matching copy, the first copy received is used so bootstrap continues with the
    next version, and after at most 1,024 versions (D-091's bootstrap bound: 64 MiB
    of root files at most per server, and the version numbers of a real
    repository's root rotations are small) the error says that none of root
    versions 1 to 1,024 has the given SHA-256. Requests: at most 1,024 × the
    number of servers (9,216 with 8 mirrors); not under the scope lock.
  - **In-memory download files.** Every download goes into an anonymous in-memory
    file (`memfd_create`, added to sloplibc for this) that is in no directory and
    disappears with the process; the bytes are then read once and handed to the same
    checks as before. Why: a hostile server cannot make SPAM write anywhere; `repo
    add` creates nothing before its first update succeeded (D-114 open question 1);
    a dry run writes nothing; a kill at any moment leaves nothing behind, so there is
    nothing for `spam check` to remove. Archives still become cache entries only at
    commit, after `repository::check_package` (the read-once trust path of D-114).
    Cost: an install's archives are bounded by 128 MiB together (checked from the
    signed lengths before any download starts: no request is made otherwise). Each
    archive is read into one buffer allocated once at its size; its in-memory file
    is closed right after, so the peak while reading is all archives once plus the
    largest one twice: at most 128 MiB + 128 MiB = 256 MiB for an install at the
    bound (for 5 archives of 25.6 MiB: 128 + 25.6 MiB). Running out of memory aborts
    the process before anything is committed; that was not tested (in-memory file
    pages do not count against `ulimit -v`, so the limit cannot isolate it).
  - **Archives.** All archives of one install that are not in the cache and not in a
    local directory are downloaded in one run of the library, at most 5 at a time,
    each with its signed length and SHA-256, from the repository's URL and then each
    mirror. A full URL (any scheme) as an archive location is refused (decisions 11
    and 16): only that package is unavailable, in an HTTP repository exactly as in
    a local directory (review item 7, M). What the user sees is the agent's choice,
    awaiting the owners, chosen to match what a local directory already did: the
    update (and `repo add`'s first update) succeeds and says nothing about the
    entry; `search`, `info` and `repo list` show the package like any other;
    `install` and `install --dry-run` of it (or of anything that needs it) fail
    with code `unsupported` ("its location … is a full URL; archives come only
    from the repository itself") before any request is made. `repo publish` writes only `packages/<SHA-256>.slpkg` (publish.rs), never a
    full URL. A redirect of an archive's own URL to another host is still followed
    (decision 12). After the first archive failed on every server, no further
    download starts (decision 13, the maintainer's finding): the running ones
    finish, the queued ones fail with no attempt (`FetchError::Io(ECANCELED)`, "not
    downloaded: another download failed first"), the install reports the archive
    that failed and installs and caches nothing. The library hook is
    `download::Options::stop_after_failure`. Checkpoints `download-started` (an
    archive's first attempt) and `download-finished` (its end, success or not) join
    the transaction matrices.
  - **One server's bytes never spoil another's (review item 1).** A file without a
    known SHA-256 (`repository.json`, root files: `Content::Bounded`) is never
    continued on another server: the next one is asked for the whole file (the
    bytes stay in the in-memory file only if no other server is asked). For a file
    with a signed length and SHA-256, a cut transfer continues on the next server
    with `Range`; when such a continued attempt ends in a mismatch, that says
    nothing about the server, so the same server is asked once more for the whole
    file (a 200 answer to a `Range` request is that server's own file and is not
    retried). Attempts per file: a pinned file at most 1 + 2 × (servers − 1) = 17
    with 8 mirrors (2 × servers if a caller passes a partial file; SPAM never
    does), an unpinned one at most one per server (9); up to 5 redirects within
    each attempt. This is this record's reading of D-092's "resume across mirrors",
    which was decided for archives; the owners confirmed it on 2026-12-07.
  - **Errors.** A transfer failure is stored in the repository's `result` as
    `transport:ROLE:CODE` with `CODE` one of `net-resolve`, `net-connect`,
    `net-connection`, `net-timeout`, `net-status-NNN`, `net-protocol`,
    `net-redirect`, `net-https`, `mismatch` (each reads back). Messages add every
    server tried and why, in words (`10.0.2.2:8000: connection failed (errno 101)`),
    only for an error a transfer caused (a transport failure, a missing file, a file
    above its bound or not matching its listing): the 404 that ends the root walk is
    never appended to, say, an expired root. No internal value is printed with
    `{:?}`. Archive failures are `fetch` (transfer) or `untrusted` (the last server
    gave a wrong length or SHA-256), naming each server with its own reason.
  - **Time limits.** Per attempt, the library's defaults: 15 s for lookup and
    connect, 30 s without data, 1 h per attempt (`http::Limits::DEFAULT`); no
    option. **Per file (decision 10):** one deadline over all its servers, attempts
    and redirects, counted from its first attempt (`download::Job::limit_ms`,
    error `job-timeout`, "the file took longer than its overall limit over all
    servers"): total + (servers − 1) × (connect + idle) = 3,600 s + 8 × (15 s +
    30 s) = 3,960 s (66 min) with 8 mirrors. Why this number: the largest accepted
    file at the slowest speed the per-attempt limits accept takes exactly the
    per-attempt total, and every other server can fail (unreachable or silent) in at
    most connect + idle, so a healthy last server is never cut after the others
    failed that way; a server that drips within the limits for the full hour does
    use up the others' share, which is the point. With one server no separate
    deadline is set (its one attempt has the same bound). No option (169.a).
    The limit belongs to the file, not to one download of it (review of PR #130's
    remark, 2026-12-07): `HttpRepository` counts the time spent on each metadata
    file over every server and every pass of an update (or of `repo add`) and
    gives each download only what is left, so the root lookups that ask one
    server at a time (the pinned root at `repo add`, the next root's main URL
    before the mirrors) and a timestamp, snapshot or targets file fetched again in
    a later pass share one limit. Each root version is its own file (188.a).
    Before this fix those fetches escaped it: the pinned root up to 1 h per server
    (9 h with 8 mirrors), the next root 1 h on the main URL plus the mirrors' own
    limit, and each pass started a fresh limit; the earlier worst-case figure of
    38 h assumed the per-pass limits. Archives are fetched once per install, in
    one download over all servers, so their limit was already per file.
    Second review round of PR #129 (2026-12-11): the deadline now also holds on a
    socket that is always readable and inside each attempt (`http::Fetch::deadline`:
    lookups, the first and after a redirect, connects and timers end with
    `job-timeout` at it), and the limit moved from `Options` to each `Job` so that
    an archive's limit comes from its own number of servers, not the batch's
    largest. Values and scope unchanged. Third round (independent review, same
    day): past its deadline a ready socket is read once more and the file ends
    unless that read finished it, so bytes that waited while another job's step
    blocked the loop are not thrown away and a flooding socket is still cut.
    **Lookups (decision 18, 192.b):** every name lookup is cut short at the
    earliest deadline of the downloads still running (`net::Resolver::cap_at`, set
    by the scheduler before each job starts and before each ready socket is read),
    as well as at the connect limit and its own file's deadline. A lookup cut this
    way fails as unanswered ("no reply from the name servers"), so that server's
    attempt fails and the file moves on to its next server; when the deadline that
    cut it was another file's, that file then ends with `job-timeout`. Numeric
    addresses and `/etc/hosts` names never wait. Hashing a finished file still
    blocks the loop and is not counted (191.a): a file's deadline can pass while
    up to 4 other finished archives are hashed (at most 128 MiB in all), and it is
    enforced right after. The earlier bound for lookups (up to 540 s past a SPAM
    archive's limit, 7,200 s in the library) is gone. Gap, the agent's choice
    awaiting the owners: a lookup started after the earliest deadline has already
    passed (that file ends at the next loop step) fails at once, without asking
    the name servers.
    Only the test-only `spam-fault` program reads `SPAM_TEST_HTTP_LIMITS` and
    `SPAM_TEST_CONCURRENCY`, so the host suite tests slow servers in seconds and
    the scheduling at 1, 2 and 5 downloads.
  - **Mirrors (decisions 4 and 7).** At most 8 per repository (9 URLs per file
    within the library's 16), only for an `http://` repository, each an `http://`
    URL under the same rules, none equal to the URL or another mirror (after
    normalisation). The URL is tried first, then the mirrors in the order given, for
    metadata and archives alike: any server may serve any file, because trust comes
    from signatures. `spam repo set-mirrors NAME [--mirror URL …]` replaces the
    stored mirrors (none: clears them) with the same checks, under the scope lock,
    through the same crash-safe list commit as `repo add`/`remove` (checkpoints
    `locked`, `repo-list-written`, `before-commit`, `committed`, `commit-synced`),
    and changes nothing else: URL, root fingerprint, trusted state and version
    floors stay, so a replayed older release is still refused. The main URL cannot
    be changed (168.a).
  - **Passes over the servers (decision 8).** An update is a sequence of passes;
    pass k fetches every file from servers k, k + 1, … only. When the copy one
    server delivered fails a check that another server's copy could pass, a new
    pass starts after that server, from the state the failed pass left (only fully
    verified metadata is ever kept, so each pass is a complete, safe update by
    itself; nothing weaker is accepted). At most one pass per server. The failure
    message names each server whose copy failed, with its reason.

    | The failure (stored result) | What happens |
    |---|---|
    | `rollback:ROLE` (older than trusted), `expired:ROLE`, `signature:ROLE`, `version:ROLE`, `repository:ROLE` (another repository's file), `malformed:ROLE` (including a file above its bound), `root-rotation` (a new root that does not chain) | next server (a new pass) |
    | `transport:ROLE:…`, `missing:ROLE`, `binding:ROLE` (snapshot or targets of the wrong length or SHA-256) | ends the update: the download library already asked every remaining server for that file |
    | the main URL down (decision 15: its own reason, `transport:ROLE:…` or `io`) | ends the update: no mirror is asked |
    | `clock`, `state` (local), the bootstrap bounds | ends the update |

    How this fits the splice fix: every pass fetches whole files, and a file without
    a known SHA-256 never continues on another server; snapshot and targets are
    taken only with the length and SHA-256 that the verified timestamp lists, so
    files of one release can come from several servers only when their bytes are
    exactly the signed ones. After a key rotation a stale mirror's timestamp fails
    as `signature:timestamp` (signed by the rotated-away key) and the recovery
    reset leaves no usable timestamp; the next pass from the next server then
    restores a usable state (reviewer's P2d, now `ok`).
  - **List format (decision 17; the manager's reading, recorded as the agent's
    choice awaiting the owners).** `list.json` has **format 2** only: #124's
    format 2 (`retained` states of removed repositories) in which every entry also
    has `mirrors` (in order; empty for a directory) and `"ca": null`, reserved for
    decision 6 (this version refuses any other value with a message naming the CA
    file). Every list is written that way, a local-only one too. A format 2 list
    whose entries have neither member (written by #124's version alone) is read as
    having no mirrors and no CA and is written back with them; such entries must
    name local directories, and a list that mixes entries with and without the
    members is refused (no version writes one). Format 1 is still read as before.
    There is no format 3: it is refused like any unknown number ("unsupported
    repository list format"). Cost: #124's version alone refuses a list this
    version wrote (its entries have two more members); no version has been
    released. `repo set-mirrors` and `repo add` carry `retained` through
    unchanged. The 64 KiB bound
    stays; `repo add` checks that the list it will commit still fits before it
    writes anything.
  - **Progress (decision 5).** Drawn on standard error, only when it is a terminal
    (`isatty`) and `--json` is not given; command output on standard output is the
    same byte for byte either way. Slopinux programs move the cursor only within one
    line so far (slopsh: CR, `ESC[nG`, `ESC[K`), so the owner's fallback is drawn: one
    permanent line per finished download (`downloaded NAME@VERSION (SIZE)` or
    `download failed: NAME@VERSION`) and a single updating line for the download that
    last made progress (`NAME@VERSION: DONE of TOTAL (P%), K of N done`). Each line is
    cut to the terminal's width less one column (`TIOCGWINSZ`; 80 when unknown);
    names go through `display::line`. Only archive downloads are shown.
  - **No network when none is needed.** `repo list`, `search`, `info` and `check`
    never open a transport; an install whose archives are all cached opens none
    either.
  - **Publishing stays local.** The publisher commands take only a local directory
    (`repo_config::directory`): no upload over HTTP.
  - **Descriptors and memory with 5 transfers:** at most 5 sockets, one in-memory
    file per archive of the install (at most the resolver's 512 candidates), the
    library's 32 KiB receive buffer and 64 KiB resolver buffer; downloaded bytes at
    most the 128 MiB install bound (metadata: one file at a time, at most 8 MiB).
  - **Descriptors and memory, once more:** each job has its own in-memory file
    (`memfd_create` makes a new inode each time), so the library's shared-sink
    refusal (PR #111: two jobs on one device and inode refuse the run) can never be
    reached from SPAM.
  - **Not supported:** HTTPS (#13), proxies (environment variables are ignored),
    content codings, resuming across runs, authentication.
- **Worst cases with these limits** (8 mirrors, 9 servers; recorded for the owner,
  review of PR #129, item 8, corrected after the per-file fix): one file at most
  66 min over every server and pass; an update reads each root version it walks,
  the timestamp, snapshot and targets, so without a key rotation 4 × 3,960 s ≈
  4.4 h for one repository, plus 66 min per further root version (36 h before
  this item, 38 h with per-pass limits), so `spam update` of 16 repositories
  ≈ 2.9 days; an install of up to 512 archives, 5 at a time, ≈ 4.7 days (39 days
  before); the `repo add` root probe at most 9,216 requests (above) and 1,024 ×
  66 min ≈ 47 days if every version used its whole limit (≈ 1 year before), not
  under the lock. All but `repo add` hold the scope lock throughout
  (decision 12); others fail at once with `busy`; `repo list`, `search` and `info`
  of uninstalled packages are unaffected. A silent last mirror no longer delays
  every update (the main URL's 404 for the next root is final).
- **The 404 rule's bound (question 170's background).** The root walk stops at N
  on a not-found. Before decision 15, with the main URL unreachable (which an
  attacker on a plain-HTTP path can arrange), a mirror's 404 held the client at
  root N until expiry. Since decision 15 the update fails while the main URL is
  down, so only the main URL's own 404 (or, in a later pass, the 404 of the server
  that starts it, after the main URL answered with a copy that failed a check:
  172.a) ends the walk. Tested (`root_lookup()`): the main URL down with 503 and a
  stale mirror: the update fails with `transport:root:net-status-503`, the mirror
  is not asked; once the main URL answers, its newer root is read.
- **Answered on 2026-12-11** (batch 7, relayed by the project member who forwards the owners' decisions, 2026-12-11); the
  earlier open list mapped to the owners' numbers: 1 → 167 (a), 2 → 168 (a),
  3 → 169 (a), 4 → 170 (b), 5 → 171 (b), 6 → 172 (a), 7 → 173 (a), 8 → 174 (b),
  10 → 175 (b), 11 → 176 (a), 12 → 188 (a); also 191 (a) and 192 (b). Decisions
  14–19 above record them.
- **The agent's choices, awaiting the owners** (each the strictest reading the
  answer supports):
  1. 170.b, what "down" covers and how far the rule reaches: any failure of the
     main URL that is no answer about the file; every metadata file of `repo add`
     and the update in a pass that asks the main URL; not archives at install
     ("The main address down").
  2. 171.b, what the user sees: as for a local directory, the update succeeds
     silently, `search`/`info`/`repo list` show the package, `install` and
     `install --dry-run` refuse it with `unsupported` before any request
     ("Archives").
  3. 175.b, the manager's reading: format 2 only, with `mirrors` and `ca` in every
     entry; #124's format 2 read as no mirrors and no CA and written back with
     them; mixed entries refused; format 1 read; format 3 refused like any unknown
     number ("List format").
  4. 192.b, a lookup started after the earliest deadline has passed fails at once
     ("Time limits").
- **Still open:** the progress display (question 9 of the earlier list, not in
  batch 7): (a) as built; (b) one updating line per download once the shell's
  terminal handling can move the cursor between lines. And the mechanism for 174.b
  (decision 19).
- **Evidence:** STATUS.md (Stage 8 #10 part 2) and TESTING.md list the suites, their
  numbers and the mutants.

## D-139 — Build dependencies from repositories (Stage 8 #11 part 4)

- **Date:** 2026-12-12 · **Status:** implemented on `stage8-11d-build-deps` (stacked on
  `stage8-11c-build`, with `stage8-10b-http-repos` merged in). The owners' answers
  below are decided; every item marked **agent's choice** is the implementing
  agent's most conservative reading, **awaiting the owners**. **Unfinished:** `spam
  install --build NAME` and `spam install NAME --build` / `--binary` are not built:
  how a repository carries a recipe is the owners' question at the end of this
  entry. The sandbox's seccomp filter (D-112) stays unfinished.
- **Problem:** D-133 refused every recipe that declares build dependencies and left an
  empty build-dependency field in the cache key, because resolving them needs
  repositories (#9, #10). With repositories in place, a recipe's `[dependencies]
  build` entries must reach the build script.
- **Owners' answers** (2026-12-07, questions 61 and 62, relayed by the project member
  who forwards the owners' decisions):
  - 61.a: "How declared build dependencies reach the build: (a) Resolved from
    repositories into the store and shown read-only inside the sandbox; they are not
    installed into any profile."
  - 62.a: the build cache reuses a package "when recipe, sources, build dependencies
    and target are unchanged".
  - The trust path is the one of `spam install NAME` (D-091, D-114, D-118): first
    repository wins, signed metadata, archive hash, architecture, no bypass of
    removed or unavailable repositories (from the task brief of this part).
- **What a build does now** (`spam/src/build_deps.rs`, `build.rs`): after the recipe,
  options, script, patches, key and local sources are checked, it takes the scope
  lock and resolves the build dependencies from signed metadata alone; their
  archives' signed digests go into the cache key; on a cache hit the package is
  copied and nothing is fetched. On a miss each archive is fetched (package cache,
  local repository or HTTP, the HTTP ones in one run of the download library),
  checked against its signed entry and the install permission rules, kept in the
  package cache and unpacked into `STATE/store/SHA-256/` by the same staging code as
  an install (`store::stage_object`; an existing object is audited instead). The lock
  is released, the build area is prepared, and the sandbox binds each package's
  `root/` read-only at `/deps/NAME` next to `/bin` and `/recipe`. No profile,
  database or generation is written.
- **Shared changes:** `store::stage_object` and `store::audit_object` are the bodies of
  `Store::stage` and `Store::audit_record`, taking the scope's `store/` directory
  instead of a profile (no behaviour change for installs); `repo_install::discover`
  and the new `discover_build` share one loop (`follow`), the second without a root
  name to look up, without installed packages and never looking up the recipe's own
  name; `repo_install::Found` also reports names listed only as pre-releases; `install::installable` is visible
  to the crate; `recipe::CacheInput` has `build_dependencies`; `build::Job` has
  `dependencies` and `build::Request` has `progress`.

**Agent's choices (alternatives; recommendation).** Each is also a question in the
PR description.

- C1 *Syntax and versions:* an entry is `NAME` or `NAME@CONSTRAINT`, the syntax of
  runtime dependencies (`package.toml` parsing already refuses anything else); the
  resolver picks the newest version that satisfies every requirement, with the rule
  for runtime dependencies, not the one of `spam install NAME`: a plain `NAME` never
  takes a pre-release, also when a repository lists only pre-releases (`install NAME`
  then installs the newest pre-release). The refusal says so ("only pre-releases of
  NAME are listed (...): like a runtime dependency, a build dependency takes a
  pre-release only when its constraint allows one, for example NAME@>=VERSION").
  (Names only; exact versions only; let a plain `NAME` take a pre-release when
  nothing else is listed, as `install NAME` does.) Keep: a build should not pick up a
  pre-release unless the recipe says so.
- C2 *A dependency's runtime dependencies are pulled in*, with the same discovery,
  resolver and claimed-name rule as `install NAME`; optional dependencies are not.
  All of them are shown and all are in the cache key. (Show only the declared
  packages, so a recipe lists every library itself; include optional ones.) Keep: a
  compiler without its libraries cannot run.
- C3 *A dependency already installed in a profile:* never counts. Build dependencies
  are always resolved from the repositories, and no profile is read or changed;
  when the same archive is installed, the build shares its store object (audited).
  (Prefer a matching installed version, as `install NAME` does for requirements.)
  Keep: the build then depends only on repository content, which the cache key
  records.
- C4 *What the script sees, and where:* each package's tree as packaged, read-only,
  `nosuid` and `nodev`, at `/deps/NAME` (`/deps/cc/bin/cc`); `PATH` stays `/bin` and
  there is no new environment variable; one version per name (two required versions
  are refused); at most 62 packages (the sandbox's 64 inputs less `/bin` and
  `/recipe`). (One merged tree at `/deps` like a profile's tree, which needs
  collision rules; `PATH=/bin:/deps/A/bin:...` in name order; a `SPAM_DEPS`
  variable.) **Recommend deciding on `PATH`** before real recipes exist: appending
  each `/deps/NAME/bin` in name order is what most build scripts will want.
- C5 *Where the unprofiled store objects live and who removes them:* in the scope's
  shared store `STATE/store/SHA-256/` (content-addressed, so an install of the same
  archive reuses and audits it), and the fetched archives in the package cache
  `STATE/cache/` (D-114 decision 7). Nothing removes them now. Store objects that no
  profile references already existed (`remove` keeps them, D-093/D-097: cleanup is
  #12), and no command walks `STATE/store/`, so `verify`, `autoremove`, `check` and
  `install` meet them only through an install of the same archive. *Known limit,
  made more common by this part:* a damaged store object that no profile uses is not
  reported by `spam check` (it passes) and nothing repairs it; every build without a
  cache hit that shows it, and every install of that archive, then fails. The build
  says which object and package it is and what to do ("If spam check passes, no
  profile uses it: remove that directory and build again ... If spam check reports
  it, a profile uses it too, and removing it would damage that profile"); an install
  still gives the older message "modified, missing or unmanaged files: PATH;
  mutation refused". This predates this part (objects left by `spam remove`) and is
  open question 3. (A separate
  `STATE/build-deps/` area emptied after every build; a record of which build uses
  which object.) **Recommend for #12:** a store cleanup removes objects no
  generation references only under the scope lock and must not remove those of a
  running build, which holds no lock while its script runs (C6), e.g. by keeping a
  record in the build's private directory.
- C6 *Locking:* the scope lock is taken before the repositories are read and held
  through resolution, the cache lookup, downloads and unpacking (as `install NAME`
  holds it from planning to commit), then released before the build area is created;
  no lock is held while the script runs. Meanwhile another command gets "another spam
  process holds the state lock". (Hold it for the whole build, which blocks every
  command for up to the time limit; a shared lock.) Keep.
- C7 *An unavailable repository:* exactly as `install NAME`: one that is unavailable and
  may list a name stops the build, even when the build cache holds a package for
  the recipe (the key cannot be computed without resolving); there is no offline
  mode. A removed repository is not consulted (its retained trust state only
  protects a later `repo add`). (Fall back to the newest cache entry for the recipe.)
  Keep.
- C8 *`--no-cache`:* bypasses only the build cache. Dependency archives still come from
  the package cache when it holds a copy that passes the signed entry's check, and an
  existing store object is audited and reused. (Also bypass the package cache.)
  Keep: both are checked against signed metadata.
- C9 *System and user scope:* dependencies come from the scope the build runs in. As
  `spam build` refuses root and `--system` requires root, that is always the user
  scope (or `--root DIR`); a user's build never uses the system scope's repositories
  (D-114 decision 4). (Let a user's build read the system scope's repositories.)
  Keep.
- C10 *The package being built:* a build never shows a package with the name it
  builds. That name is never looked up in the repositories, also when a dependency
  needs it (`install NAME` looks up its root's name; a build has no root there), so
  a later unavailable repository whose names are unknown does not stop a build
  because of it. A recipe naming itself is refused (with or without a version); a
  dependency that needs it, with or without a version requirement, is refused by the
  resolver (only the package being built carries the name, so the requirement either
  closes a cycle or finds no compatible version), and the message names every
  dependency that needs it ("...; X@V requires NAME, the package this recipe builds,
  which a build never shows"). Since the maintainer's review an entry that needs the
  name is no candidate at all, and the name is claimed (`discover_build` adds it), so
  another package's `provides` can no longer stand in for the package being built:
  before, the root met the requirement in the search and the cycle check then routed
  it through the provider, and the build went ahead. Until the independent review this held only when no
  repository listed the name: a repository that did could put its own copy of the
  package being built at `/deps/NAME` through a dependency. (Allow it on purpose,
  for example an older compiler to bootstrap a newer one, also when declared
  directly.) Keep until the owners answer open question 1.
- C11 *Cache key:* the archive SHA-256 of every shown package (declared and pulled in),
  sorted and concatenated, 32 bytes each, in the field D-133 reserved; computed from
  the signed metadata before anything is fetched; a recipe without dependencies keeps
  its D-133 key, so existing cache entries stay valid. (Names and versions instead
  of digests.) Keep: a digest covers the whole signed archive.
- C12 *Limits:* the dependency archives of one build together at most 128 MiB (one
  install's bound); at most 62 packages; the resolver's 512 candidates.
- C13 *Output:* `--json` lists `build_dependencies` (`name`, `version`, `repository`,
  `sha256`), also for a cached build; the text answer adds `build dependency:
  NAME@VERSION from repository REPO at /deps/NAME`.
- C14 *Checkpoints:* no new labels; a build with dependencies passes install's
  `download-started`, `download-finished`, `cache-written`, `locked`,
  `store-created`, `store-extracted`, `archive-written` and `store-published`, then
  the build's own (D-133).

**Security.** A repository is hostile, as always; a dependency's content is hostile
to the host: SPAM verifies the archive against its signed entry and its publisher
signature, checks the install permission rules, unpacks it without following links
(D-096; the package format already refuses a link that climbs above the package
root) and never executes, reads or follows anything in it outside the sandbox, which
binds the tree read-only, `nosuid` and `nodev`. A modified store object refuses the
build instead of being shown. The signing key is still never inside the sandbox.

**Testing.** `spam-unit` cache-key cases (same set in any order gives the same key; a
changed, added, removed or one-bit-different digest changes it; no dependencies
keeps D-133's key, checked against independently computed values); the `recipe`
fuzz family checks the same invariants on random digest sets; `make
spam-build-run` builds recipes with dependencies from local and loopback-HTTP
repositories made with the real publisher commands (what is shown, store objects,
package cache, no profile, cache hits that fetch nothing, a newer dependency
rebuilding, constraints, an installed version ignored, `install`/`verify`/`remove`/
`autoremove`/`check` afterwards, first repository wins, 62 shown and 63 refused,
every refusal of the trust path with nothing unpacked or run, a dangling link
never followed, the scope lock, and an injected error and a kill at every
checkpoint followed by `check`, `list`, `verify`, `install`, `autoremove` and the
same build); `make run-test-spam-build` (QEMU) builds a recipe whose dependency the
user packaged, published and signed, through the real sandbox: the script reads and
runs it at `/deps/greeter` and reads its runtime dependency at `/deps/greetlib`,
cannot create, overwrite, chmod or unlink anything there or read SPAM's state, and
both are in the store and in no profile. Added after the review: a repository that
lists a package with the recipe's name, reached directly with a version or through a
dependency with or without one, refused on every route, and not looked up (a later
repository with unknown names does not block it); a package listed only as
pre-releases (refused as a plain dependency with the explaining message, built with
a constraint that allows it, installed by `install NAME`); a dependency with a file
its owner cannot read (kills mutant M9, which skipped the install permission
check); another validly signed archive of the same name, version and length in
place of the listed one (kills mutant M2, which skipped the SHA-256 comparison); the
message for a damaged store object and the build after the object is removed.

**Independent review (2026-12-12).** A read-only review by another agent found no
P1, one P2 and six P3 points; no dependency the trust rules forbid, no escape or
exposure through `/deps`, no damage to a profile or the store, and nothing lost in
any of the three merges (it recomputed each merge and compared every conflict).
P2: C10's "never looked up, and a dependency that needs it is refused" was false
when a repository listed the recipe's name; fixed with tests first (the name is
never looked up). P3, fixed: the damaged-store-object message (it named neither the
package nor the object), the pre-release message, tests for the permission check
(M9) and for the signed digest (M2), the QEMU suite with a second, pulled-in
dependency, and the host suite's check count. Documented: C1 (pre-releases), C5
(damaged objects no profile uses), C10.

**Maintainer review of the build-dependency part (2026-12-12).** One P2: a recipe
for `app` with `build = ["needsapp", "appfork"]`, where `needsapp` requires `app` and
`appfork` provides `app@2.0`, built with `appfork` standing in for the package being
built. Fixed with the test first (that case, and the same with `needsapp` requiring
`app@>=2.0`; the refusal names `needsapp`). Adding the name to the claimed names, as
the review suggested, was not enough on its own (C10 above): the fix also leaves
every entry that needs the recipe's name out of the resolver's candidates. Agent's
choice, awaiting the owners: that leaving-out (C10 already refuses such an entry on
every route; leaving it out lets the resolver take another version of a dependency
that does not need it instead of refusing the build). A `provides` entry without a
version (`provides = ["app"]`) cannot stand in either: the package format refuses
it (capability@VERSION), which the host suite checks. The escaping of D-133 covers
this part too: its messages carry only names and versions checked to be ASCII
identifiers and versions; a name planted in a store object is not shown (the audit
names its directory), and the host suite checks that no control byte reaches the
terminal.

**Merged with main's HTTPS work (2026-12-12, branch `stage8-11-build`).** Build
dependencies are fetched through main's `repo_install::fetch_all`, so an `https://`
repository added with `repo add --ca FILE` works for them with its stored CA file,
as it does for `install`; the host suite builds from one (a loopback TLS 1.3 server
with a CA the suite makes). TLS warnings for a mirror whose certificate was refused
go to standard error as `install` writes them. Agent's choice, awaiting the owners:
`spam build --json` does not carry `install --json`'s `tls_warnings` member; with
`--json` the warnings are neither printed nor in the answer (the build answer's
format is D-133's and was not extended in a merge). Owners' question: add
`tls_warnings` to `build --json`, as for `install --json` (D-120 P)?

**Open questions for the owners (this part).**

1. *May a build ever see a package with the same name as the one it builds?* For
   example an older compiler to bootstrap a newer one. Today it never does, on any
   route (C10). Choices: never (today); allow it when the recipe declares it
   directly; allow it on every route.
2. *Should a plain build dependency `NAME` take a pre-release when a repository
   lists only pre-releases, as `spam install NAME` does?* Today it does not (C1).
3. *How should a damaged store object that no profile uses be reported and
   repaired?* By `spam check`, by the store cleanup of #12, or by the build itself
   (unpack it again from its archive)? Today only the build's message says what to
   do (C5).
4. *Should each `/deps/NAME/bin` be put on `PATH`?* (C4.)

**Owners' question: how does a repository carry a recipe?** (`spam install --build
NAME`, `install NAME --build` / `--binary`; not built.) Today's clients (D-091)
read only targets entries of kind `package`, skip entries of any other kind (the
kind `recipe` is reserved for this), and refuse the whole targets file if a
`package` entry has a field they do not know; the snapshot has exactly one member,
`targets`, and an unknown member makes them refuse it.

- **(a) A recipe as its own kind of signed entry in the targets metadata.** A `recipe`
  entry (name, version, URL, length, SHA-256, publisher keys) for a recipe archive
  (`package.toml`, script, `patches/`, `sources/`) next to the binary entries.
  Cost: a recipe archive format, `repo publish` accepting recipe archives, the
  client reading the new entries; `repo sign` unchanged (it signs the targets file as
  a whole). Older clients: keep working; they skip recipe entries, and a name that
  a repository lists only as a recipe is reported to them as "only in entries of a
  kind this version does not read" (that repository wins the name, so they do not
  fall through to a later repository). **Recommended:** it is what D-091 reserved,
  and nothing breaks for older clients.
- **(b) A recipe archive attached to the binary package's entry** (extra fields with
  the recipe's URL, length and SHA-256). Cost: the least new metadata, but a recipe
  can only exist next to a binary. Older clients: they refuse the whole targets file
  as soon as one entry has the new fields, so every repository that publishes one
  becomes unusable to them until they upgrade.
- **(c) A separate signed recipes list** (its own metadata file, referenced from the
  snapshot or signed by its own role). Cost: the most work: a new file or role in
  `repo create`, `publish`, `sign` and `rotate-key`, and in the client's update and
  rollback checks. Older clients: they refuse the new snapshot member or root role,
  so the repository becomes unusable to them.
- **(d) No recipes in repositories.** Recipes stay local directories (`spam build
  DIR`); `install --build NAME` and `--binary` are dropped from the specification.
  Cost: none; repositories and clients unchanged.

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

## D-120 — `https://` repositories in the `spam` commands (Stage 8 #13 part 6)

- **Date:** 2026-12-07; the owners' answers of 2026-12-11 built the same day ·
  **Status:** implemented on `stage8-13f-https-repos` (base: PR #129's
  `stage8-10b-http-repos`, D-118; it contains PR #127's `stage8-13e-https-download`,
  D-119, by merge). The owners answered this record's open questions A–K on 2026-12-11
  (owner questions 177–187, relayed by the project member who forwards the owners'
  decisions, 2026-12-11; answers 10–20 below). The decisions are binding; the choices
  after them are the implementing agent's (Claude Opus 5.5); those made for the answers
  of 2026-12-11 await the owners and are listed with options at the end. (D-110 to
  D-139 are reserved for Stage 8 #13; this entry is D-120.)
- **Problem:** join the HTTPS download library (D-119) and the repository commands
  (D-118): `spam repo add NAME https://… --ca FILE`, later updates and installs over
  TLS verified against that repository's CA certificates, without TLS ever adding to or
  replacing what is trusted about packages.
- **Owners' decisions and answers in force (2026-12-07, relayed by the project member
  who forwards the owners' decisions):**
  1. The CA file is given as `spam repo add NAME URL --ca FILE` and **stored for that
     repository; later updates and installs use it**. No CA certificates are shipped;
     there is no system trust store and no default.
  2. `https://` with no CA file is refused before any connection.
  3. A repository whose URL and mirrors mix `http://` and `https://` is refused.
  4. A redirect from `https://` to `http://` is refused, on every hop.
  5. A refused certificate fails that mirror only; the next is tried.
  6. Every file uses a fresh connection and a full handshake; a TLS error after an
     already complete response still fails that attempt; a download cut on an `https`
     server may be resumed from another server within D-118's rules (only a file with
     a known SHA-256 is continued on another server). Since the merge of PR #129's
     answer 170.b (D-118) a metadata fetch stops at a main URL that is down, and a
     refused certificate is down: for metadata the next server is a mirror after
     another mirror, or after a main URL that answered (a 404, a wrong file, a file
     over its bound); archives at install still move from the main URL to the
     mirrors.
  7. Mirrors: `--mirror URL`, repeatable, stored with the repository; changed with `repo
     set-mirrors` (D-118).
  8. A server that does not confirm ALPN is accepted; a missing close_notify is an error
     only if the response was not complete by its own stated length (built in #125/#127;
     being re-confirmed; nothing here depends on the opposite).
  9. Repository trust does not change with the transport (D-091, D-114, D-118): name
     and `--root-sha256`, signed metadata, thresholds, rollback and freeze protection,
     expiry, the signed length and SHA-256 of archives, publisher signatures. TLS is
     defence in depth and privacy; no check is skipped because a connection was TLS.
- **The owners' answers of 2026-12-11** (owner questions 177–187, relayed by the
  project member who forwards the owners' decisions, 2026-12-11; the former open
  question in brackets):
  10. *(A, 177.a)* "SPAM keeps its own copy of the file and records the copy's
      checksum; the original may be deleted or changed afterwards without effect":
      confirmed as built (Storage below).
  11. *(B, 178.b)* "Add a command, for example `spam repo set-ca NAME FILE`": built as
      `spam repo set-ca NAME FILE` (choices below).
  12. *(C, 179.a)* No CA file is used when `--ca` is not given; `--ca` is always
      required for `https://`: confirmed as built.
  13. *(D, 180.a)* A repository removed and added again uses only the file given on
      the new `repo add`: confirmed as built.
  14. *(E, 181.a)* Certificates SPAM cannot use are skipped with a warning shown once,
      at `repo add`: confirmed as built; `repo set-ca` warns about the file it is given
      the same way, once, at that command.
  15. *(F, 182.a)* A damaged CA copy blocks the repository's packages also when they
      are in the cache and verified: confirmed as built.
  16. *(G, 183.a)* `spam repo list` shows the checksum of the stored copy only:
      confirmed as built.
  17. *(H, 184.b)* "Add a field" to `spam install --json` for the warnings about
      mirrors whose certificate was refused: built as `tls_warnings` (choices below).
  18. *(I, 185.a)* At most 4 MiB; the stored copy gets the permissions of SPAM's other
      state files: confirmed as built.
  19. *(J, 186.a)* The stored copy is the file's bytes exactly as given: confirmed as
      built.
  20. *(K, 187.a)* A refused certificate outranks "could not be reached": the
      repository is recorded as failing for the certificate whatever the order of the
      servers; a server's "not found" answer still comes first. Built in
      `repo_http::classify` and `repo_http::combine` (one rule, `ranked`; choices
      below). The host suite's section `certificate_visibility`, which pinned the old
      behaviour, became `certificate_precedence`.
- **Choices (the agent's; reference in docs/spam/README.md "HTTPS repositories"):**
  - **Storage.** `repo add` copies the bytes of the CA file it was given into
    `STATE/repositories/c-<32 hex>.pem` (exclusive create with the scope's file mode
    and owner, synced, no symbolic link followed: the same rules as state files), and
    the list entry's `ca` field (`null` for every other entry, D-118) becomes
    `{"file":"c-…","sha256":"…"}`. Every use reads the copy with the state files'
    checks (single-link regular file of the scope's owner and mode, at most 4 MiB) and
    compares its SHA-256 with the list's. Why: later commands must not depend on the
    original file (answer 1), and a copy bound by its hash cannot change under the
    repository without the change being noticed. No new list format: since the merge
    of D-118's answer 175.b the list is format 2 only, every entry with `mirrors` and
    `ca`; this branch's earlier format 3 lists (never released) are refused as an
    unsupported format like any other number, and #124's old-shape format 2 list may
    name local directories only (an `https://` URL there is refused, as an `http://`
    one is).
  - **What `repo add` validates.** The `--ca` path under the rules of a trusted `--key`
    file (no symbolic link in the path; every ancestor and the file owned by root or
    the caller and not writable by group or others; a single-link regular file; at most
    4 MiB); then `TrustAnchors::from_pem`: a malformed file (base64, boundaries, a
    private key, no certificate, no usable certificate) is refused with its line; a
    certificate sloptls cannot use is skipped and shown as a warning
    `FILE:LINE: certificate skipped: REASON` (also `ca_skipped` in `--json`); finally
    the first update itself runs over TLS with those certificates. A refused add
    creates nothing.
  - **Later commands.** `repo list`, `search`, `info`, `check` and installs served from
    the cache only check the copy's presence, owner, mode and SHA-256 (no parsing, no
    connection); commands that connect parse it once per repository and command and
    share it with every connection (`Rc<TrustAnchors>`). Skipped certificates are not
    reported again (the copy is byte-identical to what was warned about at `repo add`).
  - **Damage.** A copy that is missing, changed, of another owner or mode, a symbolic
    link, or no longer parses makes the repository *damaged* like a damaged state
    (D-114): it blocks the names it may provide, nothing is fetched from it, `repo list`
    and `search` report it, `check` fails; the message names the file and the
    remedies ("replace them with spam repo set-ca NAME FILE, or remove the repository
    and add it again with --ca FILE (the same name and --root-sha256 resume its
    trusted state)"). A damaged copy never turns into "no CA".
  - **Removal.** `repo remove` keeps the trusted state as retained (D-118) and deletes
    the CA copy after the commit (checkpoint `repo-ca-removed`); a later `repo add`
    uses only the CA file it is given. A copy no list names (a kill between writing it
    and the commit of `repo add`, or between the commit of `repo remove` and the
    deletion) is removed by `spam check` as a writer and by the next successful update.
    `repo remove --forget` (D-114 answer 166.b, through the base) deletes the copy with
    every file the list no longer names; its text now says so ("its stored CA file is
    deleted: repo add of it needs --ca FILE again"), the files were already deleted.
  - **Scheme rules at the command line.** `--ca` exactly for an `https://` URL (usage
    error otherwise, also for a local directory); mirrors of the URL's scheme at `repo
    add` and `repo set-mirrors` (answer 3); archive locations are never full URLs
    (D-118 answer), so signed metadata cannot lead an `https://` repository to
    `http://` or to another host. An `https://` host (URL or mirror, at `repo add`, at
    `repo set-mirrors` and in a stored list) must be one `sloptls::ServerName::parse`
    accepts (fix round 1 of PR #130): the URL rules let through names whose last label
    is all digits but which are no dotted IPv4 address (`1.2.3.4.5`, `127.000.000.001`,
    `0x7f.0.0.1`); TLS reads them as IPv4 and refuses them, so they are refused at the
    command line with a usage error naming the host. `http://` keeps D-118's rule (such
    a host is a name for DNS). The reverse (a host TLS accepts and the URL rules refuse,
    e.g. an IPv4-mapped IPv6 address or an IPv6 address without brackets) stays refused.
  - **Installs.** All archives of `http://` repositories share one download run (as in
    D-118); each `https://` repository's archives have a run of their own with that
    repository's CA certificates, one after another; after a run with a failed archive
    no further run starts (D-118 O).
  - **Stored result codes.** `transport:ROLE:net-tls-NAME` and
    `package-transport:net-tls-NAME` with NAME one of `unknown-ca`, `host-name`,
    `expired`, `not-yet-valid`, `ca-expired`, `ca-not-yet-valid` (a certificate of the
    CA file itself), `certificate` (another refusal), `version` (no TLS 1.3),
    `truncated`, `downgrade`, `other`; a handshake timeout is `net-timeout`, a
    failing random source a local I/O error; `net-https` (an `http://` repository
    redirected to `https://`) keeps its code with new words. Messages add the
    library's words for each server (`http::tls_text`, which now tells an expired CA
    of the CA file from an expired server certificate).
  - **Warnings.** A server whose certificate was refused while a later server served
    the file is a warning: `repo add` and `repo update` print `warning: …` lines and
    give `tls_warnings` in `--json`; `install` writes them to standard error as
    `warning: REPOSITORY: …`, and with `--json` (answer 184.b) gives them in the
    document instead: `tls_warnings`, an array of strings `REPOSITORY: SERVER: REASON
    (another server was used)`, the text line without `warning: `. Name and shape are
    the agent's choice, awaiting the owners: the name `repo add` and `update` already
    use and their one string per warning, with the repository's name in front because
    one install can use several repositories. The field is present (possibly empty) on
    every successful `install --json`, absent from the other transaction commands'
    documents, and a failed install's error document has none. One warning per server
    and reason per command (fix round 1 of PR #130), however many files that server
    failed; the server is still tried again for each file (answer 6).
  - **`repo set-ca NAME FILE` (answer 178.b).** FILE is positional, as the owners
    wrote it; `--ca` with `set-ca` is a usage error that names the command. FILE is
    read exactly as `repo add --ca` reads it (the `--key` path rules, at most 4 MiB,
    refused without a usable certificate, skipped certificates warned about at this
    command and given as `ca_skipped` in `--json`). Its bytes become a new copy
    (`repo-ca-written`: scope mode and owner, synced), the list entry's `ca` names it in
    one commit (like `set-mirrors`), then the old copy is deleted (`repo-ca-removed`)
    and every CA or state file the list no longer names (an interrupted earlier run),
    as after `repo add`; a kill in between leaves at most one copy no list names,
    which `spam check`, the next successful update or the command run again removes
    (all seven checkpoints are in the host suite's fault matrix). The gaps, each the
    most conservative reading (the agent's choice, awaiting the owners): nothing but
    the CA file changes (URL, mirrors, root fingerprint, trusted state and the last
    update's time and result stay, as with `set-mirrors`); no connection is made (the
    next update is the first use of the new file, and its result is what `repo list`
    shows then); a repository that is not `https://` is refused (`invalid`, nothing
    changed); the copy is replaced even when the bytes are the same and also when the
    old copy is damaged (that is how a damaged copy is repaired); `--dry-run` is
    refused as for every repository command; `--json` gives `ok`, `changed` (always
    true), the repository's row, `ca_skipped` and `scope`; only the scope's owner may
    run it (the writer lock, as `set-mirrors`).
  - **Certificate precedence (answer 187.a).** One rule, `repo_http::ranked`, in
    both places a failure's class is chosen: `classify` (the attempts of one download
    over several servers) and `combine` (several downloads of one fetch, as 170.b asks
    the main URL and the mirrors apart). After the 404 rule (missing first), the class
    is the last attempt's, except that a network failure that is no refused
    certificate does not displace an earlier refused certificate. The agent's
    choices, awaiting the owners: "could not be reached" is read as every network
    failure that is not itself a certificate refusal (unreachable, unknown name,
    timeouts, a reset, an HTTP status other than 404/410, a broken response or
    redirect, a TLS failure that is no certificate refusal such as an alert or a cut
    handshake), because an on-path attacker can cause each of them; a wrong file, a
    file over its bound and a local failure as the last attempt still decide (D-120
    K's option (a) text); of two refused certificates the later one is stored (the
    last attempt decides among equals, as before). With 170.b the order between a main
    URL and its mirrors no longer arises for metadata: a main URL that is down
    (unreachable or refused) ends the fetch with its own reason.
  - **The job's deadline over TLS (merge of PR #129's per-job limit).** The TLS
    handshake and every TLS step end at the job's deadline like the HTTP steps: the
    transfer's wake-up time includes the job's deadline in every phase, the
    handshake's included, and the scheduler's rule (one more read of a ready socket,
    then `job-timeout` unless the file is done) applies to TLS unchanged, one call to
    `on_ready` being one read. No TLS step blocks the loop: the handshake is driven by
    readiness like the HTTP exchange; only CPU-bound work such as verifying the
    certificate chain runs inside one step. The agent's choice, awaiting the owners: a
    response that is already complete by its own length and only waits for the
    server's close_notify (at most 2 s, D-119) is finished at the job's deadline as at
    the end of that wait, not failed with `job-timeout` (answer 8: a missing
    close_notify after a complete response is no error; its bytes and SHA-256 are
    checked as always).
  - **The merge of PR #127's head `a1713a9` (2026-12-11).** What came in and what it
    means here: (1) ALPN (D-117 answer 138.a): a server that does not confirm
    `http/1.1` is refused in the handshake (`net-tls-other`, "the server did not
    agree to http/1.1 (ALPN)"); a failure of the server, so a main URL refused this
    way is down (170.b). (2) Refused servers per job (D-119 fix round 3): a server
    whose certificate was refused is not contacted again in that download job; on
    this branch the list travels in `http::Fetch::refused` (the merge's resolution
    of `Transfer::start`'s new argument, since this branch passes them as a
    `Fetch`). The skipped attempt reports the same `MirrorFailed` error as the
    refusal, so it is treated exactly like one: its class is the refusal's (187.a)
    and its warning is the same text for the same `host:port`, which the one
    warning per server and reason already merges: one warning per refused server
    (184.b and `repo add`/`update`). (3) An alert read after a reset while the
    request is sent (D-119 answer 145.b) is `net-tls-other` (`net-tls-version` for
    protocol_version), a failure of the server like the socket error it replaces:
    down for a main URL, outranked by a refused certificate (187.a). (4) PEM blocks
    over the certificate size limit (D-115, PR #123): bad padding or an incomplete
    final quartet now refuses the whole CA file at its END line, at `repo add --ca`
    and at `repo set-ca`; answer 181.a's warning covers certificates SPAM cannot
    use, not a malformed encoding.
  - **One refused server and SPAM's per-server runs** (the agent's choice, awaiting
    the owners, S below): the library remembers refused servers for one download
    job (D-119 answer 144.a: the next job tries the server again). SPAM asks some
    servers in runs of their own for one file: the pinned root at `repo add` (each
    server alone, to compare its answer with the pin) and the root file of a later
    pass (its first server alone, then the rest). A later mirror on a server
    already refused for that file in an earlier run is asked once more: one more
    handshake, no request (the certificate is refused again), the same warning
    merged. Only a repository whose URL and mirrors share a host and port can see
    it.
  - **Tests' own seam.** The test-only `spam-fault` reads `SPAM_TEST_HOSTS=FILE` (names
    from that file instead of /etc/hosts) so the host suite can use DNS names with
    certificates for them; `spam` itself never reads it.
- **Not supported:** a system trust store or default CA file, revocation, client
  certificates, proxies, connection reuse or session resumption, pinning beyond the
  CA file.
- **Open questions awaiting the owners** (the agent's choices for the answers of
  2026-12-11 and the merge of PR #127's head; the first option of each is
  implemented and pinned by tests; the
  agent's recommendation is marked; A–K were answered, 10–20 above):
  - L. `repo set-ca` and the network (178.b): (a) no connection; the next update is
    the first use of the new file (recommended: like `set-mirrors`, and the update
    checks the certificates anyway); (b) a test connection before the commit, the
    command refused if the main URL's certificate is not accepted.
  - M. `repo set-ca` and the last update's result (178.b): (a) unchanged until the
    next update (recommended: the stored result describes a real update); (b) reset
    to "not checked".
  - N. `repo set-ca` on a repository that is not `https://` (178.b): (a) refused,
    `invalid`, after the list is read (recommended); (b) a usage error.
  - O. `repo set-ca` with the same bytes as the stored copy (178.b): (a) replaced
    anyway, `changed: true` (recommended: one path, also repairs a damaged copy); (b)
    `changed: false` and nothing written when the stored copy is intact.
  - P. Name and shape of `install --json`'s field (184.b): (a) `tls_warnings`, one
    string `REPOSITORY: SERVER: REASON (another server was used)` each (recommended:
    the name `repo add` and `update` use); (b) objects `{"repository": …, "server":
    …, "reason": …}`; (c) another name, e.g. `warnings`.
  - Q. What a refused certificate outranks (187.a): (a) every network failure that is
    no certificate refusal (recommended: an on-path attacker can cause each); (b)
    only "could not be reached" in the narrow sense (connect, name lookup, timeouts).
  - R. A complete TLS response at the job's deadline while close_notify is awaited:
    (a) finished as complete (recommended: answer 8); (b) failed with `job-timeout`.
  - S. A server refused for a file and SPAM's other runs for the same file (the
    pinned root asked of each server alone; a later pass's root file): (a) asked
    again in the next run, the library's per-job memory as it is (recommended: one
    more handshake at most per configured URL, as answer 144.a for the next job, and
    no change to the library's interface); (b) the refused servers carried across
    one file's runs in `repo_http` and skipped there too.
- **Evidence:** STATUS.md and TESTING.md (`make spam-https-repo-run`,
  `run-test-spam-https`, `make spam-https-run`'s `deadline_cases`, the unit and fuzz
  additions, the mutants).
- **Consequences:** like all Slopinux crypto, the HTTPS path has had no independent
  review and is not described as secure or production-ready (AGENTS.md §8a); package
  trust is exactly that of D-091/D-114/D-118 on every transport.

## D-130 — Removing a package from a repository: `spam repo unpublish` and `spam repo clean`

- **Date:** 2026-12-11. **Status:** the owners answered questions 152–161 on
  2026-12-11 (relayed by the project member who forwards the owners' decisions,
  2026-12-11); implemented on `stage8-9d-repo-unpublish`, stacked on
  `stage8-9c-repo-publish` (PR #126, D-116). The agent's choices below are marked
  "the agent's choice, awaiting the owners". An independent review of PR #166
  (2026-12-12) led to the changes marked "review"; validation is recorded in
  STATUS.md.
- **Problem:** D-116 left the meaning of removing a package from a published
  repository undecided (its answer 4). A publisher must be able to take a broken or
  dangerous package out of a repository, clients must learn that it is gone, and
  the removal must not be undone by a later publish or a stale mirror.
- **The owners' answers (2026-12-11):**
  1. (152.c) One version can be removed, or every version of a name at once;
     removing every version needs an explicit option.
  2. (153.c) The archive file stays in the repository directory until a separate,
     explicit cleanup step deletes it.
  3. (154.a) A removed name and version may never be published again; the
     repository keeps a signed list of removed versions (a small addition to the
     metadata format).
  4. (155.b) `spam check` warns when an installed package is no longer in its
     repository.
  5. (156.a) Removing a package that other packages of the same repository depend on
     is refused unless an explicit option is given.
  6. (157.a) Keys and signing exactly as for publishing: targets, snapshot and
     timestamp keys, and the same waiting-for-signatures flow.
  7. (158.b) Clients warn during `spam update` when an installed package disappears
     from a repository.
  8. (159.a) The command is `spam repo unpublish DIR NAME[@VERSION]`.
  9. (160.a) Several packages in one run, as `spam repo publish` takes several files.
  10. (161.b) A reason text is stored with the removal and shown to clients by
      `spam info`.
- **What was built:**
  - `spam repo unpublish DIR NAME[@VERSION] … --reason TEXT [--all-versions]
    [--ignore-dependents] --root-sha256 HEX --expires targets=DATE [--expires
    snapshot=DATE --expires timestamp=DATE] --signing-key FILE …`. The release is a
    new targets file (without the removed entries, with one removal record per
    removed entry), snapshot and timestamp, made, kept pending, resumed with
    `spam repo sign`, checked and committed by exactly the code `spam repo publish`
    uses (D-116): the same checkpoints, the same reader check through the clients'
    code, the same `incomplete`/`pending`/`busy`/`clock`/`expired` codes.
  - Every publisher command that makes, signs or completes a release (review
    P2-1 a) reports what the release's targets file adds and removes against the
    current targets, read from the file itself and so whichever command made it:
    `added` (entries) and `unpublished` (removal records with their reasons), in
    `--json` and as `added …` / `removed …` lines. A holder asked to co-sign runs
    `spam repo sign DIR --root-sha256 HEX` without keys first to see it; signing
    and committing happen in the run that gives the keys, so the report of that
    run is shown after the signature, as for every other publisher command.
  - The targets document gains an optional member `removed`: an array of records
    `{name, version, architecture, sha256, reason}` copied from the removed entry
    plus the reason. The format number stays 1, following the precedent of answers
    193.b and 175.b: a document without the member has no removal records, so every
    existing file reads as before and SPAM writes the member only when there is a
    record. Readers refuse an empty array, unknown or missing record fields, a reason
    outside the description rule, records that break the architecture rule among
    themselves, and a package entry with the name and an equal-precedence version of
    a record (the record would be contradicted inside one signed document). Bounds
    (review P3-6, as the code enforces them): `removed` holds at most 16,384
    records, a bound of its own beside the 16,384 package entries; each record's
    architecture strings count against the document's shared budget of 131,072
    strings; the whole file stays within the 8 MiB targets bound. Reading is
    quadratic in the number of entries (sloplibc's first-fit allocator, D-114
    round 1 point 8): under Rosetta, parsing 1,000 / 2,000 / 4,000 records took
    1.6 / 6.5 / 23 s, against 5.0 / 17.6 / 66 s for as many package entries.
  - Older clients (review P3-8): because the format number stays 1, a SPAM build
    from before D-130 refuses the first targets file that has `removed` as
    malformed (an unknown member), so after a repository's first removal an
    un-upgraded client cannot use that repository at all and gets a "malformed"
    error rather than a format message. Nothing has been released, so no client
    in use is affected.
  - `spam repo publish` refuses (`exists`) a package whose name and version
    (precedence, build metadata aside) has a removal record, naming the reason.
    Every later release copies the records unchanged; `check_pending` refuses a
    pending targets file that drops, reorders or edits an earlier record.
  - `spam repo clean DIR --root-sha256 HEX` (answer 153.c's separate step): after
    verifying the repository as a client does, deletes `packages/SHA.slpkg` for each
    removal record whose digest no current package entry and no skipped entry
    names. It takes no keys and signs nothing; it is refused while a release is
    pending; anything at that path that is not a regular file is left alone and
    reported. Checkpoint `archive-removed` after each deletion.
  - Clients: `spam check` reports an installed package whose repository, configured
    and readable, no longer offers that name and version for this machine, with the
    removal reason when a record names it (JSON `unpublished`, also in `warnings`);
    it is a warning, `check` still passes. `spam update` reports, per repository,
    installed packages (in any profile) that the old targets offered and the new
    targets do not (JSON `disappeared`, human `warning:` lines). `spam info` of an
    installed package adds `removal` (`null` or `{repository, reason}`); of a name
    that is not installed, it lists the removal records of the chosen repository
    (`removed`), and its not-found message names removed versions and reasons of
    the repository that holds the name only (review P3-9). `spam search` lists the
    removal records whose name matches (`removed`: name, version, repository,
    reason; human `removed:` lines).
  - Selection (review P2-2; D-091 decision 7): a repository whose removal records
    name a package, on any architecture, still has the name when it offers no
    usable version of it, so a later repository's package of that name is not
    chosen. `install` (also for a dependency) and `info` stop with not-found naming
    the repository and every removed version with its reason; `search` shows the
    records.
- **check_pending and removals (D-116's rule that a pending targets file keeps every
  current entry unchanged):** a pending targets file may now drop current entries
  only when it appends exactly one removal record per dropped entry, with the same
  name, version, architecture and digest, keeps the remaining entries in their order
  and adds no new entry in the same release. The rule is tied to the signed records
  in the new document itself, so `pending/plan.json` (`PLAN_FORMAT` 1) is unchanged.
  A pending file that drops an entry without its record, or both adds and drops, is
  refused. Correction (review P2-1): this is *not* "checked exactly as before" for
  every plan. `plan.json` records the repository, the base, the root version and
  the roles, not the command, and `publish`, `unpublish` and a targets renewal all
  plan `closure([targets])`, so a holder of one targets key can replace a pending
  targets renewal's file with a removal (or, as before D-130, with an addition)
  signed by their key, and the plans stay byte-identical. What the existing data
  does tell apart (review P2-1 b, the agent's choice, awaiting the owners): a plan
  that lists root is made only by `rotate-key`, a renewal that includes root, or
  `create` (publish and unpublish refuse `--expires root`), and those keep the
  targets content, so a pending targets file in such a plan must have exactly the
  current entries and removal records (none for `create`); anything else is
  refused (`repository`). For targets-only plans only the report above protects
  the co-signer. Before D-130, `repo sign` did not list entries one holder added to
  a pending renewal either (a defect of the base branch, now reported too).
- **The agent's choices, awaiting the owners:**
  1. Option spellings `--all-versions` (answer 152.c's explicit option) and
     `--ignore-dependents` (answer 156.a's). A bare `NAME` without
     `--all-versions` is a usage error; `--all-versions` with only `NAME@VERSION`
     operands is too.
  2. `--reason TEXT` is required, one per run, applies to every operand, and has no
     control characters; on the command line it is 1–4,095 bytes, the bound on
     every argument (review P3-5; the metadata format accepts 4,096). Alternatives:
     an optional reason, or one reason per operand.
  3. A record holds name, version, architecture, digest and reason; no date (the
     targets version and issue date already date it). It lives in the targets
     document, not in a new role or file.
  4. `NAME@VERSION` is an exact version compared by precedence and removes every
     entry of that version on every architecture; no constraints, no per-architecture
     removal.
  5. The dependents rule (156.a): a remaining entry depends on the removal when one
     of its runtime, build or optional requirements is satisfied by a removed entry,
     by name and version or by a capability it provides, even if a remaining version
     would satisfy it too (the reading that refuses more); a requirement that does
     not parse counts by name. A removed entry whose other relation lists do not
     parse is still judged by what it provides, and by its capability names if its
     provides do not parse either (review P3-4). The alternative is to refuse only
     when no remaining entry satisfies the requirement.
  6. Whether `--ignore-dependents` was given is not stored in the pending release, so
     `spam repo sign` resuming a pending removal does not re-check dependents.
  7. A release never adds and removes packages at once.
  8. Removed archives are deleted only by `spam repo clean`, only for signed removal
     records, never while a release is pending, without keys.
  9. Publishing a removed version fails with the existing code `exists`.
  10. The `check` warning covers only configured repositories that load; an
      unavailable repository is skipped silently, as `check` does not use the
      network. `check` still exits 0.
  11. The `update` warning appears in the update in which the package disappears,
      not on every later update (`check` keeps reporting it).
  12. When the repository that holds a name still offers other versions, a removed
      version is simply absent from `search` results and `install NAME@VERSION`
      says not-found without the reason (`info` gives it); when it removed every
      version, `install` and `info` give the reasons (choice 13).
  13. (Review P2-2, open question 1 below.) A repository whose removal records name
      a package keeps the name for selection: a later repository's package of that
      name is never chosen. Any record of the name counts, on any architecture (the
      reading that refuses more; the alternative counts only records for this
      machine's architecture). `install` then stops with not-found and the reasons,
      also when an earlier version is installed (`install` is refused, the
      installed package stays), and also when the name is a dependency.
  14. (Review P2-1 b.) A pending release whose plan lists root must keep the targets
      entries and removal records unchanged.
  15. (Review P3-9.) `info`'s not-found message gives only the removal reasons of the
      repository that holds the name; other repositories' records of that name are
      not shown there (`search` lists every repository's records, each with its
      repository).
- **Open design questions (not decided):**
  1. When every version of a name is removed from the first repository that had it,
     does that repository still "have the name" for D-091 decision 7, or does a
     later repository's package of that name become eligible? Built since review
     P2-2: the conservative reading, choice 13 (it keeps the name). The owners may
     keep it, limit it to records for this machine's architecture, or let a later
     repository supply the name with a warning naming the removal.
  2. Should clients refuse a targets update whose removal list shrinks or changes
     against the trusted one (a change to client verification; today a client checks
     each targets document on its own, and the publisher refuses to do so)?
  3. Should a repository that is unavailable during `check` or `install` block names
     it has removed? Nothing built: today an unavailable repository blocks only the
     names its last trusted targets listed as package or skipped entries (D-091), so
     a name it had only removed falls through to a later repository (pinned by a
     `spam-unit` case).
  4. (Review P2-1 b.) Should a pending targets-only release say which command made
     it, so that `repo sign` can refuse a renewal whose targets file changes
     entries? Options: (a) leave it to the report (built); (b) an optional
     `command` member in `pending/plan.json` (`publish`, `unpublish`, `renew`),
     format number unchanged as in answers 193.b and 175.b, checked against the
     targets file; it stops only a swap of the targets file, since the plan is not
     signed and the holder who writes the pending release writes the plan too;
     (c) put the release's purpose into the signed targets document itself (a
     metadata format change), so that every signer signs it.
