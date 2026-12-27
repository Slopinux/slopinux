# SPAM handoff — Stage 8 #9 parts 2 to 4, #10 part 2, #13 part 6

## SPAM test repositories

See the [current channel notes](LIVE-REPO.md) for `core`, `extra`, `community`
and `dev`.

**Historical inventory:** The `main` test repository at `https://spam.piwo.ovh`
was retired on 2026-12-20. Its version 5 metadata listed `hello` 1.0.0 and
`slopfetch` 0.1.0, 0.1.1 and 0.1.2. Its root fingerprint and client commands
do not apply to the current channels.

## Item 12 combined (`stage8-12-management`, 2026-12-12)

The seven item-12 parts are merged onto `main` (5dd0e033) on `stage8-12-management`,
one merge commit each, in this order: `stage8-12a-history` (part 1, D-131),
`stage8-12c-lock` (part 3, D-135, bringing part 2, D-134), `stage8-12e-doctor`
(part 5, D-136), `stage8-12f-completion` (part 6, D-137), `stage8-12g-cache-clean`
(part 7, D-138), `stage8-12d-config` at `60e9118b` (part 4, D-132). The points where
the parts meet were fixed after the merges, each test first, and recorded in the
nearer decision: completion of every command (D-137), `upgrade` and `import` reading
the configured download limits (D-132), a package its repository removed in
`outdated`/`upgrade` (D-134), `rollback --dry-run` under a lockfile (D-135), doctor
and the other parts' files (D-136). Open for the owners: the agent's choices those
notes list, `tls_warnings` in `upgrade`/`import --json` (D-134), doctor and the
lockfile check (D-136). Next: merge item 11 (`stage8-11-build`) and check where the
two items meet (completion of the build commands, `cli::downloads()` for source
downloads, `doctor`/`clean`/`cache clean` against the build cache and build
directories).

**Since:** item 11 (`stage8-11-build`, `f814bab7`) is merged on
`stage8-11-12-spam` (one PR for items 11 and 12). Where the items meet: completion
of `build`/`package` (D-137), the configured download limits for `build`'s sources
and build dependencies (D-132, the agent's choice), and the item-12 commands
against built packages and the build's files (D-139, D-133, D-136, D-138), each
pinned in `spam-build-test.py`. D-138 question 6 is decided (#438): `cache clean`
removes private cached builds and interrupted cache writes. Builds wait for the
directory lock at lookup and publication; cleanup returns `busy` on contention.
Upgrade older writers before using cleanup. Still open: abandoned work directories
(D-133 B10) and store cleanup (D-139 C5).

## Next session: after `https://` repositories (#13 part 6, D-120)

Updated 2026-12-11 on `stage8-13f-https-repos` (base: PR #129's `stage8-10b-http-repos`,
merged in at `3633e08`; PR #127's `stage8-13e-https-download` merged in at `a1713a9`,
and through it #125 and #123 until they are merged). The #127 merge put the refused
servers of a job into `http::Fetch::refused` (this branch passes `Transfer::start`'s
arguments as a `Fetch`); the HTTPS test servers confirm ALPN `http/1.1` (138.a). A
later merge of the TLS branches touches `http.rs`/`http_tls.rs`/`download.rs` (the
`Fetch` fields, the close_notify wait, the scheduler's `awaiting_close` rule) and,
for a new TLS error, `repo_http::tls_class`, `down` and `ranked`.

- **What exists.** `spam repo add NAME https://… --root-sha256 HEX --ca FILE [--mirror
  https://…]`; the CA file's bytes stored as `STATE/repositories/c-<32 hex>.pem` and
  named with their SHA-256 in the list entry's `ca` field (format 2, D-118 175.b); later commands
  use only the copy (`repos::Repos::anchors`, parsed once per repository and command;
  read-only commands only check it, `Repos::load_state`); a damaged copy makes the
  repository damaged (`repos::Damage { ca: true, .. }`); `repo remove` deletes the copy
  (`repo-ca-removed`), `check` and `remove_unnamed` delete copies no list names.
  `repo set-ca NAME FILE` (178.b, `repo_cli::set_ca`) replaces the copy in one list
  commit and changes nothing else. A refused certificate outranks other network
  failures in the stored code (187.a, `repo_http::ranked` in `classify` and
  `combine`); `install --json` carries `tls_warnings` (184.b,
  `repo_install::fetch_all` → `Prepared::tls_warnings`). A complete TLS response
  waiting only for close_notify is finished at the job's deadline
  (`Transfer::awaiting_close` in the scheduler).
  Scheme selection: `repo_config::is_https`/`is_remote` in `RepoTransport::open`,
  `archive_source` and `List::parse`/`encode`. Installs: one download run per
  `https://` repository (`repo_install::download`, `runs`). Codes: `Net::Tls(Tls)`,
  `net-tls-*` (`repo_config::TLS_CODES`). Warnings for refused certificates when another
  server served: `HttpRepository::warnings`, `Got::warnings`, `tls_warnings` in JSON.
- **Tests.** `tests/spam/https-repo-cases.rs` (unit), the list fuzz family's `ca`
  values (`tests/spam/repo-list-fuzz.rs`), `scripts/tests/spam-https-repo-test.py`
  (`make spam-https-repo-run`; `SPAM_HTTPS_REPO_SECTIONS=a,b` runs single sections for
  mutation runs; it needs the test VM on the Mac because it runs installed programs),
  `tests/spam/spam-https-selftest.rs` with `scripts/tests/spam-https-qemu-test.py`
  (`run-test-spam-https`; the CA reaches the guest over a control port, nothing
  generated is in the image). `RepoServer(tls=ssl_context)` in `tests/spam/httpfixture.py`
  serves any repository over TLS with every misbehaviour of #129's suite.
- **Pending owner questions that will change behaviour under you:** D-120 L–S (the
  agent's choices for the answers of 2026-12-11: `set-ca` without a connection, with
  the last result kept, `invalid` for a repository that is not `https://`, replacing
  identical bytes; the `tls_warnings` name and shape; what a refused certificate
  outranks; a complete response at the job's deadline; S: a refused server asked
  again in SPAM's separate runs for one file); A–K were answered and built
  on 2026-12-11; D-119's remaining points (the wording per alert, question 9, the ALPN and
  close_notify answers being re-confirmed); D-118's readings awaiting confirmation (#129); D-115
  and D-117's points under re-confirmation (#123, #125). Change only the behaviour an
  answer names, with its test.
- **Since (2026-12-12):** item 12's seven parts are combined on
  `stage8-12-management` (section "Item 12 combined" above); item 11 is on
  `stage8-11-build`.

## Stage 8 #12 part 3 (D-135): `lock`, `unlock`, `export`, `import`

Branch `stage8-12c-lock`, stacked on `stage8-12b-upgrade` (part 2 below).
- **Code.** `spam/src/lockfile.rs`: the lockfile format (`Lock::of`, `encode`,
  `parse`, `allows`), `read` (owner, mode, single link, bound), the lock rule
  (`added`, `check`, `guard`, `refused`), `write`/`remove` (the commit points of
  `lock`/`unlock`) and `check_profile` (`spam check`). The rule is applied in
  `install::Prepared::prepare` (repository offers and discovered entries filtered
  by `install::offered`, local archives by `locked_archive`, `outside_lock` for a
  resolver failure after filtering), in `upgrade::compare`/`plan` (status
  `Locked`), in `import::plan`, on each finished plan, in `Prepared::commit` and in
  `Store::publish`. `spam/src/export.rs`: the export format and the file's path
  rules (`keyfile::split`, `fs::absolute`, `keyfile::create`); `spam/src/import.rs`:
  the multi-root planner (the per-name path of `install NAME`). CLI: `cli::lock`,
  `export`, `import`, and `apply` (shared by install and import).
- **Downloads.** `import` fetches archives like `install NAME`; `lock`, `unlock`
  and `export` contact nothing. When this branch meets `stage8-12d-config`, add
  `import` to `cli::downloads()` together with `upgrade`.
- **Open.** D-135's first two questions (the two file formats), its agent's
  choices (a)–(s) and the independent review's four questions await the owners; change only what an answer changes, with its
  tests (`tests/spam/lock-cases.rs`, `tests/spam/lock-fuzz.rs`,
  `scripts/tests/spam-lock-test.py`).

## Stage 8 #12 part 2 (D-134): `outdated`, `upgrade`, recommendations

Branch `stage8-12b-upgrade`, stacked on `stage8-10b-http-repos` (PR #129).
- **Code.** `spam/src/upgrade.rs`: `newer` (the only place an upgrade chooses a
  version; under a lockfile `compare` gives it only locked offers, D-135), `compare` (statuses per installed
  name), `outdated`, `plan` (the upgrade under the scope lock, building an
  `install::Prepared` that `commit` publishes) and `removals` (answer 6). Shared with
  install: `install::fetch_selected` and `install::finish`; recommendations:
  `Prepared::recommendations`. CLI: `cli::upgrade`, `with_recommendations`.
- **Downloads.** `upgrade` fetches archives (HTTP repositories too) through
  `repo_install::fetch_all`, as `install NAME`; `outdated` contacts nothing. A
  configuration branch's list of downloading commands must include `upgrade`.
- **Open.** D-134's agent's choices (a)–(s) and the seven questions from the independent review await the owners; change only the
  behaviour an answer changes, with its tests (`tests/spam/upgrade-cases.rs`,
  `scripts/tests/spam-upgrade-test.py`).

## #12 part 4 on top of #10 part 2: configuration files (D-132)

Updated 2026-12-12 on `stage8-12d-config`, stacked on `stage8-10b-http-repos`
(PR #129). Nothing on the HTTPS chain needs to change for it; what a branch built
on #129 (such as #130, `stage8-13f-https-repos`) meets when it merges:

- New module `spam/src/config.rs`: reads `/etc/spam/config.toml` and
  `~/.config/spam/config.toml` (`[download]` `connect_timeout_ms`,
  `idle_timeout_ms`, `attempt_timeout_ms`), `spam config` and `spam config set`.
  `config::apply(kind, rooted, home)` runs in `cli::execute` before every command
  `cli::downloads()` names (`repo add`, `repo update`, `update`, `install NAME`)
  and calls `repo_http::set_limits` with the configured keys only; `--root` reads
  no file. A new downloading command (or an HTTPS one that is not in
  `downloads()`) must be added there, or it keeps the defaults. Also add its
  command line to the list in `config-cases.rs` (`commands`, over
  `cli::reads_configuration`): that check catches a listed command whose
  classification changes, not a new command nobody listed.
- `toml.rs` gained `parse_located` (the line of every statement) and
  `Display for ErrorKind`; `toml::parse` and its error text are unchanged.
- Tests: `tests/spam/config-cases.rs` (unit), `config-fuzz.rs` (two families),
  `scripts/tests/spam-config-test.py` (`make spam-config-run`, in `make check`),
  `configured_limits()` in `spam-http-repo-servers.py`. `spam-fault` reads
  `SPAM_TEST_SYSTEM_CONFIG` (a stand-in for the system file; host suites must
  never use the real `/etc/spam`).
- Open: D-132's twenty agent's choices, first the per-file limit that the
  settings now change although 169.a gives it no option.

## Earlier: the HTTPS integration on top of #10 part 2 (done in #13 part 6, D-120)

Updated 2026-12-07 on `stage8-10b-http-repos` (Stage 8 #10 part 2, D-118: HTTP
repositories in the commands), stacked on `stage8-9c-repo-publish` (PR #126, D-116)
and containing `stage8-10a-http-client` (PR #111, D-092) until that is merged. The
#9 notes below were written on `stage8-9b-repo-commands`; the rest of this file was
last refreshed for #8 on `stage8-8-profiles`.

- **What exists (D-118).** `repo add NAME http://URL --root-sha256 HEX [--mirror
  URL …]`; metadata and archives over HTTP through the download library; 5 archive
  downloads at a time; progress on standard error when it is a terminal; list format
  2 with `mirrors` and the reserved `"ca": null` in every entry (owners' answer
  175.b). Code: `spam/src/repo_transport.rs` (the only
  place a URL's scheme selects a transport: `RepoTransport::open` for metadata,
  `archive_source` for archives), `repo_http.rs` (`HttpRepository` implements
  `repository::Transport`; `download_all` runs a batch into in-memory files;
  `classify`/`describe` map library failures to `FetchError::Network(Net)` and to
  text naming every server), `progress.rs`, `repo_config.rs` (URL and mirror rules,
  the list format), `repo_install::fetch_all` (the batch for one install). sloplibc gained
  `memfd_create` (`sys/mman.h`).
- **Where TLS plugs in.** (1) `repo_config::location`/`mirror` and `url::Url::parse`
  refuse `https://` today (`Refused::Unavailable`, `UrlError::HttpsUnsupported`):
  accept it there. (2) Three places select by scheme with `repo_config::is_http`,
  and each must be extended for `https://` (an `https://` URL does **not** reach
  `HttpRepository` by itself): `RepoTransport::open` (`repo_transport.rs`: anything
  not `is_http` is opened as a local directory), `archive_source` (same file: a
  relative path is fetched over HTTP only when the repository URL `is_http`), and
  `List::parse` in `repo_config.rs` (an entry without `mirrors`/`ca`, as #124's
  version wrote, must not be `is_http`: extend that check so it refuses
  `https://` too). A per-repository CA file
  (decision 6 of D-118: `repo add … --ca FILE`) goes in the list entry's reserved
  `ca` field (every entry already has `"ca": null`; this version refuses any other
  value with a message naming the CA file; add the field to `repo_config::Entry`,
  `List::parse`/`encode` and `repo list`). (3) In the library, `http::Transfer` owns
  the connection: it sends the request bytes and feeds received bytes to
  `http_response::ResponseParser`; a TLS layer goes between `net::send`/`net::recv`
  and the transfer, per connection, including on redirects (`Transfer` re-connects
  for each redirect target, which may change the scheme: today `https://` targets are
  `Error::Url(HttpsUnsupported)`, `net-https`). The other branch,
  `stage8-13e-https-download`, does this in the library; a later "part 6" (D-120)
  joins the two.
- **What changed in the review round (2026-12-07) that the HTTPS branch must
  follow.** No signature of the three places above changed; `archive_source` now
  refuses every full URL (`Location::Url`, any scheme, in both kinds of
  repository), so an `https://` archive URL in metadata stays refused (owners'
  answer: archives come only from the repository's own servers). Library
  (`download.rs`, PR #111's code): `Options` has two new fields,
  `stop_after_failure: bool` (no job starts after a failed one; running ones
  finish; queued ones end with no attempt) and `job_limit_ms: Option<u64>` (one
  deadline per job over all its mirrors, attempts and redirects; new
  `http::Error::JobTimeout`, final, code `job-timeout`); every `Options { … }`
  literal must set them. `Content::Bounded` files are never continued on another
  mirror; a continued `Content::Known` file that ends in `Mismatch` is retried
  once from zero on the same mirror (`http::Transfer::continued()` is new). A TLS
  failure's `is_final()` decides whether `job_limit_ms`'s next mirror is tried.
  SPAM: `repo_http::HttpRepository` gained `start_at`, `pin_root`, `delivered`,
  `server`, `servers` (passes over servers and the pinned bootstrap root);
  `repo_cli::update_over` and `repo_cli::next_server` are public (the fuzz uses
  them); `repo_http::set_concurrency`/`concurrency` (test-only CLI) and
  `job_limit_ms`; `STOPPED` (ECANCELED) for downloads never started. Second
  round (2026-12-11): `Options::job_limit_ms` became `Job::limit_ms` (per job;
  every `Job { … }` literal sets it), and `http::Fetch` has a new field
  `deadline: Option<u64>` (the job's absolute deadline, honoured inside the
  transfer); `Transfer::start`'s signature is unchanged. Command:
  `spam repo set-mirrors NAME [--mirror URL …]` (same mirror rules, so `https://`
  mirrors need the same change as `repo add`'s). Stored format: changed again in
  the owners' round below (format 2 only).
  Behaviour: the main URL's 404 for the next root is final; a copy that
  fails a check moves the update to the next server (D-118's table); repository
  URLs refuse escaped unreserved characters and IPv4-mapped IPv6 addresses.
- **What changed with the owners' batch 7 (2026-12-11) that the HTTPS branch must
  follow** (D-118 decisions 14–19). (1) **Main address down (170.b):**
  `repo_http::down` and `HttpRepository::get` end a metadata fetch with the main
  URL's own failure when that failure is no answer (anything but `NotFound`,
  `Mismatch`, `TooLarge`); the mirrors are not asked. A refused certificate of the
  main URL is therefore down, and the update fails with that reason (as 187.a
  wants; mirrors cannot change it). If #130 adds `FetchError` variants, decide in
  `down` whether each is an answer. A non-root fetch is now two downloads (the
  main URL alone, then the mirrors) joined by `combine`, so any ordering of
  failure reasons (187.a: a refused certificate outranks "could not be reached")
  must go into both `classify` and `combine`. (2) **Full archive URLs (171.b):**
  `repo_cli::own_servers` is gone; an HTTP update no longer fails with
  `MetaError::Location` (still produced by `repository::fetch_package` for local
  directories); `archive_source`'s `Unsupported` at install is the only refusal.
  (3) **List format (175.b):** `repo_config::FORMAT_REMOTE` is removed; `FIELDS`
  has the nine members and `FIELDS_OLD` the seven of #124's entries; `encode`
  always writes format 2 with `mirrors` and `ca`; `parse` reads an all-old-shape
  format 2 list (local directories only) and format 1, refuses mixed shapes and
  format 3 ("unsupported repository list format"). (4) **Lookups (192.b):**
  `net::Resolver` has a new private field `cap` and `pub fn cap_at(Option<u64>)`;
  the download scheduler (`Runner::cap_lookups`) sets it to the earliest deadline
  of the running jobs before each job starts and before each ready socket is
  read, so every lookup ends there (as unanswered). `Resolver::new` is unchanged
  (no cap). A TLS step that could block the loop would need the same treatment.
  (5) **174.b:** the per-attempt limits are to become user settings; on
  `stage8-10b-http-repos` nothing changed (constants `http::DEFAULT_*_MS`, read through
  `repo_http::limits()`). `stage8-12d-config` (D-132, section above) makes them
  settings of the configuration files.
- **What my code assumes about the byte stream.** Nothing beyond ordered bytes with
  a clean end-of-stream (close-delimited bodies are accepted) and errors as errno:
  `repo_http` sees only `download::run` outcomes (`Success`/`Failure` with
  `http::Error`s) and the sink files; it never touches a socket. TLS errors should
  become `http::Error` values whose `is_final()` and `keeps_partial()` are right
  (a certificate failure must move to the next mirror, not be final, unless it is a
  local CA-file problem), and `repo_http::class` needs one new `Net` code for them
  (it is exhaustive, so the compiler will point there); `repo_config::fetch_code`/
  `fetch_of`/`fetch_text` hold the stored codes and texts.
- **Owner questions.** The owners answered D-118's questions A–O and the review's
  on 2026-12-07 (decisions 7–13 there); twelve new questions are open, each
  implemented with the smallest literal reading; if an answer changes a behaviour,
  change only that behaviour and its tests.
- **Tests to extend.** `tests/spam/http-repo-cases.rs` (unit),
  `tests/spam/http-repo-fuzz.rs` (1 to 4 scripted servers in forked children and an
  in-memory model of the rules; extend `Behaviour` and the model for TLS failures),
  `scripts/tests/spam-http-repo-test.py` and `spam-http-repo-servers.py` with
  `RepoServer` in `tests/spam/httpfixture.py` (rules by path prefix), and
  `run-test-spam-http` (`tests/spam/spam-http-selftest.rs`,
  `scripts/tests/spam-http-qemu-test.py`: host repository via the publisher
  commands, guest at 10.0.2.2).
- **Known limits.** Metadata parsing was quadratic in targets entries through
  sloplibc's old first-fit allocator; D-121 now bounds every allocator call, and the
  real parse of a 16,384-entry document has not been measured since (STATUS.md,
  *Known issues*); HTTP adds no extra parsing. While an install's archives are read from their in-memory files, all of
  them exist once and the one being read twice (at most 256 MiB at the 128 MiB
  bound). Intermediate commits `06a04bb`–`c2ac349` of the review round do not build
  alone (the library's new `Options` fields reach their callers in `3fbaea8`).

## Earlier notes: #9 part 3, then #10

- **Part 4 is implemented (D-130)** on `stage8-9d-repo-unpublish` (stacked on
  `stage8-9c-repo-publish`, PR #126): `spam repo unpublish DIR NAME[@VERSION] …
  --reason TEXT [--all-versions] [--ignore-dependents]` and `spam repo clean DIR`
  (`publish::{Unpublish, unpublished, split_kept}`, `publish_repo::{unpublish,
  clean}`, `publish_cli`), the targets member `removed`
  (`repo_metadata::Removed`, `Targets::removed`; every `Targets { … }` literal
  needs it) and the client warnings (`repo_cli::{gone, annotate, Gone}`, `update`'s
  `disappeared`, `check`'s `unpublished`, `info`'s `removal`/`removed`). Contracts:
  a removal is a release through the same `finish()` as a publish; removal records
  are copied unchanged into every later targets file and `check_pending` allows a
  dropped entry only with its record; archives are deleted only by `repo clean`.
  D-130 lists twelve agent's choices and three open questions awaiting the owners.
  Tests: `tests/spam/unpublish-cases.rs`, `scripts/tests/spam-unpublish-test.py`
  (inside `spam-core`), the `removed` family in `repo-fuzz.rs` and the unpublish
  operation in `publish-fuzz.rs`. HTTP (#129) and HTTPS (#130) must add `removed`
  to their `Targets` literals when they merge this.
- **Part 3 is implemented (D-116)** on `stage8-9c-repo-publish` (stacked on PR #124):
  `spam key generate`, `spam repo create|publish|sign|rotate-key`
  (`spam/src/{date,keyfile,publish,publish_repo,publish_cli}.rs`; `cli.rs` hands a
  publisher command line to `publish_cli::wants/parse`). Contracts to keep: every
  command but `create` verifies the directory from `--root-sha256` with the
  client's own rules before signing anything (`publish_repo::Opened::start`); a
  release goes through `DIR/pending/` (the write-ahead record) and is put in place
  as versioned files, `repository.json`, the new root, then `pending/` removed; a
  rotated role's new files are signed under the old and the new keys
  (`Release::required`); documents are only created with an explicit date and
  complete documents never change; key files follow `keyfile.rs` (format, path
  rule, `O_EXCL`, wiping). Thirteen open questions in D-116 await the owner; if an
  answer changes a behaviour, change only that behaviour and its tests. Tests:
  `tests/spam/publish-{cases,fixture,fuzz}.rs`, `scripts/tests/spam-publish-test.py`
  (inside `spam-core`), `tests/spam/spam-publish-selftest.rs`
  (`run-test-spam-publish`). The fixture `spam-repo-fixture` stays for part 2's
  tests (it makes metadata the commands refuse to make: shared keys, recipes,
  overridden entries, synthetic entries).
- **Item 10 integration (HTTP):** done in #10 part 2 (D-118, above). The list is
  format 2 (#124's `retained`) with `mirrors` and `ca` in every entry, a local-only
  list too (owners' answer 175.b, 2026-12-11).
- **D-114's questions 1–9 and A–D are answered** (owners, 2026-12-07). Three
  changed the behaviour and are implemented (D-114 "Round 2"): a stale cached
  archive is deleted and fetched again (over HTTP too, by `repo_install::fetch_all`
  under the same scheduling and per-file limit); `repo remove` keeps a usable
  trusted state in the list's `retained` and `repo add` of the same name and root
  resumes from it (its mirrors are the ones the new `repo add` gives); superseded
  states are deleted after each successful update. Its questions E–I are answered
  (2026-12-11): E–H as built, I by `repo remove --forget` (D-114 round 4, whose
  agent's choices (a)–(j) await the owners).
- **Superseded states are already deleted** (`Repos::remove_unnamed`, after the
  list commit of a successful update, under the scope lock, only plain files of
  the owner that no committed list names). Lockless readers (`repo list`,
  `search`, `info`) re-read the list up to three times when a named state is gone.
  Item 12's `cache clean` must keep the same discipline for the cache.
- **sloplibc allocator cost (found in review round 1; measured before D-121):**
  `Loaded::load` over one repository with 500 / 1,000 / 2,000 entries took 1.3 / 5 /
  19 s under Rosetta, quadratic because the old first-fit `malloc`/`free` in
  `sloplibc/src/stdlib.c` walked every block; 16,384 entries (the targets bound) would
  have taken about 20 minutes. D-121 (PR #128) replaced that allocator with
  segregated free lists and boundary tags in `sloplibc/src/malloc.c`, a bounded
  number of headers per call; these figures have not been re-measured on it.
  SPAM's parsing is linear (D-114 round 1 point 8).
- **Measurement note:** `run-test-spam-unit` took 141 s under TCG on the busy Mac on
  2026-12-07 against its 180 s `SPAM_UNIT_TIMEOUT` (the cases #9 part 2 adds cost
  under a second); by D-081's rule that run alone would ask for 570 s. Not changed
  in #9 part 2; re-derive it from a quieter TCG run or CI's TCG run.

## Item #9 part 2 contracts (D-114)

- Per scope: `STATE/repositories/list.json` (format 1, the only file ever replaced:
  the commit point of `repo add|remove|update`), `STATE/repositories/s-HEX.json`
  (immutable trusted states; superseded files are deleted after each successful
  update, D-114 round 2),
  `STATE/cache/<SHA-256>.slpkg` (verified archives only, re-verified on every use;
  a stale plain file is deleted and fetched again by a committing install).
  `list.json` is format 2 (`retained` states of removed repositories); format 1
  is still read.
  Each list entry records its state's `state_sha256`; a state that is missing, not a
  plain single-link file of the owner and mode, of another digest or not a valid
  state makes the repository *damaged* (`repos::Loaded::states`, blocks like a
  never-updated one).
- A name a repository lists as a package is satisfied only by a package of that
  name (`resolver::solve_claimed` with `repo_install::Found::claimed`); local
  `--with` installs keep the plain resolver. Human output goes through
  `display::lines` and `--json` through `json::to_string_terminal`.
  `repo_config.rs` (pure list/codes/URL rules), `repos.rs` (I/O, selection sources),
  `cache.rs`, `repo_install.rs` (discovery, fetch), `repo_cli.rs` (commands).
- `install NAME` without `--with`: `store::open_scope` keeps the scope lock from
  planning to commit; the requested name's entries (`repo_install::requested`), the
  version chosen first (`install::choose`), then discovery from that version
  following only admitted dependency versions (`repo_install::discover`, finding
  P2), the resolver over
  signed entries (`resolver::Package::from_lists`), only chosen archives fetched and
  each accepted by `repository::check_package`; checkpoints add one
  `cache-written` per newly cached archive before staging (24 for a fresh
  two-package install into a `--root` state).
- Database format 4: `repository` per record (`null` for local archives); format 3
  still read.
- `repo update` persists every `Update::state` and its result, also on failure; a
  repository whose last update failed is unavailable until one succeeds (D-114
  open question 2).
- Tests: `repo-config-cases.rs`, `repo-list-fuzz.rs`, `scripts/tests/spam-repo-test.py`
  (inside `spam-core`), `tests/spam/spam-repo-selftest.rs` (`run-test-spam-repo`).

Items #6 and #7 are merged into `main` (#7 as PR #106, `bbc1175`, which this branch
contains). Item #8 is implemented; its local targeted validation is in STATUS.md
and the full `make check`/`make run-tests` evidence comes from the PR's CI.
PR #100's CI is green and it is ready for review; that CI predates items #6–#8.
This is the next-session entry point, not a second specification. The repository,
[STATUS.md](STATUS.md), [docs/spam/README.md](README.md) and [DECISIONS.md](../DECISIONS.md) (index; SPAM decisions in [spam/DECISIONS.md](DECISIONS.md)) remain the
sources of truth. Refresh this handoff when the next milestone changes its facts.

## Start here

1. Read `AGENTS.md`, [STATUS.md](STATUS.md) (claims, known issues and next tasks), and
   [ROADMAP.md](../ROADMAP.md) Stage 8, including all 13 owner-confirmed criteria.
2. Read docs/spam/README.md's implementation notes and unchanged owner specification, especially
   installation reasons (§3), dependency resolution (§9) and transactions (§10).
3. Read decisions D-064–D-067, D-088–D-090, D-093, D-096 (container) and D-097
   (store and generations). Do not re-ask settled choices below.
4. Check the actual branch, working tree, PRs and latest CI before starting. Claim
   one task in STATUS.md. PR #100's CI blocker is resolved on `4855fbf`; recheck
   the checks if its head changes. The next implementation item on this chain is
   the integration of repositories (#9 part 2) once the repository metadata library
   PR (D-091) lands.

## Branches and review status

- Package format: [PR #98](https://github.com/Slopinux/slopinux/pull/98), branch
  `codex/spam-slpkg-format`, head `1b38bde`. It also includes the separate readiness
  test fix `bc8a1ea`; that is not a fix for an existing open issue.
- Core CLI: PR #100, branch `codex/spam-core`, head `4855fbf`; implementation
  commit `af3cb1a`, diagnostic commit `61c5d9c`, CI fix `4855fbf` (D-088).
  It is stacked on PR #98, with base `codex/spam-slpkg-format`, so its review shows
  only item #5. Both PRs are open and ready for review; neither is merged.
- The owner merges protected `main`. Merge #98 first, then retarget #100 to `main`
  **before deleting its base branch**. Never rewrite pushed history; merge updates.
- Items #6 (PR #102) and #7 (PR #106) are merged into `main`.
- Item #8 is [PR #110](https://github.com/Slopinux/slopinux/pull/110), branch
  `stage8-8-profiles`, based on `main`. PR #121 (the build sandbox) is stacked on it.
- Item #11 continues the stack: PR #165 (part 2, source archives and patches,
  `stage8-11b-archives`, D-129) on PR #121, and part 3 (recipes, `spam build`,
  `spam package`, D-133) on `stage8-11c-build`, stacked on PR #165, and part 4
  (build dependencies from repositories, D-139) on `stage8-11d-build-deps`, stacked
  on part 3 with `stage8-10b-http-repos` merged in.
- Parallel branches add new modules only: repository metadata (`spam/src/repo*`,
  D-091), the HTTP client (`spam/src/http*`, `url.rs`, `download.rs`, D-092), TLS
  primitives in `slopcrypto/` (D-094) and a compiler in `slopcc/` (D-095).
- Item #12 part 5 (`spam doctor`, `spam env shell`, D-136) is
  [PR #170](https://github.com/Slopinux/slopinux/pull/170), branch
  `stage8-12e-doctor`, stacked on PR #129 (`stage8-10b-http-repos`). Code:
  `spam/src/doctor.rs` (reuses `check`'s functions: `store::pending`,
  `Store::link_check`/`apply_link_repair`, `repo_cli::check_repositories`,
  `check_cache`, `health`), `spam/src/env_shell.rs`; tests
  `scripts/tests/spam-doctor-test.py`, `tests/spam/env-cases.rs` and the
  `env_shell` section of `spam-core-selftest`. D-136 lists 22 agent's choices for
  the owners.
- Check the current head rather than assuming these recorded SHAs remain the tips.

## PR #100 CI workspace fix (D-088)

The original host failure was `unsafe state path ancestor` on the first empty
`list --json` under `/__w/slopinux/slopinux/build/test/spam-core/state`.
[Diagnostic run 47612710533](https://github.com/Slopinux/slopinux/actions/runs/47612710533)
printed actual container ownership: `slop` has uid/gid 1000, the checkout was
chowned to 1000, but `/__w` and `/__w/slopinux` both belong to uid/gid 1001,
mode 0755. SPAM correctly refuses these foreign-owned ancestors.

CI now copies the repository to `/home/slop/slopinux`, owned by `slop`, then runs
both the build and tests there. Artifacts come from that checkout's `build/`.
It neither changes the shared mount's ancestors nor weakens production checks.
A real-CLI empty-state probe checks the new path before the longer suites.
Host tests retain writable-ancestor refusal; the QEMU selftest recreates the
uid-1001 ancestor above uid 1000's private leaf, checks state/key refusal without
state creation, then verifies ordinary installation on a trusted path.

**CI validation:** [run 47613751542](https://github.com/Slopinux/slopinux/actions/runs/47613751542)
on `4855fbf5bf49c862fab01a490a0db6fee82a5751` completed successfully:

- [`make check`](https://github.com/Slopinux/slopinux/actions/runs/47613751542/job/145969084162):
  SUCCESS, including 539 core commands and clean-build reproducibility.
- [`make run-tests`](https://github.com/Slopinux/slopinux/actions/runs/47613751542/job/145969083851):
  SUCCESS, all 20 QEMU suites, including the expanded core image.
- Both early workspace trust probes and both report/log artifact uploads passed.
  The host resolver foreign-owner case retains its root-only SKIP; QEMU covers
  foreign-owned resolver files. Do not describe that host case as having run.

Local validation on 2026-12-06: full `make check` PASS (539 core commands, 2,875
unit checks, previous analysis/audit/fuzz/codec/extraction suites); targeted
`run-test-spam-core` PASS (27 checks). Full `make run-tests` PASS (all 20 suites,
including the expanded core image), final `make repro-check` PASS (two clean
builds including the modified image), Clippy/ELF audit PASS. Logs are
`build/pr100-check.log`, `build/pr100-qemu.log` and `build/pr100-repro.log`.
The local sandbox maps `/home` to uid 65534 and denies socket binds/fakeroot
fixture ownership; these full checks passed outside it, still confined to BUILD.
The diagnostic run used the **old** workflow setup and is historical failure
evidence, not the current CI result. The owner has marked #100 ready for review.
Inspect the latest [PR #100 checks](https://github.com/Slopinux/slopinux/pull/100/checks)
again after any head/base change; a pass applies only to the commit it tested.

`main`, merged in on 2026-12-06, adds a third CI job: `make check` as root (D-087).
It copies the checkout to `/root/slopinux` (owned by root) and
builds and tests there the same way; the root-only host cases that report SKIP in
the ordinary-user job (such as the resolver foreign-owner case) run there. The local
and CI evidence above predates that merge.

## What exists

| Item | Implementation | Location |
|---|---|---|
| #1 | Pinned no_std Rust build, C runtime FFI, allocator, panic handling, audits | `sloplibc/rust/`, Makefile, `scripts/elf-audit.py` |
| #2 | C SHA-512 and Ed25519; SHA-256 streaming API also public | `slopcrypto/` |
| #3 | TOML subset, JSON, versions and constraints | `spam/src/{toml,json,version}.rs` |
| #4 | Signed native indexed `.slpkg` v1, gzip/DEFLATE, verified safe extraction | `spam/src/{package,gzip,deflate,deflate_write,extract}.rs` |
| #5 | Real CLI, local install/update/remove, manifests, reasons/protection, queries, atomic generations | `spam/main.rs`, `spam/src/{cli,database,fs,store}.rs` |
| #6 | Local-candidate dependency resolver, constraints/capabilities/conflicts/cycles, graph queries and autoremove | `spam/src/{resolver,install}.rs`, CLI/store |
| #7 | Several versions per name, alias trees (D-090 amendment), default/pin policy, `use`/`current`/`versions`/`pin`/`unpin`, `install NAME@SERIES` | `spam/src/{versions,aliases,plan,query}.rs`, database/resolver/install |
| #8 | User/system scopes, named profiles sharing one store per scope, `profile list/create/remove`, `--profile`, `~/.local/bin` links, system bin on the login `PATH` | `spam/src/{scope,profile,links}.rs`, store/cli, `slopuser/auth.c` (`auth_login_path`) |
| #9 part 1 | Signed repository metadata library (D-091) | `spam/src/{repo_metadata,repo_sign,repo_trust,repository}.rs` |
| #9 part 2 | `repo add/list/remove/update`, `update`, `search`, `info`, install by name from local repositories, cache (D-114) | `spam/src/{repo_config,repos,cache,repo_install,repo_cli}.rs`, install/cli/database |
| #9 part 3 | `key generate`, `repo create/publish/sign/rotate-key` (D-116) | `spam/src/{date,keyfile,publish,publish_repo,publish_cli}.rs` |
| #10 | HTTP/1.1 download library (part 1, D-092); HTTP repositories in the commands, mirrors, progress (part 2, D-118) | `spam/src/{url,http_response,net,http,download}.rs`; `spam/src/{repo_transport,repo_http,progress}.rs`, repo_config/repo_cli/repo_install |
| #11–#14 | Not implemented (TLS/compiler on parallel branches) | ROADMAP.md |

CLI commands: `install FILE|NAME[@SPEC] [--key FILE] [--with FILE ...] [--with-optional]`,
`remove`, `info`, `files`, `verify`, `mark-explicit`, `mark-dependency`, `protect`,
`unprotect`, `deps`, `rdeps`, `graph` (each NAME or NAME@SPEC), `list [NAME]`,
`owns PATH`, `check`, `autoremove`, `versions NAME`, `current NAME`,
`use NAME@SPEC`, `pin NAME[@SPEC]`, `unpin NAME`, `profile list`,
`profile create NAME`, `profile remove NAME [--yes]`; every command takes
`--user`/`--system` and `--profile NAME`. Since #9 part 2: `repo add NAME DIR
--root-sha256 HEX`, `repo list`, `repo remove NAME`, `repo update [NAME]`,
`update [NAME]`, `search TEXT` (no `--profile`/`--dry-run`), `info` of a package
that is not installed, and `install NAME[@SPEC]` from repositories. JSON and mutation dry-run are
implemented. `--key` is required exactly when an archive (FILE or `--with`) is
supplied; all supplied candidates use it, installed versions keep their accepted
keys. Scopes and profiles: D-093. Repositories: D-114. History, rollback and cleanup: D-131. Unsupported operations fail;
there are no installation scripts.

## Settled architecture and invariants

The owner has accepted:

- Stage 8 implements the whole SPAM specification, before deferred Stage 7.
- Rust uses original C sloplibc/slopcrypto, no second runtime; crypto stays in C.
- TOML subset plus JSON; gzip; Ed25519 package trust independent of transport;
  local directories, then HTTP, then HTTPS. The original compiler is #14,
  `slopcc`; the owner agreed its scope on 2026-12-06 (D-095, [slopcc's README](https://github.com/Slopinux/slopcc/blob/main/docs/slopcc/README.md)).
- A native indexed package container with separate per-file gzip streams (D-096).
- A store plus atomic generations, rather than in-place files and an undo journal.
- Initially reject owner-unreadable regular files and owner-unreadable/unsearchable
  directories for user-profile installation; preserve package modes (D-097).

State is `$HOME/.local/share/spam` (user scope), `/var/lib/spam` (system scope)
or an explicit absolute `--root`. Active files are at
`STATE/profiles/NAME/current/tree/` (D-093; the old top-level `STATE/current` layout
is refused with `unsupported-layout`). `store/<archive SHA-256>/` (shared by the
scope's profiles) holds `package.slpkg` and extracted `root/`.
`profiles/NAME/generations/g-<32 hex digits>/` holds the complete `database.json`, `tree/`
(default versions merged) and `aliases/` (D-090 as amended 2026-12-06:
`NAME@VERSION/` is a tree of links like `tree/` holding that version's files
plus its dependency closure, linking into the scope's shared `store/`;
`NAME`/`NAME@M`/`NAME@M.m` are symlinks to an exact entry).
`profiles/NAME/current -> generations/g-...` is the profile's sole activation pointer. Regular active
files link to the store; package symlinks keep their relative targets. SPAM does
not mutate a published store object's contents; user changes are detected.

Do not break these boundaries while adding the resolver:

- Verify archives before extraction. No input can make a package trust its own key.
- Audit old state and reject modified, missing or unmanaged data before mutation.
  Do not overwrite another package's file or silently hide user-created data.
- Validate the **merged** link graph, not just each package in isolation.
- Prepare/sync every store object, database and file tree before pointer rename;
  sync the parent afterwards. Post-rename errors are `commit-uncertain`, not an
  ordinary claim that the old state is still active.
- Hold the checked nonblocking state lock. Retry reads the actual pointer and
  removes only a checked pending pointer. Unpublished/old objects are retained;
  `clean` removes old listed states, not arbitrary objects.
- Protection is separate from the explicit/dependency base reason. Explicit
  reinstall promotes a dependency; replacement preserves protection. Explicit
  remove is allowed; future autoremove must preserve protected/explicit packages.
- Keep no-follow walks, ownership/mode checks, bounded regular-file reads and FIFO
  refusal. Same-uid hostile concurrent mutation is outside the private-state model.

Bounds and exact on-disk fields are documented in docs/spam/README.md/D-097/D-090. The database
is format 3 only (formats 1/2 are refused with an explicit error, never converted),
at most 8 MiB, 256 installed versions and 4,096 manifest entries across them;
`name@version` fits one 255-byte path component.
The archive bounds are 128 MiB compressed, 256 MiB unpacked and a 1 MiB index.

## Item #6 contracts

D-089/docs/spam/README.md document the owner-approved metadata and local candidate policy:
`name` or `name@CONSTRAINT`, `[package] provides = ['cap@VERSION']` and
`conflicts = ['name@CONSTRAINT']`, repeatable `--with FILE.slpkg`, opt-in
`--with-optional`. Build arrays are validated but kept separate until #11.
Installed candidates are preferred, then descending existing Version order,
name/archive digest. The requested archive is fixed; other installed names remain.
Every supplied archive is verified, including unused candidates. There is no
repository catalogue or implicit filesystem/network discovery.

Graphs are reconstructed from the signed retained archives and each record's
`with_optional` boolean. Optional selection/reasons/protection belong to one record
and survive a replacement archive of the same name@version; new automatic packages
are dependencies and only an explicit request promotes one. Constraints must keep
using `version.rs::VersionReq` and its pre-release rules.

`resolver::solve` selects a complete candidate set; `resolver::graph` reconstructs
actual acyclic provider edges, and `Graph::closure/reachable` drive queries and
autoremove. Explicit/protected roots retain their transitive closure. Remove
validates the remaining graph and may choose another already active virtual
provider. `install::Prepared` validates the complete plan, stages all chosen
objects, then calls `Store::publish` once. Never publish once per dependency.
Catalogue bounds: 512 entries, 4,096 aggregate metadata entries, 100,000 shared
search/provider attempts; supplied archives total 128 MiB. Bounds fail explicitly.

## Item #7 contracts (D-090) and next implementation: item #8

The owner's ten answers are D-090; do not re-ask them. Records are unique by
name@version; `selections` holds one `{name, default, pinned}` per name. Pure
policy lives in `versions.rs`: `aliases()` (series = newest SemVer member, a
release preferred; generic versions exact only; exact text wins over a series),
`reselect()` (explicit install selects unless pinned, dependencies never move a
default, a removed default moves to the newest remaining release, a pinned
version cannot be removed), `find()` (bare NAME = default; `remove` needs it
unique). `aliases.rs` plans (`layout`: closure, merged trees validated by
`database::merge`, links resolving inside each tree, bounds), builds and audits
the per-generation directory; `plan.rs` holds
remove/autoremove/reason/use/pin/unpin plans; `query.rs` the read-only outputs.
The resolver treats installed records as fixed members and adds versions by
identity; graph edges go to the newest matching version of a name. Every
generation-publishing fault matrix includes the `aliases-written` checkpoint and
one `alias-tree-written` per exact alias (D-090 amendment; matrices assert both
counts). Two refusals of that amendment await the owner's confirmation (D-090).

## Item #8 contracts (D-093)

The owner's thirteen answers are D-093; do not re-ask them. `scope.rs` is pure:
`select(uid, user, system, read_only)` (root without a flag = system, `--user`
as root = root's own user scope, `--system` as a user only for read-only
commands, both = usage), `valid_profile`, `Target` (state,
profile, `bin` = `~/.local/bin` only for the user default profile without
`--root`). `Store::open(&Target, access)` opens the root (refusing the old
layout), takes the one scope-wide `.lock`, then `profiles/NAME`; a named profile
must exist. `fs::Policy::{Private, Shared}` holds the per-scope modes (system:
root, 0755/0644). `install::permitted` enforces decision 10 before staging.
`links.rs`: pure `decide(record, current, desired, observed)` (one rule for
created and pending names, releases and adoption), the write-ahead `links.json`
(`links` and `pending`), `LinkSync` (plan, intent, apply, `check` report),
`Store::link_plan` (called by cli before staging, and by publish) and
`Store::repair_links` (`check`). `profile.rs`: list/create/remove with one
rename each; `remove` decides under the scope lock. Every publish of the default
user profile adds four link checkpoints. D-093 records the relayed answers to
I–N and (a)–(h); no item #8 question is open.

#9 part 2 (repository integration) is implemented (D-114): configuration is per
scope (owner decision 3/4), see "Item #9 part 2 contracts" above.

## Verification and workflow

Item #7 local evidence (2026-12-06, arm64 Mac, test VM under TCG; the owner's rule
is that full suites run on CI): `make -j6 all`, Clippy for the SPAM crates touched,
`spam-unit` 3,040 checks PASS, `spam-fuzz` twelve families × 12,000 PASS,
`spam-core` 2,485 commands PASS (new matrices: install second version 15, use 10,
pin 10, remove one of two versions 10 checkpoints, error and SIGKILL at each),
`run-test-spam-core` 60 checks PASS. Two isolated mutants (series selection without
release preference; dependency stealing the default) failed unit/fuzz/core. Not
run locally: `make check`, `make run-tests`, `make repro-check`, `make analyze`.

Alias tree amendment (D-090, PR #106 review) local evidence (2026-12-06, test VM
under TCG): fail-before on `4cf2e8e` (CLI ENOENT through `current/aliases/launch/`,
QEMU 7 of 75 checks FAIL); after: `spam-unit` 3,113 checks, thirteen fuzz families
× 12,000, `spam-core` 4,056 commands (4,055 as root), `run-test-spam-core` 75
checks PASS; two isolated mutants caught. Details in STATUS.md.

Item #6 local evidence (2026-12-06): `make check` PASS with 2,952 unit checks,
nine 12,000-input fuzz families, 1,046 core commands, 186 C/12 Rust analysis,
ELF audits and clean-build reproducibility. The isolated version-check mutant was
caught (19 unit failures). Core QEMU PASS (39 ordinary-user checks); full `make run-tests` PASS, all 20
suites including the unit/core images and UBSan persistent root, no panic. Final
current-build core rerun PASS (1,046 commands); its CLI matches the clean build.
The alternate-provider mutant also failed its dedicated regression (one failure). Logs are `build/item6-check.log`,
`build/item6-core-current.log`, `build/item6-run-tests.log` and
`build/item6-mutant.log` / `build/item6-provider-mutant.log`. The earlier sandboxed
full QEMU attempt stopped at denied host fixture sockets; the successful complete
run used the normal host environment, with all outputs still under BUILD.

Prior item #5 **local** implementation validation, 2026-12-06 for `4855fbf`
(the item #6 evidence is in STATUS.md):

- `make check BUILD="$PWD/build/core-final-host"`: PASS, including 186 C sources,
  Clippy on 12 crates, audits, two-clean-build reproducibility, 2,875 unit checks,
  12,000 inputs per parser (eight parsers), and 539 core fixture/CLI commands.
- `make run-tests BUILD="$PWD/build/core-regression-qemu"
  KERNEL=/usr/lib/modules/7.3.6-zen1-2-zen/vmlinuz TIMEOUT=180`: PASS, all 20 suites;
  the core image performs 27 checks as uid/gid 1000, including foreign-ancestor
  regressions, and executes an installed original Slopinux ELF. No kernel panic.
- Final `make repro-check BUILD="$PWD/build/core-final-host"`: PASS, two clean
  builds including the modified core selftest and initramfs. Targeted Clippy and
  ELF audit of that selftest also pass.
- Fault tests cover errors and self-SIGKILL at all 14 fresh-install and 9
  remove/reason checkpoints, plus a real EFBIG error. A deliberately broken
  premature-publication copy was caught during the initial implementation
  (`af3cb1a`). Do not reuse a baseline with a retained
  target object: it skips store creation; the suite now asserts all 14 checkpoints.

The green fixed-head CI run is linked above. These recorded checks were run during
the implementation/CI-fix work; these historical results do not validate the item #6 branch.
Do not report them as tests run in a new session. Logs are under `build/` and are
not committed.
Useful targeted commands are `make spam-core-run`, `make spam-unit-run`,
`make spam-fuzz-run`, `make clippy-spam-library clippy-spam`, and
`make run-test-spam-core KERNEL=...`.

Use stable rustc 1.96.0 or newer with matching Clippy (D-099), without Cargo or
external crates. Make artifact targets are absolute; prefer phony targets or `make "$PWD/build/..."`. Add audits, Clippy
roots and reproducibility comparisons for new binaries. The `spam` library and
program deliberately use different dep-info/log/Clippy paths; retain dependency
lookup for transitive rlibs. Keep FFI identical to C headers. Directory records
have variable lengths: never read 256 bytes unconditionally from `d_name`.

Run host mutation tests **only** through their BUILD-confined runners. Never run
the QEMU PID 1 selftest, mount/init/reboot or identity-changing components on the
host. Separate BUILD directories when running full host and QEMU jobs concurrently;
never overlap two runners using the same scratch directory. The exhaustive unit
image has `SPAM_UNIT_TIMEOUT=180`; the core image also has a 180-second budget.

## Other follow-ups

#81 is resolved by the owners' decision of 2026-12-16 (Option 1): appending `-N`
packaging revisions is not supported because SemVer reads `-N` as a pre-release
identifier (`2.4.1-1` sorts before `2.4.1` and is not matched by `*`, `>=2.4` or
`2.4.1`); no package revision field is added. docs/spam/README.md ("Formats and
versions") documents this. #79 (Ed25519 local signature wipe), #80 (`BadSemver`
names its cause) and #82 (cross-style pre-release constraints documented and pinned
in `spam-unit`) were fixed on `main` and came in when `main` was merged into this
stack on 2026-12-06.
PR #78's competing C sloppkg is closed without merging and was not reused. Networking
and resolver/TCP APIs from #67 are merged, as are #84–#88 fixes; do not duplicate
that work. HTTP must set its own I/O time limits and heap-allocate the 64 KiB
resolver buffer when #10 starts. Never close an issue merely because a different
component has a superficially similar regression.
