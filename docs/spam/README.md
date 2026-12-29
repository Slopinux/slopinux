# SPAM — Slop PAckage Manager

SPAM is the Slopinux package manager: the `spam` command, `.slpkg` packages and their
repositories. It replaces the earlier working name `sloppkg`. Stage 8 implements the
whole specification below (D-064); it is the first Rust component (D-065).

This file has two parts:

1. **Implementation notes** — how Slopinux implements the specification, what is
   fixed by decisions, and the Stage 8 work items. Written and kept up to date by agents.
2. **Specification** — the owners' text, unchanged. Only Markdown headings, code blocks
   and list markers were added when it was copied into the repository on 2026-12-05.

Where the two disagree, the specification states the goal and the notes record a
decision that the owners accepted. Change the specification only on the owners' word.

## Implementation notes

**State:** work items #1–#8 are implemented: Rust/crypto foundations, parsers,
signed `.slpkg` packages, the local CLI with atomic generations, dependency
resolution/graph queries/autoremove (D-089), several installed versions with
automatic aliases, `use`/`current`/`versions` and pinning (D-090), and user and
system scopes with named profiles and `~/.local/bin`/`PATH` integration (D-093).
#9 adds signed repository metadata (part 1, D-091) and the consumer commands
(part 2, D-114): `repo add|list|remove|update`, `update`, `search`, `info` and
`install NAME` from signed repositories in local directories, with a package cache.
#9 part 3 (D-116) adds the publisher commands `repo create|publish|sign|rotate-key` and
`spam key generate`; part 4 (D-130) adds `repo unpublish` and `repo clean`. #10 adds
the HTTP/1.1 download library (part 1, D-092) and HTTP repositories in the
commands with mirrors and download progress (part 2, D-118). #13 adds HTTPS to the
download library (part 5, D-119) and `https://` repositories (part 6, D-120). Item
#11 part 1 adds the isolated build sandbox as a library (D-112); part 2 adds the
source-archive reader and the patch applier, also as libraries (D-129); part 3 adds
recipes, `spam build` and `spam package` (D-133); part 4 resolves a recipe's build
dependencies from the scope's repositories into the store and shows them read-only
in the sandbox (D-139). Item #12 part 1 adds `history`/`transaction list`,
`rollback` and `clean` (D-131); #12 part 2 (D-134) adds `spam outdated`, `spam
upgrade [NAME]` and optional dependencies shown as recommendations; #12 part 3
(D-135) adds `spam lock`, `spam unlock`, `spam export FILE` and `spam import FILE`;
#12 part 4 (D-132) adds the configuration files and `spam config` with the
per-attempt download limits as the only settings; #12 part 5 adds `spam doctor` and
`spam env shell` (D-136); #12 part 6 adds `spam completion` with a slopsh completion
hook and supported metapackages (D-137); #12 part 7 adds `spam cache clean`
(D-138). `spam build NAME`, `spam install --build NAME` and `install NAME
--binary` use signed repository targets (D-139 proposal).
HTTPS recipe sources use `build --ca FILE` (D-133); named groups are postponed (D-137). The
rest remains. See
STATUS.md for validation evidence;
the merge of `main` (2026-12-06) brings `run-tests` to 22 QEMU suites, and CI
verifies the merged tree.

### Fixed by decisions

- **Language and runtime (D-065):** Rust, `#![no_std]`, `panic = "abort"`, only the
  toolchain's `core` and `alloc`, no crates. `spam` calls the C sloplibc (syscalls,
  `malloc`, files, sockets) and C slopcrypto (hashes, signatures) through hand-written
  `extern "C"` declarations. It is a static binary that passes the ELF audit like
  every other one. A static binary needs nothing from the host's libraries, so `spam`
  can also run on other Linux distributions (specification §1).
- **Crypto (D-066):** SHA-256 (exists), SHA-512 and Ed25519 are added to C slopcrypto
  and tested against FIPS 180-4 and RFC 8032 vectors. SPAM has no crypto of its own.
- **Formats (D-064):** `package.toml` and every other file people write use a
  documented TOML subset; generated metadata (`files.json`, `repository.json`,
  `packages.json`) and `--json` output use JSON (RFC 8259). Both parsers are written
  in Rust for SPAM, treat their input as hostile and are fuzzed.
- **Compression (D-064):** gzip (RFC 1952) over DEFLATE (RFC 1951), implemented in
  Rust for SPAM, both directions. The `.slpkg` format records its compression so later
  formats can add others.
- **Trust (D-064):** a package or repository is trusted because of Ed25519
  signatures over SHA-256 checksums, never because of the transport. Repositories
  work over a local directory first, then plain HTTP, and HTTPS comes last in
  Stage 8. HTTPS adds privacy and availability protection, not authenticity.
- **Networking:** downloads use the resolver and TCP connect already merged into
  sloplibc (D-074). The HTTP client is part of SPAM, in Rust; it must enforce its own
  read/write time limits.
- **Privileges:** `spam` is never setuid. As an ordinary user it works only in that
  user's scope; `--system` needs root and fails with a clear message otherwise, and
  `spam` never escalates privileges itself (specification §15). Slopinux has no
  `sudo`; the specification's `sudo spam …` examples mean "run as root".
- **Build scripts** run without root, in a separate mount, user and network namespace
  with only the declared inputs visible (specification §7, §18).

### Stage 8 work items

ROADMAP.md lists the same items with the stage's acceptance criteria. Each item is
one or more PRs; the order is the planned order.

| # | Item | Specification |
|---|---|---|
| 1 | Rust in the build: `rustc` without Cargo, the ELF audit's Rust rules, Clippy in `make analyze`, Rust in `repro-check`, FFI declarations for sloplibc, the panic handler and the allocator over sloplibc `malloc`; a Rust test program runs in QEMU | — |
| 2 | slopcrypto: SHA-512 and Ed25519 | §12 |
| 3 | SPAM foundations: TOML subset, JSON, semantic versions and constraints, each with fuzz tests | §5, §6, §7 |
| 4 | `.slpkg` format version 1 (documented here): reader, writer, gzip, safe extraction | §6, §12, §13 |
| 5 | Phase 1 — core: CLI, local install and remove, package database, installation reasons, `owns`, `files`, `verify`, `check` | §3, §13, §15 |
| 6 | Phase 2 — dependencies: resolver, constraints, virtual packages, conflicts and cycles, `deps`, `rdeps`, `graph`, `autoremove` | §3, §9 |
| 7 | Phase 3 — versions: versioned store, aliases, `use`, `current`, `versions`, `pin`, `unpin` | §5 |
| 8 | Phase 4 — scopes and profiles: user and system scope, independent profiles and databases | §4.1, §4.2 |
| 9 | Phase 5a — repositories on a local directory: repository format, signed metadata with root, targets, snapshot and timestamp roles, key rotation, expiry, rollback protection | §11, §12 |
| 10 | Phase 5b — HTTP repositories: HTTP/1.1 client, mirrors, download resume, parallel downloads, progress | §11, §14 |
| 11 | Phase 6 — build system: recipes, source download and checksums, patches, isolated builds, build cache, binary package generation, cross-compilation | §7, §8 |
| 12 | Phase 7 — advanced: transactions, history and rollback, lockfiles, project environments, export and import, `doctor`, `outdated`, `clean`, groups and metapackages, completion | §4.3, §10, §14 |
| 13 | HTTPS: an original TLS 1.3 client with certificate validation | §12 |
| 14 | An original Slopinux compiler, so packages can be built from source on Slopinux itself | §8 |

Database writes are atomic from item 5 on (write a new file, `fsync`, `rename`):
item 12 adds history and rollback; it does not make an unsafe database safe later.

Items 13 and 14 are the last of the stage. The compiler is original Slopinux code
(D-064), so the dependency rule (AGENTS.md §3) stays as it is; its scope (language
subset, assembler, linker) was agreed with the owner on 2026-12-06 (D-095, [slopcc's README](https://github.com/Slopinux/slopcc/blob/main/docs/slopcc/README.md)).


### Local CLI and atomic database (Stage 8 #5, D-097)

Implemented on `codex/spam-core`, stacked on package-format PR #98 while that PR
is unmerged. Full host validation, reproducibility and all 20 QEMU suites passed
before `main` was merged in (22 suites since; CI verifies them). Current
evidence belongs in STATUS.md. The core command is `build/bin/spam`, freestanding and audited.

Examples (use a key obtained through a trusted channel):

```sh
spam install ./example.slpkg --key ./publisher.pub
spam list --json
spam info example
spam files example
spam owns bin/example
spam verify example
spam check
spam mark-dependency example
spam mark-explicit example
spam protect example
spam unprotect example
spam remove example --dry-run
spam remove example
```

Local install requires `--key FILE`: raw 32-byte Ed25519 public key or 64 lowercase
hex digits, optionally followed by LF. The key must be a single-link regular file,
owned by root or the caller, without group/other write permission. Its directory
chain must also be protected against other users and is walked without following
symlinks (root-owned sticky ancestors are allowed). Parent components in key paths
are refused; `./key.pub` works. No key is implicitly trusted or downloaded, and
no signing secret is generated/stored by the installer. Packages from repositories
are trusted through signed repository metadata instead (D-091, D-114: "Repository
commands and install by name" below).

The default state is `$HOME/.local/share/spam`; `--root /absolute/private/state`
selects another independent state directory. Normal commands support `--user`,
`--system`, `--profile NAME`, `--json`, `--verbose`, and `--yes` (commands are
noninteractive); scopes and profiles are described in "Scopes and profiles" below.
`--dry-run` previews mutations without creating state or publishing a generation.
State paths must be absolute UTF-8 without `.`/`..` components. In user scope,
the state root and managed directories must belong to the caller, have mode
0700 exactly and have no extended access ACL. If a parent default ACL gives
a new generation an extended access ACL, SPAM refuses the change before
switching `current`. The previous generation remains readable.
On first use, SPAM removes a newly created empty private state directory
if it inherits an extended access ACL. It also checks for an extended
default ACL before creating `.lock`. Remove the offending default ACL
from the parent directory or state root and retry.
Ancestors must belong to root or the caller and not allow group/other writes,
except root-owned sticky directories. The owner is responsible for same-uid
concurrent changes. `HOME` is required unless an explicit root is supplied.

The layout of #5–#7 had `current` and `generations/` directly in `STATE`. Since #8
(D-093) they belong to a profile, and that older layout is refused (see "Scopes and
profiles"); `STATE/current/...` below and in the #6/#7 sections means
`STATE/profiles/NAME/current/...`:

```text
STATE/
├── .lock
├── store/<archive SHA-256>/          shared by the scope's profiles
│   ├── package.slpkg
│   └── root/                     extracted package contents
└── profiles/NAME/
    ├── current -> generations/g-<32 hex digits>
    └── generations/g-<32 hex digits>/
        ├── database.json
        ├── previous.json         the state it replaced (#12, D-131)
        ├── tree/                 merged directories and file/symlink entries
        └── aliases/              (#7)
```

Run installed programs through `~/.local/bin/PROGRAM` (user scope, default
profile), the login `PATH` (system scope), or
`STATE/profiles/NAME/current/tree/bin/PROGRAM`. Install/remove print the active
tree root.
Regular active file links refer to the matching package-store path. Directories
can be shared only when their permissions agree; other file conflicts are refused.
Package symlinks keep their original relative targets, and the complete merged
link graph is checked before activation. Since #7 (D-090) installing another
version of a package adds it beside the installed ones; only the default version
of each name is merged into `tree/`, and every version is reachable through
`STATE/current/aliases/` (see "Versions and aliases" below).

New database generations normally contain format 4 JSON (D-114; format 3 of
D-090 is still read). When a removal or upgrade needs strict name matching to
reconstruct its provider choices, format 5 adds `strict`, a sorted unique list
of affected requirements including version constraints (D-197). Publication,
queries and audits use this generation's rules without reading live repositories.
Both formats contain the generation ID, package
records sorted by name and Version order (`name`, `version`, `archive`, accepted
public `key`, `reason`, `protected`, `with_optional`, `files`, and since format 4
`repository`: the configured repository it came from, or `null` for a local
archive), complete manifests
and one `selections` entry per installed name. File records have `path`, `kind`, decimal `mode`,
`size`, lowercase `sha256` and `target`. Base reason is `explicit` or `dependency`;
protection is independent and survives mark/replacement operations. Explicitly
installing an already installed dependency promotes it to explicit. Protection
prevents automatic removal; explicit `remove` is permitted when the remaining
dependency graph stays valid. Formats 1 and 2 (development builds of #5/#6) are no
longer read: they give the explicit error `unsupported database format` and are
never rewritten (D-090 supersedes D-089 here). Dependency edges are reconstructed
from retained signed archives, not copied from unauthenticated cached metadata.
Build metadata is retained. Bounds: 8 MiB database, 256 installed versions and
4,096 manifest entries across them, plus the archive bounds below.

Under a nonblocking lock, prepare and sync store objects, the complete new database
and the active tree. `current.next` is synced and atomically renamed over `current`;
that pointer rename is the commit point. Sync its parent after renaming. Queries
read a complete old or new database/tree; writers do not edit the active generation.
A failure after the rename has an explicit `commit-uncertain` result: inspect
`spam check` before retrying. Retry validates the actual pointer, removes a checked
stale pending pointer under the lock and can adopt a fully prepared store object.
Incomplete staging directories and historical data are retained and never activated.
History, rollback and the removal of old generations are #12 part 1 (D-131, "History,
rollback and clean" below).

`verify NAME` checks the original archive signature, database manifest, stored
bytes/types/modes/links and that package's active paths. `check` additionally
validates the complete active tree, including missing and unmanaged entries,
and the complete runtime/selected-optional dependency graph. It also audits every
store object under `STATE/store/<sha>/`, including objects no profile uses (the
store is shared by all profiles of the scope, so `--profile NAME` does not narrow
this audit): the archive name must equal its directory SHA-256, and its structure,
checksums and extracted `root/` must be intact. For the checked profile's records
the signature and manifest are verified against the database too; for objects no
checked record names, no publisher key is recorded, so the archive is checked
without one (its signature was checked when staged). A damaged object is reported
with its digest and path. Reusing a damaged object fails with its digest, package
name/version and recovery: remove `STATE/store/<sha>/` so the next install fetches
it again. `spam check` without an active profile (after all profiles are removed
or with only build-dependency objects) still audits the store. Retained
`stage-<32 hex>` directories of interrupted operations are ignored; another entry
in `store/` is unmanaged. The directory walk is bounded to 32,768 entries and
stops at the first damaged object in name order, like the rest of `check`.
Every mutation first requires a clean state; modified/unmanaged user files cause
refusal, never automatic deletion, overwriting or hiding. Remove deactivates files
without deleting old store data/generations. By owner decision, user-profile regular
files must be owner-readable and directories owner-readable/searchable, so later
checks do not need to change permissions or gain privilege. Other archive modes
remain valid at the format layer but are refused for initial user-profile install.

`owns` accepts a relative package path or an absolute path beneath the selected
active tree; it reports every owner of a shared directory. `files` returns active
absolute paths. `list --explicit` and `list --dependencies` filter base reasons.
JSON output uses deterministic JSON; mutation results include `ok`, `changed`,
`dry_run`, `would_change`, `generation`, `path`, and the complete change `plan`.
Human output prints that plan before staging/publication; JSON dry runs expose
the same plan without mutation, and JSON mutation results include it. Errors go to stderr (JSON when
requested, with `error.code` and `error.message`). Exit status is 0 for success,
1 for operational/verification failures (including commit uncertainty), 2 for usage
errors/unavailable commands or options. Input filenames/arguments must be UTF-8;
archives, keys and state files are bounded and nonblocking, so a FIFO cannot hang.

Testing: `make spam-core-run` exercises the real CLI in its private directory under
`build/test/`; `make run-test-spam-core` boots a separate integration image and runs
the CLI as uid/gid 1000. Test-only fixture/signing keys and the fault CLI are never
trusted or selected by production. Host test helpers must be run through their
runners; never use the default user root when testing installation on the host.

Current continuation notes and PR/CI status are in [docs/spam/HANDOFF.md](HANDOFF.md).

### Dependencies and graph commands (Stage 8 #6, D-089)

The owner approved explicit local candidates before repositories exist:

```sh
spam install ./app.slpkg --with ./library.slpkg --with ./leaf.slpkg --key ./publisher.pub --dry-run
spam install ./app.slpkg --with ./library.slpkg --with ./leaf.slpkg --key ./publisher.pub
spam install ./app.slpkg --with ./extra.slpkg --with-optional --key ./publisher.pub
spam deps app --json
spam rdeps leaf --json
spam graph app
spam autoremove --dry-run
spam autoremove
```

Every supplied archive, including unused candidates, is signature-checked with
that invocation's explicitly trusted key. Already installed packages retain their
accepted keys and supply candidates from their signed stored archives. No directory
scan, network fetch, implicit repository or trust-key discovery occurs. Supplied
archives total at most 128 MiB; existing per-archive limits still apply.

Dependency strings are `name` (equivalent to `name@*`) or `name@CONSTRAINT` using
VersionReq's existing semantics, including pre-release exclusions. Runtime arrays
are recursive requirements. Optional arrays become requirements only for records
selected with `--with-optional`; this option enables optional dependencies for the
explicit archive and newly selected local candidates. Existing optional selection
is preserved on replacement/reinstall. Build requirements are parsed/validated but
never installed as runtime dependencies; `spam build` resolves them from the configured
repositories and shows them read-only at `/deps/NAME` (D-139, "Build dependencies from
repositories").
Optional arrays do not change automatically just because a matching package exists.

Optional `[package] provides = ['capability@VERSION']` lists capabilities with
concrete versions independent of the package version; bare/unversioned or duplicate
capability names are refused. Optional `conflicts = ['name@CONSTRAINT']` uses the
same dependency syntax and matches both package identities and capabilities.
Conflicts apply between distinct installed packages, in either direction. A
package may describe its own capability without conflicting with itself.

The requested archive is fixed. Every installed version stays installed (#7,
D-090): a requirement is satisfied by any installed matching version, and a
missing one adds another version rather than replacing an installed one.
Prefer installed candidates, then supplied candidates by descending existing
Version order, package name and archive digest. No match, incompatible constraints, conflicts,
cycles, package/file limits or exhausted search budgets refuse publication. All
selected store objects are prepared before one generation switch. Replacements
preserve explicit/dependency reason, protection and optional selection; only the
explicit request promotes a dependency. New automatic packages get dependency reason.
File ownership and merged-link checks remain mandatory before staging.

The graph has one edge per runtime/selected-optional requirement, naming its actual
provider. Real package names are preferred to virtual providers, then providers
are sorted by name; bounded provider backtracking avoids cycles when an alternative
exists. Runtime cycles, including self-dependencies, are refused. Graph reconstruction
uses the selected root's complete active package set and never borrows packages or
reasons from another state directory/profile. Bounds are 512 catalogue entries,
4,096 aggregate dependency/build/optional/provides/conflict entries, 256 active
packages, and 100,000 search/provider attempts per solve or reconstruction.

`deps NAME` and `rdeps NAME` return the transitive dependency/reverse-dependency
records, excluding NAME, as `name@version` (since #7) in database order. Human
output lists one per line; JSON is an array. `graph NAME` prints Graphviz DOT
edges for NAME's dependency closure; JSON contains `profile`, `root`, `nodes`, and
`edges` (`from`, `to`, `requirement`), all nodes as `name@version`. A bare NAME is
the default version; `NAME@SPEC` selects another installed version.

Remove refuses to leave any remaining dependency unsatisfied. It may switch a
virtual dependency to another already active provider. It does not recursively
remove unrelated packages. `autoremove` computes reachability from every explicit
or protected package in the selected profile, retaining their full dependency
closures and removing only unreachable dependency records together. It deactivates
files without deleting retained store objects or old generations; `spam clean`
(#12 part 1, D-131) removes old generations, never store objects.

### Versions and aliases (Stage 8 #7, D-090)

The owner's answers of 2026-12-06 are recorded in D-090. Examples:

```sh
spam install ./xyz-1.2.3.slpkg --key ./publisher.pub
spam install ./xyz-2.0.0.slpkg --key ./publisher.pub   # added beside 1.2.3; now the default
spam list xyz                                          # versions with default/pin markers
spam versions xyz --json                               # versions plus the alias table
spam current xyz                                       # xyz@2.0.0
spam use xyz@1.2                                       # default := newest in 1.2.x
spam pin xyz@1.2.3                                     # select and hold
spam unpin xyz
spam install xyz@1 --with ./xyz-1.1.0.slpkg --key ./publisher.pub
spam remove xyz@2.0.0
STATE/current/aliases/xyz@2/bin/xyz                    # run a non-default version
```

**Layout** (D-090 decision 2 as amended by the owner on 2026-12-06 after the
PR #106 review). Each generation holds `database.json`, `tree/` and `aliases/`
(mode 0700). Every installed version has an exact entry `aliases/NAME@VERSION/`,
a directory tree (mode 0700) built like `tree/`: real directories with their
package modes, every regular file a link to `STATE/store/<archive SHA-256>/root/PATH`,
package symlinks with their relative targets. It holds that version's files plus
the files of its dependency closure: every package reached through the
dependency graph's edges from that version, each edge resolved to the version the
graph uses (the newest installed match; real names before virtual providers).
So `aliases/launch@1.0.0/bin/launch -> ../lib/engine` reaches the `lib/engine`
of the `engine` version that launch 1.0.0 depends on, default or not. `NAME`,
`NAME@MAJOR` and `NAME@MAJOR.MINOR` are symlinks to such an exact entry
(relative link text). No package file is copied: aliases only reference the
immutable store objects of D-097. Only the default version of each name is
merged into `tree/`; other versions are reached through aliases. The closure is
computed from the signed archives' metadata and each record's `with_optional`,
as for `deps`; it is not stored, and the database format stays 3.

Every alias tree gets the active tree's validation, from the same code
(`database::merge`): two members providing one path (except a directory with
equal modes), a file above another member's path, or an unsafe merged link graph
(escape, loop, file used as a directory). In addition every link in an alias
tree must resolve to an entry of that tree. Any operation whose new generation
would contain a failing alias tree (`install`, `use`, `pin`, `remove`,
`autoremove`, marks) is refused before anything is staged, with error code
`conflict`, exit 1, a message naming `aliases/NAME@VERSION/PATH` and the packages
involved, and no change on disk. This refuses, for example, an application whose
two dependencies need different versions of a third package with the same paths,
and a package whose symlink resolves to nothing inside its own closure; the owner
confirmed both (D-090 amendment). Alias trees are built and synced
inside the new generation (checkpoint `alias-tree-written` once per exact alias,
then `aliases-written`) before the single `current` rename. `check` and the audit
before every mutation first recompute the expected alias trees and their link
graphs (a link that would not resolve fails `check` even when the files on disk
match), then compare every alias tree exactly like `tree/`: every entry present,
right type, link text, mode and owner, nothing extra, at every depth.
`verify NAME@SPEC` checks that version's own alias tree completely, its own paths
in every other alias tree containing it, and the partial aliases naming it.

**Alias rules** (pure, `versions.rs`): `NAME` is the default version. `NAME@M`
and `NAME@M.m` exist for SemVer versions and point at the newest installed member
of that series, a pre-release only when the series has no release. Generic
(non-SemVer) versions have only their exact entry. Build metadata does not make
a pre-release; versions of equal precedence order by their text (D-067). An
installed exact version whose text equals a series key wins over the series.
`NAME@VERSION` must fit one 255-byte path component; a longer identity is
refused explicitly.

**Default policy** (pure, `versions::reselect`): the first installed version of
a name is its default. A version the user explicitly installs becomes the default
unless the name is pinned; installing versions as dependencies never moves an
existing default. Removing the default (by `remove`, or by `autoremove` when the
default is an unreachable dependency) makes the newest remaining version the
default, a release preferred, and the plan says so.

**Commands.** Every command that takes NAME also takes `NAME@SPEC`, where SPEC is
an exact version or a series (`1`, `1.2`) resolved by the alias rules; a bare
NAME means the default version. `remove` is the exception: it refuses a bare NAME
with several versions installed, and a series matching more than one installed
version (`remove xyz@1` with 1.1.0 and 1.2.3), with error code `ambiguous`, exit
1, the matching versions in the message and no change (also under `--dry-run`).
A series matching one installed version, or an exact version, removes that
version; an installed exact version whose text equals the series key (generic `1`)
is an exact match.

- `install FILE.slpkg` adds that version (a different archive of an installed
  name@version replaces that one record). `install NAME[@SPEC]` picks the newest
  match among installed versions and `--with` archives; bare NAME picks the newest
  version, a release preferred. An install argument containing `/` or ending in
  `.slpkg` is an archive; `--key` is required exactly when an archive is supplied.
  Since #9 part 2 (D-114) `install NAME[@SPEC]` without `--with` chooses among the
  installed versions and the scope's repositories ("Repository commands and
  install by name" below); with `--with` no repository is consulted.
- `list [NAME]` and `versions NAME` (adds `aliases`: `alias`, `version`, `path`);
  `current NAME` prints `NAME@VERSION` (` (pinned)` when held); JSON has `name`,
  `version`, `pinned`, `path`.
- `use NAME@SPEC` switches the default in a new generation; `pin NAME[@SPEC]`
  selects and holds (bare: the current default); `unpin NAME` clears the hold.
  `use` and `pin` validate the new merged tree, so a file conflict or an unsafe
  merged link graph refuses the switch with no change. While pinned, installs
  keep the default, `use`/`pin` of another version give error code `pinned`,
  `remove` of the pinned version is refused with error code `pinned` and no
  change, also when it is the only installed version of its name (by bare NAME
  or by `NAME@SPEC`), and `autoremove` keeps it (pinned records are roots). Run
  `spam unpin NAME` first.
- `files NAME@SPEC` of a non-default version lists its paths under
  `current/aliases/NAME@VERSION/`; `info` adds `default` and `pinned`; `owns`
  reports owners in the active tree (default versions). Shown paths use the
  normalised state path (`--root /a//b/` is shown as `/a/b`), the same text the
  alias links on disk contain.
- `remove`, `use`, `pin`, `unpin`, `mark-*`, `protect` and `unprotect` act on
  installed records: on a missing or never-activated state directory they fail
  `not-found` without creating anything (`autoremove` reports no change).
- Plans list record changes by name@version (`install`/`replace` with a
  `default` flag, `remove`) and selection changes of names that stay installed:
  `{"action":"default","from":…,"to":…}`, `pin` and `unpin`.

**Dependencies.** A requirement is satisfied by any installed matching version,
except for the claimed-name rule below. Graph reconstruction picks, among versions of one name, the newest that matches
(real names before virtual providers, independent of the default), so autoremove
drops an older dependency version once a newer one serves the same requirement.
A package may conflict with other versions of its own name (`conflicts =
['xyz@<2.0.0']`); such versions are never selected together.

**Removal and the claimed-name rule (D-114, D-197).** Explicit `remove` (also
`--dry-run`) checks the entire remaining dependency graph. Only requirements
that the removed version could satisfy (its name or a `provides` entry, at a
matching version) use the strict rule: if a configured repository lists the
name as a package for this platform, only a real package of that name counts.
Other requirements retain their previous rules, including ordinary matching
for local `--with` installs whose name was claimed after installation. If the
strict rule changes how the solver avoids a cycle, the generation records it
so the published aliases, `graph` and `check` agree even after a repo update.

`remove` and `upgrade` use the scope's current or last trusted targets for
this check. A repository with unknown names conservatively claims all affected
names. With no affected requirements `remove` skips repository metadata;
otherwise a damaged repository list stops it with `invalid` before any change.

**Limits.** 256 installed versions in total, 4,096 manifest entries across them.
Alias trees: at most 4,096 entries below one exact alias (implied by the manifest
bound) and 65,536 filesystem entries in one generation's `aliases/` (exact
directories, everything below them and the partial links), both checked before
any link validation and before staging; exceeding them gives error code
`invalid` with the messages `an alias tree exceeds 4,096 entries` and `alias
trees exceed 65,536 entries in one generation`. The measurement behind the
generation bound is in D-090. Every retained generation keeps its alias trees
(old generations are kept until `spam clean` removes them, D-131).
Generic versions have no series aliases. `versions` lists installed versions
only; `info NAME` of a name that is not installed lists a repository's versions
(D-114). Since #8 every path above is per profile
(`STATE/profiles/NAME/current/aliases/`, D-093) and the limits apply per profile.

### Scopes and profiles (Stage 8 #8, D-093)

The owner's answers of 2026-12-06 are recorded in D-093. Examples:

```sh
spam install ./tool.slpkg --key ./publisher.pub         # ordinary user: user scope
~/.local/bin/tool                                        # linked by spam
spam install --system ./tool.slpkg --key ./publisher.pub # as root (root's default)
spam profile create work
spam install ./tool-1.slpkg --key ./publisher.pub --profile work
spam list --profile work
spam profile list
spam profile remove work --yes
```

**Scopes.** An ordinary user without a flag uses the **user scope**,
`$HOME/.local/share/spam` (private: 0700 directories, 0600 files, owned by the
user, D-097/D-088 rules). Root without a flag uses the **system scope**,
`/var/lib/spam` (root-owned, directories exactly 0755, files 0644, `.lock` 0600;
missing ancestors are created 0755 and every component of `/var/lib/spam` must be
searchable by everyone; an explicit `--root` is exempt). `--user` and `--system` select explicitly; both together are a usage
error (exit 2). An ordinary user may run read-only queries against the system
scope (answer I, below); every change to it (`install`, `remove`, reason, version
and `profile create|remove` commands, also with `--dry-run`) is error
`permission` (exit 1). `--user` as root is root's own user scope under root's
`HOME` (answer J), with every user-scope rule (a `HOME` of `/` is refused).
`spam` never escalates and is never setuid: before it looks at any argument or
environment variable it refuses to run, exit 1, when the real and effective user
or group ids differ. Scopes are independent: a requirement is satisfied only
inside the selected profile, never by another scope or profile, and nothing
modifies another profile. Profile names are case-sensitive (`Default` and
`default` are different profiles; answer e).
`--root DIR` selects an independent state directory with the same layout under
the selected scope's permission rules; it never links into `~/.local/bin`, also
when DIR happens to be the default user state (answers M and f). It is meant for
tests and alternative states; using it on the default user state leaves that
state's links unchanged until the next ordinary mutation or `check`.

**Read-only system queries (answer I).** `list`, `info`, `files`, `owns`,
`versions`, `current`, `deps`, `rdeps`, `graph`, `verify`, `check` and `profile
list` with `--system` work for an ordinary user. Such a query never writes or
creates anything and does not take the scope lock (`.lock` is root's, 0600): it
reads the profile's `current` pointer once and answers from that generation,
whose files are never changed after publication (generations are only added;
`spam clean`, D-131, removes only states older than the current one and the 3
before it). So a query while root mutates gives the
state before or after root's commit, never a mixture, and is never `busy`. State
must still be root-owned with the system modes. `check` by an ordinary user
audits that generation and every store object (including objects no profile
uses) but repairs nothing: its JSON has `"read_only": true` and
`"pending_pointer"` (true when root's operation is running or was interrupted);
the human output says that nothing was repaired. Root's own queries keep taking
the lock (`busy` while another root command runs).

**Layout** (both scopes):

```text
STATE/
├── .lock                            one lock for the whole scope
├── store/<archive SHA-256>/         shared by all profiles of the scope
└── profiles/
    ├── default/                     always exists (created on first install)
    │   ├── current -> generations/g-HEX
    │   ├── generations/g-HEX/{database.json,previous.json,tree/,aliases/}  aliases/NAME@VERSION/ is a link tree
    │   └── links.json               user scope only: ~/.local/bin record
    ├── NAME/                        spam profile create NAME
    ├── .create-HEX/                 an interrupted profile create (ignored)
    └── .removed-NAME-HEX/           a removed profile, retained (spam clean does not remove it)
```

A state directory with `current`, `current.next` or `generations` at its top is
the pre-profile layout of #5–#7: every command refuses it with error code
`unsupported-layout` (exit 1) and the message "unsupported state layout: …
neither reads nor migrates it (move the state directory away and reinstall)".
Nothing is created or changed.

**Profiles.** Each profile has its own database, default versions, pins,
per-record reasons, dependency graph, `tree/` and `aliases/`; one store object
serves every profile that installed that archive. Store objects are never
modified after publication and are reused by digest after an audit. Every command
takes `--profile NAME` (default `default`). Names are 1–64 ASCII letters, digits,
`.`, `_`, `-`, starting with a letter or digit; an invalid name is a usage error.
A named profile must be created first (otherwise `not-found`, nothing created).

- `profile list` (no `--profile`): every profile with `name`, `packages`,
  `active` (true only for `default`) and `path` (its `current/tree`).
- `profile create NAME [--dry-run]`: stages `profiles/.create-HEX/` with
  `generations/` and renames it to `NAME` (one commit point); `default` or an
  existing name is error `exists`.
- `profile remove NAME [--yes] [--dry-run]`: refuses `default` (`invalid`),
  audits the profile like every mutation (`modified` when dirty), needs `--yes`
  while it has packages (`confirm`), and renames it to
  `profiles/.removed-NAME-HEX/` (one commit point). No data is deleted.
- Output: `ok`, `changed`, `dry_run`, `would_change`, `plan`
  (`create-profile`/`remove-profile` with `name` and `packages`), `path`,
  `profile`, `scope`. Transaction output of other mutations also has `profile`
  and `scope`; the active path is `STATE/profiles/NAME/current/tree`.

`default` is always the active profile; there is no command to switch it. Only
`default` is integrated: in the user scope through `~/.local/bin`, in the system
scope through `PATH`. `spam env shell NAME` (#12, D-136) starts a shell with a named profile first in PATH.

**Executables.** User scope, default profile, default state only: for every NAME
for which a lookup of `current/tree/bin/NAME` ends at a regular file of the merged
tree, SPAM keeps
`~/.local/bin/NAME -> STATE/profiles/default/current/tree/bin/NAME`. The lookup
follows the merged tree's validated links at every component, as the kernel
does, using the manifests only: `bin -> sbin`, `bin -> usr/bin` or a chain such
as `bin -> a`, `a -> sbin` give the regular files of the directory reached, and a
`bin/` entry linking to a file elsewhere is a name. Directories, links that
resolve to a directory (and everything below either) and links that dangle in the
active tree are not names (PR #110 re-review; before, every literal non-directory
manifest entry `bin/NAME` was a name and a symlinked `bin` gave none). The whole
lookup of `~/.local/bin/NAME` must stay within the kernel's 40 symbolic links: it
follows the generated link, `current`, every link of the merged tree on the path
`bin/NAME` (counted together) and the tree's link of the file into the store, so
the tree may add at most 37; a longer lookup is not a name. The link
text goes through `current`, so a generation switch changes what it runs without
relinking; only added and removed names are linked or unlinked. SPAM's record is
`profiles/default/links.json`:
`{"directory": "/home/u/.local/bin", "format": 1, "links": [...], "pending": [...]}`
(sorted names; `links` are names whose link SPAM created or adopted, `pending`
names it is about to link; at most 4,096 names in both together and 1 MiB). An
entry is **SPAM's link** only when it is a symlink owned by the user whose text is
byte for byte the text above for that name. One rule (answers a and b, review
item 2) decides every name; nothing that is not SPAM's link is ever created over,
changed or removed:

- A name the operation **newly** wants (the resulting generation provides it and
  the active one does not) that another entry occupies refuses that operation with
  `conflict` (decision 4), before anything is staged or written — on a first
  install too, when no state exists yet and none is created.
- A recorded or pending name occupied by another entry is **released**: dropped
  from the record, the entry left alone, and the operation continues. Plans show
  `{"action": "release", "name", "path", "reason"}` with reason `replaced` (SPAM
  had created that link) or `occupied` (an interrupted operation had only intended
  to create it). Unrelated operations are never refused because of it.
- SPAM's exact link for a name the resulting generation provides that is not
  recorded (for example after `links.json` was lost) is **adopted**: plan action
  `adopt`, `check` reports `adopt NAME`. Nothing else is adopted (another owner,
  another text, or a name the generation does not provide).
- A missing link for a wanted name is created (`link`); SPAM's link for a name no
  longer wanted is removed (`unlink`). A released name that becomes free is linked
  again by the next operation or `check`.
- `~/.local/bin` is created 0700 when missing. When it (or a directory above it)
  is a symbolic link or not a directory, is not owned by the user, is writable by
  group or others, or cannot be examined, SPAM never creates or removes links in
  it (answer c): only an operation that changes the names the default profile
  provides is refused (error `invalid`, a message naming the directory and the
  reason); every other operation proceeds with a `links-skipped` plan entry, and
  `check` passes with a warning.
- A `links.json` SPAM cannot read back (truncated, hand-edited out of order, a
  symlink, another directory) refuses every default-profile mutation with error
  `invalid` naming the file and saying to run `spam check`; `check` rebuilds it
  (`rebuild links.json (reason)`) by adopting SPAM's exact links. A missing record
  counts as empty. A record that would exceed the limits is refused at planning
  time (error `invalid`, "too many executables for ~/.local/bin"), so SPAM never
  writes a record it would refuse to read.

The links are a second, non-atomic step after the pointer rename. The record is
written ahead: before the rename it holds SPAM's current links in `links` and the
names about to be linked in `pending` (checkpoint `links-intent`); after it SPAM
removes stale links (`links-removed`), adds new ones (`links-added`) and records
exactly the linked names with an empty `pending` (`links-recorded`). A pending
name is SPAM's only if the generation that wanted it is active and the entry is
exactly SPAM's link; otherwise it is dropped (never removed), so an interruption
followed by the user creating a file of that name is released, not misreported
as a changed link. A failure after the rename is error `links-incomplete`
(exit 1). `spam check` (for the owner of the scope it takes the lock and may
write, answer h) and the next mutation finish the links from the record; `check`
reports `repaired` (`rebuild …`, `remove NAME`, `add NAME`, `adopt NAME`),
`released` (`name`, `path`, `reason`), `occupied` (paths of wanted names another
entry holds, not linked) and `warnings`; the human output adds a line for each.

System scope: the system `default` profile's `current/tree/bin` is on every login
session's `PATH` (`login`: `$HOME/.local/bin`, then
`/var/lib/spam/profiles/default/current/tree/bin`, then `/bin`), so it switches
atomically with the generation. `login` leaves the first entry out when the home
is `/` or is not a directory owned by the account (a no-follow stat at login; a
missing home counts as not owned; answer d). Services started by slopinit keep
`PATH=/bin`. An installed program therefore comes before one of the same name in `/bin`. SPAM
does not check for that; the packages made here must not hide a system command (D-243).

**Permissions.** User scope: D-097 (owner-readable files, owner-readable and
searchable directories). System scope (decision 10): files readable by everyone
(0444), directories readable and searchable by everyone (0555), and no group- or
other-writable entry, checked at install time before staging. An extracted
system store root is set to 0755.

**Locking.** One nonblocking scope-wide lock: while any `spam` holds it, every
other command on any profile of that scope gets `busy`. Two profiles are never
changed concurrently, so the shared store needs no separate lock.

**Alias trees in profiles.** Each profile generation has its own `aliases/`
(D-090 amendment): an exact alias `NAME@VERSION/` is a tree of links whose file
links point into the scope's shared `STATE/store/`, the same form as `tree/`. In
the system scope the exact alias directories are root-owned 0755 like every
other system directory; the packages' own directories inside keep their modes
(decision 10 already refuses group/other-writable or not world-readable ones).
An ordinary user's read-only system queries (`check`, `verify`, `versions`, and
running a program through `current/aliases/...`) read and validate the trees
without the lock. `~/.local/bin` links always go through `current/tree/bin`.

**Checkpoints.** Generation publishing has one `alias-tree-written` per exact
alias of the new generation (D-090 amendment), e.g. 17 for installing a second
package into a profile with one; the default user profile adds `links-intent`
before `pointer-created` and `links-removed`, `links-added`, `links-recorded`
after `commit-synced` (the core suite's link matrices: 24 with five exact
aliases, 18 with four). `profile create`: `locked`,
`profile-staged`, `profile-prepared`, `before-commit`, `committed`,
`commit-synced` (6); `profile remove`: `locked`, `checked`, `before-commit`,
`committed`, `commit-synced` (5). `profile remove` takes the scope lock before it
looks at the profile and decides everything under it (exists, database, audit,
package count, `--yes`), so a concurrent install into a profile that looked empty
either gets `busy` or makes the removal need `--yes` (PR #110 review).

### Build sandbox (Stage 8 #11 part 1, D-112)

A library only: `spam::sandbox::run(&Spec) -> Result<Outcome, Error>` runs one untrusted
build script; there is no `spam build` yet. The owner's answers and the full design are
in D-112; this section is the reference for the parts that build on it.

**What the script sees.** A fresh root (a tmpfs, read-only) containing exactly:

| Path | What |
|---|---|
| each input's `inside` path | the host directory, read-only, `nosuid,nodev` (the caller passes the base system's `/bin`, build dependencies and sources) |
| the build area's `inside` path | the one writable host directory, `nosuid,nodev`; also the working directory |
| `/dev` | read-only tmpfs: `null`, `zero`, `full`, `random`, `urandom` (the host's nodes, read-only, `nosuid,noexec`) and the links `fd -> /proc/self/fd`, `stdin`, `stdout`, `stderr` |
| `/proc` | a new proc instance that shows only the sandbox's own processes; `/proc/sys` read-only |

Not provided: `/sys`, `/tmp` (use a directory in the build area), `/etc`, any other host
path, a terminal, a network (only a down loopback in its own network namespace).
The host name is `spam-build`. Stdin is the sandbox's `/dev/null`; stdout and stderr
are a pipe of the sandbox, which its init copies into the caller's output descriptor
(a regular file or a pipe, open with `O_WRONLY` or `O_RDWR`; anything else is refused),
so the script never holds a descriptor of the caller and cannot read back, truncate or
change the caller's output through `/proc/self/fd`, nor reach the init's descriptors
through `/proc/1/fd`. Output is never dropped: a non-blocking output is waited on
(`poll` for `POLLOUT`; its flags are not changed), and any write error on it (EFBIG
from the caller's own file-size limit, ENOSPC, EPIPE when a pipe's reader is gone, ...)
ends the run at once with `Error::Output(errno)`, the script killed with the whole
sandbox and the output incomplete. The environment is exactly the
specification's list; every signal starts at its default action with an empty mask.
The script runs as the fixed build ID, uid and gid 7000 (`sandbox::BUILD_UID`,
`BUILD_GID`; owner's answer, D-112), the same on every machine: the only IDs mapped,
each to the caller's real uid or gid. Inside, files the script creates and the
caller's own files show as 7000, root's and other users' as 65534 (the overflow ID),
supplementary groups as 65534; on the host the script's files belong to the caller.
`/proc/self/uid_map` and `gid_map` still show which real IDs 7000 stands for (by
design). The script has no
capabilities, an empty bounding set, `no_new_privs`, locked securebits and no way to
create a nested user namespace; inside, set-ID files have no effect (outside, see
"The build area" below).

**Specification (`sandbox_spec.rs`, checked before anything is opened).** `program`
(absolute, inside a bind), `args`, `env` (`NAME=value`, unique valid names), `inputs`
(at most 64 binds), `build` (one bind), `output` (descriptor), `limits` (`seconds`
1–604,800 always; optional `cpu_seconds`, `file_size`, `processes`, `open_files` (at
least 4: 0-2 and one more), `address_space`, never 0 or infinite; they are set in the
script's process just before its exec and bind everything it starts, not the init that
writes the output, so `file_size` never cuts the log; `processes` counts the init too). Paths are normalised absolute paths
(no empty, `.` or `..` component, at most 4,095 bytes, components at most 255). A host
source may not be `/` or lie in `/proc`, `/sys` or `/dev`; an inside path may not be
`/` or cover or lie in `/proc` or `/dev`; bind targets may not be equal or nested; the
build directory may not contain or lie in an input. At most 1,024 arguments, 1,024
environment entries and 128 KiB of strings.

**Host paths and descriptors (checked by `run`, error `Unsafe`).** Every component of
every host path (inputs and build area) must be a real directory (no symbolic link),
owned by root or the caller, and not writable by group or others unless it is a
root-owned sticky directory such as `/tmp` (SPAM's state-path rule). The build area
must be the caller's own directory with mode 0700 exactly. The build area may not be
an input or lie inside or contain one under any path (step `overlap`, EEXIST): device
and inode are compared along the ancestors of the opened directories, and each
directory's path inside its filesystem (its mount's root from `/proc/self/mountinfo`,
found by the mount id in fdinfo, plus its path below the mount point) is compared on
the same device, which also catches a bind mount of a subdirectory. A directory on
overlayfs is refused (`overlap` EOPNOTSUPP); malformed, oversized or ambiguous
mountinfo, or a deleted directory, refuses the build (`overlap` EINVAL).
An unrelated `nsfs` mount may have a namespace handle such as `net:[4026532861]`
as its root. A lookup for that mount ID still fails because the handle gives
no directory path. The output
descriptor must be a regular file or a pipe open with `O_WRONLY` or `O_RDWR` (not
access mode 3), not an `O_PATH` descriptor. The
caller must not ignore SIGCHLD (`Unverifiable`).

**The build area after a run is hostile data.** The script can leave set-user-ID and
set-group-ID files of the caller, symbolic links to anywhere, FIFOs, Unix sockets, hard
links between its own files, huge or sparse files, deep trees and arbitrary names; it
cannot create device nodes or files owned by anyone else. Mode 0700 keeps other users
out; the later `spam build` parts must collect outputs without following links,
executing anything or trusting modes. Owner's answer (D-112): `spam build` always
uses a fresh private area and copies out only the declared outputs; `run` sweeps
nothing.

**The base system's `/bin` (`Spec::base_bin`, error `BaseBin { entry, problem }`).**
The caller names which input is the base system's `/bin`. It is bound read-only as it
is, but the run is refused unless the directory and every entry in it are owned by
root and not writable by group or others (owner's answer, D-112). Checked by `run`
before anything is created, with the caller's real IDs, through the opened directory,
without following symbolic links: a regular file must be root's without group/other
write (set-ID bits are allowed; a hard link counts as its inode); a symbolic link must
be root's and point to the bare name of another entry of the same directory (no "/",
".", ".."; dangling and absolute links are refused); a subdirectory, device, FIFO or
socket is refused. At most 4,096 entries, UTF-8 names. The error names the first
offending entry in byte order ("." for the directory itself). The sandbox then binds
only the directory with the checked device and inode (step `base-bin`, ESTALE
otherwise). Cost: about 0.5 ms per run for a `/bin` like the real image's (43
entries) under TCG emulation. `sandbox::check_base_bin(path)` runs the same rule on its
own.

**Setup order** (`sandbox.rs` parent side, `sandbox_child.rs` child side; each step has
the stable name shown, used in `Error::Setup { step, errno }`):
`output` (the descriptor is open and not a terminal), `pipe`, `clone` (new user and PID
namespace; the child is the namespace's PID 1), `parent` (die with the caller),
`setgroups`, `uid-map`, `gid-map`, `nested-user-namespaces`, `unshare` (mount,
network, UTS, IPC), `private-mounts`, `open-input`, `open-build` (owned by the caller,
not read-only), `open-device` (all opened without following any symlink), `stage-root`
(tmpfs over `/tmp` in the private namespace), `mount-point`, `bind`, `remount`, `dev`,
`proc`, `pivot-root`, `detach-old-root`, `read-only-root`, `hostname`, `workdir`,
`session`, `resource-limits` (core dumps 0 for the init; the specification's limits in
the script's process before its exec), `close-descriptors`, `no-new-privs`,
`bounding-set`, `ambient`, `securebits`, `capabilities`, `dumpable`, `fork`, `stdio`,
`seccomp`, `exec`, `wait`, and (added by the PR #121 review) `signals` (every signal to its
default, empty mask), `init-stdio` (the init's own 0-2 become `/dev/null`), `relay`
(the script's output pipe), `overlap` and, for the owner's base `/bin` rule,
`base-bin` (the opened `/bin` is the checked one). A `Setup` error is only ever sent before
the script is started (the init's last one is the relay pipe's `O_NONBLOCK`, set
before the fork; the script's own process reports `stdio`, `close-descriptors`,
`resource-limits`, `seccomp` and `exec` before its exec). Before the clone the parent also refuses: an invalid
specification (`Invalid`), any uid/gid 0 (`Root`, owner decision 3), differing
real/effective/saved IDs, a non-dumpable caller, a `/proc` that is not procfs or an
ignored SIGCHLD (`Unverifiable`), an unsafe output or host path (`Unsafe`), a base
`/bin` that breaks the owner's rule (`BaseBin`). A refused
user namespace is `UserNamespaces(errno)` (owner decision 2), also when a security
module lets the namespace be created but refuses its ID maps (EPERM/EACCES on
`setgroups`, `uid-map` or `gid-map`). `Lost(n)` means the sandbox ended without
reporting the script's end (a wait status, or a negative errno when waiting failed):
the script may have run.

**End of a run.** The script's exit or signal is `Outcome::Exited`/`Signaled`. When the
script ends, the sandbox's PID 1 exits and the kernel kills everything left (background
jobs, double forks, processes ignoring signals). At the time limit the caller kills the
sandbox's PID 1 (`Outcome::TimedOut`). A write error on the output ends the sandbox the
same way (`Error::Output(errno)`). `run` returns only after that, so nothing of the
sandbox survives the call. The init reaps every process of the namespace on each round
of one `poll` loop (at most 100 ms), also while the output is stalled, and writes at
most 4,096 bytes at a time only after `POLLOUT`. The result comes from the init's
reports (`sandbox::conclude`): a setup failure wins, then an output failure, then the
time limit, then the script's reported status, which counts even if waiting for the
init failed. The caller must not reap children it did not create (`waitpid(-1)` from
elsewhere, or a SIGCHLD handler that reaps) while `run` runs; sloplibc supports signal
handlers since D-165, so callers must avoid this.

**Host requirements.** Unprivileged user namespaces; `/proc` mounted; a `/tmp`
directory (only the private namespace mounts over it); a root that `pivot_root` can
leave (any installed system; an initramfs root works on kernels from about 6.18).

**Limits and residuals** (D-112): supplementary groups stay (they cannot be dropped
without privilege; group 0 is refused); no total memory bound without cgroups
(`RLIMIT_AS` is per process; `RLIMIT_NPROC` counts the sandbox's own processes, per user
namespace since Linux 5.14); no disk quota (the build area and the output file can
fill the caller's filesystem); a Unix socket file inside a declared input can be
connected to (a read-only mount does not stop `connect()`), so `spam build` must not
put socket files into the inputs it assembles, while the host's abstract Unix sockets
are unreachable; an input with anything mounted beneath it is refused at `bind`;
`/proc/1/cmdline` shows the caller's command line, `/proc/self/cgroup` the host's
cgroup path (no cgroup namespace), and the caller's session keyring is inherited;
same-user concurrent changes to the declared directories (renames during the overlap
check included) are outside the model; the overlap check is untested on btrfs
subvolumes and cannot see the same tree reached through two separate FUSE or network
mounts (different devices); overlayfs is refused.

**The build command (decided by the owner, D-112).** Part 3 (D-133) implements
recipes and their build sections; source download and checksums before the sandbox
starts; the `.tar`/`.tar.gz` unpacker and the exact-match unified-diff applier (owner
decisions 4–5, D-129); `spam build`/`spam package` with `--sign-key FILE` (decision
6); the build cache; targets, only x86_64 tested (decision 8); `spam build` as root
refused (decision 3) and no `--no-sandbox` (decision 2); from the owner's answers of
2026-12-07: the default limit of 1 hour wall clock with a flag to change it and no
other default limits, the fixed environment (`PATH`, `HOME` and `TMPDIR` inside the
build area, `SOURCE_DATE_EPOCH`, `LANG=C`, `TZ=UTC`, plus `DESTDIR`, `SPAM_TARGET` and
`SPAM_OPT_*`, no user variables), the base system's `/bin` as `Spec::base_bin`, a fresh
private build area per build of which only `$DESTDIR` is copied out, and
byte-identical builds. Build dependencies resolved from repositories are done (part
4, D-139). Linux seccomp filter support is mandatory. Just before exec,
the sandbox restricts the script and its descendants to native x86_64,
denying namespace creation and switching, mount operations (including `open_tree_attr`), `chroot`, `fchroot`,
cross-process memory access, ptrace, pidfd_getfd, kernel keyrings, BPF,
perf_event_open, userfaultfd and io_uring with EPERM. clone3 returns
ENOSYS for fallback to ordinary clone. Installation failure stops the
build at `seccomp`. This denylist supplements namespace and capability limits.

### Source archives and patches (Stage 8 #11 part 2, D-129)

A library only (`spam/src/{tar,tar_pax,patch,patch_apply}.rs`); no command or flag yet.
The owners' answers and every agent's choice (marked as awaiting the owners) are in
D-129; this is the reference for the build command that will use them.

**Archives.** `tar::unpack(bytes, Compression::None | Gzip, parent_fd, leaf, time)`, or
`tar::decompress` + `tar::Archive::parse` (no filesystem access; `entries()` sorted)
+ `Archive::unpack_at(parent_fd, leaf, time)`. The caller names the compression from
the source's file name. `leaf` is one new name below `parent_fd`; it is created 0700 and
never merged into or followed; every entry and the root get `time` (seconds since the
epoch). A refused archive creates nothing; an I/O error while unpacking can leave a
partial `leaf`, which the caller discards (as for packages, D-096).

| Accepted | Refused |
|---|---|
| ustar (`ustar\0` `00`) and GNU (`ustar  \0`) headers, unsigned checksum | v7 headers, signed checksums, base-256 or signed numbers in mode/size |
| regular files, directories, symbolic links, hard links | devices, FIFOs, contiguous files, GNU sparse/volume/multi-volume/incremental and unknown types |
| pax `x` records `path`, `linkpath`, `size`; ignored: times, owners, `comment`, `charset`, `SCHILY.xattr.*`, `LIBARCHIVE.xattr.*`, `hdrcharset` = UTF-8 | any other pax key, duplicate keys, empty values, more than 64 KiB |
| pax `g` headers with ignored keys only (`git archive`'s `comment`) | `path`, `linkpath`, `size` in a global header |
| GNU `L`/`K` long names (name + one NUL, at most 4,096 bytes) | repeated or dangling meta headers; a pax name and a long name for one entry |
| canonical relative UTF-8 paths (D-096), one trailing `/` on directories | absolute names, `..`, `.`, `./` prefixes, empty components, control characters, non-UTF-8 |
| permission bits 0–0o777, restored exactly | set-ID, sticky or type bits; owners are never restored |
| symbolic links resolving inside the tree (may dangle) | absolute links, escapes (also through other links), more than 40 hops |
| hard links to an earlier regular file, unpacked as a copy | hard links to anything else |
| explicit parent directories, in any order | missing parents, parents that are files or links, duplicate paths |
| two zero blocks, then only zero padding | truncation, a single zero block, trailing data |

Limits: 320 MiB compressed and as a tar stream, 4,096 entries and 256 MiB unpacked
(D-096; hard-link copies count), 16,384 headers, paths 4,095 bytes, 128 components,
255 bytes each.

**Patches.** `patch_apply::apply(tree_fd, patch_bytes, time)` applies one patch below
`tree_fd` (the caller applies a recipe's patches one at a time, in its order);
`patch::parse` alone checks a patch; `patch_apply::apply_file(old, &file)` applies one
file's hunks in memory. Unified diffs from `diff -u` and git: one leading path
component is stripped (`a/`, `b/`); a hunk applies only at its stated lines with every
context line equal (also the new line numbers); `/dev/null` creates (mode 0644, or git's
`new file mode` 100644/100755; the directory must exist) and deletes (the whole content
must match); `\ No newline at end of file` is honoured. Refused: renames and copies, mode
changes, binary patches, other git modes, git sections without `---`/`+++`, text outside
file sections (e-mail headers, descriptions, trailers, and the `diff -ruN a/f b/f` line
that `diff -r` writes before each file), quoted names, non-UTF-8 or NUL in the patch or
a target, CR LF differences, the same file twice, targets that are not a single-link
regular file reached without symbolic links. Changed files keep their mode and get
`time`, as do the directories whose entries changed.

All or nothing, with one stated gap (D-129 P13). A refused patch changes no file's
content, permissions or modification time; reading a target may update its access
time. Every change is staged first: new contents in temporary files, and files to
delete moved aside to temporary names. A staging failure removes or moves back what
was staged; only the directories it wrote in get a new modification time. Only then
are the targets replaced. That last step can still leave part of the patch applied on
an I/O error, or on a target this user may not replace although its directory is
writable (another user's file in a sticky directory, an immutable file, a mount
point; trees unpacked by `tar` contain none of these). The caller discards the tree on
any error. Limits: 4 MiB per patch, 64 KiB per line, 1,024 files, 65,536 hunks, 64 MiB
per file, 256 MiB of results.

### Recipes, `spam build` and `spam package` (Stage 8 #11 part 3, D-133)

`spam/src/{recipe,build,build_tree}.rs` and the two commands. The owners' answers and
every agent's choice (marked as awaiting the owners) are in D-133; build
dependencies (part 4) are in D-139 and the section after this one.

**Building by repository name (D-139 proposal).** Use an ordinary user
account, an existing local signing key and a configured repository that
publishes paired recipes. For example:

```sh
spam build hello --sign-key ~/keys/build
spam install --build hello@1.0.0 --sign-key ~/keys/build
spam install --binary hello@1.0.0
```

`build NAME[@VERSION]` selects the same signed recipe as `fetch-recipe`,
verifies it even on a cache hit and stages the declared files in a private
directory under `STATE/build`. The usual sandbox, options, source digest
checks and local signing rules apply. Supply `--ca FILE` for HTTPS sources;
the repository uses its own stored CA. In named builds, each source may
redirect only within its own scheme, host and port. A missing or invalid recipe stops
the command. To build a local directory, include a slash (`./hello`), or
use `.` or `..`. A bare name always selects a repository, even when the
working directory contains a directory with that name.

`install NAME --build` also installs the signed result. Its temporary
package is removed after the transaction unless `--output DIR` is given.
`build NAME --install` keeps its normal output. Both resolve runtime
dependencies from the profile and configured repositories. JSON includes
`recipe_repository`, `recipe`, `recipe_warnings` and, on installation,
`install`. `--dry-run`, `--system` and local `--with` archives are
unavailable with `install --build`.

`install NAME --binary` selects the repository binary even when the same
version is already installed from a local build. It never requests a
recipe. `--dry-run` and profile locks apply. Ordinary `install NAME`
retains its installed-version preference. Choose at most one mode.

**Recipe directory.** `package.toml`, the build script, `sources/` (local source
archives) and `patches/`; nothing else is read. Checksums live only in `package.toml`
(there is no `checksums` file).

```toml
[package]                 # the package metadata rules of D-096
name = "xyz"
version = "1.2.3"
description = "Example package"
license = "MIT"
maintainer = "Someone"
architecture = ["x86_64"] # exactly one entry: the build's target

[dependencies]
runtime = []
build = ["cc", "libz@>=1.2"]  # NAME or NAME@CONSTRAINT, from the scope's repositories
optional = []

[[source]]                # or one [source] table; 1 to 16 sources
url = "https://example.com/xyz-1.2.3.tar.gz"  # or: file = "xyz-1.2.3.tar.gz" in sources/
sha256 = "64 lowercase hex digits"
patches = ["fix-build.patch"]  # file names in patches/, applied in this order

[build]
script = "./build.sh"     # one file name in the recipe directory

[options]                 # optional: NAME = "default"
GREETING = "hello"
```

Refused: any other top-level table or key (also `[local-build]`, which SPAM writes);
unknown keys in a source or in `[build]`; schemes other than HTTP and HTTPS;
source file names other than `*.tar` and `*.tar.gz` (letters, digits,
`. _ + -`); a source without `sha256`; the same URL, file, checksum or patch twice;
more than 64 patches; option names other than `[A-Z][A-Z0-9_]*` (at most 64 bytes)
and values other than printable ASCII (at most 256 bytes); more than 64 options;
`package.toml` over 64 KiB, a script over 1 MiB, a patch over 4 MiB; symbolic links
for any file or directory SPAM reads.

For recipes with HTTPS sources, supply `--ca FILE` even on a cache hit:

```sh
spam build ./xyz --sign-key ~/keys/build --ca ~/keys/source-ca.pem
```

The PEM file follows the `repo add --ca` rules, applies only to source
downloads for this invocation and is required exactly when a recipe uses
HTTPS. Dependency repositories retain their own CA settings. With `--ca`,
each remote source may redirect only within its original scheme, host and
port. Use the final archive URL for a CDN. SHA-256 remains mandatory.
Skipped certificates appear in `source_ca_warnings` in successful JSON output.

**`spam build DIR --sign-key FILE`** `[--ca FILE] [--option NAME=VALUE]... [--output DIR]
[--no-cache] [--time-limit SECONDS] [--install [--profile NAME]] [--json]`, as an
ordinary user only (user or group ID 0, also as a supplementary group, is refused
before anything is read). In order:

1. Everything is read and checked before anything is created: the recipe, the options
   (`--option` sets a declared option; undeclared or repeated names are refused), the
   script, the patches, the signing key's public half and every local source's
   SHA-256. An existing output file is refused here, and so is a `package.toml`
   whose metadata with the `[local-build]` table (step 8) would exceed D-096's
   65,536 bytes.
2. Build dependencies, if the recipe declares any, are resolved from the scope's
   repositories under the scope lock, from signed metadata alone (D-139, next
   section); nothing is fetched yet.
3. Unless `--no-cache`: a cached package for the same inputs is checked (see *Build
   cache* below for what that covers) and copied to the output (`(reused from the
   build cache)`); nothing runs.
4. The chosen dependency archives are fetched (package cache, local repository or
   HTTP), checked against their signed entries, kept in the package cache and
   unpacked into the store; then the scope lock is released.
5. A private build directory `STATE/build/build-RANDOM` (0700) is created; HTTP and HTTPS
   sources are downloaded into it (at most 4 at once, each at most 320 MiB; each
   attempt has the per-attempt download limits in effect, by default up to an hour
   and configurable with `spam config`, D-132; `--time-limit` does not count this
   time) and
   checked. Each source must hold exactly one top-level directory, which is unpacked
   to `area/src/NAME` with every time set to 0; its patches are applied in order.
   Every source is held in memory at once while this happens (measured: 111 MiB for
   one 40 MiB source, 257 MiB for four; estimated 5–6 GiB at the limit of 16 sources
   of 320 MiB each).
6. The script runs in the build sandbox (D-112) as `/bin/slopsh /recipe/SCRIPT`:
   `/bin` is the base system's, read-only; `/recipe` holds only the script, read-only;
   each build dependency is at `/deps/NAME`, read-only;
   `/build` (`src/`, `destdir/`, `home/`, `tmp/`) is writable and the working
   directory; no network; umask 022; time limit `--time-limit` (default 3,600 s). Its
   only environment is `DESTDIR=/build/destdir`, `HOME=/build/home`, `LANG=C`,
   `PATH=/bin`, `SOURCE_DATE_EPOCH=0`, `SPAM_OPT_NAME=VALUE` per option,
   `SPAM_TARGET=<architecture>`, `TMPDIR=/build/tmp`, `TZ=UTC`. Its output goes to a
   log file that is shown on standard error afterwards, every byte other than
   printable ASCII, tab and newline as `\xNN`. The signing key is never inside.
7. A nonzero exit, a signal or the time limit fails the build. Otherwise everything in
   `$DESTDIR` becomes the package, checked like any package (D-096) and more: refused
   are an empty `$DESTDIR`, files not owned by the user, hard links, set-user-ID,
   set-group-ID and sticky bits, devices, FIFOs and sockets, unreadable entries,
   absolute or escaping symbolic links, invalid names, more than 4,096 entries or
   256 MiB. A refusal names the entry with every byte other than printable ASCII
   as `\xNN` (so are names from archives, patches and `package.toml` keys in
   other messages), so a name cannot send control sequences to the terminal.
8. The key file is read again and must still hold the same key; the package is
   signed. Its metadata is `package.toml` unchanged plus a table that marks it as
   built locally:

   ```toml
   [local-build]
   target = "x86_64"

   [local-build.options]   # only if the recipe declares options
   GREETING = "hi"
   ```

9. The build directory is removed (also after any failure; a killed `spam` leaves it
   behind). The package goes to the cache (unless `--no-cache`) and to
   `OUTPUT/NAME-VERSION-ARCH.slpkg` (default: the working directory), each written as
   a 0600 temporary file `.spam-build-RANDOM` and renamed to its name after a check
   that the name is free. The rename itself cannot refuse an existing name (SPAM has
   no system call for that yet), so a file that appears between the check and the
   rename (written by another program of the same user, or in a shared directory
   without the sticky bit) is replaced. A `spam` killed between writing and renaming
   leaves the temporary file behind; it is never used, and nothing removes it yet.
10. `--install` installs the new package into the current (or `--profile`) profile with
   the build's public key, as `spam install FILE --key` would.

The output names the file, its SHA-256 and the public key that verifies it
(`--json`: `ok`, `package`, `name`, `version`, `architecture`, `sha256`, `cached`,
`public_key`, `build_dependencies` (each `name`, `version`, `repository`, `sha256`)
and, with `--install`, `install`); the text answer adds one line per dependency,
`build dependency: NAME@VERSION from repository REPO at /deps/NAME`.

**Signing key.** A file of the user's own (single link, exactly 0600 or 0400,
no extended access ACL) with
the 32-byte Ed25519 seed: 32 raw bytes, 64 lowercase hex digits and an optional
newline, or the 97-byte private key file `spam key generate` writes (the same file
that signs repository roles; D-146). A public key is also 32 raw bytes or 64 hex
digits, so never pass a public key (raw or `.pub`) as `--sign-key`, even after
changing its mode: it would still be accepted as a legacy seed (D-146's open
owner question). Use the 97-byte generated key file instead; its header
distinguishes that file from the legacy shapes. A 32-byte file that is exactly
the key-file header is refused as a truncated key file, and a key inside a
repository or SPAM state directory is refused with the publisher commands'
key-hygiene rule. SPAM reads it outside the
sandbox, keeps the seed in memory only while it derives the public key or signs,
and wipes it.

**Build cache.** `STATE/build-cache/KEY.slpkg`, where KEY is the SHA-256 over
`package.toml`, the script, every patch in order, the resolved options, the target
the archive SHA-256 of every build dependency shown (sorted, D-139) and the signing
public key. Sources are covered by their checksums in `package.toml`. Not in the key:
the base system's `/bin` and SPAM's own version (a later SPAM that builds differently
reuses entries an older one made). On a hit SPAM checks exactly three things: the
entry is a single-link regular file of at most 128 MiB (not a symbolic link or a
directory), its signature verifies with this signing key, and its metadata equals
this recipe's `package.toml` plus `[local-build]` (target and options). The script,
the patches and the build dependencies are not in the metadata, so they are not
checked: an entry built from the same `package.toml` and options with another
script, other patches or other build dependencies, if placed under this build's KEY,
is accepted and used. Placing it there needs write access to the user's own private
state directory, which the build script does not have. An entry that fails a check
is an error that names it and says why (remove it, or use `--no-cache`); nothing is
removed. `--no-cache` neither reads nor writes the cache, so it also leaves a bad
entry in place. `spam cache clean --yes` removes cached builds (D-138).

**`spam package DIR --sign-key FILE [--output DIR] [--json]`** signs a prepared tree
without running anything: `DIR/package.toml` (package metadata, exactly one
architecture, no `[local-build]`) is used unchanged as the metadata and `DIR/payload/`
becomes the package, with the `$DESTDIR` rules above. Refused as root (user ID 0;
a group ID 0 is not checked, since nothing runs) and with `--root`, `--profile`,
`--user` or `--system`.

Tests: `make spam-build-run` (host suite with a stand-in for the sandbox that never
runs a script), the `recipe` cases of `spam-unit`, three `spam-fuzz` families
(recipes, `--option` arguments, file names) and `make run-test-spam-build` (QEMU: the
real sandbox). See TESTING.md.

The recipe of `slophello`, built with `slopcc`, is in `spam/recipes/`; `make slophello-package`
completes it in `build/slophello-package/build/release/recipe/`. The recipe of `slopcc` itself comes
with its pinned release (D-219, D-278). `make run-test-slopcc-package` builds both in QEMU.

### Build dependencies from repositories (Stage 8 #11 part 4, D-139)

`spam/src/build_deps.rs`. Owners' answer 61.a: build dependencies are "resolved from
repositories into the store and shown read-only inside the sandbox; they are not
installed into any profile"; 62.a: the cache reuses a package "when recipe, sources,
build dependencies and target are unchanged". Everything else below is an agent's
choice awaiting the owners (D-139 lists the alternatives).

- **Declaring.** `[dependencies] build` entries are `NAME` or `NAME@CONSTRAINT`, the
  syntax of runtime dependencies (`cc`, `cc@=1.0`, `libz@>=1.2`). A recipe may not
  name the package it builds.
- **Resolving.** Under the scope lock, from the scope's configured repositories only,
  through the path of `spam install NAME` (D-091, D-114, D-118): the first repository
  that lists a name wins entirely; a repository that is unavailable and may list the
  name stops the build (also when a cached package exists; there is no offline
  mode); only entries for x86_64 or `any`; the resolver with the claimed-name rule
  chooses versions, newest first, with the rule for runtime dependencies: a plain
  `NAME` never takes a pre-release, also when a repository lists only pre-releases
  (unlike `spam install NAME`, which then installs the newest pre-release; the
  refusal says so, and `NAME@>=2.0~rc1` takes one). The runtime dependencies of
  every chosen package are resolved and shown too; optional ones are not. Installed
  packages never count: a profile's version is neither used nor changed. A build
  never shows a package with the name it builds: that name is never looked up in the
  repositories, also when a dependency needs it, and a dependency that needs it is
  refused (with or without a version requirement), naming that dependency. Refused
  as well: two versions of one name, and more than 62 packages.
- **Fetching and unpacking.** Only on a cache miss: each archive comes from the
  package cache (re-verified), a local repository directory or HTTP, is checked
  against its signed length, SHA-256, publisher key and architecture and against the
  install permission rules, is kept in `STATE/cache/`, and is unpacked into
  `STATE/store/SHA-256/` exactly as an install stages it (an existing object is
  audited, and a modified one refuses the build with a message that names the object
  and the package, as an install does, and says to remove that directory so the next
  build unpacks it again). At most 128 MiB of archives per build. No profile,
  database or generation is written. The lock is released before the build
  directory is created.
- **What the script sees.** Each package's tree read-only (and `nosuid`, `nodev`) at
  `/deps/NAME`, e.g. `/deps/cc/bin/cc`. `PATH` stays `/bin`; there is no new
  environment variable. SPAM never runs, reads or follows anything of a
  dependency's content outside the sandbox: it verifies and unpacks the archive
  (no link is followed while unpacking) and the sandbox binds the tree.
- **Cache key.** The archive SHA-256 of every shown package, sorted, 32 bytes each, in
  the field D-133 reserved; a recipe without dependencies keeps its D-133 key.
  Computed from the signed metadata, so a cache hit fetches nothing.
- **What is left behind.** Store objects and cached archives of build dependencies are
  in no profile and are kept, like the objects `remove` leaves. `spam clean` (D-131)
  removes no store object, so a running build's objects stay; `spam cache clean`
  (D-138) removes cached archives and builds. `spam check` audits every store object under `STATE/store/`, including
  those no profile uses, and reports damage with its digest and path (D-192);
  `spam doctor` reports damaged objects no active profile covers once. An install or build
  that reuses a damaged object names its digest, package name/version and recovery:
  remove that `STATE/store/<sha>/` directory and the next install or build unpacks
  the archive again. Removing store objects no generation uses is still #12 cleanup
  work (D-139 C5, answered in D-192 for audit and reporting).
- **Scope.** The scope the build runs in, which is always the user's (or `--root`'s):
  `spam build` refuses root and `--system` needs root. A user's build never uses the
  system scope's repositories.
- **Checkpoints.** A build with dependencies passes install's checkpoints:
  `download-started`, `download-finished`, `cache-written`, `locked`,
  `store-created`, `store-extracted`, `archive-written`, `store-published`.

### Repository metadata (Stage 8 #9 part 1, D-091)

The library (`spam/src/{repo_metadata,repo_sign,repo_trust,repository}.rs`); the
commands that use it are in the next section (D-114). The owner's decisions are in D-091: TUF-style roles
with M-of-N key lists and one targets role (no delegations), package trust needs
both the signed targets entry and the package's own signature by a publisher key
that entry names, first trust is the repository's expected name and the SHA-256 of
one root metadata file obtained from a trusted place, configuration is per scope,
signing keys are caller-chosen files never read by the library, expired metadata or
an obviously wrong clock always fails (300-second tolerance), no maximum validity
period, and the first configured repository that lists a package name for the
architecture wins entirely. Signed `recipe` references are separate from binary
packages (D-139 option a). `info` reports them without downloading or
executing them.

**Layout.** Below a repository root (a local directory, or an `http://` base URL since D-118,
or an `https://` one since D-120):

| File | Role | Specification §11 name |
|---|---|---|
| `repository.json` | timestamp: identity, repository version, the snapshot it points to; the only unversioned file and the entry point of every update | `repository.json` |
| `metadata/root/N.json` | root version N = 1, 2, …: identity, role keys and thresholds | `metadata/` |
| `metadata/snapshot/N.json` | snapshot version N: the exact targets file of this repository version | `metadata/` |
| `metadata/targets/N.json` | targets version N: packages, versions, architectures, download locations, checksums, publisher keys, dependency information | `packages.json` |
| anywhere a targets entry points | `.slpkg` archives (a relative path below the repository root; a full URL is refused, D-118) | — |

Signatures are embedded in every file instead of a separate `signatures/` directory,
so a file and its signatures can never be read from two different repository
versions. Snapshot and targets files are named by version (TUF's consistent
snapshots, always on), so a reader never mixes versions while a repository is
being replaced.

**Envelope and signed bytes.** Every metadata file is the JSON object
`{"signatures":[{"key":HEX64,"sig":HEX128},…],"signed":DOCUMENT}` with exactly these
fields; the generator writes it compactly with a final LF. `signed` is the document's
JSON text as a JSON string. The signed bytes are that string's decoded UTF-8 bytes,
exactly; nothing is re-serialised, so there is no canonical-JSON step. Each signature
is RFC 8032 Ed25519 (not Ed25519ph) over the ASCII bytes `Slopinux repository
metadata v1`, NUL, the role name (`root`, `timestamp`, `snapshot` or `targets`), NUL,
and the 32-byte SHA-256 of the signed bytes. Keys are raw Ed25519 public keys written as
64 lowercase hex digits (the key is its own identifier). A role's threshold counts
distinct listed keys with at least one valid signature: a key counts once however
often it appears, unlisted keys are ignored, an invalid signature by a listed key does
not count. At most 64 signatures per file. The signing tools (`sign`,
`add_signature`) refuse a second signature by the same key; a reader accepts such a
file and counts that key once.

**Documents.** All numbers are JSON integers (no fraction or exponent) that fit in
64 bits. Every object has exactly the fields listed; unknown or missing fields are
errors. Every document has:

| Field | Meaning |
|---|---|
| `type` | the role name; must match the role the file is read as |
| `spec` | 1 |
| `repository` | repository identity: 1–128 ASCII characters, alphanumeric first, then alphanumerics and `._+-`; equal in every document of the repository |
| `version` | ≥ 1 |
| `issued` | seconds since the Unix epoch (UTC) when signed; `issued < expires` |
| `expires` | the document is valid while `now < expires` |

- **root** adds `roles`: exactly `root`, `timestamp`, `snapshot` and `targets`, each
  `{"keys":[HEX64,…],"threshold":M}` with 1–32 distinct keys and 1 ≤ M ≤ keys.
  The same key may serve several roles.
- **timestamp** adds `snapshot`, **snapshot** adds `targets`:
  `{"version":V,"length":L,"sha256":HEX64}`, the exact version, byte length (1 up to
  the referenced role's file bound) and SHA-256 of the referenced file.
- **targets** adds `packages`, at most 16,384 entries. Each entry has `kind`. Kind
  `package` (a binary `.slpkg`) has exactly: `kind`, `name` (the package-name rule),
  `version` (a valid SPAM version), `description` (the package's own description,
  1–4,096 bytes without control characters; added by D-114 for `spam search`),
  `architecture` (1–32 distinct identifiers of the
  `.slpkg` rule), `url` (a relative path under the package path rules, or an
  `http://`/`https://` URL of at most 2,048 printable ASCII bytes with a host and a
  path, without spaces, quotes, `<>\^`{|}` or `#`), `length` (1 to 128 MiB),
  `sha256`, `keys` (1–8 distinct publisher keys allowed to sign the archive), and the
  arrays `runtime`, `build`, `optional`, `provides`, `conflicts` (each at most 4,096
  strings, nonempty, ≤ 1,024 bytes, no control characters; 131,072 strings per
  document). **Architecture rule:** for one package name and version, the
  architecture sets of all `package` entries are pairwise disjoint, where `any`
  overlaps every architecture, `any` included; "the same version" means equal
  precedence, so SemVer spellings that differ only in build metadata (`1.0.0+a`,
  `1.0.0+b`) are the same version. Within one entry the same holds: an
  architecture may not be listed twice, and `any` may only stand alone. So
  `["any"]` next to `["x86_64"]` (either order), `["any"]` twice, or `["any",
  "x86_64"]` in one entry are refused (`Malformed(Targets)`), while `["x86_64"]`,
  `["aarch64"]` and `["riscv64"]` for one version are accepted. Skipped entries
  (below) take no part: they are never installable, so they cannot shadow a
  package entry. The reader and the writer (`Document::document`, used by
  `repo_sign::sign`) apply the same rule, and the check is O(n log n) in the
  architectures listed. The architecture `any` fits every architecture.

  **Recipe references** (D-139 option a): `kind: "recipe"`, `recipe_format: 1`,
  package `name` and `version`, `architecture` (an array with one target),
  `url` (exactly `recipes/<sha256>.slrecipe`), positive `length` up to 128 MiB,
  `sha256` and `keys` (1–8 distinct publisher keys under the package rules).
  No additional fields. Apply the architecture overlap rule independently
  within recipes: a binary and its matching recipe can coexist. For an
  uninstalled binary `spam info NAME` reports a matching recipe path and
  size; `--json` includes the signed entry as `recipe`. Matching requires
  the same repository, name, exact version text and compatible architecture.
  For recipe-only names, `install`, `info`, `fetch-recipe` and building by name
  report `unsupported`: a recipe is used only together with its binary.
  The publisher supports paired recipes (see `repo publish` below). When
  resuming a pending release, `repo sign` preserves existing recipe references
  unless their matching binaries are withdrawn.

  **Downloading a signed recipe** (D-139 proposal):

  ```sh
  spam fetch-recipe hello@1.0.0 --output ./downloads --json
  ```

  `fetch-recipe NAME[@VERSION]` selects the same repository and version
  as repository `info`, regardless of installed packages. A missing recipe
  fails without trying older versions or lower-priority repositories.
  Update the repository state first with `spam update` if necessary.
  Like package downloads, recipe downloads try mirrors in order even if
  the primary is unreachable or its certificate is refused. The repository's
  CA, redirect restrictions and download settings apply. SPAM checks
  the signed length, SHA-256, publisher signature, local source digests
  and manifest identity before creating `<sha256>.slrecipe` (0600) in an
  existing directory (default `.`). SPAM syncs an unnamed temporary file
  before linking it there. This requires `O_TMPFILE` support on the output
  filesystem and `/proc/self/fd`. Existing files are never replaced.
  JSON reports `path`, `repository`, `recipe` and `warnings`. This command
  does not extract files, contact upstream source servers, run scripts or
  install a package.

  **Creating a recipe archive** (proposed D-139 format 1):

  ```sh
  spam package ./hello --recipe --sign-key ~/keys/publisher --output ./out --json
  ```

  Run as an ordinary user. Keep secrets outside the recipe directory and
  review all declared inputs before signing. `out` must already exist.
  The result is `<sha256>.slrecipe` (`recipe` in JSON). The command neither
  executes the script nor contacts source servers. Local sources must match
  their declared SHA-256. Ordinary `spam package` still packages `payload/`.

  Wire format, at most 128 MiB including the signature:
  `SLREC\x01\r\n`, then frames (little-endian u32 length followed by that
  many raw bytes), then a 64-byte Ed25519 signature. The frames are
  `package.toml`, the build script, then for each source in declaration order
  its patches in order (first occurrence only), followed by its archive if
  local. Local filenames cannot repeat. Script names `package.toml`, `sources`
  and `patches` are reserved. There is no separate path index. Sign the bytes
  `Slopinux .slrecipe v1\0` followed by the raw SHA-256 of everything preceding
  the signature. Verification against a signed reference checks length, hash,
  allowed publisher, framing, local digests and exact package identity.

  Unversioned recipe placeholders, future recipe formats and unknown kinds
  (the kind must be a string under the package-name
  rule) are skipped. Each is kept as `Targets::unread` (its kind, and its `name`
  if that is a valid package name) so that requesting that name is a defined error
  (`TargetKind` / `Selection::Unsupported`), and so the document re-writes whole.
  It is covered by the file's signatures and hash, is never installable and never
  shadows or changes a `package` entry of the same name.
  **Removal records** (D-130): targets may also have `removed`, the signed list of
  package entries `spam repo unpublish` removed. It is written only when it has a
  record (an empty array is refused), so a document without it has none and the
  format number stays 1. Each record has exactly `name`, `version`, `architecture`,
  `sha256` (copied from the removed entry, under the entry rules) and `reason`
  (the description rule: 1–4,096 bytes, no control characters). `removed` holds at
  most 16,384 records, a bound of its own beside the 16,384 package entries; each
  record's architecture strings count against the shared budget of 131,072
  strings, and the whole file stays within 8 MiB. Records keep the architecture
  rule among themselves, and no `package` entry may have a record's name and an
  equal-precedence version. A SPAM build from before D-130 refuses a targets file
  with `removed` as malformed (the format number did not change), so it cannot use
  a repository after that repository's first removal.

Bounds on whole files: root 64 KiB, timestamp and snapshot 16 KiB, targets 8 MiB.

**Bootstrap** (`repo_trust::bootstrap(name, root_sha256, transport, now)`). The
caller supplies the repository name it configured and the SHA-256 of one root
metadata file, both from a trusted place (decision 3); no key. Root files are read
from `metadata/root/1.json` upward and only hashed until one's SHA-256 equals the
given value exactly; earlier files are never parsed. A missing file before a match
is `Anchor`; no match within 1,024 versions is `TooManyRoots`. The matching file
must be at its own version's path (`Version(Root)`), meet its own root threshold
(`Signature(Root)`), name the expected repository (`RepositoryName`) and not be
issued more than 300 s in the future (`Clock`). The hash fixes the file's whole
content, so the repository can only make bootstrap fail, never steer it to another
root. The anchor may be expired: the first update walks forward from it, and only
the final root must be unexpired. Bootstrap trusts only that root.

**Update** (TUF client workflow, from its specification):

1. `now + 300 s` must not be earlier than the latest `issued` of trusted metadata
   (`Clock`). The 300-second tolerance is the only clock slack.
2. Root: read `metadata/root/N+1.json` until it is missing. Each new root must meet
   the previous root's root threshold (`RootRotation`), its own (`Signature(Root)`),
   be exactly version N+1 (`Version(Root)`) and keep the repository name
   (`Repository(Root)`). Each accepted root is kept even if a later step fails, and
   the trusted files that no longer meet the new root's thresholds are dropped (their
   version floors stay). The final root must not be expired (`Expired(Root)`). At
   most 1,024 new roots per update (`TooManyRoots` beyond). Then fast-forward attack
   recovery: only if a key trusted for the timestamp or snapshot role under the
   recovery reference is no longer trusted for that role, the trusted timestamp,
   snapshot and targets files and versions are forgotten. The reference is the
   timestamp and snapshot key lists of the last root that passed an update's expiry
   check (stored in the state); afterwards the final root becomes the reference.
   Adding keys or changing thresholds resets nothing.
3. Timestamp: `repository.json` must exist (`Missing`), meet the timestamp threshold
   (`Signature`), name the repository and not be older than the trusted timestamp
   (`Rollback(Timestamp)`). A version equal to the trusted one is no change: the new
   file is discarded, whatever it contains, and the trusted timestamp is used; it
   must still be unexpired (`Expired(Timestamp)`). Otherwise the snapshot reference
   it names must move forward (below) and the file must be unexpired, and it is
   accepted.
4. Snapshot: if the trusted snapshot is exactly the file the timestamp lists (same
   version, length and SHA-256) it is used without reading (it must be unexpired).
   Otherwise `metadata/snapshot/V.json` of the listed version must have exactly the
   listed length and SHA-256 (`Binding`), meet its threshold, be exactly version V
   (`Version`), not be older than the trusted snapshot (`Rollback(Snapshot)`), name
   a targets reference that moves forward (below) and be unexpired. 5. Targets: the
   same against the snapshot's listing.

**Child references move forward** (TUF 5.4.3.2 and 5.5.5). A new timestamp names a
snapshot and a new snapshot names a targets file, each as (version, length,
SHA-256). That reference is refused with `Rollback(child role)` if it goes backward
from any of: the reference the latest accepted parent named (the trusted state's
`references`, see *Trusted state*), the stored child itself (its version, length
and SHA-256), or the child's version floor. Backward
means a lower version, or the same version naming another file (length or SHA-256
differs): one version of a role is one file. The parent's reference counts even when
its child never arrived (an update interrupted after accepting the parent keeps it,
see *Persisting*), when the parent has expired, and when a root change drops the
stored parent file (it no longer meets the role's threshold): the state keeps the
reference itself, unlike TUF, which would lose it with the file. A reference the
latest parent already named is accepted again and its child is fetched again. Only
the recovery reset on key removal forgets files, floors and references.

Every accepted document must also satisfy `issued ≤ now + 300 s` (`Clock`) and
`now < expires` (`Expired(role)`); there is no override (decision 6). Checks run in
the order above, so each input has exactly one defined result.

**Persisting (contract for the integration).** `update` returns `Update { state,
result }`; both `Update` and `TrustedState` are `#[must_use]`. `state` is ALWAYS the
state to persist, whatever `result` is: it carries every step TUF persists at once
even when a later step fails (each accepted root, the recovery reset, the accepted
timestamp, the accepted snapshot), and equals the previous state when nothing was
accepted. A caller that saves only on success would let a hidden `root/N+1.json`
bring back revoked keys or a missing targets file re-open a replay of the older
release. After a failure at targets the state holds a newer timestamp and snapshot
than targets: valid, with no usable targets (`NoMetadata`) until an update completes.

**Trusted state** (`TrustedState::to_bytes`/`load`, at most 24 MiB, JSON):
`{"type":"spam-repository-state","spec":1,"root":ROOTFILE,"recovery":{"timestamp":
[HEX64,…],"snapshot":[HEX64,…]},"floors":{"timestamp":F,"snapshot":F,"targets":F},
"files":{"timestamp":FILE|null,"snapshot":FILE|null,"targets":FILE|null},
"references":{"snapshot":R|null,"targets":R|null}}` where each file is the exact
metadata file as a JSON string (the latest accepted file of that role),
`F = {"version":V,"issued":T}` (version 0 = none, then issued 0) and `R` is the
snapshot (targets) reference the latest accepted timestamp (snapshot) named, in the
form of the metadata references: `{"version":V,"length":L,"sha256":HEX64}`. A
reference outlives its parent file when a root change drops that file; only the
recovery reset forgets it (D-091). `to_bytes` always writes `references`; a state
without it (written by an earlier build) is read as having, for each child, the
reference its stored parent file names, or `null`, and those derived references are
checked like stored ones. The state is untrusted input on load; anything
wrong is `State`. Checked: the exact format and bounds; the stored root file against
its OWN key list and threshold only (nothing older is kept to chain it to); the
recovery key lists (1–32 distinct keys each); every stored file against the stored
root's thresholds and name, at exactly its floor's version, with an `issued` time
not above the floor; each reference as a metadata reference (version ≥ 1, length 1
to the role's file bound), equal to the one a stored parent file names, present only
once the parent role has a floor, not below the child's floor and, at the stored
child's version, describing that very file. Not checked on load:
the clock and expiry, which `targets` and `update` check against the time they are
given. `TrustedState::current()` is the stored triple only when the timestamp lists
exactly the snapshot and it exactly the targets file; `targets(now)` returns its
targets only while the clock is plausible and root, timestamp, snapshot and targets
are all unexpired. `last_targets()` is the latest accepted targets document even if
not current or expired, for selection only (never to install from).

**Packages.** `repository::check_package` accepts an archive only if its length and
SHA-256 equal the entry (`PackageLength`, `PackageDigest`), its `.slpkg` signature
verifies with one of the entry's publisher keys (`PackageKey`), and its signed
package metadata repeats the entry's name, version, architectures, dependency
arrays, `provides`, `conflicts` and description exactly (`PackageMismatch`). A malformed archive
signed by a named key gives `Package(error)`. `fetch_package` reads a relative
location through the transport (bounded by the listed length); a full URL is
`Location` in this library function, and the commands refuse it as `unsupported`
before any request (D-118 171.b). `repository::describe` builds an entry from a signed
archive for repository tooling.

**Selection** (decisions 7, 8 and 11): `repository::select(sources, name,
architecture)` takes every configured repository in configuration order as
`Source::Verified(targets)` (from `TrustedState::targets(now)`) or
`Source::Unavailable { reason, last }` (its update failed or its metadata is
unusable; `last` from `TrustedState::last_targets()`), and returns:
- `Found(i, entries)`: repository `i` is the first whose verified targets list
  `name` for `architecture` (an entry listing it or `any`); its entries usable on
  that architecture, newest first. It wins entirely: later repositories are not
  consulted, even with newer versions. A repository that has the name only for
  other architectures is skipped. Only package names count, never `provides`.
- `Unsupported(i)`: the first repository with the name lists it only in skipped
  entries (a kind this version does not read).
- `Unavailable(i, reason)`: repository `i`, before any winner, is unavailable and
  its last trusted targets listed `name` (for the architecture, or in a skipped
  entry), or it has no last trusted targets at all, so its names are unknown
  (assumption recorded in D-091). An unavailable repository whose last targets did
  not list the name is passed over. The policy is the one function
  `unavailable_blocks`.
- `Absent`: no repository lists the name.

**Transport.** `Transport::fetch(path, max)` returns bytes, `NotFound`, `TooLarge`,
`Refused` or `Io(errno)`. `LocalDirectory` opens an absolute path and every file path
component by component with `O_NOFOLLOW`, refuses `.`/`..` components and symlinks,
opens the file once with `O_NONBLOCK` (a FIFO cannot hang it), refuses anything but
a regular file (FIFOs, devices, directories) and reads at most `max` bytes through
that same descriptor. Hard-linked files are accepted (decision 12). Repository files
need no particular owner: trust comes only from signatures.

**Generation.** `repo_sign::sign(document, seeds)` writes a signed file from a
document value and caller-supplied Ed25519 seeds, refusing any document the reader
would refuse; `repo_sign::add_signature` adds one more key holder's signature. The
library never generates, stores or looks for private keys (decision 5).

**Integration:** the consumer commands, per-scope configuration and state files
and the persisting of `Update::state` after every update are in the next section
(D-114); the publisher commands and key files in "Publishing a repository"
(D-116); HTTP repositories in "HTTP repositories" (D-118); HTTPS repositories in
"HTTPS repositories" (D-120). See D-139 for paired recipes.

Tests: `spam-unit` has named cases for every role's valid and malformed input,
thresholds, each acceptance criterion 9 result above, hash bootstrap, persisted
progress and replays after reload, equal versions, recovery on removal only, root
walks to the 1,024 bound, selection and the local transport; `spam-fuzz` adds 12,000
generated inputs per role document, 12,000 trusted states, 12,000 multi-update
scenarios checked against an oracle written from TUF's numbered steps (result and
exact persisted state after every call), 12,000 selections against an oracle of the
owner's rules, and one bit flipped in every byte of every role file of a repository
in which each signature is needed, plus every byte of snapshot and targets with the
listings above re-signed.

### Repository commands and install by name (Stage 8 #9 part 2, D-114)

The owner's answers of 2026-12-07 are recorded in D-114. Examples (the root file's
SHA-256 comes from a trusted place, for example the repository's publisher):

```sh
spam repo add main /srv/slopinux-repo --root-sha256 4c56…858e   # verify, update, record
spam repo list                         # order, status, versions, entries, expiry
spam update                            # = spam repo update: refresh every repository
spam repo update main                  # refresh one
spam search editor                     # names and descriptions, any case
spam info hello                        # not installed: the repository's entry
spam install hello                     # newest release, dependencies from repositories
spam install hello@1.2 --profile work  # any NAME[@SPEC], scope and profile
spam repo remove main                  # installed packages stay; its trusted state is kept
spam repo remove --forget main         # forget it entirely: the next add starts fresh
spam --system repo add main /srv/slopinux-repo --root-sha256 4c56…858e   # as root
```

**Configuration per scope** (decisions 3 and 4). Each scope (user, system, or a
`--root` state) has its own ordered repository list and trusted metadata, used by
every profile of that scope and changed only by `spam repo` commands; the user
scope never uses the system scope's repositories, nor the reverse. Order is the
order of `repo add`; the first repository that has a name wins entirely (D-091
decisions 7, 11, 14); to reorder, remove and add again (with the same root
fingerprint the add resumes from the kept trusted state, see `repo remove` below). A repository URL is an
absolute local directory (stored normalised; `.`/`..` components, relative paths and
other schemes are refused) or, since D-118, an `http://` URL ("HTTP repositories"
below), or since D-120 an `https://` URL with `--ca FILE` ("HTTPS repositories"
below).
At most 16 repositories per scope.

**Layout** (in the scope's state directory, with its owner and modes: user 0700/0600,
system root 0755/0644):

```text
STATE/
├── repositories/
│   ├── list.json          the ordered list and the retained states of removed
│   │                      repositories (format 2, below); replaced atomically
│   ├── s-<32 hex>.json    a trusted metadata state (TrustedState, D-091), written once
│   │                      (single-link regular file, the scope's owner and mode);
│   │                      deleted after a successful update once no list names it
│   └── .tmp-<32 hex>      an interrupted write (spam check removes it)
└── cache/
    └── <SHA-256>.slpkg    a verified archive, kept until spam cache clean (D-138)
```

`list.json`: `{"format":2,"repositories":[{"name":N,"url":URL,"mirrors":[…],"ca":null,
"root_sha256":HEX,"state":"s-…","state_sha256":HEX,"checked":UNIX,"result":R},…],
"retained":[{"name":N,"root_sha256":HEX,"state":"s-…","state_sha256":HEX},…]}`,
exact fields (`state_sha256` is the SHA-256 of the named state file, checked on
every load; `url` a directory or an `http://` URL, `mirrors` and `ca` as in "HTTP
repositories" below, D-118; format 1, without `retained`, and a format 2 list
written without `mirrors` and `ca` are still read), at most 64 KiB, 16 repositories and
16 retained states, names and state files unique, a retained name and root never
equal to a configured one, `result` = `ok` or the code of the error that ended the
last update (`expired:timestamp`, `signature:targets`, `rollback:snapshot`,
`transport:root:not-found`, `binding:targets`, `root-rotation`, `clock`, …; every
D-091 error has one code, which reads back to it). The list is the only file ever
replaced, and its rename is the single commit point of `repo add`, `repo remove`
and `repo update`: a new state is written and synced under a new name first. After
the commit of a `repo add`, or of a `repo update` in which at least one repository
updated successfully, every `s-*.json` the committed list (configured and retained)
does not name and that is a plain file of the scope's owner and mode is deleted
(owners' answer of 2026-12-07; checkpoint `repo-state-removed` per file); a kill
or error there leaves unnamed files for the next successful update (an error ends
the command with code `cleanup`: the change itself is committed). A failed update
deletes nothing. An update that changes nothing writes no new state. The cache is shared by the
scope's profiles and named by the archive's signed SHA-256.

**Commands.**

- `repo add NAME DIR|URL --root-sha256 HEX [--mirror URL …]` (64 lowercase hex
  digits; required; an `http://` URL and mirrors since D-118):
  bootstraps trust from the root metadata file with that SHA-256 (D-091 decision
  3), runs a complete first update, and only then creates the state directory,
  takes the scope lock and commits. Any failure adds nothing and creates nothing
  (answer 1). When a removed repository of that name and root fingerprint has a
  retained state, the add loads it (validated like any state) and runs the first
  update from it instead of the root file, so its rollback protection is kept: a
  replayed older release is refused (`repository`, rollback). A retained state of
  another root fingerprint is not used and stays. A retained state that cannot be
  used never blocks the add: it starts fresh, says why (JSON `warning`, human
  `note:` line) and the retained entry is dropped. JSON `resumed` says whether it
  resumed. An existing name is `exists`. Checkpoints: `locked`,
  `repo-state-written`, `repo-list-written`, `before-commit`, `committed`,
  `commit-synced`, then one `repo-state-removed` per deleted state.
- `repo remove NAME`: removes it from the list (`not-found` if absent); installed
  packages, their records (which keep the repository's name) and the cache stay.
  Its trusted state is kept in the list's `retained` (one copy, the current one),
  so `repo add` with the same root fingerprint resumes from it (owners' answer of
  2026-12-07); the output says so (JSON `retained: true`). A state that cannot be
  used is not kept (`retained: false`): adding the repository again then starts
  fresh from the root file with no version floors, so whoever controls the
  directory can serve any older unexpired release. A CA file deletion that fails
  after the commit ends with `cleanup`; the removal stands and the next successful
  update deletes the copy. At most 16 states are retained;
  a 17th removal drops the oldest and says so (JSON `dropped`) (owners' answer 164.a,
  relayed by the project member who forwards the owners' decisions, 2026-12-11). Checkpoints: `locked`,
  `repo-list-written`, `before-commit`, `committed`, `commit-synced`.
- `repo remove --forget NAME` (owners' answer 166.b, same source; the details below
  are the agent's choices awaiting the owners, D-114 round 4): the client forgets
  NAME entirely, so a repository whose remembered state can never be satisfied
  again (for example the publisher restored an old backup) can be added under the
  same name; that add starts fresh from the root file, without rollback protection.
  A configured NAME is removed without keeping its state, and every remembered
  state of NAME (any root fingerprint) is dropped, in one list commit; then the
  state files no list names are deleted, as after `repo add`. Installed packages,
  their records and the cache stay. Other repositories' remembered states are
  untouched. A name neither configured nor remembered is `not-found`. JSON:
  `removed` (it was configured), `forgotten` (remembered states dropped),
  `retained: false`, `dropped: null`. Checkpoints: `locked`, `repo-list-written`,
  `before-commit`, `committed`, `commit-synced`, then one `repo-state-removed` per
  deleted state.
- `repo update [NAME]`, `update [NAME]`: runs the TUF update of each (or the named)
  repository and persists every resulting state together with its result in one
  list commit, also after a failure (D-091 "Persisting"). It prints the report;
  when an update failed it then exits 1 with error code `repository` naming each
  failure. Metadata is refreshed only here (decision 5). Checkpoints: `locked`, one
  `repo-state-written` per changed state, `repo-list-written`, `before-commit`,
  `committed`, `commit-synced`, then one `repo-state-removed` per deleted state.
- `repo list`: per repository `name`, `url`, `mirrors` (D-118), `root_sha256`, `status` (`ok`,
  `unavailable`, or `damaged` when its state file cannot be used), `reason` and `message` (why unavailable), `last_update` (the
  stored result), `checked`, `versions` (`root`, `timestamp`, `snapshot`,
  `targets`), `packages` (entries in the last trusted targets) and `expires` (the
  earliest expiry of the current metadata). Human: one line per repository.
- `search TEXT`: every entry usable on x86_64 whose name or description contains
  TEXT, compared after Unicode lower-casing (decision 8), over all repositories of
  the scope in order; per repository and name the newest version (a release
  preferred), all `versions`, `repository` and `description`. A repository that is
  unavailable now is skipped and listed under `skipped` with its reason (open
  question 8). JSON: `{"results":[…],"skipped":[…],"removed":[…]}` (`removed`: D-130);
  no match is not an error.
- `info NAME[@SPEC]`: an installed package as before, now with `installed: true`
  and `repository`; a package that is not installed shows the entry `install`
  would choose from the repository selection would use (open question 6):
  `installed: false`, `repository`, `description`, `architecture`, `url`, `length`,
  `sha256`, `keys`, the dependency arrays, `provides`, `conflicts`, `versions`.
- `install NAME[@SPEC]` without `--with`: see below. `install FILE` and `install
  NAME --with FILE` never consult repositories (open question 4).

**Install by name.** The requested name is looked up with D-091's selection
(available repositories in order; an unavailable one stops it with `unavailable`
when it listed the name or its names are unknown; a name listed only as a recipe is
`unsupported`), and the version is chosen first among its entries and the installed
versions (bare NAME: newest release; a series: its newest member, a release
preferred; an exact version; an installed archive of the same version wins). The
choice uses the versions alone: only the chosen version's entries are read for
their dependency arrays, so a malformed dependency or `provides` string in another
version's entry refuses nothing, while one in the chosen version's entry refuses
the install, with no fall-back to another version (owners' answer 190.b, relayed by the project member who forwards the owners' decisions, 2026-12-11;
D-114 rounds 3 and 4).
Discovery then starts from that version's runtime requirements (optional ones too
with `--with-optional`) and looks up every required name that no installed package
*of that name* satisfies; an entry of it is followed (becomes a candidate and has
its own requirements looked up) only when its version satisfies a requirement on
that name from the chosen version or from an entry already followed (maintainer
finding P2, D-114 round 2). So an unavailable repository holding a dependency of a
version that cannot be chosen never blocks the install; one holding a dependency
of the chosen version, or of a followed entry, still does. A
requirement on a name a repository lists as a package is then satisfied only by a
package of that name (the winning repository's, or an installed one), never by
another package's capability, from any repository or installed (D-091 decision 7;
D-114 open question A, reading (a)); an installed package that only provides the
name does not stop its lookup. A requirement naming a capability that no repository
lists as a package is never looked up (`provides` never counts, open question 9)
and is satisfied by any candidate that provides it. The
resolver (D-089/D-090) then picks, among installed versions and the followed
entries, using each entry's signed metadata only: the root is the chosen version,
dependencies prefer installed packages, then newer versions. Only the
chosen archives are fetched: from the cache if it holds the SHA-256 (verified
again), otherwise read from the repository directory (bounded by the signed length,
no-follow) and accepted only if `repository::check_package` passes. A cached file
that is a plain file of the scope's owner and mode but fails the check is deleted
and the archive fetched again (owners' answer of 2026-12-07), by an install that
will commit; a dry run leaves it and reads the repository's copy; a second failure
is the ordinary `untrusted`. Any other entry under that name (a symbolic link, a
hard link, a device, a socket, another owner or mode) is refused and left in place. Then the usual
permission rules (D-097, D-093 decision 10), file-conflict, alias and link checks
and the one generation switch apply; new archives are written to the cache at commit
time, before staging (checkpoint `cache-written` per archive). A dry run fetches
into memory and writes nothing. The repository's metadata must be current: a
repository whose last update failed or whose metadata has expired is unavailable
until `repo update` succeeds (decision 5, answer 2). Bounds: 512 candidates
(installed versions, the requested name's entries and the followed entries
together, one error), 128 MiB of archives per install. The install holds the scope lock from planning to
commit. Records note their repository (database format 4).

**Damaged state.** A state file that is missing, a symbolic link, a hard link, not
a regular file, of another owner or mode, of another SHA-256 than the list
recorded, not a valid trusted state, or of another repository makes that
repository *damaged*: `repo list` shows it with the file and the remedy (remove and
add again, including `--ca FILE` for HTTPS, which starts fresh and so forgets its rollback protection; D-114
answer C); like a
never-updated repository it blocks every name after it (`unavailable`); `search`
skips it; `repo update` updates the others and reports it (exit 1); `repo remove`
works and keeps nothing of it; `check` fails `invalid` naming it. A retained state
that cannot be used also fails `check`, and `repo add` of that name and root starts
fresh and drops it. Read-only commands read the list again
(up to three times) when a state it names is missing before calling it damaged.

**Terminal-safe output.** Every human-readable line writes each control character
(Unicode Cc), format character (Cf: bidirectional overrides, zero-width
characters, the byte-order mark, …) and line or paragraph separator (Zl, Zp) as
`\u{X}` (lowercase hex); other text, backslashes included, is unchanged. Every
embedded name, path and message is escaped as one line before lines are joined,
so a line break in it prints as `\u{a}` and cannot start a forged line; only
line breaks SPAM itself adds between human output lines stay real, and standard
error messages are one line. `--json` output keeps the original text and writes
the same characters as JSON `\uXXXX` escapes, so it decodes to the original text.
The metadata rules still accept such characters (a format change would be the
owner's decision).

**Errors** (exit 1 unless stated): `repository` (metadata verification failed at
add or update; the message names the D-091 result), `unavailable`, `untrusted` (an
archive failed its check: length, SHA-256, publisher key or repeated metadata,
or an unsafe cached entry; nothing is installed), `cleanup` (deleting superseded
trusted-state or CA files failed after the commit),
`fetch` (reading an archive failed), `unsupported`, `exists`, `not-found`,
`invalid` (a damaged list or state, the bounds). Usage errors (exit 2): a missing
or malformed `--root-sha256`, `--root-sha256` outside `repo add`, `http://` and
`https://`, relative or dotted directories, invalid names, `--profile` or
`--dry-run` with a repository command, an empty search text, extra operands.

**Locking.** Changes take the scope lock (`busy` while another `spam` holds it).
`repo list` and `search` never take it: they read the list once and the immutable
states it names; `info` first reads the installed packages, which takes the lock as
every installed query by the scope's owner does. An ordinary user may run `repo
list`, `search` and `info` on the system scope (D-093 answer I) and is refused every
change (`permission`).

**`spam check`** also checks, for the scope's owner, the list, every state it names,
configured or retained (it must load and belong to that repository), the owner, mode and type of every
state and cached file, and every cached archive against the SHA-256 in its name
(linear in the cache size: 20.5 MB in 0.1 s under Rosetta)
(`modified` on a mismatch: such a file is never installed; the next install that
needs it deletes it and fetches it again, `check` itself deletes nothing). It removes `.tmp-` files
of interrupted writes in `repositories/` and `cache/` (JSON `removed`, human line
"removed interrupted writes"); a `.tmp-` entry that is not a plain file of the
scope's owner is reported (`modified`) and left alone. After an error
or a kill at any checkpoint the list and the cache are consistent and `check`
passes (tested at every checkpoint).

**`spam cache clean [--dry-run] [--yes]`** (Stage 8 #12 part 7, D-138; owners'
answer 5: downloaded archives and build caches only) removes the scope's cached
archives (`cache/<SHA-256>.slpkg`) and interrupted writes (`cache/.tmp-` followed
by 32 hex digits of either case, as `spam check` matches them), cached user
builds (`build-cache/KEY.slpkg`) and interrupted writes in that directory
(`.spam-build-` followed by 32 lowercase hex digits), and
nothing else: not the repository list or trusted states, the store, profiles,
generations, pending pointers, the lock or the cache directory itself. The cache is
the scope's, shared by its profiles: `--profile` is a usage error. With anything to
remove it needs `--yes`, also with `--dry-run` (`confirm`), as `profile remove`;
an absent or empty cache needs none. Nothing is created, except that a real run in
an existing state directory without a `.lock` creates it (as `check` and `repo
update` do); an absent state directory stays absent. A real run takes the
scope lock (`busy` while an install or another change holds it; every writer of
the download cache holds it); a dry run takes none, so it shows a moment that may already
have passed: a name that vanishes between its listing and its inspection is left
out of a dry run, while in a real run it is an error (`io`) and nothing is removed. Every entry is inspected (`lstat`, never
opened or followed) before anything is removed: another name, a symbolic link, a
directory, a FIFO, a device or socket, a hard link, another owner, an archive of
another mode, or a cache directory that is a link, not a directory, of another
owner or mode refuses the whole command (`modified`, the entry named) and nothing is
removed. A cache directory with more than 32,768 entries (the most spam reads from
one directory) is refused (`invalid`, the message names the directory, the limit
and what to do: move files out by hand) and nothing is removed. Each file goes
with one `unlinkat` after its device and inode are checked again; checkpoints
`locked` (not in a dry run), `cache-listed`, `checked`, `cache-file-removed` per
file, `cache-synced`; after a kill some files are gone and the rest stay, which every
command accepts. JSON: `changed`, `dry_run`, `would_change`, `plan` (entries
`{"action":"remove-cached-archive"|"remove-interrupted-write","path":"cache/NAME",
"size":N}`), `files`, `bytes`, `path`, `scope`. Only root cleans the system scope;
an ordinary user is refused (`permission`) even a dry run of it, as other dry runs
of system-scope changes on this version.
For cached builds the action is `remove-cached-build`, plan paths start
with `build-cache/`, and the summary path is the common state directory.
The scope lock and a nonblocking build-cache directory lock protect removal.
Builds wait for that directory lock only for lookup and publication; cleanup
returns `busy` if it is held. Upgrade older writers before cleaning. A running script
can populate it again after cleanup. The work area `STATE/build/` stays intact.

```text
$ spam cache clean --root STATE
spam: spam cache clean would remove 2 file(s) (7551 bytes) from STATE/cache; cached builds must be rebuilt; an install fetches a removed archive again from its repository, which may no longer serve it; pass --yes to remove them (spam cache clean --dry-run --yes lists them)
$ spam cache clean --yes --root STATE
plan: [{"action":"remove-cached-archive","path":"cache/3a6648e0….slpkg","size":3770},{"action":"remove-cached-archive","path":"cache/f13fd1f8….slpkg","size":3781}]
cache clean complete: removed 2 file(s) (7551 bytes) from STATE/cache
```

(a test state with `hello` 1.0.0 and `libgreet` installed; digests shortened.)


Tests: `spam-unit` (`repo-config-cases`: list format, codes, URLs, discovery, list,
state and cache files), `spam-fuzz` (lists, codes, repository command lines),
`spam-core` (`scripts/tests/spam-repo-test.py`, `spam-repo-rules-test.py` and
`spam-cache-clean-test.py`), `spam-unit` `cache-clean-cases` and
`run-test-spam-repo`; see
TESTING.md.

### Publishing a repository (Stage 8 #9 part 3, D-116)

The owner's answers of 2026-12-07 are in D-116: the commands live under `spam repo`
(`create`, `publish`, `sign`, `rotate-key`), `spam key generate FILE` writes a
private key (0600) and `FILE.pub`, and every expiry date is given explicitly, with no
defaults. These commands act only on the directory and the key files you name: no
scope, profile or state is involved, they behave the same for every user (as root
the files are simply root's), and `--user`, `--system`, `--root`, `--profile` and
`--dry-run` are refused. Dates are `YYYY-MM-DDTHH:MM:SSZ` (UTC). Slopinux crypto has
had no independent review; do not treat these repositories as secure.
The project's own live test repository, its client commands, its key location
(no offline backup has been made) and the package signing-key format are
described in [LIVE-REPO.md](LIVE-REPO.md).

**A publisher's walk-through** (one key per role plus a package key, as most
repositories need):

```sh
mkdir -m 700 ~/keys                         # outside any repository or SPAM state
for r in root timestamp snapshot targets packages; do spam key generate ~/keys/$r; done
spam repo create /srv/repo --name main \
    --role-key root=~/keys/root.pub --role-key timestamp=~/keys/timestamp.pub \
    --role-key snapshot=~/keys/snapshot.pub --role-key targets=~/keys/targets.pub \
    --expires root=2028-01-01T00:00:00Z --expires targets=2027-06-01T00:00:00Z \
    --expires snapshot=2027-01-01T00:00:00Z --expires timestamp=2026-12-31T00:00:00Z \
    --signing-key ~/keys/root --signing-key ~/keys/timestamp \
    --signing-key ~/keys/snapshot --signing-key ~/keys/targets
# prints: clients add the repository with: spam repo add main /srv/repo --root-sha256 HEX
# The archives are prepared trees packaged and signed with the package key:
spam package ./hello-1.0.0 --sign-key ~/keys/packages
spam package ./libgreet-1.0.0 --sign-key ~/keys/packages
spam repo publish /srv/repo hello-1.0.0-x86_64.slpkg libgreet-1.0.0-x86_64.slpkg --root-sha256 HEX \
    --publisher-key ~/keys/packages.pub \
    --expires targets=2027-06-01T00:00:00Z --expires snapshot=2027-01-01T00:00:00Z \
    --expires timestamp=2026-12-31T00:00:00Z \
    --signing-key ~/keys/targets --signing-key ~/keys/snapshot --signing-key ~/keys/timestamp
# before the timestamp expires (clients refuse expired metadata):
spam repo sign /srv/repo --root-sha256 HEX --expires timestamp=2027-01-31T00:00:00Z \
    --signing-key ~/keys/timestamp
# replace a key (here targets; also how a compromised key is revoked):
spam key generate ~/keys/targets2
spam repo rotate-key /srv/repo --root-sha256 HEX --role targets \
    --old ~/keys/targets.pub --new ~/keys/targets2.pub \
    --expires root=2028-01-01T00:00:00Z --expires targets=2027-06-01T00:00:00Z \
    --expires snapshot=2027-01-01T00:00:00Z --expires timestamp=2026-12-31T00:00:00Z \
    --signing-key ~/keys/root --signing-key ~/keys/targets --signing-key ~/keys/targets2 \
    --signing-key ~/keys/snapshot --signing-key ~/keys/timestamp
```

Hand out the `spam repo add … --root-sha256 HEX` line through a trusted channel; the
same HEX (the SHA-256 of `metadata/root/1.json`) stays valid after rotations, and
every later command prints the newest root's fingerprint too. Packages are signed
`.slpkg` archives (made with `spam build` or `spam package`, D-133); `--publisher-key` is the
public key their signature must verify with.

**Commands.**

- `key generate FILE`: 32 bytes from the kernel (`getrandom`), `FILE` with mode 0600
  (never replaced, never widened) and `FILE.pub` (0644). Both are complete before they
  get their names, `FILE.pub` first, so an interrupted run leaves at most `FILE.pub`;
  the retry then says to remove it (D-233). Needs `O_TMPFILE` and
  hard links in that directory, and `/proc` before Linux 6.10.
  Prints the paths and the public key, never the private key. The private file is
  accepted wherever SPAM reads a private key: repository roles, `spam build
  --sign-key` and `spam package --sign-key` (D-116, D-146). Refuses a directory on
  the path that others can write, a symbolic link in the path, and a repository or
  SPAM state directory on the path (below).
- `repo create DIR --name NAME --role-key ROLE=FILE.pub … [--threshold ROLE=M …]
  --expires root=DATE --expires targets=DATE [--expires snapshot=DATE --expires
  timestamp=DATE] --signing-key FILE …`: a new or empty absolute DIR (created with
  0755 if missing); root version 1 and an empty release (targets, snapshot,
  timestamp version 1). Every role needs at least one key; a role with several keys
  needs `--threshold`; one key may serve only one role (answered 2026-12-07). The whole
  root threshold must sign in this run (the root file's SHA-256 is the
  fingerprint).
- `repo publish DIR FILE.slpkg|FILE.slrecipe … --root-sha256 HEX --publisher-key FILE.pub …
  --expires targets=DATE [--expires snapshot=DATE --expires timestamp=DATE]
  --signing-key FILE …`: new targets with one entry per archive (at most 64), each
  derived from the verified archive: name, version, description, architectures and
  dependency arrays from its own metadata, length and SHA-256 from its bytes, url
  `packages/<SHA-256>.slpkg` (the archive is copied there), and the one publisher key
  that signed it. A name and version the repository has for an overlapping
  architecture is refused before anything is signed (`exists`, answered 2026-12-07: even with identical bytes),
  by the library's targets rule (`repo_metadata::disjoint_architectures`: versions
  equal apart from build metadata are one version, `any` overlaps every
  architecture); an archive listing `any` beside other architectures, or one
  architecture twice, is `invalid`. Disjoint variants of one version publish, in
  one run or several. A name and version that `repo unpublish` removed is never
  published again (`exists`, naming the reason; answer 154.a, D-130). Snapshot and timestamp are signed in the same run when their
  dates and keys are given (answered 2026-12-07); otherwise the release waits.
  Include a `.slrecipe` operand to publish the recipe alongside its binary:

  ```sh
  spam repo publish "$repo" "$binary" "$recipe" --root-sha256 "$root" \
    --publisher-key "$binary_pub" --publisher-key "$recipe_pub" \
    --expires "targets=$expiry" --expires "snapshot=$expiry" --expires "timestamp=$expiry" \
    --signing-key "$targets_key" --signing-key "$snapshot_key" --signing-key "$timestamp_key"
  ```

  Each supplied publisher key is trusted for either archive kind. Only the
  actual signer is recorded per entry. A recipe requires a binary with the
  same name and exact version supporting its architecture, already present
  or in this command (either order). The publisher verifies the signed
  archive and copies it to `recipes/<SHA-256>.slrecipe`. `repo sign` verifies
  new recipe files again before resuming the release. Both commands report
  additions under `recipes` in JSON. `repo unpublish` withdraws the matching
  recipe references with the binary version; archives stay until explicit
  `repo clean` (see below). Use upgraded writers for all operations on repositories
  with recipes. Check the web server and catalog support this kind before use.
- `repo sign DIR --root-sha256 HEX [--expires ROLE=DATE …] [--signing-key FILE …]`:
  with a pending release (below), adds the given keys' signatures, creates the
  documents whose dates are given, and puts the release in place once complete
  (with no options it only shows what is missing, or finishes an interrupted
  command). Without one, it renews the roles whose dates are given: new versions,
  same content; renewing targets also needs snapshot and timestamp dates, renewing
  snapshot a timestamp date (or they wait for a later `sign`).
- `repo rotate-key DIR --root-sha256 HEX --role ROLE --old OLD.pub --new NEW.pub
  --expires root=DATE [--expires ROLE=DATE …] --signing-key FILE …`: root version N+1
  with OLD replaced by NEW in ROLE, threshold unchanged (answered 2026-12-07). The new
  root must be signed by the old and the new root threshold (TUF). For timestamp,
  snapshot or targets, that role's metadata (and what references it) gets a new
  version signed by the new key; give the old key too when you have it, so that
  clients that have not yet seen the new root accept the transition seamlessly.
  **A lost key** (owners' answer, 2026-12-07): leave out the old key; the root keys
  sign the change, as in TUF, and clients that update follow the new root. A client
  that updates in the moment between the new `repository.json` and the new root
  file gets a signature error for that role once and succeeds on its next update.
  A lost root key can only be replaced with the threshold of the remaining root
  keys; with a single root key that is lost, the repository cannot be recovered.
  Revoking a key means rotating away from it (answered): clients that walked to the
  new root ignore its signatures, and a removed timestamp or snapshot key makes them
  forget their trusted files (D-091).

**Output** (`--json`): `repository`, `directory`, `committed`, `pending`,
`root_sha256` and `root_version` (the newest root file in place), `add_command`,
`roles` (per role: `role`, `version`, `created`, `issued`, `expires`, `complete`,
`thresholds` with `threshold`, `signatures`, `keys`, `signed`), `added` (per entry:
`name`, `version`, `architecture`, `url`, `length`, `sha256`, `keys`) and `removed`
(leftovers of an interrupted run). `key generate`: `private_key`,
`public_key_file`, `public_key`. Human output says the same in lines.

**Before anything is put in place** a complete release is read with the client's
own update code twice, as a client of the previous release and as a newly added
one, at the current time; if either would refuse it the command refuses and changes
nothing, with one exception below. A pending release's plan must also be the one its
command made (a key rotation of role R plans exactly root, R and what references R).
A pending release whose stored metadata expired while it waited cannot be re-dated:
remove `DIR/pending`, and any versioned files the message names that the release
already wrote, and run the command again. The exception: once its publication has
started (`repository.json` or its new root file is in place) it is not given up;
`repo sign` puts its signed files in place as they are and fails `expired`, naming
the `repo sign --expires ROLE=DATE …` renewal and the keys it needs (D-116 round 4;
the owners' answer 194.a, relayed by the project member who forwards the owners' decisions, 2026-12-11).

**Errors** (exit 1 unless stated): `expired` (clients would refuse the result: the
message names the role, its date and what to do), `incomplete` (the release is kept in
`DIR/pending`; the report on stdout says which role needs how many more signatures
or is still to be created), `pending` (another command found a pending release),
`busy` (another publisher command locks `DIR`), `repository` (unsafe owner or mode, the directory's
metadata does not verify from `--root-sha256`, a file newer than the entry point
references, or a pending release that SPAM did not make), `untrusted` (an archive
not signed by a given publisher key, or invalid), `exists`, `invalid` (unsafe key
files, expiry not in the future, one key in two roles, a role at the largest version), `clock` (this computer's
clock is more than 300 s behind the newest metadata), `io`; usage errors exit 2.

**Key files.** Private: `slopinux-ed25519-private-key-v1` LF, the 32-byte Ed25519
seed as 64 lowercase hex digits, LF (97 bytes). Public: 64 lowercase hex digits and LF
(what `spam install --key` reads; publisher commands accept only this form). A
private key is read only if every directory on its path is owned by root or you and
not writable by others (a root-owned sticky directory such as /tmp is allowed),
there is no symbolic link on the path, and the file is a single-link regular file of
97 bytes owned by you with mode 0600 or 0400, including no special bits.
Publisher and build signing keys, private state directories (exactly 0700)
and the scope lock (0600) must have no extended POSIX access ACL, even if
masked. SPAM checks the open descriptor, including a newly generated private
key before writing its bytes. If generation fails due to an inherited ACL,
check the parent directory's default ACL. On filesystems without ACL support
the mode check suffices; other ACL lookup errors fail closed.
A key on a path that runs through a
repository (`repository.json`, `metadata/root/1.json` or `pending/plan.json`), a
SPAM state directory (`.lock` beside `profiles`, `repositories`, `store` or `cache`)
or the directory a command writes is refused; keys copied there later, bind mounts
and directories that become repositories later are not detected. Key bytes are
wiped from memory after use (`slop_wipe`) and never printed.

**Thresholds signed separately.** A release whose thresholds are not all met is kept
in `DIR/pending/` (`plan.json`, `base.json` and the role files; clients never read
them) and every other command refuses until it is complete. Each holder then runs
`spam repo sign DIR --root-sha256 HEX --signing-key THEIR-KEY`; the snapshot can only
be made once the targets file is complete (it covers its signatures), so the holder
of the snapshot and timestamp keys runs `spam repo sign … --expires snapshot=DATE
--expires timestamp=DATE` last. `sign` checks the pending release against the
verified repository before adding anything (versions, kept entries, verified
archives, key changes, references, and a signature by a holder already present).
To abandon a pending release, remove `DIR/pending` before its commit has started
(the report then still says `pending: true` and `repository.json` is unchanged).

**Write order.** Archives; the pending release (the write-ahead record); new
versioned targets and snapshot files; `repository.json`; the new root file; then
`pending/` is removed. Each file is written under a temporary name, synced, renamed
and its directory synced. Clients therefore see the complete old or the complete new
release at every moment (they find a new root by its existence, so it comes last,
and the files before it verify under both roots; after a lost-key rotation, which
has no old key's signature, only under the new one, so a client updating in that
moment sees one signature error). An interrupted command leaves
`pending/`; `spam repo sign DIR --root-sha256 HEX` finishes it. The fingerprint of
an interrupted `create` is the SHA-256 of `DIR/pending/root.json`.

**Publisher directory:** `DIR` must not be `/`. It must belong to the publishing
user (root when publishing as root) and must not be writable by group or others.
0755 works. The publisher locks the directory itself; clients can still read it.
Stop older publishers before upgrading all writers: their `.lock` file does not
coordinate with the directory lock. A leftover `.lock` can stay in place.

**Layout added to a repository:** `packages/<SHA-256>.slpkg`, and while a
release is pending `pending/`. Directories 0755, files 0644.

**Limits:** archives as for packages (128 MiB), 64 archives and 64 signing keys per
command, 32 keys per role, 8 publisher keys; the metadata bounds of D-091 (a targets
file over 8 MiB or 16,384 entries is refused). Not supported:
changing thresholds or the number of keys, one key in several roles, HTTP upload
(#10); packages are built by `spam build` and `spam package` (D-133), not by the
publisher commands. A `repository.json` replaced by an older, validly
signed one with no newer files left behind is not noticed by the publisher (clients
refuse it as a rollback; SPAM keeps no publisher state).

Tests: `spam-unit` (`publish-cases`), `spam-fuzz` (dates, key files, plans,
publisher command lines, failure-injected publisher sequences), `spam-core`
(`scripts/tests/spam-publish-test.py`) and `run-test-spam-publish`; see
TESTING.md.

### Removing packages from a repository (Stage 8 #9 part 4, D-130)

The owners' answers 152–161 of 2026-12-11 are in D-130. A removal is a release like a
publish: the same keys, thresholds, pending flow, checks, write order and errors as
"Publishing a repository" above (answer 157.a).

```sh
spam repo unpublish /srv/repo hello@1.0.0 --reason "crashes on start" --root-sha256 HEX \
    --expires targets=2027-06-01T00:00:00Z --expires snapshot=2027-01-01T00:00:00Z \
    --expires timestamp=2026-12-31T00:00:00Z \
    --signing-key ~/keys/targets --signing-key ~/keys/snapshot --signing-key ~/keys/timestamp
spam repo unpublish /srv/repo oldtool --all-versions --reason "no longer maintained" …
spam repo clean /srv/repo --root-sha256 HEX     # later: delete the removed archives
```

- `repo unpublish DIR NAME[@VERSION] … --reason TEXT [--all-versions]
  [--ignore-dependents] --root-sha256 HEX --expires targets=DATE [--expires
  snapshot=DATE --expires timestamp=DATE] --signing-key FILE …`: new targets without
  the named entries and with one removal record per removed entry, carrying the
  reason. Up to 64 operands (answer 160.a). `NAME@VERSION` is an exact version (no
  constraint) and removes every entry of equal precedence, on every architecture;
  a bare `NAME` removes every version and needs `--all-versions` (answer 152.c).
  `--reason` is required, 1–4,095 bytes (the command line's bound on any argument)
  without control characters, one for the
  whole run, and shown to clients (answer 161.b); treat it as public. Refused:
  an operand that matches no entry (`not-found`, naming earlier removals of it and
  their reasons); as usage errors (exit 2) an operand that only names entries
  another operand already removes, duplicate operands, a bare `NAME` without
  `--all-versions`, `--all-versions` with only `NAME@VERSION` operands, and
  `--expires root`; and removing what a remaining entry of the repository requires
  (`dependency`; runtime, build and optional requirements and provided capabilities
  count, even when another remaining version would satisfy them), unless
  `--ignore-dependents` is given (answer 156.a). A release never adds and removes
  packages at once.
- The archive stays at `packages/<SHA-256>.slpkg` (answer 153.c): a client in the
  middle of an update, or a mirror that is behind, can still fetch it.
  `repo clean DIR --root-sha256 HEX` is the separate step that deletes it: after
  verifying the repository from the fingerprint it deletes, for each removal record,
  the archive file of that digest when no package entry or skipped entry still names
  it. It takes no keys, changes no metadata, and is refused while a release is
  pending; a non-regular file at that path is left alone and reported. Checkpoint
  `archive-removed` after each deletion (unlink and directory sync).
- For a `.slrecipe` file, `repo clean` also requires an older targets document
  signed under the current targets policy pairing the recipe digest with
  that exact removed binary (name, version, architecture list and digest).
  It excludes current and skipped references and checks the file digest.
  Unsafe or damaged candidates appear under `left`. Files without evidence
  of withdrawal remain untouched, including after loss of history or key
  rotation. Keep the versioned targets files until cleanup is complete.
- `repo publish` and `repo sign` copy the removal records into every later targets
  file unchanged; a pending targets file that drops or edits a record, drops an
  entry without its record, or both adds and drops entries is refused
  (`repository`), and so is one that changes entries or records at all in a
  release whose plan lists root (a key rotation, a renewal that includes root, or
  `create`).
- **Co-signing.** The pending plan does not say which command made a release: a
  publish, a removal and a targets renewal all plan targets, snapshot and
  timestamp, so a holder of one targets key could put a removal (or an addition)
  into a pending targets renewal. Every publisher command that makes, signs or
  completes a release therefore reports what its targets file adds (`added`) and
  removes (`unpublished`, with the reasons) against the current targets, read from
  the file itself. Before adding your signature to someone else's pending release,
  run `spam repo sign DIR --root-sha256 HEX` without keys and read those lines.

**Output** (`--json`): every publisher command's report has `added` and
`unpublished` (per removal record the release adds: `name`, `version`,
`architecture`, `sha256`, `reason`); the human `removed …` line says the archive
stays until `spam repo clean`.
`repo clean`: `repository`, `directory`, `deleted` and `left` (paths under DIR)
and `removed` (leftovers of interrupted runs).

**Clients** (answers 155.b, 158.b, 161.b). Every reason is repository text and is
printed escaped like every other repository string.

- `spam update` / `repo update`: each repository row gets `disappeared`: packages
  installed (in any profile of the scope) from that repository that the targets
  before the update offered and the new targets do not, with `profile`, `name`,
  `version`, `repository` and `reason` (`null` when no removal record names it).
  Human output prints a `warning:` line each. The warning is given in the update in
  which the package disappears; `check` keeps reporting it afterwards.
  If the scope's `profiles/` exists but cannot be opened or enumerated, the
  update stops before fetching metadata rather than silently skipping this comparison.
- `spam check` warns (JSON `unpublished` with the same fields, also in `warnings`)
  about each installed package whose repository, configured and readable, no longer
  offers its name and version for this machine. The package stays installed and
  `check` still passes; a repository that cannot be read is skipped.
- `spam info NAME` of an installed package adds `removal` (`null`, or `repository`
  and `reason`; a damaged or unusable repository list leaves it `null` and the
  installed package's info still prints). For a name that is not installed, `info` adds `removed` (`version`,
  `architecture`, `reason`) from the chosen repository's records, and its not-found
  message names removed versions with their reasons, from the repository that
  holds the name only.
- A repository whose removal records name a package (on any architecture) keeps
  the name for selection (D-091 decision 7) when it offers no usable version of
  it: a later repository's package of that name is not chosen. `install` (also for
  a dependency, and also when a version is installed) and `info` stop with
  not-found naming the repository and each removed version with its reason. An
  unavailable repository blocks only the names its last targets listed as
  entries, not names it only removed (D-130 open question 3).
- `spam search TEXT` adds `removed`: the removal records whose name matches, with
  `name`, `version`, `repository` and `reason` (human `removed:` lines). Other
  removed versions are simply absent from the results, and `install NAME@VERSION`
  of one says not-found without the reason while its repository still offers
  other versions of the name.

Tests: `spam-unit` (`unpublish-cases`), `spam-fuzz` (removal records in targets
documents; removals in failure-injected publisher sequences), `spam-core`
(`scripts/tests/spam-unpublish-test.py`); see TESTING.md.

### History, rollback and clean (Stage 8 #12 part 1, D-131)

The owners' answers of 2026-12-06 and every agent's choice awaiting the owners are
recorded in D-131. Examples:

```sh
spam history                       # newest first; the current state on top
spam transaction list --json       # the same list (answer 3)
spam rollback --dry-run            # preview: back to the state before the current one
spam rollback                      # a NEW state equal to the previous one (answer 1)
spam rollback                      # ... and again: undoes the first rollback
spam rollback g-0123456789abcdef0123456789abcdef   # any state spam history lists
spam clean --dry-run --yes         # what clean would remove
spam clean --yes                   # keep the current state and the 3 before it
spam history --profile work        # every command works per profile and scope
```

**States.** Each generation published since #12 records the generation it
replaced in `generations/g-HEX/previous.json`
(`{"format":1,"previous":"g-HEX"}`, `null` for a profile's first state), written
with `database.json` before the pointer rename. The history of a profile is the
chain of these records from `current`, so (as long as nobody edits a record) it
lists only states that were really active; a generation an interrupted operation
abandoned is never a state. A
generation made by an earlier SPAM build has no record: the list ends there
(`earlier: "unrecorded"`). A state is named by its generation ID, the same text
every mutation returns as `generation`.

**`history` / `transaction list`** (read-only; an ordinary user may read the
system scope's history). JSON: an array, newest first, of `generation`, `current`,
`packages` (installed versions), `previous` (ID or null), `earlier` (`listed`,
`none` for the first state, `removed` when the previous generation directory no
longer exists, as after `clean`, `unrecorded`) and `changes`:
the plan entries (`install`, `replace`, `remove`, `default`, `pin`, `unpin`)
between that state and the one before it, or null when that one is not
available. Human output: one line per state, e.g.
`g-… (current) 3 package(s): remove beta@1.0.0`.

**A damaged history** refuses `history`, `transaction list`, `rollback` and
`clean` alike with `invalid` and a message naming the path (D-131 choices 16 and
18): a looping, malformed or symbolic-linked `previous.json`, a listed generation
that is a link or not a directory, or a listed state whose `database.json` is
missing, unreadable, invalid or names another generation. Nothing is hidden,
rolled back to across the damage, or removed.

**`rollback [ID]`** publishes a new generation whose database (records, reasons,
protection, optional selections, default versions and pins) equals the target
state's; without ID the target is the state before the current one, so a second
`rollback` undoes the first. It is an ordinary mutation: scope lock, audit of the
current state (`modified`), plan before staging, `--dry-run`, the publish
checkpoints, `~/.local/bin` by D-093's rules (a foreign entry at a name the
rollback newly provides: `conflict`). Every store object of the target state must
be present and unmodified (`not-found` / `modified`); nothing is reinstalled or
downloaded. `not-found`: an ID the history does not list (an abandoned or
removed generation), no state before the first one, a removed or unrecorded
previous state. A malformed ID is a usage error. Rolling back to the current
state changes nothing. JSON adds `"restored": ID`.

**`clean [--yes]`** (per profile) keeps the current state and the 3 listed states
before it and removes the older listed states. It never removes store objects,
generations the history does not list (reported as `unlisted`), or retired and
staged profiles. It needs `--yes` whenever it would remove something, also with
`--dry-run` (error `confirm`). JSON adds `kept` and `unlisted`; plan entries
`remove-state` (oldest first) and `finish-removal`. Before anything is removed,
every entry of `generations/` and every directory to be removed is inspected:
only generation IDs and `.clean-g-HEX` directories in `generations/`; only
`database.json`, `previous.json` (single-link regular files), `tree/` and
`aliases/` at a generation's top; only directories and symbolic links below;
every entry owned by the scope's owner and on the same file system. Anything else
refuses the whole clean (`modified`) with nothing removed. Links are removed with
`unlinkat`, never followed. Each state is renamed to `.clean-g-HEX` first (it
leaves the history with that one rename) and then removed; an interrupted removal
is finished by the next `clean`. Checkpoints: `locked`, `checked`, then
`generation-retired`, `generation-emptying` (after the first entry inside it is
removed) and `generation-removed` per state; a rollback has the
publish checkpoints of every other generation switch (12 for a profile with two
exact aliases, more with `~/.local/bin`).

**Limits:** `clean` reads at most 32,768 entries of `generations/`; above that it
refuses (`invalid`, nothing removed) and says so, while `history` and `check`
still work. Measured before D-121, `history` and `clean` took time that grew with
the square of the number of states, from sloplibc's old first-fit allocator
(measurements in D-131); D-121 bounds every allocator call, and they have not been
re-measured since.

**Unfinished:** Removing store objects no generation
uses, abandoned generations and retired profiles is left to the owners' answers on
D-131's questions.

### Development workflow

The pinned Rust toolchain is 1.96.0 with Clippy, no Cargo and no external crates.
Library modules go in `spam/src/`. Programs use the Makefile's `RUST_PROGRAM` macro
with `$(SPAM_RLIB)` and, when needed, `$(SLOPCRYPTO_LIB)` as its fourth argument.
Add each program's audit stamp to `all`, a Clippy target for every no_std crate
root, and comparisons to `scripts/tests/repro-test.sh`. Main functions use
`sloplibc::entry!` and take byte-string arguments; handle output errors. Keep FFI
identical to the hand-written C headers, and allocate the resolver's 64 KiB buffer
on the heap when adding HTTP (#10).

Makefile artifact targets are **absolute**: use a phony target or
`make "$PWD/build/..."`; a relative `make build/bin/...` can miss a rebuild.
Compiler-emitted helpers must come from C sloplibc with tests and a decision record;
never relax the ELF audit or supply them from compiler_builtins. Keep sysroot panic
path remapping and its audit tests. zsh does not word-split a multi-flag variable;
use explicit arguments for compiler experiments.

Use a feature branch and a PR; the owner merges protected `main`. Retarget stacked
PRs before deleting their base branches; never rebase pushed commits. Test parsers
with defined malformed-input errors, generated inputs with invariants, independent
oracles and deliberate broken variants that the tests demonstrably reject.
`make check` and `make run-tests` can run concurrently with separate BUILD
paths; record actual results in STATUS.md. Match KERNEL to the installed module
version. The experimental Rust-rewrite branch is not accepted; only its build/audit
pieces were taken in #75. The competing C sloppkg PR #78 is closed without merging;
#4 did not reuse its implementation. Follow-up #81 was resolved by the owners'
decision of 2026-12-16: appending `-N` packaging revisions is not supported because
SemVer reads them as pre-releases, no package revision field is added, and "Formats
and versions" above documents this. #79, #80 and #82 were fixed on `main`.

### HTTP client (Stage 8 #10 part 1, D-092)

A library only (`spam/src/{url,http_response,net,transport,http,download}.rs`); no
`spam` command uses it yet. `https://` is the next section (Stage 8 #13 part 5,
D-119). Owner decisions (D-092): at most **5 redirects** per request;
mirrors tried **in the configured order**; parallel downloads **in one process** on
non-blocking sockets with a validated concurrency (1–16; the product default is 5,
as in pacman, applied by the integration PR); a mirror whose content is wrong
**fails** and the next one starts from zero. Trust never comes from the transport:
signed metadata gives the expected size and SHA-256, and the library checks them.

**Jobs.** `download::Job { urls, sink, content, resume }`. `Content::Known { size,
sha256 }` is what every package and every file a snapshot lists uses: the sink
(open read-write) never exceeds `size`, and success is reported only after the
whole file has exactly that size and SHA-256. Every sink must be a regular file
(pipes, devices and sockets are refused), and no two jobs may write the same file:
the same descriptor, or descriptors with the same device and inode (the path opened
twice, a hard link, a `dup`), refuse the whole run with `invalid` before any sink is
truncated. `Content::Bounded { max_size }` is
for a file nobody can know beforehand (TUF-style timestamp metadata): only the
bound is enforced and the caller verifies the content.

**Supported subset.** `http://host[:port]/path?query` and `https://…` URLs (DNS
names, dotted IPv4, bracketed IPv6; an empty port means 80, or 443 for `https`; no
user information; RFC 3986 characters and `%HH` escapes; dot segments removed; a
fragment is checked and dropped); every other scheme fails with "unsupported URL
scheme". `GET` with `Host`, `User-Agent: spam`, `Accept-Encoding:
identity`, `Range: bytes=N-` when resuming and `Connection: close`; one connection
per request. Responses: HTTP/1.x status lines, `Content-Length` (leading zeros
allowed), a single `Transfer-Encoding: chunked` (empty list elements ignored;
extensions and trailers checked and ignored), close-delimited bodies, no body for
1xx/204/304, interim 1xx responses skipped.

**Limits and time-outs.** Head 16 KiB, 64 fields, 4 interim responses, chunk-size
line 1 KiB, trailer 4 KiB and 16 fields, URL 4 KiB. Per attempt on a mirror
(monotonic clock): connect limit for the lookup and all addresses (each address
gets an equal share of what is left), idle limit for any period without a byte
sent or received, total limit for the attempt including redirects and lookups;
each 1 ms–24 h, defaults 15 s / 30 s / 1 h (`http::Limits::DEFAULT`). The total
limit is checked on every event, so even a server that never stops sending cannot
outlive it. The library sets **no overall limit per download** by default (owner,
D-092): such a job takes at most mirrors × total limit plus the time to hash the
file, and a run of J jobs with concurrency C at most ⌈J/C⌉ times that. A caller
may give each job one deadline over all its mirrors (`Job::limit_ms`, error
`job-timeout`); SPAM does (D-118, below). The resolver's 64 KiB buffer is
allocated once on the heap. Lookups and hashing a finished file are synchronous
and pause the other transfers while they run. A lookup lasts at most until the
smallest of the connect limit, the total time left and the earliest overall
limit still ahead of every job still running (answered, D-118 192.b; a deadline
already passed is left out, issue #191). Each mirror and redirect gets a fresh
cap. A lookup cut at another file's limit fails as unanswered. A subsequent
lookup can pause all transfers again for up to its connect limit, delaying
notification of an expired job. If both job and attempt timeouts have elapsed
when the loop resumes, `job-timeout` takes priority.

**Redirects.** 301, 302, 303, 307, 308 with exactly one `Location`, resolved per
RFC 3986 §5.2 (absolute, `//host`, `/path`, relative and `?query` forms). A target
already visited in the chain is `redirect-loop`; the 6th redirect is
`too-many-redirects`; an `https://` target is followed over TLS, verified for the
target's host (D-119; without trust anchors `no-trust-anchors`, which fails only that
mirror); `https://` to `http://` is `https-downgrade`. `Range` is carried to the
target. **Repository downloads** (metadata and archives, #216) check each
redirect before DNS or connection. The scheme, host and effective port must
match the repository or one of its configured mirrors, even for loopback or
private addresses. Paths may change. Configure a CDN as a mirror before
redirecting to it. An unconfigured origin fails that mirror only. The generic
HTTP library and HTTP-only recipes have no repository allowlist. With
`build --ca`, each source is limited to its own origin.

**What success means.** The sink never exceeds the size bound. A `Content-Length`
body succeeds only when complete; a chunked body only after its last chunk; a 206
only when it reaches the end its `Content-Range` names; a body without a stated
length ends when the server closes (owner) and could be short. For
`Content::Known` every success is then checked against the size and SHA-256 of
what is actually in the sink, including bytes kept from an earlier mirror and the
`416` and `200` paths below, so a short or mixed file is never reported as
success. For `Content::Bounded` that check is the caller's.

**Resume.** `resume` keeps the sink's content (unless it is longer than the size
bound) and asks for the rest with `Range`. A 206 must carry exactly one
`Content-Range: bytes N-LAST/COMPLETE` starting at N and reaching the end, with a
matching length and `LAST + 1` representable in 64 bits (so `LAST` below
18446744073709551615); a 200 restarts the file from zero; a 416 `bytes */N` with N equal
to the sink's length completes the download without data (then verified); any
other 416 fetches the whole file once more. No `If-Range`.

**Mirrors and what the sink keeps.** Each job lists 1–16 URLs (`Url::child` joins
a mirror base URL and a relative path). Failures that belong to a mirror move to
the next one: lookup, connect, time-outs, HTTP status, malformed response,
redirect errors, size bound, range errors, content coding, and a wrong file
(`mismatch`). Local failures end the job at once: sink I/O, descriptor or memory
exhaustion, `poll`/clock errors, an unusable hosts file or resolv.conf, invalid
arguments. After a failed attempt the sink holds: nothing after a `mismatch` (the
next mirror starts from zero); the received prefix after a cut (I/O error, idle or
total time-out, the server closing early, also a close-delimited 206 that stops
short), which the next mirror resumes; its content unchanged after a sink error;
otherwise its length before the attempt. The observer gets that length in a
`Progress` event. If `run` itself fails (`poll` or the clock) the running sinks
keep what they had, within their bounds and never reported complete. A failure
lists every attempt's mirror and error.

**Progress.** `download::run` reports `Attempt`, `Redirect`, `Progress { done,
total }` (bytes in the sink, total once known; also after a failed attempt),
`MirrorFailed` and `Finished` events; it renders nothing.

**Errors** (`http::Error`, stable `code()` names):

| Code | Meaning | Next mirror? |
|---|---|---|
| `bad-url` | invalid mirror URL or redirect target | yes |
| `no-trust-anchors` / `https-downgrade` / `tls-name` | an `https://` redirect target without trust anchors; `https://` → `http://`; a host TLS cannot verify (D-119) | yes |
| `tls-handshake-timeout` | the TLS handshake passed the connect or idle limit | yes |
| `tls-certificate` | the server's certificate was refused, on the mirror or a redirect target | yes (owners' answer of 2026-12-07); nothing kept |
| `tls-truncated` | the connection ended without close_notify before the response was complete | yes, partial kept |
| `tls` | any other TLS failure (an alert from the server, also one that arrived just before a reset while the request was sent; a record that fails authentication; TLS 1.2 only; no ALPN confirmation, …); also a failing random source (final) | yes, nothing kept |
| `resolve` | the name did not resolve (`slop_resolve` status) | yes |
| `connect` / `connect-timeout` | every address failed or the connect limit passed | yes |
| `io` | `send`/`recv` failed (e.g. reset) | yes, partial kept |
| `idle-timeout` / `total-timeout` | idle or total limit | yes, partial kept |
| `protocol` | malformed response or early close (a `ParseError`) | yes; partial kept only for `Truncated` |
| `status` | any other status (404, 500, a 416 not handled above, …) | yes |
| `missing-location` / `too-many-redirects` / `redirect-loop` / `redirect-origin` | redirect errors | yes |
| `too-large` | the file would exceed the size bound | yes |
| `bad-content-range` / `unexpected-partial` / `length-mismatch` | range errors | yes |
| `content-coding` | a `Content-Encoding` other than identity | yes |
| `mismatch` | the finished file has the wrong size or SHA-256 | yes, from zero |
| `sink` / `local` / `invalid` | local failure or invalid arguments | no |

`ParseError` distinguishes: no response, truncated, head too large, too many fields
or interim responses, bare CR/LF, bad status line, unsupported version, bad status
code, 101, obs-fold, missing colon, bad field name, whitespace before a colon, bad
field value, bad or duplicate `Content-Length`, `Content-Length` with
`Transfer-Encoding`, unsupported transfer coding, `Transfer-Encoding` in HTTP/1.0,
bad chunk size, chunk line too long, bad chunk extension, bad chunk end, trailer
too large.

**Numbers from the network.** Every length, chunk size and `Content-Range` value
is parsed with an overflow check and every value derived from one (range end and
length, the sink length plus received bytes, deadlines) uses checked or saturating
arithmetic; a number that does not fit ends that attempt with an error, never an
abort (the program is built with `panic = "abort"` and overflow checks).

**Deliberately not implemented or stricter than the RFCs:** proxies,
cookies, authentication, content codings, keep-alive/pooling, pipelining, HTTP/2,
conditional requests and `If-Range`, retries on the same mirror, IDNs, IPv6 zone
identifiers; host names with a trailing dot (`a.example.`) are refused; lines
ending in a bare LF are refused (RFC 9112 §2.2 allows accepting them); duplicate
`Content-Length` fields are refused even when equal (RFC 9110 §8.6 allows
accepting them).

**Integration:** done in Stage 8 #10 part 2 (D-118, next section): HTTP
repositories, archives with their signed size and SHA-256, 5 downloads at a time,
in-memory download files instead of `.part` files, progress, and the QEMU test of
criterion 7 over HTTP.

**Tests.** `spam-unit` (URLs, joins, request bytes, the response parser whole and
byte by byte, every `ParseError`, `Content-Range`, error classes); `spam-fuzz` URL
and HTTP response families (12,000 inputs each, results independent of how the
input is split, an oracle for unmutated generated responses); `make spam-http-run`
drives `spam-http-test` against the loopback fixture server
`tests/spam/httpfixture.py` (TESTING.md lists the cases).

### HTTP repositories (Stage 8 #10 part 2, D-118)

`spam repo add` takes an `http://` URL besides a local directory; everything else
about repositories is unchanged (D-091, D-114): first trust by name and
`--root-sha256`, refresh only by `repo update`/`update`, installs from the last
trusted metadata, every archive checked against signed metadata and its publisher
signature, the first repository that has a name wins, scopes have their own
repositories. Trust never comes from the transport. The owners answered this item's
open questions on 2026-12-07 (relayed by the project member who forwards the owners'
decisions); "answered" below means that answer, D-118 lists the questions still open.

```sh
spam repo add web http://repo.example.org/slopinux --root-sha256 4c56…858e \
    --mirror http://mirror1.example.net/slopinux --mirror http://10.0.0.5:8080/repo
spam repo set-mirrors web --mirror http://mirror2.example.net/slopinux
spam update            # metadata from the URL, then each mirror in order
spam install hello     # archives: 5 downloads at a time; progress on a terminal
```

**URLs.** `http://host[:port][/path]` with the client's rules (D-092: a DNS name,
a dotted IPv4 address or a bracketed IPv6 address; a port 1–65535; no `user@`),
no query or fragment, no `.`, `..` or empty path segments in any spelling (`%2e`
too), no %-escape of a letter, digit or `-._~` (write them plainly), no IPv4-mapped
IPv6 address (`[::ffff:127.0.0.1]`: write the IPv4 address) and no zone id; at most
4,095 bytes. Stored and shown in one form: scheme and host in lower case, port 80
left out, other %-escapes in upper case, IPv6 in its shortest form
(`[0:0::1]` → `[::1]`), no trailing slash except the root path (`http://host/`).
Number-like names such as `2130706433` or `0x7f.1` are DNS names, not addresses.
Repository files are below the URL (`URL/repository.json`, `URL/metadata/…`,
archive paths). `https://` URLs follow the same rules with `--ca FILE` since D-120
("HTTPS repositories" below). The publisher commands still write only local
directories.

**Mirrors** (answered): `--mirror URL`, repeatable, with `repo add` or `repo
set-mirrors NAME` (which replaces the stored mirrors; none clears them), at most 8,
only for a remote repository, each a URL of the repository's scheme (`http://`, or
`https://` since D-120) under the same rules, none
equal to the URL or another mirror. `repo set-mirrors` changes nothing else: the
URL, the root fingerprint and the trusted versions stay, so a server replaying an
older release is still refused. For every file the URL is tried first, then each
mirror in the order given; a server that fails (network, HTTP status, malformed
answer, time limit, a file larger than its bound, a wrong file) passes the file to
the next. A cut transfer of an archive, snapshot or targets file (signed length
and SHA-256) continues on the next server with `Range`; if that continued file
does not match, the same server is asked once more for the whole file before the
next. `repository.json` and root files (no known SHA-256) are never continued on
another server: the next one is asked for the whole file. Any server may serve
any file. `repo list` shows `mirrors` (JSON array) and ` (mirrors: A, B)`.

**A stale or broken copy: the next server** (answered). An update runs in passes;
when the copy one server delivered fails a check another server's copy could pass,
the update starts again from the next server, from the state already verified:

| The failure | What happens |
|---|---|
| older than trusted (`rollback`), expired, bad signature, wrong version, another repository's file, malformed or too large, a new root that does not chain | the next server is tried |
| no server delivered the file (`transport:…`), a server said it does not exist (`missing`), snapshot or targets of the wrong length or SHA-256 on every server (`binding`) | the update ends: every server was already asked for that file |
| the main URL is down (below) | the update ends; no mirror is asked |
| the local clock or state | the update ends |

When every server fails, the message names each server and its reason. Nothing
weaker is ever accepted: each pass is a complete TUF update.

**What is fetched when.** `repo add`: `metadata/root/1.json`, then the following
versions, each asked of every server in turn until one copy has the given SHA-256
(a different copy or a body above 64 KiB moves on to the next server); at most
1,024 versions, then "none of root metadata versions 1 to 1024 has the given
SHA-256"; then a complete update. An update (TUF workflow, D-091):
`metadata/root/N+1.json` from the main URL — its 404 or 410 is final (answered),
other servers are asked only when its answer is a file above the bound (then one
404/410 among them counts as not found) — then `repository.json`, then only if they
changed `metadata/snapshot/V.json` and `metadata/targets/V.json`. One file at a
time, each with a bound fixed before any byte is read: root files 64 KiB and
`repository.json` 16 KiB (their length is unknown), snapshot and targets exactly
the length and SHA-256 the signed listing gives. `install`: only the chosen
archives that are not in the cache, all in one run, at most **5 at a time**, each
with its signed length and SHA-256; the signed lengths of one install together at
most 128 MiB, checked before any request. Archives come only from the repository's
own servers (answered): a full URL as an archive location makes only that package
unavailable (answered, D-118 171.b), in an HTTP repository as in a local one. The
update succeeds and says nothing about it; `search`, `info` and `repo list` show
the package; `install` and `install --dry-run` of it fail with `unsupported`
before any request (the agent's choice, awaiting the owners). After one archive failed on every server no
further download starts (answered): those running finish, nothing is installed or
cached, and the error names the archive that failed.

**The main URL down** (answered, D-118 170.b: mirrors help only while the main URL
works). When the main URL's attempt at a metadata file ends in anything that is
no answer about the file — no connection, a name that does not resolve, a time
limit, an HTTP status other than 404/410, a broken redirect, a local
failure — `repo add` and the update fail with its reason, and no mirror is asked
("mirrors are not asked while the main address is down"). A 404/410 or a copy
that is wrong or too large is an answer. A valid redirect to an unconfigured
origin also allows fallback to the next configured mirror (#216). This
holds for every metadata file in a pass that asks the main URL; archives at
install still come from the mirrors when the main URL is down. What "down"
covers and how far the rule reaches are the agent's choice, awaiting the owners.

**Nothing on disk until verified.** Every download goes into an anonymous
in-memory file (`memfd_create`): not in any directory, gone when SPAM exits, so a
failure or a kill leaves nothing behind and a hostile server cannot make SPAM
write anywhere. The bytes are read once into a buffer of exactly their size and
checked exactly as from a local directory; verified archives enter `STATE/cache/`
at commit (checkpoint `cache-written`). Memory while reading: all archives once
plus the largest twice, at most 256 MiB at the 128 MiB bound. A download
interrupted by a kill starts again on the next run (answered: kept as built).

**Time limits.** Per attempt on one server: 15 s for the name lookup and connect,
30 s without any byte received or sent, 1 hour for the attempt. Per file over all
its servers, attempts and redirects (answered): 1 hour plus 45 s per further server
(66 min with 8 mirrors). The limit belongs to the file: a root file asked of one
server at a time and a metadata file fetched again from the next server share it;
each root version is its own file (answered: 169.a, 188.a; the SHA-256 computed
after the last byte is not counted: 191.a). A name lookup is cut short at the
earliest limit still ahead of the files still downloading (answered: 192.b; a
deadline already passed is left out on each mirror and redirect, issue #191). A server that
drips data, accepts and never answers, or sends forever is cut by these and by the
file's size bound. The three per-attempt limits are settings (174.b): see
"Configuration files" (D-132); the per-file limit follows them through the formula
above (a question for the owners).

**No network when none is needed.** `repo list`, `search`, `info` and `check` read
only local state; an `install` whose archives are all cached contacts no server;
a local repository never causes a request. All of them work with the network down.

**Errors.** A failed update stores `transport:ROLE:CODE` with `CODE` one of
`net-resolve`, `net-connect`, `net-connection`, `net-timeout`, `net-status-NNN`,
`net-protocol`, `net-redirect` (no single `Location`, a loop, more than 5),
`net-redirect-origin` (unconfigured origin; try the next configured mirror),
`net-https` (legacy redirect to `https://` without a CA), `mismatch`; `missing:ROLE` when a server
answered 404 or 410. Messages name every server tried and the reason
(`10.0.2.2:8000: connection failed (errno 101)`), only for errors a transfer
caused. An archive that could not be downloaded is `fetch`; one whose last server
gave the wrong length or SHA-256 is `untrusted`. Both say "nothing was installed".

**Progress** (answered: as built). On standard error, only when it is a terminal and
`--json` is not given; standard output is identical either way. One line per
finished download (`downloaded hello@1.0.0 (5.2 KiB)` or `download failed: …`) and
one updating line for the download that last made progress (`hello@2.0.0: 1.0 KiB
of 5.2 KiB (19%), 1 of 3 done`), each cut to the terminal's width less one column
(80 columns when the width is unknown), names escaped as all terminal output. Only
archive downloads are shown; metadata has no progress (answered).

**Also answered, as built:** the scope lock is held for the whole command
(others get `busy`); `install --dry-run` downloads the archives to check them and
keeps nothing; redirects are limited to configured origins and never
remembered; `spam update` contacts repositories one after another;
proxy variables are ignored; numeric addresses are accepted.

**List format** (answered, D-118 175.b; the reading is the agent's choice,
awaiting the owners). `STATE/repositories/list.json` is format 2 (with `retained`)
and every entry has `"mirrors":[…]` (empty for a directory) and `"ca"` (`null`, or
for an `https://` repository its stored CA file, D-120: `{"file":"c-…","sha256":…}`),
a local-only list too. A format 2 list without those two members (written
by the version before mirrors) is read as having no mirrors and no CA and is
written back with them; its entries must be local directories, and a list mixing
entries with and without them is refused. Format 1 is still read. There is no
format 3: it is refused like any unknown format.

**Content codings, authentication, cookies, keep-alive:** not supported. **HTTPS:**
"HTTPS repositories" below (D-120).

Tests: `spam-unit` (`http-repo-cases`: URL rules and forms, mirrors, the list format,
failure classes and messages, archive sources, the next-server table, the per-file
limit, the progress renderer, an unreachable server), `spam-fuzz` (the HTTP
repository transport on 1 to 4 scripted hostile servers with independent
behaviours, against an in-memory model of these rules; lists and command lines with
URLs and mirrors), `make spam-http-run` (the download library),
`make spam-http-repo-run` (the real `spam` against misbehaving loopback servers,
including `spam-http-repo-servers.py`) and `run-test-spam-http` (criterion 7 in
QEMU); see TESTING.md.

### HTTPS in the download library (Stage 8 #13 part 5, D-119)

A library feature like the HTTP client; the `spam repo` commands use it in part 6
(D-120). TLS is the project's own TLS 1.3 client (`sloptls`, D-117) with the
owners' policy (D-094, D-110, D-115): TLS 1.3 only, no CA certificates shipped, no
revocation. Like all Slopinux crypto it has had no independent review and is **not
secure or production-ready**. Trust in packages still comes only from signatures and
hashes; TLS adds privacy and defence in depth, and is never allowed to be silently
absent.

**What is verified, for every `https://` request** (a mirror URL or a redirect
target): the server's certificate chain against the caller's trust anchors
(`download::Options::anchors`, read by the caller from the file the user names), for
the host of the URL being fetched (after a redirect: the target's), at the time of
the real-time clock when the connection starts; its CertificateVerify signature and
Finished. Only then is the request written. A DNS host is sent as server_name; an IP
literal needs an iPAddress entry and sends none. Any TLS failure fails the attempt;
nothing falls back to plain TCP. ALPN "http/1.1" is offered; a server that does not
confirm it is refused in the handshake (code `tls`, "the server did not agree to
http/1.1 (ALPN)"), a mirror failure like any other TLS refusal (owners' answer 138.a
of 2026-12-11, which replaced answer 2 of 2026-12-07; D-117 T-3).

**Where a response ends** (owners' answer 1, `http::judge_tls_end`): close_notify is a
proper end. A connection that ends without it is accepted only after a response that
is complete by its own framing (`Content-Length` reached, or the last chunk and the
trailer end); otherwise it is `tls-truncated`: always for a close-delimited body,
which only close_notify can end. After a complete response the client sends
close_notify, takes what it already received (the server's close_notify often comes
with the last data), and otherwise reads on for at most 2 s (and the idle limit) for
the server's close_notify or the end of the connection; a record that fails authentication or a
fatal alert there still fails the attempt (the agent's reading of the answer).

**Refused before any connection:** an `https://` URL without trust anchors (a job's
mirror: the whole run is refused, "https:// needs trusted CA certificates, and none
were given (pass the CA file)"; a redirect target: that mirror fails, before the
target's lookup); a mirror list that mixes `http://` and `https://`. **Refused during a download:** a redirect from
`https://` to `http://`, on any hop of a redirect chain (that mirror fails); a refused
certificate, on the mirror or on a redirect target: that mirror fails and the next
one is tried (owners' answer of 2026-12-07); the refusal is reported as itself (never
as a socket error, even when the server resets before the client's alert) and the
refused server (its TLS name and port) is not contacted again for that file, whether
a later mirror names it at any path or a later mirror redirects to it: that mirror
fails with the same `tls-certificate` error (the maintainer's P2 of 2026-12-07, fix
round 3). The next file of the same run tries it again (owners' answer 144.a of
2026-12-11). A server that sends a fatal alert and resets the connection while the
request is being sent is reported with its alert, not as a socket error (owners'
answer 145.b of 2026-12-11; one bounded `recv` before reporting).

**Limits.** The limits of the HTTP client hold unchanged above TLS. The connect limit
covers the lookup, the TCP connect and the TLS handshake; the idle limit applies to
the handshake too, so a server that stalls inside the handshake, or keeps it alive
with change_cipher_spec records, is stopped. sloptls bounds records (2^14 bytes of
plaintext), handshake messages (512 KiB), post-handshake messages and empty records
(docs/sloptls/README.md §10.4). Per TLS connection at most about 0.6 MiB of buffers; one
socket per transfer; with 5 transfers at most 5 sockets and about 3.1 MiB (D-119).

**Errors a user sees** (`Display` of `http::Error`): "unknown CA: the server's
certificate is not issued by a trusted certificate authority (check the CA file)";
"the server's certificate does not match the host name"; "the server's certificate
has expired" / "is not yet valid (check the system clock)"; "the server's certificate
was refused: SHA-1 signatures are refused" (and the other reasons of sloptls); "the
server does not support TLS 1.3 (only TLS 1.3 is accepted)"; "the server ended the
TLS connection with the alert NAME (CODE)"; "the server closed the connection during
the TLS handshake"; "the connection ended without a TLS close_notify before the
response was complete (possible truncation)"; "TLS handshake timed out"; "refused a
redirect from https:// to http://".

**Not supported:** connection reuse (every request is a new connection and a full
handshake), session resumption, HTTPS proxies, client certificates, a system CA
store.

**Owners' answers of 2026-12-07 (D-119)**, with the review's costs: a refused
certificate, on a mirror or a redirect target, fails that mirror only (changed;
before, the job stopped); mixed `http://`/`https://` lists refused (as built; no
`http://` fallback next to `https://` mirrors); https → http redirects refused, on
every hop (as built; mirrors that redirect to plain-HTTP CDNs fail); kept as built:
`Range` resume across schemes, no trust anchors refused before any connection, a TLS
failure after a complete response fails the attempt (the next one starts from byte
0), a fresh connection and full handshake per file. Still open: the wording per
alert. **Owners' answers of 2026-12-11 (D-119**, relayed by the project member who
forwards the owners' decisions, 2026-12-11): a server that does not confirm ALPN is
refused (138.a, changed); a missing close_notify is an error only if the response was
not complete by its stated length (139.b, confirmed); a mirror refused for one file is
tried again for the next (144.a, confirmed); a server's alert before a reset while
the request is sent is reported as the alert (145.b, built); at the key-usage limit
nothing is kept and the next mirror starts from the beginning (146.a, confirmed).

**Known property of the HTTP design (D-092):** a body cut on one mirror and resumed
with `Range` from a mirror that serves different content is accepted when the caller
gives no expected hash (`Content::Bounded`); there is no `If-Range`. Callers that
download trusted data pass `Content::Known` or verify signatures or hashes after the
download (D-119 names the repository code's cases).

**For part 6 (the `spam repo` commands, D-120).** The CA file is given as `spam repo
add NAME URL --ca FILE` and stored for that repository; mirrors as `--mirror URL`
(owners' answer 3). Part 6 reads the stored CA file (at most 4 MiB), calls
`sloptls::TrustAnchors::from_pem(&bytes)` (an `AnchorError { kind, line }` gives the
user `kind.message()` and the line; never the file's content), shows every skipped
certificate as a warning (`FILE:LINE: certificate skipped: REASON`; sloptls fix round
2: certificates the parser refuses are skipped, never dropped silently) and passes
the anchors to the library:

```rust
let (anchors, skipped) = TrustAnchors::from_pem(&ca_file_bytes)?.into_parts();
for s in &skipped {
    warn!("{}:{}: certificate skipped: {}", ca_path, s.line, s.kind.message());
}
let anchors = Rc::new(anchors);
let options = download::Options {
    concurrency: 5, limits: http::Limits::DEFAULT,
    hosts: None, resolv: None, dns_port: 0,
    anchors: Some(anchors),           // None for http:// repositories
};
let jobs = vec![download::Job { urls: mirror_urls, sink, content, resume }];
let outcomes = download::run(&jobs, &options, &mut observer)?;
```

`urls` are the repository's mirrors joined with `Url::child` (all `https://` or all
`http://`); `download::run` returns `Err(Error::NoTrustAnchors)` for an `https://`
job without anchors and `Err(Error::Invalid("mirrors mix http:// and https://"))` for
a mixed list, before anything is downloaded. Failures print with `Display` (the texts
above); `Error::code()` is stable for `--json`. One `TrustAnchors` per repository
(jobs of several repositories with different CA files go in separate `run` calls).
A refused certificate is a mirror failure since the owners' answer of 2026-12-07:
`Event::MirrorFailed` with `Error::Tls { error: TlsError::Certificate(_), .. }` (code
`tls-certificate`) is the warning to show for that mirror when a later one succeeds
(its `url` is the URL the attempt failed on, after redirects), and a failure lists
each mirror's own error. A later mirror of the same job on a
server already refused (directly or by a redirect) is not contacted and fails with
the same event and error (fix round 3; D-119 lists this as the agent's choice). The QEMU system test (ROADMAP criterion 11: an HTTPS server on the test host with a
test CA; wrong host name, expired and untrusted certificates and a downgrade refused)
is part 6's.

**Tests.** `make spam-https-run` (TESTING.md): the transport over a fake socket and
the HTTP-over-TLS seam fuzz against the scripted TLS server of
`tests/spam/https-server.rs` (`spam-https-test`, with a UBSan-trap twin), and
`scripts/tests/spam-https-test.py` against `openssl s_server` and Python's `ssl` on
127.0.0.1.

### HTTPS repositories (Stage 8 #13 part 6, D-120)

The `spam` commands reach `https://` repositories through the download library's
TLS 1.3 (D-119, sloptls D-115/D-117). Trust in packages is exactly what it is for a
local directory and for `http://` (D-091, D-114, D-118): the repository's name and
`--root-sha256`, signed metadata, thresholds, rollback and freeze protection, expiry,
the signed length and SHA-256 of every archive and its publisher signature. TLS adds
privacy and a second check on who answers; it never replaces any of those checks.
Like all Slopinux crypto it has had no independent review and is not described as
secure or production-ready.

#### Using an HTTPS repository

1. Get the repository's root fingerprint (`--root-sha256`) and its CA certificate
   file (PEM) from a place you trust; no CA certificates are shipped with Slopinux and
   there is no default.
2. `spam repo add NAME https://HOST[:PORT]/PATH --root-sha256 HEX --ca FILE
   [--mirror https://… …]` (add `--system` as root for every user). The CA file must
   be a single-link regular file of at most 4 MiB, owned by you or root, not writable
   by group or others, with no symbolic link in its path (the rules of `--key`). A
   malformed file is refused with its line; a certificate in it that sloptls cannot use
   is skipped with a warning `FILE:LINE: certificate skipped: REASON` (a block too
   large for a certificate is skipped too, but only if its base64 is valid). The
   first update runs over TLS 1.3 before anything is written; the server must
   confirm ALPN `http/1.1` (D-117 answer 138.a). A refusal creates nothing.
3. spam keeps a copy of the file in the scope's state
   (`repositories/c-<32 hex>.pem`, named with its SHA-256 by `list.json`); every later
   `update` and `install` uses that copy, never the original file. `repo list` shows
   `(CA file sha256 HEX)` and `ca_sha256` in `--json`.
4. `--ca` is accepted only for `https://`; mirrors must use the URL's scheme (also with
   `repo set-mirrors`); a redirect from `https://` to `http://` is refused on every
   hop; archives come only from the repository's own servers. An `https://` host must
   be one TLS can check a certificate for: a DNS name, a dotted IPv4 address (four
   numbers 0 to 255 without leading zeros) or a bracketed IPv6 address; a name ending
   in a number that is no such address (`1.2.3.4.5`, `127.000.000.001`) is refused
   with a usage error naming it (as URL, as mirror and in a stored list). `http://`
   keeps sending such names to DNS.
5. A server whose certificate is refused fails for that file only: the next server is
   tried, and if it succeeds the refused one is reported as a warning (`warning: …`
   lines; `tls_warnings` in `--json` of `repo add` and `update`; `warning:
   REPOSITORY: …` on standard error for `install`, and `tls_warnings` with
   `REPOSITORY: …` items in `install --json`), once per server and reason per command
   however many files it failed (the server named is the URL that failed after
   redirects, the redirect target when one was refused; it is still tried first for
   each file, and within one file's download it is not contacted again, also not
   through another mirror URL on it, D-119; issue #194). For
   metadata, the main URL is the exception (D-118, owners' answer 170.b): a main URL
   whose certificate is refused is *down*, like one that cannot be reached, so the
   update (or `repo add`) fails with that reason and the mirrors are not asked;
   archives at install still move from the main URL to the mirrors. When every server
   asked is refused, the error lists each server's own reason. A refused certificate
   outranks every other network failure in the stored code, whatever the order of the
   servers (owners' answer 187.a): a refused server and one that cannot be reached give
   `net-tls-…`, not `net-connect`; a server's 404 still comes first (`missing:…`), and
   a wrong file, a file over its bound or a local failure as the last attempt still
   decide.
6. To use a new CA file (an expired or replaced CA): `spam repo set-ca NAME FILE`
   (owners' answer 178.b). FILE is read under the rules of step 2 (skipped
   certificates are warned about at this command, `ca_skipped` in `--json`); its bytes
   become the new stored copy in one list commit and the old copy is deleted. A
   failure deleting the old copy after the commit ends with `cleanup`; the new copy
   stands. Nothing else changes: no connection is made, the trusted state and the
   last update's result stay, and the next `update` uses the new file. Only an
   `https://` repository
   has a CA file to replace (`invalid` otherwise); `--dry-run` is refused as for every
   repository command. Removing and adding the repository again also works: the same
   name and fingerprint resume the kept trusted state. `repo remove` and `repo remove
   --forget` delete the CA copy.
7. A missing, changed or unreadable CA copy makes the repository *damaged* (it blocks
   the names it may provide and nothing is fetched from it); `repo list`, `search` and
   `check` say so and name the remedies (`repo set-ca`, or step 6's remove and add).
   Read-only commands and installs from the cache open no connection and do not parse
   the copy.

The repository list stays format 2 (owners' answer 175.b): the `ca` member of an
`https://` entry is `{"file":"c-…","sha256":"…"}`, `null` for every other entry.

Stored result codes of TLS failures (`repo list`'s `last_update`): `…:net-tls-NAME`
with NAME `unknown-ca`, `host-name`, `expired`, `not-yet-valid`, `ca-expired`,
`ca-not-yet-valid`, `certificate`, `version`, `truncated`, `downgrade` or `other`.
An HTTPS to HTTP downgrade is always refused. SPAM can then try a configured
HTTPS mirror.
Older records may contain `net-https` for an `http://` repository redirected
to `https://` without a CA file. An unconfigured HTTPS target now gives
`net-redirect-origin` before the CA check, allowing a configured mirror to answer.

#### Serving a repository over HTTPS

The publisher commands write a local directory (D-116); any web server may serve it
over TLS. What the client requires (D-094, D-110, D-115, D-117, D-119; several of
these rules came from the owners' answers of 2026-12-07 and some still await
re-confirmation, see D-115/D-117/D-119):

- TLS 1.3 only (a TLS 1.2-only server gets `net-tls-version`), one of the suites and
  groups of D-094 (AES-128-GCM-SHA256 or ChaCha20-Poly1305-SHA256; X25519 or P-256).
  ALPN `http/1.1` may be confirmed or not; another protocol is refused.
- A certificate chain to a CA certificate in the file users give with `--ca` (the CA
  certificate itself, or a pinned server certificate, may be the anchor). Every
  certificate in the path: X.509 v3, DER, valid at the client's clock (no grace),
  keys RSA 2,048–4,096 bits with e = 65537, EC P-256/P-384 or Ed25519; signatures
  with SHA-256/384/512 (never SHA-1), ECDSA hash matching its curve; no name
  constraints or policy extensions in the path. The server certificate names the host
  in subjectAltName (dNSName for names, iPAddress for IP addresses; the subject CN is
  not used); keyUsage, if present, allows digitalSignature; extendedKeyUsage, if
  present, includes serverAuth; it is not a CA certificate. Full rules: docs/sloptls/README.md §4–§6.
- One full handshake per file; the server may end each response with close_notify
  (preferred) or without it after a response complete by its own length
  (`Content-Length` or chunked); a close-delimited body needs close_notify.
- Mirrors are other `https://` base URLs serving the same files; each needs a
  certificate the same CA file verifies (one CA file per repository).

Not supported: a system trust store or default CA file, revocation (CRL, OCSP),
client certificates, proxies, connection reuse or session resumption.

**Tests.** `make spam-https-repo-run` (the real `spam` against TLS servers on
127.0.0.1) and `run-test-spam-https` (QEMU, criterion 11); `spam-unit`'s
`https-repo-cases.rs` and the list fuzz family's `ca` values; TESTING.md.

### Upgrades, `outdated` and recommendations (Stage 8 #12 part 2, D-134)

The owners' answers 6, 7 and 15 (relayed by the project member who forwards the
owners' decisions, 2026-12-06), the agent's choices (a)–(s) awaiting the owners
and the owners' questions from the independent review
are in D-134. Examples:

```sh
spam update                      # refresh metadata (= spam repo update, answer 7)
spam outdated                    # installed packages against that metadata
spam upgrade --dry-run           # the plan: installs, removals, kept versions
spam upgrade                     # every outdated package of the profile
spam upgrade hello --profile work
spam install app                 # prints app's optional dependencies as recommendations
```

**No refresh, no background.** `outdated` and `upgrade` use the metadata the last
`spam update` (or `repo update`, `repo add`) fetched and say when that was (JSON
`repositories`: `name`, `checked`, `last_update`, `status`; human "metadata from the
last spam update at TIME (N hours ago)"). `outdated` is the only update notice;
nothing runs in the background (answer 15).

**What is compared.** Per installed name of the profile: its newest installed
version against the repository `install NAME` would use (D-091 selection: the first
available repository that lists it). The candidate is the version `install NAME`
would choose (newest, a release preferred), and it counts only when it is newer
than every installed version of the name (`upgrade::newer`, the one place an
upgrade chooses a version). A release is never replaced by a pre-release, and an
installed pre-release is replaced by a newer pre-release only while the repository
lists no release at all (with `1.0.0` listed beside `2.0.0-rc.2`, an installed
`2.0.0-rc.1` stays). `available` is never older than the installed version, and a
`current` row with a newer `available` says why it is not taken. Versions of equal
precedence order by their text, so `1.0.0+a` → `1.0.0+b` is an upgrade (choice
(p)). Status
per name: `current`; `outdated` (upgrade takes it); `pinned` (held); `other-source`
(held: the installed version came from a local archive or another repository, and
an upgrade takes a version only from the repository it came from); `not-offered`
(no repository lists it, or its deciding repository removed every version of it;
a full upgrade holds the latter, see below); `unavailable` (the deciding
repository's last update failed, its metadata expired or its state is damaged;
never skipped to a later repository); `unsupported` (listed only as a recipe).

**`spam outdated`** (read-only; no operand, no `--dry-run`; an ordinary user may run
it on the system scope): JSON `packages` (every installed name: `name`, `installed`,
`default`, `pinned`, `from`, `repository`, `available`, `status`, `message`),
`repositories`, `profile`, `scope`; exit 0 also with unavailable repositories. Human
output: the ages, one line per name that is not `current`/`not-offered`
(`hello 1.0.0 -> 1.1.0 (repository main)`, `… held (…)`, `… unknown: …`), a line for
a `not-offered` name whose repository removed every version of it (`app 1.0.0 not
offered: repository main removed every version of it: …`; `upgrade app` then
refuses `not-found`: `app is installed, but repository main removed every version of
it: …`; D-134, with D-130) and a count.

**`spam upgrade [NAME]`** (a mutation: `--dry-run`, `--json`, scopes and profiles as
every mutation; `NAME@VERSION` and install's options are usage errors). Without NAME
every `outdated` name, with NAME that one (`not-found` when it is not installed or
no repository lists it, `pinned`, `unsupported` for another source or a recipe,
`unavailable`; `current` is no change). A name whose deciding repository removed
every version of it is not upgraded: a full `upgrade` lists it under `held` in
JSON (the `outdated` row, `status` `not-offered`, with the repository and removal
reason in `message`) and as `held NAME: …` in human output (owner decision,
D-134); a name no repository lists is not held. An unavailable repository that
decides any installed name refuses `upgrade` entirely (`unavailable`, nothing
changed). Each new
version is installed like `install NAME` installs it: its dependencies from the
repositories (claimed names, D-114), the resolver (once per upgraded name, keeping
everything selected so far), the archives from the cache or the repository, each
accepted only after `repository::check_package`, the permission, file, alias and
link checks, one generation switch, the scope lock from planning to commit. The new
record keeps the replaced record's base reason and optional selection, not its
protection. Then each replaced version is removed **unless** (answer 6) its name is
pinned (pinned names are not upgraded; but an upgrade of another package can
install a second version of a pinned name beside it when its new version requires
one, pin and default unchanged, as `install pa@2` does), it is protected (`spam
protect`), or it is still needed: another remaining package requires the name at a
version only it satisfies among the packages *of that name* (a package that
merely provides the name does not count, install's claimed-name rule,
D-114/D-197), or the dependency graph of the rest cannot be built without it
under that same rule (`resolver::after_removal`, which `spam remove` also uses).
With several installed versions the newest is the one
replaced. The default moves to the new version when the replaced version was the
default. The replaced version's own dependencies stay (run `spam autoremove`); a new
version that conflicts with an installed one refuses the upgrade.
Output: the plan (printed before anything is staged; `install`, `remove`, `default`,
link entries and `{"action":"keep","name","version","reason"}` for every replaced
version that stays), the usual transaction fields, `upgrades` (`name`, `from`, `to`,
`repository`), `kept` (`reason` `protected` or `needed`, `message`), `held` (rows
as in `outdated`, including a name whose repository removed every version of it),
`repositories`, `recommendations`. Human: the ages, `upgrade NAME
FROM -> TO (repository R)`, `keep …`, `held …`, the summary line. Checkpoints: those
of `install NAME` (24 for hello and libgreet, two `cache-written`).

**Recommendations** (answer 15). `install` (by name or archive, dry runs and
installs that change nothing) and `upgrade` list the optional dependencies of the
requested package and of every record they add or replace, unless that record's
optional dependencies are selected (`--with-optional`): JSON `recommendations`
(`package` as `name@version`, `requirement` in its normal form, `installed`: a
package of the resulting state satisfies it); human `recommended by app@1.0.0:
extra@>=1.0.0 (not installed)` — a statement, no command to follow. Nothing is
installed for them.

**Limits.** The candidate bound (512) counts, for each upgraded name, what `install
NAME` counts (the installed versions and the name's entries), and towards the plan
only the chosen version's entries and the dependencies. The replaced versions stay
in the plan until every new version is solved, and a plan may hold at most 256
package versions: a full `upgrade` with more installed plus upgraded versions than
that is refused (`invalid`, with the numbers; nothing changed) and `outdated`
says so. Both this limit and the archive limit below suggest `spam upgrade NAME`
(one name at a time) only for a full `upgrade` with multiple outdated names;
`upgrade NAME` and a full upgrade with a single outdated name have no smaller step
and give no hint (issue #301). The repository archives of one upgrade may total at
most 128 MiB (the same bound as `install NAME`): before any archive is read,
`upgrade::plan` sums the signed target lengths and refuses an over-limit upgrade
(`invalid`, with the total; nothing changed). `outdated` does not check the
archive limit (issue #198). Planning time grows faster than linearly with the
number of upgraded names (D-134, known limit). `outdated` answers `busy` while an
upgrade or install holds the scope lock.

**Network.** `upgrade` downloads archives from HTTP and HTTPS repositories (as `install NAME`),
also with `--dry-run` (as `install --dry-run`); `outdated` and recommendations
contact nothing.

Under a lockfile (D-135, next section) `upgrade` takes only locked versions.

Tests: `spam-unit` (`upgrade-cases.rs`), `spam-fuzz` (command lines), `spam-core`
(`scripts/tests/spam-upgrade-test.py`, run by `spam-repo-test.py`).

### Lockfiles, export and import (Stage 8 #12 part 3, D-135)

The owners' answers 8 and 9 (relayed by the project member who forwards the
owners' decisions, 2026-12-06), the two file formats (the first two questions for
the owners), the agent's choices (a)–(s) and four questions from the
independent review, all awaiting the owners, are in D-135.
Examples:

```sh
spam lock                        # record the profile's exact versions and archives
spam install hello@2.0           # refused while locked (error code locked)
spam unlock                      # remove the lockfile
spam export ~/packages.txt       # the explicitly installed NAME@VERSION list
spam import ~/packages.txt --profile work   # install that list from the repositories
```

The lock also holds for `spam rollback` (#12 part 1): a rollback that would bring
back a version outside the lockfile is refused `locked`, also as `--dry-run`, and
changes nothing; one that only removes records or brings back locked versions is
done (the agent's choice, awaiting the owners; D-135). `clean` and `cache clean`
leave the lockfile alone.

**The lockfile** is `STATE/profiles/NAME/lock.json` (per profile and scope; owner
and mode of the scope's files), exactly:

```text
{"format":1,"packages":[{"archive":"<SHA-256 of the archive>","name":"hello","version":"1.0.0"},…]}
```

and a final LF: every installed record of the profile (explicit and dependency,
every installed version), sorted by name and version order, at most 256. Read
without following links, only as a single-link regular file of the scope's owner
with the scope's mode, at most 128 KiB, strictly (exact keys, format 1, valid
names and versions, lowercase digests, no duplicates) and only in the canonical
form `spam lock` writes, so the same profile always gives the same bytes.

**`spam lock [--dry-run]`** writes it (a new `.tmp-` file, synced, renamed into
place); refused (`exists`) when anything is at its name and (`not-found`) for a
profile without packages. **`spam unlock [--dry-run]`** removes it (`not-found` when
there is none); it removes a damaged lockfile too, but only a single-link regular
file of the scope's owner (anything else is left alone, `invalid`). Output: the
plan, the transaction fields, `lockfile` and, for `lock`, `packages` (`name`,
`version`, `archive`). Checkpoints: `lock-written`, `before-commit`, `committed`,
`commit-synced` (lock); `before-commit`, `committed`, `commit-synced` (unlock).

**While locked**, every record an operation would add (one not installed with the
same name, version and archive) must be a lock entry, or the whole operation is
refused with the code `locked` and nothing changes: `install NAME` takes the newest
locked version of the name (so after `remove` the locked version comes back),
`NAME@SPEC` and dependency discovery see only locked repository entries, a local
archive (`FILE.slpkg`, `--with`) must be locked by name, version and digest,
`upgrade` holds a newer version outside the lock (status `locked` in `outdated`
and `held`; `upgrade NAME` is error `locked`), and `import` sees only locked
entries. The rule is checked again on every plan, before an install or import
stages anything, and in `Store::publish`, where every change commits. A resolver
failure is `locked` only when the lock is what forbids the request (the same
solve with the entries the lock left out succeeds); otherwise it is that solve's
own error, e.g. `dependency` for a dependency no repository offers (D-135 (o)).
The lockfile counts also in a profile without a generation yet (made by `spam
profile create`): planning, `check` and `unlock` see it as the commit does. `remove`,
`autoremove`, marks, protection, `use` and `pin` add nothing and are not affected.
A lockfile that cannot be used refuses everything that would add a record, plus
`upgrade`, `outdated` and `check`, with `invalid`; removals still work. `spam
check` reads the lockfile of the selected profile only (`--profile`, `default`
without it; other profiles' lockfiles are not read) and removes interrupted
lockfile writes there (single-link regular `.tmp-` files of the scope's owner; a
link, directory, FIFO or another owner's file of that name is reported and left
alone). `unlock` runs the store audit first, like every change. After `unlock` everything behaves exactly as before
`lock` (tested against a profile that was never locked).

**The export file**, exactly:

```text
# spam export 1
hello@1.0.0
tool@1.0.0
```

one `NAME@VERSION` LF per explicitly installed record, sorted by name and version
order; at most 256 lines and 65,552 bytes (the largest file `export` writes: 256
lines of the longest `NAME@VERSION`, 255 bytes; `export` writes only what `import`
reads back); no comments, blank lines, spaces, CR or duplicates; canonical bytes
only. **`spam export FILE`** creates it exclusively
with mode 0600 (never replacing anything, never through a symbolic link) in a
directory reached without symbolic links whose components are owned by root or
the caller and not writable by group or others (a root-owned sticky directory
such as /tmp allowed): the `--key` rule. The name appears only after the full
file is written and synced. An interrupted write can be retried immediately.
This requires `O_TMPFILE` and hard links on the destination filesystem and
access to `/proc/self/fd` (D-232). A close or directory sync error after
publication can leave the complete file in place. It changes no state (no `--dry-run`; an
ordinary user may export the system scope). JSON: `ok`, `path`, `packages`,
`profile`, `scope`.

**`spam import FILE [--dry-run]`** reads the file under the same rule (a
single-link regular file owned by root or the caller, not writable by group or
others) and installs exactly the listed versions from the configured repositories
in one generation switch, into a profile without packages (`exists` otherwise,
also for a file that lists nothing; into a profile without packages such a file
changes nothing).
Every name takes the path of `install NAME`: the first available repository that
lists it decides it (a later repository's version is never used), signed
metadata, dependency discovery with claimed names, the resolver once per listed
package, archive fetching and every check. Listed packages are explicit, the rest
dependencies. All or nothing: every listed version its deciding repository does
not offer is named (with the removal records when that repository removed every
version of the name) and nothing is installed (`not-found`). The file adds no
repository, key or archive. Pins, default versions, protection and
`--with-optional` are not in the file and are not restored (D-135 (p)). Output as
`install` plus `imported`; checkpoints those of `install NAME`.

**Limits.** The 512-candidate bound counts, for each listed name, what `install
NAME` counts (that name's entries), and the chosen version's entries towards the
plan's total. The listed packages and their dependencies together can be at most
256 package versions, the limit of a profile; above that the import is refused
(`invalid`, naming the limit and the number listed) and nothing changes.
The signed lengths of the selected archives, dependencies included, must total
at most 128 MiB. A larger import fails before fetching archives; use a smaller
export or install packages individually. Measured
under x86_64 emulation with 256 packages of the longest names: `import` of 255
packages 68 s, `lock` 7.2 s (a 91,162-byte lockfile), `check` with it 7.7 s,
`export` 2.3 s.

**Network.** `import` downloads archives from HTTP repositories (as `install
NAME`); `lock`, `unlock` and `export` contact nothing.

Tests: `spam-unit` (`lock-cases.rs`), `spam-fuzz` (lockfiles, export files, command
lines), `spam-core` (`scripts/tests/spam-lock-test.py`, run by `spam-repo-test.py`).

### Doctor and environments (Stage 8 #12 part 5, D-136)

The owners' answers 10 and 11 of 2026-12-06 are recorded in D-136; the details
below that they leave open are the agent's choices, awaiting the owners (D-136
lists each with its options). Examples:

```sh
spam doctor                       # check every profile, ~/.local/bin, repositories, cache
spam doctor --json
spam doctor --fix                 # shows what it would repair; refused without --yes
spam doctor --fix --yes           # repairs what spam check would repair
spam --system doctor              # an ordinary user: read-only report of the system scope
spam profile create work
spam install ./tool.slpkg --key ./publisher.pub --profile work
spam env shell work               # $SHELL (or /bin/slopsh) with work's programs first in PATH
spam env shell work --dry-run --json
```

**`spam doctor [--fix [--yes]]`** checks the whole scope (user, system or a
`--root` state) and reports every problem instead of stopping at the first. It
runs `spam check`'s own checks once per area: the state root; every entry of
`profiles/` (an invalid name or an unknown `.` entry is a problem, an interrupted
`profile create` a note); per profile a pending pointer `current.next` (an
interrupted operation), its directory and `generations/`, its active database and
the complete audit (records, store objects, `tree/`, `aliases/`); the scope's
store objects no active profile covers (same audit as `spam check`, reported once
under area `store`); for the default profile of the default user state
`~/.local/bin` and `links.json` (only when that
profile is clean, as for `check`: it passes the audit and its `current.next` is
absent or a pointer SPAM writes; otherwise a note says `~/.local/bin` was not
checked); every configured repository's availability
from its stored state (a failed last update or expired metadata, a damaged state:
the reasons `repo list` shows); and the `repositories/` and `cache/` directories
(states, retained states, owners and modes, cached archives against their names,
`.tmp-` files of interrupted writes). Notes also carry `spam check`'s warnings,
including each installed package a usable repository no longer offers (with the
profile named) in a profile that passes the audit. It never contacts a repository.
`--profile` and `--dry-run` are usage errors (doctor without `--fix` changes
nothing).

`--fix --yes` makes only the repairs `check` or every change of a profile already
makes, under the scope lock: it removes a checked pending pointer, brings
`~/.local/bin` to the active generation of a clean default profile, and removes
`.tmp-` files in `repositories/` and `cache/` when the rest of that directory
passes. Anything that is not exactly what SPAM writes (another link text, owner
or type, a symbolic link out of the state) is reported and left alone. Without
`--yes`, `--fix` prints the report and changes nothing; it fails `confirm` when
something is repairable, and otherwise ends as doctor without `--fix` does
(`problems` or PASS).
Other problems are reported with a remedy (`spam repo update NAME`, `spam repo
set-ca NAME FILE` or remove and add with `--ca FILE` for damaged CA certificates,
remove and add a damaged repository state, restore or move an unmanaged entry by
hand).

Output: JSON `ok`, `fix`, `problems` (each `area`: `state`, `profile`, `store`,
`links`, `repository`, `repositories` or `cache`; `name`; `code`: the error code
`check` would give, `interrupted`, `links`, or a repository's reason code; `message`;
`fix`: the repair `--fix` makes or null; `remedy` or null; `fixed`), `remaining`,
`repairable`, `notes`, `profiles` (`name`, `packages`), `repositories`,
`read_only`, `scope`, `state`. The human output has one `problem:` or `fixed:`
line per problem with an indented repair or remedy, `note:` lines and `doctor:
PASS` or the count; every name and message in it is one escaped line (a line break
in a state name prints as `\u{a}`), and a finding names the entry it is about. The
output has one line per damaged entry and is not bounded: with 2,000 entries in
`profiles/` and 2,000 `.tmp-` files the independent review measured 65 s under
emulation and 906 KB of output. Exit status 0 when no problem remains; otherwise the report is
printed and the command fails with code `problems` (exit 1). An ordinary user may
run `doctor --system` (read-only, without the lock, `read_only: true`); a pending
pointer or `.tmp-` file it sees may be root's running operation, which the message
says, with the remedy `spam doctor --fix --yes` as root; `--fix` there is
`permission`. The owner's doctor holds the scope lock (`busy` while
another `spam` runs). Checkpoints of `--fix --yes`: `locked`, then per profile
`pointer-removed`, `links-intent`, `links-removed`, `links-added`,
`links-recorded` as they apply, and `leftover-removed` per file; after an error
or a kill at any of them the next `doctor --fix --yes` finishes the repairs.

**`spam env shell NAME [--dry-run]`** starts the user's shell with the named
profile's programs first in PATH; nothing else is isolated (owners' answer 10).
NAME is a named profile (`default` is refused: its programs are already on PATH)
with installed packages, and it must not be damaged: it must pass `check`'s audit
and its `current.next` must be absent or a pointer SPAM writes (a valid pending
pointer of an interrupted operation does not stop it; the rest of the state is not
looked at). The shell is `$SHELL` (an absolute path; anything else is refused) or
`/bin/slopsh`; its argv is just its path. When it cannot be started, the error
names it and whether it came from `SHELL` or is the default; `--dry-run` checks
only the text of `SHELL`. Its environment is the caller's with `PATH=STATE/profiles/NAME/current/tree/bin:`
followed by the caller's PATH, or `STATE/profiles/NAME/current/tree/bin:/bin:/usr/bin`
when PATH is unset or empty (the shell's default path, so system commands remain
reachable while the profile's programs stay first), and `SPAM_ENV=NAME`; it
inherits the working directory and descriptors.
The entry goes through `current`, so an install into the profile from inside the
shell is visible at once. `spam` replaces itself with the shell, so the shell's
exit status is the command's. Refused: running it inside another `env shell`
(`SPAM_ENV` set), a state path containing `:` or a control character, a `--json`
without `--dry-run`, `--profile`. `--dry-run` prints the shell, argv, the PATH
entry and the two changed variables (JSON `ok`, `dry_run`, `profile`, `scope`,
`shell`, `argv`, `path`, `environment`). An ordinary user may enter a profile of the
system scope. `spam env` has no other subcommands: an environment is a named
profile (`spam profile create`, `--profile`).

Tests: `spam-unit` (`env-cases`: the environment, the shell, the command lines),
`spam-core` (`scripts/tests/spam-doctor-test.py`: every check against a damaged
state, every repair, hostile trees, the lock, the `--fix` fault matrix, `env
shell` through a real exec of a test shell) and `run-test-spam-core` (`env shell`
with the real slopsh as uid 1000); see TESTING.md.

### Completion and metapackages (Stage 8 #12 part 6, D-137)

Owner answers 13 and 14 (relayed by the project member who forwards the owners'
decisions, 2026-12-06): `spam completion` with a completion hook in slopsh, and
metapackages only; named groups are postponed (D-137 says what they would need).

**`spam completion WORD...`** prints the completions of the last WORD of the
command line `spam WORD...`, one per line. The last WORD is the prefix being
completed (it may be empty); the earlier words are taken verbatim.

```sh
spam completion in              # info, install
spam completion repo ''         # add create list publish remove rotate-key ...
spam completion remove al       # installed packages starting with "al"
spam completion --profile ''    # default and the other profiles
spam completion profile remove ''  # the other profiles (default cannot be removed)
spam completion repo remove ''  # configured repositories
spam completion install --w     # --with --with-optional
```

It offers commands, subcommands and each command's options, and from the local
state installed package names, profile names and repository names of the scope the
earlier words select (`--user`, `--system`, `--root DIR`, `--profile NAME`). It
reads without the state lock, creates and downloads nothing, and an unreadable
state gives no names. It knows every command and option of Stage 8 #11 (`build`, `package`) and #12 and of the
repository commands (`repo set-ca`, `repo unpublish`, `repo clean`); it does not
complete a generation ID after `rollback` or a setting name after `config set`
(D-137, the agent's choices awaiting the owners). An empty answer means SPAM has nothing to offer there (a
file, directory, URL or new name); the shell then completes file names. In slopsh,
Tab on an argument of `spam` asks it when `spam` is the first command on the line
(see [the slopsh reference](https://github.com/Slopinux/slopsh/blob/main/docs/slopsh/README.md#interactive-editing-and-history)).

To add a command to completion, add its line to `COMMANDS` in
`spam/src/completion.rs` (and an option with a value to `VALUE_OPTIONS`) and a
valid sample command line to `sample()` in `tests/spam/completion-cases.rs`; the
unit test fails while the parser knows a command the table lacks.

**Metapackages** are ordinary signed packages with an empty file list that depend
on others: `[dependencies] runtime = ['editor', 'compiler@>=2.0.0']` and no files.
`spam install kit` makes `kit` explicit and what it depends on dependencies;
`spam remove kit` leaves them, and `spam autoremove` removes those nothing else
needs (an explicit or protected one stays, D-089). Every command already handled
them; there is no new package field. `spam files kit --json` prints `[]`; the
plain `spam files kit` prints nothing.

Tests: `spam-unit` (`completion-cases`: the table against the parser, every
position, hostile names), `make spam-core-run` (`spam-completion-test.py`: names
from a real state with the lock held elsewhere, nothing created or changed;
`spam-meta-test.py`: metapackages locally, in the user scope, with versions and
from a repository made with the real publisher commands) and `make slopsh-test`
(the hook); see TESTING.md.

### Configuration files (Stage 8 #12 part 4, D-132)

Owners' answers: item 12's answer 12 (the two files, `spam config` and `spam config
set KEY VALUE`) and 174.b (the per-attempt download limits are settings). Every
other rule here is the agent's choice, awaiting the owners (D-132's list).

```sh
spam config                                         # the settings in effect, and where each comes from
spam config --json
spam config set download.idle_timeout_ms 5000       # the user file (root: --user)
spam config set --system download.connect_timeout_ms 30000   # the system file, as root
```

**Files.** `/etc/spam/config.toml` (system) and `~/.config/spam/config.toml` (user),
in the TOML subset below. A user-scope command reads the system file, then the user
file, which wins for every key it sets; a system-scope command reads the system file
only; with `--root DIR` no file is read (every setting has its default). A missing
file or directory sets nothing. So does a directory on the path that spam does not
trust (a symbolic link such as a dotfile manager's `~/.config`, a dangling link, or
one writable by group or others such as a 0775 `~/.config`) when nothing exists
where `~/.config/spam` (or `/etc/spam`) would be below it; if anything is there,
the file is not trusted and is refused for that reason (below). The only settings:

| Key | Default | Limits, per attempt on one server |
|---|---|---|
| `download.connect_timeout_ms` | 15000 | name lookup and connect |
| `download.idle_timeout_ms` | 30000 | time without any byte sent or received |
| `download.attempt_timeout_ms` | 3600000 | the whole attempt |

```toml
# /etc/spam/config.toml or ~/.config/spam/config.toml
[download]
idle_timeout_ms = 5000   # any TOML integer of the subset: 5_000 works too
```

Values are whole milliseconds from 1 to 86400000 (24 hours). The per-file limit over
all servers ("Time limits" in "HTTP repositories") is derived from them, so it
changes with them.

**Which commands use them.** `repo add`, `repo update`, `update`, `install NAME`,
`upgrade`, `import` and `build` (its sources and build dependencies) read the files before they open or lock anything and use the values they set;
`spam config` shows them. No other command reads the files.

**A file that cannot be used** refuses those four commands (error `invalid`, exit 1,
also when only local repositories are involved) with `FILE:LINE` and the reason, or
`FILE` and the reason: a syntax error (`FILE:LINE:COLUMN`), an unknown table or key,
a value that is not an integer or is outside 1 to 86400000, a file or directory not
owned by root (system file) or the caller (user file) or writable by group or others,
a symbolic link anywhere in the path (with a `spam` directory below it), a file that is not a single-link regular file
or is larger than 64 KiB, a file or directory the caller cannot read (for example a
system file root made 0600, or `/etc/spam` 0700: every ordinary user's downloading
commands then stop with "permission denied"). Other commands are not affected. `spam config` still shows
its report (the file's status `invalid` with the reason) and then exits 1 with the
same error.

**`spam config`** prints one line per setting (`download.idle_timeout_ms = 5000 (user
file /home/u/.config/spam/config.toml; …)` or `(default; …)`) and one per file read
(`missing`, `read`, `cannot be used: …`); with `--json`: `ok`, `files` (`path`,
`source` `system`/`user`, `status` `missing`/`read`/`invalid`, `error`), `settings`
(`key`, `value`, `source` `default`/`system`/`user`, `default`) and `scope`. It is a
read-only query: an ordinary user may run `spam config --system`.

**`spam config set KEY VALUE`** changes the file of the scope (`--user`, or `--system`
as root; an ordinary user's `--system` is error `permission`). KEY is one of the three
names; VALUE is digits only (no sign, leading zero, `_` or unit); anything else is a
usage error (exit 2), as are `--root`, `--profile` and `--dry-run`. It creates missing
`~/.config` and `~/.config/spam` with mode 0700 (a missing `/etc/spam` 0755; `$HOME`
and `/etc` must exist), and writes the file with the scope's mode (user 0600, system
0644; an existing file of another mode keeps it until a `set` changes a value, since
the same value writes nothing) through a synced temporary file and a rename, under a lock on the directory
(another `config set` at the same time is `busy`). It changes only a file it can
rewrite faithfully: it replaces the value on the key's line (`KEY = V` under a bare
`[download]` header, or `download.KEY = V`), inserts a missing key right after
`[download]`, or appends a `[download]` table; every other byte stays, and the result
must read back as the old settings with that one value changed. A file in another
spelling (an inline table, quoted keys or headers) or an invalid file is refused and
left unchanged ("edit the file by hand"), and so is a change that would make the
file larger than 64 KiB (a file spam would then refuse to read). A key it inserts or
a table it appends gets CRLF line endings when the file has any CRLF (also in a file
that mixes line endings), else LF. The same value again writes nothing
(`changed: false`). A temporary file (`.tmp-<32 hex>`) that a `set` killed or failed
after writing it left is removed by the next `set`. Every path in the human output
is escaped (a line break in `HOME` stays on its line). Output: `download.idle_timeout_ms = 5000 in PATH (was 30000)`;
with `--json`: `ok`, `changed`, `file`, `key`, `value`, `previous` (the file's value
before, or null), `removed`, `scope`. Checkpoints (test program): `locked`,
`config-written`, `committed`, `commit-synced`; a failure after the rename is
`commit-uncertain`.

Tests: `spam-unit` (`config-cases`), `spam-fuzz` (configuration files and `config`
command lines against a model), `make spam-config-run` and `configured_limits()` in
`make spam-http-repo-run`; see TESTING.md. Host suites never touch `/etc/spam`: the
test program `spam-fault` reads `SPAM_TEST_SYSTEM_CONFIG` in its place.

### Package format version 1 (Stage 8 #4, D-096)

The owner chose a native indexed container with each regular file compressed
separately. All integers below are unsigned, little-endian. There is no padding.

| Offset | Bytes | Meaning |
|---|---|---|
| 0 | 8 | Magic: `53 4c 50 4b 47 00 0d 0a` (`SLPKG`, NUL, CR, LF) |
| 8 | 4 | Format version: 1 |
| 12 | 4 | Flags: 0; unknown flags are rejected |
| 16 | 8 | JSON index length in bytes |
| 24 | 8 | Compressed payload length in bytes |
| 32 | index length | UTF-8 JSON index |
| after index | payload length | Contiguous gzip streams, one per regular file |
| after payload | 64 | Ed25519 signature |

The exact file length must be `32 + index_length + payload_length + 64`. Version 1
readers reject other versions; future readers must retain a v1 decoding path when
adding versions. Files have no timestamps, owner IDs, xattrs or implicit defaults.

The signature message is the ASCII bytes `Slopinux .slpkg v1`, followed by one NUL
byte, followed by the 32-byte SHA-256 digest of **all preceding archive bytes**
(header, index and compressed payload). This is ordinary RFC 8032 Ed25519 over that
message, not Ed25519ph. The verification API takes an externally trusted 32-byte
public key; there is no self-trusting key in the archive. Key selection and trust
policy arrive with the CLI/keyring/repositories in later work items.

The JSON root has exactly two fields: `package` (the complete original TOML text)
and `files` (an array). Each file record has exactly these eight fields:

| Field | Type | Meaning |
|---|---|---|
| `path` | string | Relative UTF-8 path, sorted strictly by bytes; directories precede their descendants |
| `kind` | string | `file`, `directory`, or `symlink` |
| `mode` | integer | Permission bits 0–0777, decimal in JSON; symlinks must use 0777 |
| `size` | integer | Uncompressed file length, link-target byte length, or zero for a directory |
| `offset` | integer | Regular file's byte offset into payload; zero for other types |
| `length` | integer | Regular file's compressed byte length; zero for other types |
| `sha256` | string | 64 lowercase hex characters: digest of file bytes, link-target bytes, or empty bytes for a directory |
| `target` | string | Relative symlink target, otherwise empty |

Regular-file offsets must cover the entire payload contiguously in index order,
without gaps, overlaps or unused bytes. Each stream is a complete RFC 1952 gzip
file; concatenated members are accepted and their output sizes are added. CRC32,
ISIZE and optional header CRC are checked independently of archive signatures.
The writer emits one member, zero MTIME, no optional fields, OS=255, and deterministic
fixed-Huffman/LZ77 or stored DEFLATE blocks. The reader also supports dynamic trees.
JSON output uses the deterministic writer described below; signatures authenticate
the actual bytes rather than a reserialised interpretation.

`package` must parse as the documented TOML subset. `[package]` requires nonempty
string fields `name`, `version`, `description`, `license`, `maintainer` and a nonempty
`architecture` array of identifier strings. Name is at most 128 ASCII characters,
starts with an alphanumeric character and otherwise allows alphanumerics plus
`._+-`; version follows the rules below. The other strings are at most 4,096 bytes
and contain no controls. Architecture identifiers are at most 64 ASCII characters
(alphanumerics, `_`, `-`), at most 32 entries. `[dependencies]` requires `runtime`,
`build` and `optional` arrays (empty is valid), each at most 4,096 nonempty strings
of at most 1,024 bytes without controls. Dependency syntax is interpreted by #6;
other TOML fields are preserved for installation/build metadata.

Paths are at most 4,095 bytes and 128 components, each at most 255 bytes. Empty,
absolute, dot, dot-dot and control-character components are rejected. Every parent
must appear explicitly as a directory; duplicate paths and non-directory parents
are errors. Link targets may contain `.` and `..`, but cannot be absolute or empty;
the complete graph is expanded before processing `..`, with at most 40 symlink
hops and 8,192 component steps per link. Escapes, cycles and traversal through a
regular file are refused. Dangling links confined within the root are allowed.
Hard links, devices, FIFOs, sockets and modes outside 0777 are rejected.

The initial APIs are `package::build`, `package::verify`, and
`VerifiedPackage::extract_at`. Verification has **no filesystem access** and checks
all signatures, metadata, paths, gzip streams and per-entry checksums before it
returns an immutable verified object. Extraction creates a new 0700 directory under
a caller-controlled parent descriptor; it refuses an existing destination, walks
every directory using `O_NOFOLLOW`, creates regular files exclusively, and creates
symlinks last. It fsyncs files and directories and applies final directory modes
children-first. Ownership stays with the caller; the package root remains 0700.
A restrictive umask can cause an explicit creation/open failure; the library does
not change the process umask.

Bounds: archive at most 128 MiB including signature; index at most 1 MiB; TOML at
most 64 KiB; 4,096 entries; total unpacked file/target bytes at most 256 MiB.
The current reader and writer operate in memory. An invalid archive changes no
files. An I/O error can leave a private staging directory, never an overwritten
existing destination. Atomic publication, database updates and recovery belong to
#5; this API alone is not an installer. All failures are typed errors; allocation
failure follows the abort policy of D-065. Crypto has not had an independent review.

Host verification is `make spam-unit-run spam-fuzz-run spam-codec-run
spam-package-run`; QEMU verification uses `make run-test-spam-unit`
(`SPAM_UNIT_TIMEOUT=180` by default for exhaustive signatures under TCG). The host unit
runner changes into its own scratch directory under `build/`; do not execute the
unit/extraction probes directly in the repository or another host directory.

### Formats and versions (Stage 8 #3)

Implemented in `spam/src/` (`toml.rs`, `json.rs`, `version.rs`) and tested by
`spam-unit` (hand-made cases) and `spam-fuzz` (generated inputs). D-067 records the
choices below.

**TOML subset** (for `package.toml`, recipes and configuration). A document is UTF-8
text with LF or CRLF line endings. Supported:

- comments (`#` to the end of the line), blank lines;
- `key = value`, one per line; keys are bare (`A-Z a-z 0-9 _ -`), basic-quoted or
  literal-quoted, and may be dotted (`a.b = 1`, spaces allowed around the dots);
- `[table]` and `[[array.of.tables]]` headers, including sub-tables of the last
  element of an array of tables;
- basic strings (`"..."`, escapes `\b \t \n \f \r \" \\ \uXXXX \UXXXXXXXX`,
  Unicode scalar values only) and literal strings (`'...'`), each on one line;
- decimal integers in 64 bits: optional sign, no leading zero, `_` only between digits;
- `true` and `false`;
- arrays (`[1, 2]`, over several lines, comments inside, trailing comma allowed);
- inline tables on one line (`{ a = 1, b = "x" }`) with simple keys, no trailing
  comma.

Reported as unsupported, never guessed: floating-point numbers (including `inf` and
`nan`), dates and times, multi-line strings, hexadecimal, octal and binary integers,
dotted keys inside inline tables. Every redefinition is an error: a key twice, a table
header twice, a header for a table made by dotted keys or inline, an array of tables
after a table of the same name or the reverse, and dotted keys reaching into a table
defined by a header. Arrays and inline tables nest at most 32 deep and a key has at
most 32 parts. Errors give the line and the column (in characters).

**JSON** (generated metadata and `--json` output) follows RFC 8259, with these rules:
the input must be UTF-8; nesting is at most 64 deep; duplicate object keys are an
error; `\u` escapes must be scalar values (surrogates only as pairs); numbers keep
their exact text (always valid number syntax) and convert to 64-bit integers without
rounding. Errors give the line and the column in characters, as for TOML. Output is
deterministic: object keys are sorted, compact output has no whitespace, pretty
output indents by two spaces and ends with a newline. Signatures always cover the
written bytes, never a value re-parsed from other text (`1`, `1.0` and `1e0` are
different numbers).

**Versions.** A version is at most 128 characters of ASCII letters, digits and
`. - + _ ~`, starts with a letter or digit and has no empty part. A version that is
valid Semantic Versioning 2.0.0 orders by SemVer precedence (build metadata ignored).
Any other version is *generic* and orders by the Debian/RPM convention: it is split at
`.`, `-`, `+` and `_` and between digits and letters; numbers compare numerically,
letters bytewise, and `~` starts a pre-release, so
`1.0~rc1 < 1.0 < 1.0a < 1.0.1` and `9.6 < 9.6p1 < 9.7`. Both kinds are placed in one
order (a SemVer pre-release counts as `~` plus its identifiers), so SemVer and generic
versions of a package can be compared and sorted consistently. A *pre-release* is a
SemVer version with a `-` part or a generic version with `~`. Text that starts like
SemVer with a pre-release or build part (`1.0.0-...`, `1.0.0+...`) must be valid
SemVer: `1.0.0-rc_1` or `1.0.0-01` is an error, never a generic version (which would
sort after `1.0.0`). This includes zero-padded calendar versions with a suffix:
`2024.01.15` is a generic version, but `2024.01.15-1` is an error (leading zero in a
SemVer number); write `2024.1.15-1`, or use a fourth part such as `2024.01.15.1`. The
error names the cause: a leading zero in one of the three numbers, a leading zero in a
numeric pre-release identifier, a number beyond 64 bits, or a pre-release or build
identifier with a character other than a letter, digit or `-`. Versions with equal
precedence but different text (`1.0.0+a`, `1.0.0+b`; `1.01`, `1.1`) are different
versions, ordered by their text.

**Constraints** (`spam install xyz@1.2`, dependencies): `*`, or comparators joined
by `,` that must all hold:

| Form | Meaning |
|---|---|
| `1`, `1.2`, `1.2.3`, `9.6` | prefix: versions whose leading parts are these (`1.2` is the 1.2 series; for a generic version, its leading segments) |
| `=V` (or `==V`) | exactly V (by precedence; build metadata ignored). Against a SemVer version a short V is filled with zeros: `=1.2` is `=1.2.0`, never 1.2.5 (for the series, write `1.2`); against a generic version V is taken as written (`=9.6` is not `9.6p1`) |
| `>V`, `>=V`, `<V`, `<=V` | by the order above; a SemVer prefix compares only the parts it gives (`>1.2` means after the whole 1.2 series, and `<1.0` does not include `1.0~rc1` or `1.0.0-rc.1`, which belong to the 1.0 series) |
| `^V` | SemVer only, bound and candidate: `>=V` and below the next breaking version (`^1.2.3` < 2.0.0, `^0.2.3` < 0.3.0, `^0.0.3` < 0.0.4) |
| `~V` | SemVer only, bound and candidate: `>=V` and below the next minor (`~1.2.3` < 1.3.0) or, for `~1`, the next major |

`^` and `~` never match a generic version, and a version with fewer than three parts
(`1.2`, `2024`) is generic: for such packages use a prefix (`1.2`) or `>=`/`<`.

A pre-release matches only a constraint that names a pre-release of the same release
(`>=1.0.0-rc.1` matches `1.0.0-rc.2` but not `1.1.0-rc.1`; `>=2.0~rc1` matches
`2.0~rc2`), so `spam install xyz` never picks a pre-release by accident. A
pre-release constraint should use the same style (SemVer `-` or generic `~`) as the
package's versions: across styles the single order above decides, where a SemVer
pre-release identifier that is not a number sorts above generic text, so
`>=2.0.0-rc.1` does not match `2.0.0~rc2`. A constraint has at most 16 comparators and
128 characters.

**Packaging revisions.** Appending a Debian/RPM-style `-N` packaging revision to a
version is not supported, and SPAM has no package revision field: SemVer reads `-N`
as a pre-release identifier. Thus `2.4.1-1` sorts before `2.4.1` and is not matched
by `*`, `>=2.4` or `2.4.1` (owners' decision on #81, 2026-12-16). Do not append `-N`
revisions to a version.

## Specification

**SPAM — Slop PAckage Manager**\
**Project Specification & Development Guidelines**

- Project name: SPAM (Slop PAckage Manager)
- CLI executable: spam
- Package extension: .slpkg
- Target OS: Slopinux (x86_64 initially)
- Primary goal: Build a modern, powerful, secure, flexible and user-friendly Linux package manager.

### 1. Project Vision

SPAM should be a next-generation package manager designed to provide a significantly better package management experience than traditional package managers such as pacman, apt and dnf.

It should combine the best ideas from Nix, Guix, Homebrew, Conda and traditional Linux package managers while introducing its own features and workflow.

SPAM must prioritize:

- Excellent user experience.
- Multiple versions of the same package installed simultaneously.
- Intelligent dependency management.
- Explicit distinction between user-installed packages and dependencies.
- Per-user package installation without root privileges.
- System-wide package installation.
- Easy package creation and distribution.
- Binary package installation and local source compilation.
- Transactional operations and rollback.
- Secure package distribution and verification.
- Flexible repository management.
- Extensibility and portability.

SPAM should not simply be another traditional package manager. Its architecture should make advanced package management features easy and intuitive.

The package manager should eventually be usable on Linux distributions other than Slopinux.

### 2. Naming and Terminology

Use the following terminology consistently:

- SPAM: Slop PAckage Manager.
- spam: CLI executable.
- .slpkg: Native package archive format.
- Package: An installable software component.
- Repository: A source of package metadata and package archives.
- Store: A location containing installed package versions.
- Profile: An isolated package installation scope.
- Explicit package: A package explicitly requested by the user.
- Dependency: A package installed to satisfy another package's requirements.
- Build recipe: Instructions describing how to build a package.
- Transaction: A collection of package operations executed as one logical operation.

### 3. Package Installation Reasons

One of SPAM's most important features is intelligent package ownership tracking.

Every installed package must have an installation reason.

Supported reasons:

- explicit: The user explicitly requested the package.
- dependency: The package was installed automatically to satisfy another package.
- protected: The package must not be automatically removed.

Example:

```sh
spam install firefox
```


Result:

```text
firefox    explicit
gtk4       dependency
glib2      dependency
zlib       dependency
```


If the user subsequently executes:

```sh
spam install gtk4
```


GTK4 must become explicit.

Removing Firefox must never automatically remove GTK4.

Implement:

```sh
spam install <package>
spam remove <package>
spam autoremove
spam mark-explicit <package>
spam mark-dependency <package>
spam protect <package>
spam unprotect <package>
```


autoremove must only remove packages that:

- Are marked as dependencies.
- Are not required by any remaining installed package.
- Are not protected.
- Are not explicitly installed in the relevant profile.

Installation reasons must be tracked separately for each profile.

Dependency tracking must use a complete dependency graph rather than relying exclusively on installation timestamps or package flags.

### 4. Installation Scopes and Profiles

SPAM must support installing packages without root privileges.

There must be at least two primary installation scopes.

#### 4.1 User scope

Packages installed only for the current user.

Example:

```sh
spam install neovim
spam install --user neovim
```


Suggested directories:

```text
~/.local/share/spam/
├── store/
├── profiles/
├── database/
├── cache/
└── repositories/
```


User executables should be accessible through:

```text
~/.local/bin/
```


User libraries should be stored in appropriate user-specific locations.

Normal user installation must never modify system directories or system package databases.

#### 4.2 System scope

Packages available to all users.

Example:

```sh
sudo spam install --system firefox
```


Suggested directories:

```text
/var/lib/spam/
├── store/
├── profiles/
├── database/
├── cache/
└── repositories/
```


System-wide executable and library integration must be managed safely.

System installation requires appropriate privileges.

#### 4.3 Project environments

SPAM should eventually support isolated project environments.

Example:

```sh
spam env create myproject
spam env install myproject python
spam env install myproject nodejs
spam env shell myproject
spam env remove myproject
```


Different projects must be able to use different versions of the same software without interfering with each other.

Profiles must have independent dependency graphs, installation reasons and active version selections.

### 5. Multiple Versions and Version Aliases

This is a core SPAM feature.

Multiple versions of the same package must be installable simultaneously.

Example:

```sh
spam install xyz@1.1.0
spam install xyz@1.2.3
spam install xyz@2.0.0
```


All three versions must coexist.

Suggested store structure:

```text
store/
└── xyz/
    ├── 1.1.0/
    ├── 1.2.3/
    └── 2.0.0/
```

#### 5.1 Automatic aliases

SPAM must generate aliases pointing to the appropriate installed versions.

Example:

```text
xyz       -> xyz@1.2.3
xyz@1     -> xyz@1.2.3
xyz@1.2   -> xyz@1.2.3
xyz@1.1   -> xyz@1.1.0
xyz@2     -> xyz@2.0.0
```


Alias rules:

- xyz points to the default version.
- xyz@1 points to the newest installed compatible version in major version 1.
- xyz@1.2 points to the newest installed compatible version in the 1.2 series.
- xyz@1.1 points to the newest installed compatible version in the 1.1 series.
- Fully qualified versions identify exact versions.

Version selection must use proper semantic version comparison when packages follow SemVer.

Aliases must be generated and managed automatically.

Aliases must not contain actual package files. They should reference immutable versioned installations.

#### 5.2 Version management commands

Implement:

```sh
spam list xyz
spam use xyz@1.1.0
spam current xyz
spam versions xyz
spam pin xyz@1.2.3
spam unpin xyz
spam install xyz@1
spam install xyz@1.2
```


Version selection must be profile-specific.

Different environments must be allowed to select different versions of the same package.

### 6. Package Archive Format (.slpkg)

SPAM must use its own native package archive format: .slpkg.

The format should be documented, versioned and designed for long-term compatibility.

A package must contain:

- Package metadata.
- Package name.
- Package version.
- Architecture.
- Description.
- License.
- Maintainer information.
- Runtime dependencies.
- Optional dependencies.
- Build dependencies.
- Package files.
- File permissions.
- Symbolic link information.
- Checksums.
- Package signature.
- Installation metadata.

Suggested logical structure:

```text
xyz-1.2.3.slpkg
├── metadata/
│   ├── package.toml
│   ├── files.json
│   └── checksums.sha256
├── payload/
└── signatures/
    └── package.sig
```


This is a logical structure, not a requirement to use an uncompressed directory archive internally.

The actual archive implementation should be selected with consideration for security, performance, random access and compression.

The archive format must support future format versions and backward compatibility.

### 7. Package Creation and Build System

Creating packages should be easy.

Users must be able to create their own packages without needing to modify SPAM itself.

Suggested package recipe:

```text
xyz/
├── package.toml
├── build.sh
├── patches/
├── sources/
└── checksums
```


Example package.toml:

```toml
[package]
name = "xyz"
version = "1.2.3"
description = "Example package"
license = "MIT"
architecture = ["x86_64"]

[source]
url = "https://example.com/xyz-1.2.3.tar.gz"
sha256 = "..."

[dependencies]
runtime = ["glibc", "zlib"]
build = ["gcc", "cmake", "ninja"]
optional = []

[build]
script = "./build.sh"
```


Example commands:

```sh
spam build ./xyz
spam build ./xyz --install
spam package ./xyz
spam install ./xyz-1.2.3.slpkg
```


The build system must support:

- Source downloads.
- Checksum verification.
- Patches.
- Build scripts.
- Runtime dependencies.
- Build-time dependencies.
- Optional dependencies.
- Build configuration options.
- Cross-compilation.
- Build caching.
- Reproducible builds where possible.
- Custom package recipes.
- Binary package generation.

Build dependencies must not automatically become runtime dependencies.

Build scripts execute arbitrary code and must therefore be treated as untrusted unless explicitly trusted.

Provide isolated build environments and never silently grant build scripts unrestricted system access.

### 8. Binary and Source Installation

SPAM must support two installation methods.

Binary installation

```sh
spam install firefox
```


SPAM downloads a prebuilt .slpkg package from a configured repository.

Source installation

```sh
spam build firefox
spam install --build firefox
```


SPAM builds the package locally using its build recipe.

Users should be able to select the preferred installation method.

Example:

```sh
spam install firefox --binary
spam install firefox --build
```


The package manager should support caching locally built packages.

A locally built package must be distinguishable from an official repository binary in package metadata.

### 9. Dependency Resolver

SPAM must implement a robust dependency resolver.

Requirements:

- Recursive dependency resolution.
- Version constraints.
- Multiple versions of dependencies.
- Runtime and build dependencies.
- Optional dependencies.
- Dependency conflict detection.
- Circular dependency detection.
- Virtual packages and capabilities.
- Reverse dependency lookup.
- Dependency graph visualization.

Example:

```sh
spam deps firefox
spam rdeps zlib
spam graph firefox
```


The resolver must be profile-aware.

It must not silently modify another profile to satisfy a dependency.

It must show the user a clear installation plan before executing potentially destructive operations.

### 10. Transaction System

All package modifications should be transactional.

Example commands:

```sh
spam upgrade
spam rollback
spam history
spam transaction list
spam install firefox --dry-run
```


A transaction should:

- Resolve dependencies.
- Calculate required changes.
- Download packages.
- Verify package signatures and checksums.
- Prepare package installations.
- Validate file conflicts.
- Activate the new profile state.
- Record the transaction.

If an operation fails, the previously active profile must remain usable.

Prefer immutable package installations and atomic profile switching.

Rollback should restore a previous package state without requiring users to reinstall everything manually.

### 11. Repository System

SPAM must support multiple repositories.

Repositories should be independent of any specific hosting provider.

Support static HTTP/HTTPS repository hosting.

GitHub Pages and GitHub Releases should be usable as hosting infrastructure, but SPAM must not depend on GitHub.

Suggested repository structure:

```text
repository/
├── repository.json
├── packages.json
├── signatures/
└── metadata/
```


Package archives can be hosted separately from repository metadata. (The owners'
later answer 171.b, implemented since D-118, refuses a full URL as an archive
location: archives come only from the repository's own servers; see the HTTP
repositories implementation notes, "HTTP repositories (Stage 8 #10 part 2,
D-118)".)

Repository metadata must include:

- Repository identity.
- Repository version.
- Package names.
- Available package versions.
- Architecture compatibility.
- Download URLs.
- Package checksums.
- Package signatures.
- Dependency information.

Example commands:

```sh
spam repo list
spam repo add <name> <url>
spam repo remove <name>
spam repo update
spam search firefox
```


Users must be able to create and host their own repositories.

### 12. Security and Cryptography

Security is a fundamental requirement.

Integrate with slopcrypto where appropriate.

Requirements:

- SHA-256 package integrity verification.
- Ed25519 digital signatures.
- Trusted public keys.
- Signed repository metadata.
- Secure key management.
- Key rotation.
- Metadata expiration.
- Rollback protection.
- Package authenticity verification.
- Secure HTTPS downloads.
- Safe archive extraction.
- Path traversal protection.
- Symlink extraction protection.
- File ownership validation.
- Protection against malicious package scripts.

Never execute package installation scripts as root without an explicit and carefully designed security policy.

A package must be verified before installation.

Do not trust a package merely because it was downloaded over HTTPS.

Consider implementing The Update Framework (TUF) concepts for repository security, including root, targets, snapshot and timestamp metadata.

Private signing keys must never be stored in public repositories.

### 13. File Management

SPAM must maintain a complete database of files owned by every installed package.

It must support:

- File ownership lookup.
- File conflict detection.
- File permission tracking.
- Symlink tracking.
- Package verification.
- Missing file detection.
- Modified file detection.
- Safe package removal.

Commands:

```sh
spam owns /usr/bin/example
spam files firefox
spam verify firefox
spam check
```


Removing one package must never accidentally remove files belonging to another package.

The package manager must distinguish package-managed files from user-generated data.

### 14. Additional Features

SPAM should eventually support:

```sh
spam info firefox
spam list
spam list --explicit
spam list --dependencies
spam outdated
spam upgrade
spam clean
spam cache clean
spam export
spam import
spam lock
spam unlock
spam doctor
spam config
spam completion
```


Additional capabilities:

- Package pinning.
- Lockfiles.
- Package export and import.
- Custom repositories.
- Package signing.
- Package verification.
- Package search.
- Package recommendations.
- Package groups and metapackages.
- Automatic cache management.
- Update notifications.
- Configurable mirrors.
- Download resume.
- Parallel downloads.
- Progress indicators.
- Shell completion.
- JSON output for scripting.
- Human-readable error messages.

### 15. CLI Design

The CLI should be intuitive and consistent.

Examples:

```sh
spam install firefox
spam remove firefox
spam search firefox
spam info firefox
spam list
spam update
spam upgrade
spam autoremove
spam build ./my-package
spam rollback
spam doctor
```


Support useful flags:

```sh
--user
--system
--profile
--version
--binary
--build
--dry-run
--yes
--verbose
--json
```


Avoid unnecessary command complexity.

The default behavior should be safe and predictable.

For example, spam install without an explicit scope should install into the current user's scope when running as a normal user.

Do not silently escalate privileges.

### 16. Architecture and Code Quality

The implementation should be modular.

Suggested modules:

```text
spam/
├── cli/
├── core/
├── resolver/
├── installer/
├── remover/
├── store/
├── profiles/
├── versions/
├── aliases/
├── builder/
├── repository/
├── downloader/
├── transactions/
├── database/
├── security/
├── archive/
└── config/
```


Each module should have a clearly defined responsibility.

Separate the CLI from package management logic.

Prefer reusable libraries and well-defined internal APIs.

Use robust error handling.

Avoid unnecessary dependencies.

Document public APIs and package format specifications.

Write automated tests for critical functionality.

### 17. Development Priorities

Do not attempt to implement every feature simultaneously.

Develop SPAM incrementally.

Suggested phases:

##### Phase 1 — Core

- CLI.
- Package metadata.
- .slpkg format.
- Local package installation.
- Package database.
- Package removal.
- Explicit/dependency tracking.

##### Phase 2 — Dependency Management

- Dependency resolver.
- Version constraints.
- Reverse dependencies.
- Autoremove.
- Conflict detection.

##### Phase 3 — Multi-version Support

- Versioned store.
- Multiple installed versions.
- Automatic aliases.
- Version selection.
- Version pinning.

##### Phase 4 — User and System Profiles

- Per-user installation.
- System-wide installation.
- Independent package databases.
- Profile management.

##### Phase 5 — Repositories

- Static repository format.
- Repository metadata.
- Binary downloads.
- Signature verification.
- Repository management.

##### Phase 6 — Build System

- Package recipes.
- Source downloads.
- Local compilation.
- Build dependencies.
- Build isolation.
- Binary package generation.

##### Phase 7 — Advanced Features

- Transactional installations.
- Rollback.
- Lockfiles.
- Project environments.
- Reproducible builds.
- Advanced repository security.

### 18. Important Design Principles

These principles must guide all development decisions:

- Never sacrifice package database consistency for convenience.
- Never remove explicitly installed packages through automatic dependency cleanup.
- Never require root for ordinary per-user package installations.
- Never assume only one version of a package can exist.
- Never overwrite another installed package's files without resolving the conflict.
- Never trust downloaded packages without cryptographic verification.
- Never execute untrusted build scripts with unrestricted privileges.
- Never make repository hosting dependent on GitHub.
- Keep installed package versions separate from version aliases.
- Make package operations transactional whenever possible.
- Keep profiles and installation reasons independent.
- Make errors understandable and actionable.
- Prefer simple, composable interfaces over complicated command syntax.
- Preserve backward compatibility of package formats whenever possible.
- Design for extensibility without overengineering the initial implementation.

### 19. Final Goal

SPAM should become a package manager that makes traditional Linux package management feel unnecessarily restrictive.

Users should be able to:

- Install packages without root.
- Install packages system-wide when necessary.
- Keep multiple versions simultaneously.
- Switch between versions effortlessly.
- Understand which packages they installed themselves.
- Remove unused dependencies safely.
- Build packages locally.
- Create and distribute their own packages.
- Manage independent environments.
- Roll back failed upgrades.
- Use custom repositories.
- Trust the integrity and authenticity of their packages.

The user experience should be simple even when the underlying implementation is sophisticated.

The ultimate goal: SPAM should be one of the most flexible, powerful, secure and enjoyable package managers available for Linux.
