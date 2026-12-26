# spam status

Only verified facts, current state only: replace outdated text, do not add a log
(AGENTS.md §2). Older evidence: [STATUS-ARCHIVE.md](../STATUS-ARCHIVE.md).

## In progress

| Agent / model | Since | Task |
|---|---|---|

## State

### SPAM (`spam`)

- **State:** SYSTEM-TESTED (local subset; #7 and #8 by targeted local suites, full CI pending)
- **Implemented:** library/CLI (D-064, D-067, D-096, D-097, D-089, D-090, D-091, D-092, D-093), signed packages, gzip, local dependency transactions, atomic generations, reasons/protection, deps/rdeps/graph, autoremove, ownership and verification, several versions per name with aliases, use/current/versions, pin/unpin, user and system scopes, named profiles (`profile list/create/remove`, `--profile`), `~/.local/bin` links, system profile on the login `PATH`; repository metadata library (D-091); repository commands (D-114): `repo add/list/remove/update`, `update`, `search`, `info` of packages not installed, `install NAME` from signed local repositories with dependencies, per-scope package cache, database format 4; publishing (D-116): `key generate`, `repo create/publish/sign/rotate-key`; HTTP/1.1 download library (D-092) with `https://` over sloptls TLS 1.3 (D-119); HTTP repositories (D-118): `http://` URLs, `--mirror`, 5 parallel archive downloads, progress on a terminal; HTTPS repositories (D-120): `https://` URLs with `repo add … --ca FILE` stored per repository, TLS 1.3 through sloptls; removing packages (D-130): `repo unpublish/clean`, removal records, client warnings; `history`/`transaction list`, `rollback [ID]` and `clean` (#12 part 1, D-131); updates (D-134): `outdated`, `upgrade [NAME]`, optional dependencies shown as recommendations; lockfiles and export/import (D-135): `lock`, `unlock`, `export FILE`, `import FILE`; `doctor` and `env shell` (D-136); completion and metapackages (D-137, #12 part 6): `spam completion WORD...` (commands, options, installed/profile/repository names read without the lock), metapackages (packages with no files) tested on every path; configuration files (D-132, #12 part 4): `spam config`, `spam config set`, the per-attempt download limits as settings; #11 part 1: the isolated build sandbox library `spam::sandbox` (D-112); #11 part 2: source archives and patches (D-129); #11 part 3: recipes, `spam build`, `spam package`, build cache, `--install` (D-133); private build-cache cleanup (D-138); #11 part 4: build dependencies from repositories into the store, shown at `/deps/NAME` (D-139); mandatory script seccomp filter (D-112, #437)
- **Missing:** #11 `install --build NAME` (owners' question in D-139), `https://` recipe sources (D-133); #14; named groups (postponed, D-137)
- **Builds:** ok 2026-12-06 (#6: audits, Clippy, clean-build reproducibility; #7: build and Clippy of the SPAM crates locally)
- **Tests:** #12 part 1 (local, 2026-12-12, D-131): unit 3,689; nineteen fuzz families × 12,000 PASS; history suite 494 commands with rollback/clean fault matrices; full core suite and QEMU on CI. #8 merged with #7's alias trees (test VM, 2026-12-07): unit 3,230 and core 7,440 commands as `slop` and as root; sixteen fuzz families × 12,000 PASS (binaries; runners over their emulated limits); core QEMU 198 checks PASS. Before the merge, #8 with the PR #110 review fixes: unit 3,197 and core 4,456 commands as `slop` and as root (no SKIPs); fifteen fuzz families × 12,000 PASS; core QEMU 171 checks PASS. Earlier, #8 local on the tree merged with #106 `4cf2e8e` (contains `main`): unit 3,166 (as `slop` and as root); fifteen fuzz families × 12,000 PASS; core 3,506 commands as `slop`, 3,084 as root with two explicit SKIPs; core QEMU 112 checks PASS (system scope as root, uid 1000 through the login `PATH`). #7 local: unit 3,040; core 2,485 commands; core QEMU 60 checks PASS. #6: codec 1,113; extraction 1,071; all 20 QEMU suites PASS. #9 part 1 (UNIT-TESTED) locally after the review fixes: unit 3,301, repository families × 12,000 (role documents, state, multi-update workflow, selection) and 5,459 metadata mutations (CI pending). #9 part 2 (test VM, 2026-12-07): unit 3,916; all fuzz families × 12,000 PASS (runner); core 8,080 commands as `slop`, 8,076 as root (new matrices: repo add 6, remove 5, update 6, install from a repository 24); QEMU `run-test-spam-repo` 45, `run-test-spam-core` 198, `run-test-spam-unit` 3,916 PASS; after review round 1: unit 3,922, fuzz PASS, core 8,226 as `slop` and 8,222 as root, QEMU repo 45, core 198, unit 3,922 PASS, nine mutants killed (CI pending). #9 part 3 (2026-12-07): unit 4,175 and core 8,425 commands as `slop` (VM); fuzz × 12,000 PASS (Rosetta); QEMU `run-test-spam-publish` 45, repo 45, unit 4,175 PASS; eleven mutants killed (CI pending). #9 part 4 (2026-12-11, dev container, merged with the base at `d808174`): unit 5,184, fuzz PASS, host unpublish suite PASS, eight mutants killed; review round (2026-12-12): unit 5,227, fuzz PASS, host unpublish, publish and repo suites PASS (payload stood in), three more mutants killed (CI pending). HTTP (#10 part 1, local test VM): unit 3,380 in total on its branch, URL/HTTP-response fuzz families, loopback suite 256 checks as uid 1000 and root PASS. #10 part 2 (test VM, 2026-12-07): unit 4,911, HTTP repository suite 573 commands, core 8,432 as `slop`; fuzz × 12,000 PASS (Rosetta); QEMU `run-test-spam-http` 39 PASS; twelve mutants killed (CI pending); after review round 1, the owners' answers and the merge with #126 `009845a`: unit 5,159, HTTP repository 783 commands, core 8,788 as `slop` and 8,784 as root, library 349, fuzz × 12,000 PASS (750 HTTP scenarios), QEMU http 39, repo 45, publish 45 PASS (CI pending). HTTPS (#13 part 5, container 2026-12-07, after fix round 1): unit 3,561, `spam-https-run` PASS (39 transport checks, fixed and 400 + 100 fuzz cases, 185 loopback checks), 13 + 8 mutants caught; CI PASS at `179476a` before fix round 1. #13 part 6 (D-120, 2026-12-07): container: unit 5,377, fuzz × 12,000 PASS (the list family with `ca` values), `spam-https-run` 246, sloptls suites PASS; test VM as `slop`: HTTPS repository suite 520 commands (with the add/remove fault matrices and criterion 9 over three transports); QEMU `run-test-spam-https` 41 checks PASS under TCG (12 s); core 8,788 commands and HTTP repository 783 as `slop` (test VM) after the merges; 17 of 17 D-120 mutants killed (CI pending); after the owners' answers of 2026-12-11 and the merge of #129 `3633e08` (container): unit 5,708, fuzz × 3,000 PASS, `spam-https-run` 258, HTTPS repository suite every section PASS with installed programs stubbed, mutants M22–M24. #12 part 2 (Docker, 2026-12-12): unit 5,387, upgrade host suite 416 commands (24-checkpoint matrix), repository rules 261 commands, fuzz × 3,000 PASS; two mutants killed; after the independent review's fix round: unit 5,387, upgrade host suite 501 commands, repository rules 261, fuzz × 1,000 PASS, review mutants M2 and M7 killed by the host suite (CI pending). #12 part 3 (Docker, 2026-12-12): unit 5,453, lock host suite 668 commands (lock 4, unlock 3, import 31 checkpoints), upgrade 416 and repository rules 261 commands, fuzz × 3,000 PASS (lockfile and export-file families); two mutants killed; after merging part 2's review fix round: unit 5,453, lock 668, upgrade 501 and repository rules 261 commands PASS; after part 3's independent review fix round: unit 5,458, lock 756, upgrade 501, repository rules 261, fuzz × 1,000 PASS, the review's three surviving mutants killed by the host suite (CI pending).; #12 part 5 (D-136, 2026-12-12, container under Rosetta): unit 5,416, the doctor suite 188 commands (187 as root) with its 9-checkpoint `--fix` matrix, core QEMU 202 PASS (CI pending); #12 combined (`stage8-12-management`, container, 2026-12-12): unit 7,098, fuzz × 1,000 PASS, config 186, history 560, upgrade 501, lock 774, repository rules 261, doctor 237, completion 29, metapackages 73, cache clean 265, unpublish 139, HTTP repository servers 287, HTTPS repository 756 (installed programs stubbed) commands PASS (CI pending); #11 part 1 (2026-12-07, local, with the owner's answers): `run-test-spam-sandbox` 205 checks PASS (uid 1000 running as the build ID 7000, real slopsh/slopbox; 8 fail without the build ID, 14 without the base `/bin` rule, 11 against the library before the second review, 20 of the earlier ones against the first); `spam-sandbox-run` in the test VM 130 checks as `slop` (real runs), 103 as root (uid-0 refusal, 1 SKIP); earlier 56 with 8 named SKIPs with user namespaces off; all non-equivalent mutants caught (TESTING.md). #11 part 2 (D-129, source archives and patches, with the review fixes): unit 3,870, package 1,071, 22 fuzz families × 12,000 and `spam-archive` 739 checks (743 with permissions enforced) PASS locally; CI green on `88074dc` before the fixes. #11 part 3 (D-133, local): unit 3,954, three new fuzz families at 2,000/3,000 inputs, `spam-build-run` 708 checks, QEMU `run-test-spam-build` 30 checks PASS; #11 part 4 (D-139, local): unit 5,677, `spam-build-run` 2,176 checks, QEMU `run-test-spam-build` 60 checks PASS
- **Known problems:** bounded in-memory parsing/search; D-134's agent's choices (a)–(s) and the review's seven questions await the owners; a full upgrade above 256 package versions is refused (`spam upgrade NAME` suggested only when several names are outdated); upgrade planning time grows about 7× when the names double; D-135's two file formats, agent's choices (a)–(s) and the review's four questions await the owners; `import` does not restore pins, defaults, protection or `--with-optional`; `check` reads only the selected profile's lockfile; D-120's questions answered 2026-12-11 (eight of the agent's choices, L–S, await the owners); D-118's questions answered 2026-12-11 (four of the agent's readings await confirmation; 174.b's limit settings built by D-132 (#12 part 4), twenty agent's choices awaiting the owners); nine D-114 open questions and review round 1's A–D and thirteen D-116 open questions implemented conservatively; metadata load was quadratic in targets entries and removal records (sloplibc's old allocator; measured before D-121: 4,000 records 23 s under Rosetta; not re-measured since, D-130); superseded repository state files are deleted after each successful update (D-114 round 2), and retained states of removed repositories stay until resumed, forgotten or dropped (D-114, answers 164 and 166.b); cached archives stay until `spam cache clean` (D-138), which also removes cached builds and interrupted cache writes; store objects, generations no history lists (abandoned, or made before D-131), removed profiles and interrupted profile creations are retained (`spam clean` removes only old listed states; the rest awaits the owners' answers to D-131); directories above 32,768 entries are refused (the error names the directory and the limit; only the read-only profile listing adds `nothing was changed`, #176)

## Known issues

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

## Next tasks

Stage 8 items #1 to #13 and the recipe work (#426 to #439) are merged. Start with
[HANDOFF.md](HANDOFF.md) and [README.md](README.md).

1. Move to its own repository, directly after `sloptls`
   ([the steps](../DECENTRALIZATION.md#moving-a-component), D-254). Before the source is removed
   here, the build needs a pinned `spam` and `run-test-slopcc-package` must not link its library.
2. Questions recorded as waiting for the owners. Check the decision first, since some may
   have been answered there: D-093 (confirm the relayed answers), D-114 round 4 (a)–(j),
   D-116 (removing a given-up release's versioned files), D-118 (170, 171, 175, 192),
   D-119 (alert wording, fix round 3), D-120 L–S, D-129, D-130, D-132 (twenty questions, the
   per-file limit first), D-133, D-134 (a)–(s) and seven review questions, D-135 (the two
   file formats first), D-136, D-138 and D-139.
3. Warn when an installed package hides a command of the system (the owners' decision, D-256).
4. Measure `Targets::parse` and the repository commands on a 16,384-entry document
   (see *Known issues*).
