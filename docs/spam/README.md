# SPAM — Slop PAcker Manager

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
Candidates are signed local archives; repositories remain #9–#10. Item #11 part 1
adds the isolated build sandbox as a library (D-112), without a `spam build` command;
part 2 adds the source-archive reader and the patch applier, also as libraries (D-129);
part 3 adds recipes, `spam build` and `spam package` (D-133), without build
dependencies and `install --build` (both need repositories).
See STATUS.md for validation evidence;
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
subset, assembler, linker) is agreed with the owners before item 14 starts.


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
no signing secret is generated/stored by the installer. Repository keyrings,
revocation and rotation are future work item #9.

The default state is `$HOME/.local/share/spam`; `--root /absolute/private/state`
selects another independent state directory. Normal commands support `--user`,
`--system`, `--profile NAME`, `--json`, `--verbose`, and `--yes` (commands are
noninteractive); scopes and profiles are described in "Scopes and profiles" below.
`--dry-run` previews mutations without creating state or publishing a generation.
State paths must be absolute UTF-8 without `.`/`..` components. State/managed
folders must belong to the caller and have no group/other permission bits.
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

New database generations contain format 3 JSON (D-090) with their ID, package
records sorted by name and Version order (`name`, `version`, `archive`, accepted
public `key`, `reason`, `protected`, `with_optional`, `files`), complete manifests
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
Rollback/history/cleanup UI is #12, not part of this core command set.

`verify NAME` checks the original archive signature, database manifest, stored
bytes/types/modes/links and that package's active paths. `check` additionally
validates the complete active tree, including missing and unmanaged entries,
and the complete runtime/selected-optional dependency graph.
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
never installed as runtime dependencies; their build-environment integration is #11.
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
files without deleting retained store objects or old generations; cleanup is #12.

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
  Repository lookup is #9; no other source is searched.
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

**Dependencies.** A requirement is satisfied by any installed matching version.
Graph reconstruction picks, among versions of one name, the newest that matches
(real names before virtual providers, independent of the default), so autoremove
drops an older dependency version once a newer one serves the same requirement.
A package may conflict with other versions of its own name (`conflicts =
['xyz@<2.0.0']`); such versions are never selected together.

**Limits.** 256 installed versions in total, 4,096 manifest entries across them.
Alias trees: at most 4,096 entries below one exact alias (implied by the manifest
bound) and 65,536 filesystem entries in one generation's `aliases/` (exact
directories, everything below them and the partial links), both checked before
any link validation and before staging; exceeding them gives error code
`invalid` with the messages `an alias tree exceeds 4,096 entries` and `alias
trees exceed 65,536 entries in one generation`. The measurement behind the
generation bound is in D-090. Every retained generation keeps its alias trees
(old generations are kept until cleanup, #12).
Generic versions have no series aliases. Repository versions in `versions` are
a later item (#9). Since #8 every path above is per profile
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
whose files are never changed after publication (generations are only added, and
nothing is deleted before cleanup #12). So a query while root mutates gives the
state before or after root's commit, never a mixture, and is never `busy`. State
must still be root-owned with the system modes. `check` by an ordinary user
audits that generation but repairs nothing: its JSON has `"read_only": true` and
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
    │   ├── generations/g-HEX/{database.json,tree/,aliases/}  aliases/NAME@VERSION/ is a link tree
    │   └── links.json               user scope only: ~/.local/bin record
    ├── NAME/                        spam profile create NAME
    ├── .create-HEX/                 an interrupted profile create (ignored)
    └── .removed-NAME-HEX/           a removed profile, retained until cleanup (#12)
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
scope through `PATH`. `spam env` (#12) will build on named profiles.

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
`PATH=/bin`.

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
mountinfo, or a deleted directory, refuses the build (`overlap` EINVAL). The output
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
`exec`, `wait`, and (added by the PR #121 review) `signals` (every signal to its
default, empty mask), `init-stdio` (the init's own 0-2 become `/dev/null`), `relay`
(the script's output pipe), `overlap` and, for the owner's base `/bin` rule,
`base-bin` (the opened `/bin` is the checked one). A `Setup` error is only ever sent before
the script is started (the init's last one is the relay pipe's `O_NONBLOCK`, set
before the fork; the script's own process reports `stdio`, `close-descriptors`,
`resource-limits` and `exec` before its exec). Before the clone the parent also refuses: an invalid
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
elsewhere) while `run` runs; sloplibc cannot install a SIGCHLD handler that would.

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
byte-identical builds. **Still to do:** build dependencies resolved from repositories
and signed recipes in repositories (`install --build NAME`, decision 7), both after
#9/#10, and a minimal seccomp filter.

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
every agent's choice (marked as awaiting the owners) are in D-133. **Unfinished:**
build dependencies from repositories (a recipe that declares any is refused) and
`spam install --build NAME` (repository recipes) need repositories (#9, #10) and are
not implemented; the minimal seccomp filter the owners asked for (D-112) is added in
a later part.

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
build = []                # must be empty for now (needs repositories)
optional = []

[[source]]                # or one [source] table; 1 to 16 sources
url = "http://example.com/xyz-1.2.3.tar.gz"  # or: file = "xyz-1.2.3.tar.gz" in sources/
sha256 = "64 lowercase hex digits"
patches = ["fix-build.patch"]  # file names in patches/, applied in this order

[build]
script = "./build.sh"     # one file name in the recipe directory

[options]                 # optional: NAME = "default"
GREETING = "hello"
```

Refused: any other top-level table or key (also `[local-build]`, which SPAM writes);
unknown keys in a source or in `[build]`; `https://` sources (until TLS exists) and
other schemes; source file names other than `*.tar` and `*.tar.gz` (letters, digits,
`. _ + -`); a source without `sha256`; the same URL, file, checksum or patch twice;
more than 64 patches; option names other than `[A-Z][A-Z0-9_]*` (at most 64 bytes)
and values other than printable ASCII (at most 256 bytes); more than 64 options;
`package.toml` over 64 KiB, a script over 1 MiB, a patch over 4 MiB; symbolic links
for any file or directory SPAM reads.

**`spam build DIR --sign-key FILE`** `[--option NAME=VALUE]... [--output DIR]
[--no-cache] [--time-limit SECONDS] [--install [--profile NAME]] [--json]`, as an
ordinary user only (user or group ID 0, also as a supplementary group, is refused
before anything is read). In order:

1. Everything is read and checked before anything is created: the recipe, the options
   (`--option` sets a declared option; undeclared or repeated names are refused), the
   script, the patches, the signing key's public half and every local source's
   SHA-256. An existing output file is refused here, and so is a `package.toml`
   whose metadata with the `[local-build]` table (step 6) would exceed D-096's
   65,536 bytes.
2. Unless `--no-cache`: a cached package for the same inputs is checked (see *Build
   cache* below for what that covers) and copied to the output (`(reused from the
   build cache)`); nothing runs.
3. A private build directory `STATE/build/build-RANDOM` (0700) is created; `http://`
   sources are downloaded into it (at most 4 at once, each at most 320 MiB; each
   attempt may take up to an hour, and `--time-limit` does not count this time) and
   checked. Each source must hold exactly one top-level directory, which is unpacked
   to `area/src/NAME` with every time set to 0; its patches are applied in order.
   Every source is held in memory at once while this happens (measured: 111 MiB for
   one 40 MiB source, 257 MiB for four; estimated 5–6 GiB at the limit of 16 sources
   of 320 MiB each).
4. The script runs in the build sandbox (D-112) as `/bin/slopsh /recipe/SCRIPT`:
   `/bin` is the base system's, read-only; `/recipe` holds only the script, read-only;
   `/build` (`src/`, `destdir/`, `home/`, `tmp/`) is writable and the working
   directory; no network; umask 022; time limit `--time-limit` (default 3,600 s). Its
   only environment is `DESTDIR=/build/destdir`, `HOME=/build/home`, `LANG=C`,
   `PATH=/bin`, `SOURCE_DATE_EPOCH=0`, `SPAM_OPT_NAME=VALUE` per option,
   `SPAM_TARGET=<architecture>`, `TMPDIR=/build/tmp`, `TZ=UTC`. Its output goes to a
   log file that is shown on standard error afterwards, every byte other than
   printable ASCII, tab and newline as `\xNN`. The signing key is never inside.
5. A nonzero exit, a signal or the time limit fails the build. Otherwise everything in
   `$DESTDIR` becomes the package, checked like any package (D-096) and more: refused
   are an empty `$DESTDIR`, files not owned by the user, hard links, set-user-ID,
   set-group-ID and sticky bits, devices, FIFOs and sockets, unreadable entries,
   absolute or escaping symbolic links, invalid names, more than 4,096 entries or
   256 MiB. A refusal names the entry with every byte other than printable ASCII
   as `\xNN` (so are names from archives, patches and `package.toml` keys in
   other messages), so a name cannot send control sequences to the terminal.
6. The key file is read again and must still hold the same key; the package is
   signed. Its metadata is `package.toml` unchanged plus a table that marks it as
   built locally:

   ```toml
   [local-build]
   target = "x86_64"

   [local-build.options]   # only if the recipe declares options
   GREETING = "hi"
   ```

7. The build directory is removed (also after any failure; a killed `spam` leaves it
   behind). The package goes to the cache (unless `--no-cache`) and to
   `OUTPUT/NAME-VERSION-ARCH.slpkg` (default: the working directory), each written as
   a 0600 temporary file `.spam-build-RANDOM` and renamed to its name after a check
   that the name is free. The rename itself cannot refuse an existing name (SPAM has
   no system call for that yet), so a file that appears between the check and the
   rename (written by another program of the same user, or in a shared directory
   without the sticky bit) is replaced. A `spam` killed between writing and renaming
   leaves the temporary file behind; it is never used, and nothing removes it yet.
8. `--install` installs the new package into the current (or `--profile`) profile with
   the build's public key, as `spam install FILE --key` would.

The output names the file, its SHA-256 and the public key that verifies it
(`--json`: `ok`, `package`, `name`, `version`, `architecture`, `sha256`, `cached`,
`public_key` and, with `--install`, `install`).

**Signing key.** A file of the user's own (single link, no group or other access) with
the 32-byte Ed25519 seed: 32 raw bytes or 64 lowercase hex digits and an optional
newline. SPAM reads it outside the sandbox, keeps the seed in memory only while it
derives the public key or signs, and wipes it.

**Build cache.** `STATE/build-cache/KEY.slpkg`, where KEY is the SHA-256 over
`package.toml`, the script, every patch in order, the resolved options, the target
and the signing public key (build dependencies join once they exist). Sources are
covered by their checksums in `package.toml`. Not in the key: the base system's
`/bin` and SPAM's own version (a later SPAM that builds differently reuses entries an
older one made). On a hit SPAM checks exactly three things: the entry is a
single-link regular file of at most 128 MiB (not a symbolic link or a directory), its
signature verifies with this signing key, and its metadata equals this recipe's
`package.toml` plus `[local-build]` (target and options). The script and the patches
are not in the metadata, so they are not checked: an entry built from the same
`package.toml` and options with another script or other patches, if placed under
this build's KEY, is accepted and used. Placing it there needs write access to the
user's own private state directory, which the build script does not have. An entry
that fails a check is an error that names it and says why (remove it, or use
`--no-cache`); nothing is removed. `--no-cache` neither reads nor writes the cache,
so it also leaves a bad entry in place. Nothing removes cache entries yet (cleanup
is #12).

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
#4 did not reuse its implementation. Non-blocking follow-up #81 is recorded in
STATUS.md; #79, #80 and #82 were fixed on `main`.

### HTTP client (Stage 8 #10 part 1, D-092)

A library only (`spam/src/{url,http_response,net,http,download}.rs`); no `spam`
command uses it yet. Owner decisions (D-092): at most **5 redirects** per request;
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

**Supported subset.** `http://host[:port]/path?query` URLs (DNS names, dotted IPv4,
bracketed IPv6; an empty port means 80; no user information; RFC 3986 characters
and `%HH` escapes; dot segments removed; a fragment is checked and dropped);
`https://` fails with "HTTPS is not supported yet", every other scheme with
"unsupported URL scheme". `GET` with `Host`, `User-Agent: spam`, `Accept-Encoding:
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
outlive it. **There is no overall limit per download** (owner): a job takes at
most mirrors × total limit plus the time to hash the file, and a run of J jobs
with concurrency C at most ⌈J/C⌉ times that. The resolver's 64 KiB buffer is
allocated once on the heap. Lookups and hashing a finished file are synchronous
and pause the other transfers while they run (a lookup at most for the smaller of
the connect and the total time left).

**Redirects.** 301, 302, 303, 307, 308 with exactly one `Location`, resolved per
RFC 3986 §5.2 (absolute, `//host`, `/path`, relative and `?query` forms). A target
already visited in the chain is `redirect-loop`; the 6th redirect is
`too-many-redirects`; `https://` is `https-unsupported` and fails only that
mirror. `Range` is carried to the target. **A redirect may lead to any host and
port, including loopback (`127.0.0.1`, `::1`) and private addresses** (owner):
a mirror can make SPAM send a plain `GET` with the fixed headers to a service on
the user's machine or network. Nothing but the request line, `Host` and the fixed
fields is sent, and what comes back is verified like any download; the
integration should still keep this in mind (for example when reporting errors).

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
| `bad-url` / `https-unsupported` | invalid mirror URL or redirect target; HTTPS | yes |
| `resolve` | the name did not resolve (`slop_resolve` status) | yes |
| `connect` / `connect-timeout` | every address failed or the connect limit passed | yes |
| `io` | `send`/`recv` failed (e.g. reset) | yes, partial kept |
| `idle-timeout` / `total-timeout` | idle or total limit | yes, partial kept |
| `protocol` | malformed response or early close (a `ParseError`) | yes; partial kept only for `Truncated` |
| `status` | any other status (404, 500, a 416 not handled above, …) | yes |
| `missing-location` / `too-many-redirects` / `redirect-loop` | redirect errors | yes |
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

**Deliberately not implemented or stricter than the RFCs:** HTTPS (#13), proxies,
cookies, authentication, content codings, keep-alive/pooling, pipelining, HTTP/2,
conditional requests and `If-Range`, retries on the same mirror, IDNs, IPv6 zone
identifiers; host names with a trailing dot (`a.example.`) are refused; lines
ending in a bare LF are refused (RFC 9112 §2.2 allows accepting them); duplicate
`Content-Length` fields are refused even when equal (RFC 9110 §8.6 allows
accepting them).

**Still to do in the integration PR:** use the client for HTTP repositories and
`spam install` (passing size and SHA-256 from signed metadata), apply the
concurrency default of 5, choose cache/`.part` paths, render progress, and add the
QEMU end-to-end test of criterion 7 (HTTP repository served by the test host).

**Tests.** `spam-unit` (URLs, joins, request bytes, the response parser whole and
byte by byte, every `ParseError`, `Content-Range`, error classes); `spam-fuzz` URL
and HTTP response families (12,000 inputs each, results independent of how the
input is split, an oracle for unmutated generated responses); `make spam-http-run`
drives `spam-http-test` against the loopback fixture server
`tests/spam/httpfixture.py` (TESTING.md lists the cases).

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

## Specification

**SPAM — Slop PAcker Manager**  
**Project Specification & Development Guidelines**

- Project name: SPAM (Slop PAcker Manager)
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

- SPAM: Slop PAcker Manager.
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


Package archives can be hosted separately from repository metadata.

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
