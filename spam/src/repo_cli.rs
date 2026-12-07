//! The repository commands (Stage 8 #9 part 2, D-114): `spam repo add|list|
//! remove|update`, `spam update`, `spam search` and `spam info` for a package
//! that is not installed. Each returns the JSON value and the human text the
//! CLI prints, as `query.rs` does.
//!
//! Changes (`add`, `remove`, `update`) take the scope lock and commit by
//! replacing the repository list (repos.rs). Read-only commands (`repo list`,
//! `search`, `info`) never take the lock: they read the list once and the
//! immutable state files it names, so they see the list before or after a
//! concurrent change, never a mixture; an ordinary user may run them on the
//! system scope (D-093 answer I).
use crate::{
    database,
    fs::{self, Error, Fd, Result},
    json::Json,
    query::Answer,
    repo_config::{self, Entry},
    repo_metadata::{Error as MetaError, Role, Target as Offer},
    repo_trust::{self, TrustedState},
    repos::{self, Loaded, Repos},
    repo_transport::RepoTransport,
    repository::{self, Selection},
    scope::Target,
    store::{self, Hook},
    version::Version,
    versions::{self, Spec},
};
use alloc::{
    collections::BTreeMap,
    format,
    rc::Rc,
    string::{String, ToString},
    vec::Vec,
};
use sloptls::TrustAnchors;

fn text(s: &str) -> Json {
    Json::String(s.to_string())
}

/// The scope root and lock for a change; `create` makes a missing state
/// directory (only `repo add`). None: no state directory.
fn writer(target: &Target, create: bool) -> Result<Option<(Fd, Fd)>> {
    let policy = target.policy();
    if store::reader(policy) {
        return Err(Error::Permission(
            "the system scope's repositories can only be changed by root".to_string(),
        ));
    }
    let Some(root) = store::open_root(&target.state, policy, create, target.public)? else {
        return Ok(None);
    };
    let lock = store::lock(&root, true)?;
    Ok(Some((root, lock)))
}

/// The configured repositories and their states for a read-only command, which
/// takes no lock: the list is read once and the states it names are immutable.
/// A named state that is missing may have been retired by a writer that
/// committed a newer list in between (none deletes states today; cleanup #12
/// may), so the list is read again, up to three times, before such a state is
/// reported as damaged.
fn snapshot(target: &Target, now: u64) -> Result<(Repos, Loaded)> {
    let mut tries = 0;
    loop {
        tries += 1;
        let repos = reader(target)?;
        let loaded = Loaded::load(&repos, now);
        if tries >= 3 || !loaded.states.iter().any(|s| s.as_ref().err().is_some_and(repos::Damage::missing)) {
            return Ok((repos, loaded));
        }
    }
}

/// The configured repositories for a read-only command (no lock).
fn reader(target: &Target) -> Result<Repos> {
    let policy = target.policy();
    let shown = target.shown_state();
    match store::open_root(&target.state, policy, false, target.public)? {
        None => Ok(Repos::none(&shown, policy)),
        Some(root) => Repos::open(&root, &shown, policy, false),
    }
}

fn exists(name: &str) -> Error {
    repos::error(
        "exists",
        format!(
            "repository {} is already configured (to change it, remove it and add it again)",
            name
        ),
    )
}

fn missing(name: &str) -> Error {
    repos::error("not-found", format!("no repository named {} is configured", name))
}

/// The repository's transport (repo_transport.rs chooses it by the URL), with
/// its CA certificates for an `https://` URL (D-120).
fn transport(
    url: &str,
    mirrors: &[String],
    anchors: Option<Rc<TrustAnchors>>,
) -> core::result::Result<RepoTransport, MetaError> {
    RepoTransport::open(url, mirrors, anchors).map_err(|e| MetaError::Transport(Role::Root, e))
}

/// A CA file given to `repo add --ca` (D-120): its bytes as read and the CA
/// certificates they parse to. `cli.rs` reads it with the `--key` path rules.
pub struct CaFile {
    pub bytes: Vec<u8>,
    pub anchors: Rc<TrustAnchors>,
}

/// A metadata error in words; when the last file fetched over HTTP failed (the
/// transport keeps that failure until its next fetch), also every server tried
/// and why, in words (D-118).
fn reason(e: MetaError, transport: Option<&RepoTransport>) -> String {
    let text = repo_config::describe(e);
    match transport.and_then(RepoTransport::failure) {
        Some(detail) => format!("{} ({})", text, detail),
        None => text,
    }
}

/// `repo list` row of one repository.
fn row(entry: &Entry, state: &TrustedState, now: u64) -> (Json, String) {
    let reason = repos::unavailable(entry, state, now);
    let status = if reason.is_none() { "ok" } else { "unavailable" };
    let versions = repos::versions(state);
    let packages = state.last_targets().map_or(0, |t| t.packages.len());
    let expires = state.current().map(|c| {
        [
            state.root().header.expires,
            c.timestamp.doc.header.expires,
            c.snapshot.doc.header.expires,
            c.targets.doc.header.expires,
        ]
        .into_iter()
        .min()
        .unwrap_or(0)
    });
    let message = reason.map(repo_config::describe);
    let value = database::object(&[
        ("name", text(&entry.name)),
        ("url", text(&entry.url)),
        ("mirrors", mirrors(entry)),
        ("ca_sha256", ca_sha256(entry)),
        ("root_sha256", text(&crate::repo_metadata::hex(&entry.root_sha256))),
        ("status", text(status)),
        ("reason", reason.map_or(Json::Null, |r| text(&repo_config::code(r)))),
        ("message", message.as_deref().map_or(Json::Null, text)),
        ("last_update", text(&entry.result)),
        ("checked", Json::from_u64(entry.checked)),
        (
            "versions",
            Json::Object(versions.iter().map(|(k, v)| (k.to_string(), Json::from_u64(*v))).collect()),
        ),
        ("packages", Json::from_u64(packages as u64)),
        ("expires", expires.map_or(Json::Null, Json::from_u64)),
    ]);
    let human = format!(
        "{} {}{} {}{} (targets version {}, {} package entries)",
        entry.name,
        entry.url,
        mirrors_text(entry),
        status,
        message.map(|m| format!(": {}", m)).unwrap_or_default(),
        versions[3].1,
        packages
    );
    (value, human)
}

/// `repo list` row of a repository whose state cannot be used: status
/// `damaged`, reason `state`, the message naming the file.
fn damaged_row(entry: &Entry, message: &str) -> (Json, String) {
    let versions = ["root", "timestamp", "snapshot", "targets"];
    let value = database::object(&[
        ("name", text(&entry.name)),
        ("url", text(&entry.url)),
        ("mirrors", mirrors(entry)),
        ("ca_sha256", ca_sha256(entry)),
        ("root_sha256", text(&crate::repo_metadata::hex(&entry.root_sha256))),
        ("status", text("damaged")),
        ("reason", text(&repo_config::code(MetaError::State))),
        ("message", text(message)),
        ("last_update", text(&entry.result)),
        ("checked", Json::from_u64(entry.checked)),
        (
            "versions",
            Json::Object(versions.iter().map(|k| (k.to_string(), Json::from_u64(0))).collect()),
        ),
        ("packages", Json::from_u64(0)),
        ("expires", Json::Null),
    ]);
    (value, format!("{} {}{} damaged: {}", entry.name, entry.url, mirrors_text(entry), message))
}

fn mirrors(entry: &Entry) -> Json {
    Json::Array(entry.mirrors.iter().map(|m| text(m)).collect())
}

/// The SHA-256 of an `https://` repository's stored CA file (null otherwise):
/// which CA certificates its servers are verified against, read from the list
/// alone, so `repo list` needs no CA file to be loadable (D-120).
fn ca_sha256(entry: &Entry) -> Json {
    entry.ca.as_ref().map_or(Json::Null, |ca| text(&crate::repo_metadata::hex(&ca.sha256)))
}

/// ` (mirrors: A, B)` when the repository has mirrors, and ` (CA file
/// sha256 HEX)` for an `https://` repository.
fn mirrors_text(entry: &Entry) -> String {
    let mut out = String::new();
    if !entry.mirrors.is_empty() {
        out = format!(" (mirrors: {})", entry.mirrors.join(", "));
    }
    if let Some(ca) = &entry.ca {
        out.push_str(&format!(" (CA file sha256 {})", crate::repo_metadata::hex(&ca.sha256)));
    }
    out
}

/// `spam repo list`.
pub fn list(target: &Target) -> Result<Answer> {
    let now = fs::now()?;
    let (repos, loaded) = snapshot(target, now)?;
    let mut rows = Vec::new();
    let mut lines = Vec::new();
    for (entry, state) in repos.list.entries.iter().zip(&loaded.states) {
        let (value, human) = match state {
            Ok(state) => row(entry, state, now),
            Err(why) => damaged_row(entry, &repos.damaged(entry, why)),
        };
        rows.push(value);
        lines.push(human);
    }
    if lines.is_empty() {
        lines.push("no repositories configured (add one with spam repo add NAME DIRECTORY --root-sha256 HEX)".to_string());
    }
    Ok((Json::Array(rows), lines.join("\n")))
}

/// `spam repo add NAME URL --root-sha256 HEX [--mirror URL …] [--ca FILE]`:
/// bootstrap trust from the root metadata file with that SHA-256 (D-091
/// decision 3), run a complete first update and only then record the
/// repository (open question 1 of D-114: a failure adds nothing and creates
/// nothing). Checkpoints: `locked`, `repo-state-written`, `repo-ca-written`
/// (`https://` only), `repo-list-written`, `before-commit`, `committed`,
/// `commit-synced`.
///
/// `url` and `mirrors` are in their stored form (repo_config::location and
/// mirrors). Over HTTP every metadata file is fetched from the URL, then each
/// mirror in order (D-118); nothing is written before the first update passed.
/// `ca` is given exactly for an `https://` URL (cli.rs checks it): its
/// certificates verify the first update, and its bytes are stored for the
/// repository and named by the list with their SHA-256 (D-120).
#[allow(clippy::too_many_arguments)]
pub fn add(
    target: &Target,
    name: &str,
    url: &str,
    mirrors: &[String],
    ca: Option<&CaFile>,
    root_sha256: &[u8; 32],
    hook: Hook,
) -> Result<Answer> {
    if store::reader(target.policy()) {
        return Err(Error::Permission(
            "the system scope's repositories can only be changed by root".to_string(),
        ));
    }
    // A name already configured is refused before the repository is read
    // (checked again under the lock below).
    if reader(target)?.list.find(name).is_some() {
        return Err(exists(name));
    }
    // The repository is verified before anything is created or locked, so a
    // refused `repo add` leaves no trace (not even a new state directory).
    let now = fs::now()?;
    let refused = |e: MetaError, t: Option<&RepoTransport>| {
        repos::error(
            "repository",
            format!("repository {} was not added: {}", name, reason(e, t)),
        )
    };
    if repo_config::is_https(url) != ca.is_some() {
        return Err(Error::Invalid("--ca is given exactly for an https:// repository"));
    }
    let anchors = ca.map(|c| c.anchors.clone());
    let mut transport = transport(url, mirrors, anchors).map_err(|e| refused(e, None))?;
    let anchored = match repo_trust::bootstrap(name, root_sha256, &mut transport, now) {
        Ok(anchored) => anchored,
        Err(e) => return Err(refused(e, Some(&transport))),
    };
    let update = repo_trust::update(&anchored, &mut transport, now);
    if let Err(e) = update.result {
        return Err(repos::error(
            "repository",
            format!(
                "repository {} was not added: its first update failed: {}",
                name,
                reason(e, Some(&transport))
            ),
        ));
    }
    let (root, _lock) = writer(target, true)?.ok_or(Error::Invalid("state directory"))?;
    hook("locked")?;
    let mut repos = Repos::open(&root, &target.shown_state(), target.policy(), true)?;
    if repos.list.find(name).is_some() {
        return Err(exists(name));
    }
    if repos.list.entries.len() >= repo_config::MAX_REPOSITORIES {
        return Err(repos::error(
            "invalid",
            format!("at most {} repositories can be configured per scope", repo_config::MAX_REPOSITORIES),
        ));
    }
    let mut entry = Entry {
        name: name.to_string(),
        url: url.to_string(),
        mirrors: mirrors.to_vec(),
        // A placeholder no other entry names, until the CA file is written.
        ca: ca.map(|c| repo_config::Ca {
            file: ["c-", "c-0"]
                .iter()
                .map(|p| format!("{}{}", p, "f".repeat(34 - p.len())))
                .find(|f| repos.list.entries.iter().all(|e| e.ca.as_ref().is_none_or(|x| &x.file != f)))
                .unwrap_or_default(),
            sha256: package_sha256(&c.bytes),
        }),
        root_sha256: *root_sha256,
        // A placeholder no other entry names, until the state is written.
        state: ["s-", "s-0"]
            .iter()
            .map(|p| format!("{}{}", p, "f".repeat(34 - p.len())))
            .find(|s| repos.list.entries.iter().all(|e| &e.state != s))
            .unwrap_or_default(),
        state_sha256: [0; 32],
        checked: now,
        result: repo_config::OK.to_string(),
    };
    // The list must fit its bound (64 KiB) with this repository's URLs; checked
    // before the state is written, so a refusal leaves nothing behind.
    let mut next = repos.list.clone();
    next.entries.push(entry.clone());
    next.encode().map_err(|m| {
        repos::error("invalid", format!("repository {} was not added: {}", name, m))
    })?;
    let state = update.state;
    (entry.state, entry.state_sha256) = repos.write_state(&state, hook)?;
    if let Some(ca) = ca {
        entry.ca = Some(repos.write_ca(&ca.bytes, hook)?);
    }
    let mut next = repos.list.clone();
    next.entries.push(entry.clone());
    repos.commit(next, hook)?;
    let (value, human) = row(&entry, &state, now);
    Ok((
        database::object(&[
            ("ok", Json::Bool(true)),
            ("changed", Json::Bool(true)),
            ("repository", value),
            ("scope", text(target.kind.text())),
        ]),
        format!("repository added: {}", human),
    ))
}

fn package_sha256(bytes: &[u8]) -> [u8; 32] {
    crate::package::sha256(bytes)
}

/// `spam repo remove NAME`: drop it from the list (its retained state file is
/// no longer read) and then delete its stored CA file, if it has one (D-120; a
/// kill in between leaves a CA file no list names, which `spam check` removes).
/// Installed packages stay installed (owner decision 10 of D-114).
/// Checkpoints: `locked`, `repo-list-written`, `before-commit`, `committed`,
/// `commit-synced`, `repo-ca-removed` (`https://` only).
pub fn remove(target: &Target, name: &str, hook: Hook) -> Result<Answer> {
    let (root, _lock) = writer(target, false)?.ok_or_else(|| missing(name))?;
    hook("locked")?;
    let mut repos = Repos::open(&root, &target.shown_state(), target.policy(), false)?;
    let at = repos.list.find(name).ok_or_else(|| missing(name))?;
    let mut next = repos.list.clone();
    let gone = next.entries.remove(at);
    repos.commit(next, hook)?;
    if let Some(ca) = &gone.ca {
        // The repository is removed (committed); a failure here only leaves the
        // file behind, so it is reported as uncertain like a failure after a commit.
        repos.remove_ca(ca, hook).map_err(|e| match e {
            Error::Io(n) => Error::CommitUncertain(n),
            other => other,
        })?;
    }
    Ok((
        database::object(&[
            ("ok", Json::Bool(true)),
            ("changed", Json::Bool(true)),
            ("repository", text(name)),
            ("scope", text(target.kind.text())),
        ]),
        format!(
            "repository {} removed; packages installed from it stay installed. Its rollback protection is forgotten: adding it again trusts any unexpired release its directory then serves, even an older one",
            name
        ),
    ))
}

/// `spam repo update [NAME]` and `spam update [NAME]`: run the TUF update of
/// each (or the named) repository and persist every resulting state, also
/// after a failure (D-091 "Persisting"), together with each result, in one
/// list commit. Returns the report and, when an update failed, the error the
/// command ends with (exit 1) after the report is printed. Checkpoints:
/// `locked`, one `repo-state-written` per changed state, `repo-list-written`,
/// `before-commit`, `committed`, `commit-synced`.
pub fn update(target: &Target, name: Option<&str>, hook: Hook) -> Result<(Answer, Option<Error>)> {
    let Some((root, _lock)) = writer(target, false)? else {
        return match name {
            Some(n) => Err(missing(n)),
            None => Ok(((Json::Array(Vec::new()), "no repositories configured".to_string()), None)),
        };
    };
    hook("locked")?;
    let mut repos = Repos::open(&root, &target.shown_state(), target.policy(), false)?;
    if let Some(n) = name {
        repos.list.find(n).ok_or_else(|| missing(n))?;
    }
    if repos.list.entries.is_empty() {
        return Ok(((Json::Array(Vec::new()), "no repositories configured".to_string()), None));
    }
    let now = fs::now()?;
    let mut next = repos.list.clone();
    // A repository whose state cannot be used is not updated (its entry stays
    // as it is) and is reported; the others are updated.
    let states: Vec<_> = repos.list.entries.iter().map(|e| repos.load_state(e)).collect();
    let mut failed = Vec::new();
    let mut report = Vec::new();
    let mut damaged = Vec::new();
    for (i, old) in states.into_iter().enumerate() {
        let entry = &mut next.entries[i];
        if name.is_some_and(|n| n != entry.name) {
            continue;
        }
        let old = match old {
            Ok(state) => state,
            Err(why) => {
                let message = repos.damaged(entry, &why);
                failed.push(format!("{} ({})", entry.name, message));
                damaged.push(damaged_row(entry, &message));
                continue;
            }
        };
        // The CA certificates are parsed once per repository and command and
        // shared by its connections; ones that cannot be used make it damaged
        // (not updated), never fetched without them (D-120).
        let anchors = match repos.anchors(entry) {
            Ok(anchors) => anchors,
            Err(why) => {
                let message = repos.damaged(entry, &why);
                failed.push(format!("{} ({})", entry.name, message));
                damaged.push(damaged_row(entry, &message));
                continue;
            }
        };
        let (state, result, detail) = match transport(&entry.url, &entry.mirrors, anchors) {
            Err(e) => (old.clone(), Err(e), String::new()),
            Ok(mut t) => {
                let u = repo_trust::update(&old, &mut t, now);
                let detail = u.result.err().map(|e| reason(e, Some(&t))).unwrap_or_default();
                (u.state, u.result, detail)
            }
        };
        if state != old {
            (entry.state, entry.state_sha256) = repos.write_state(&state, hook)?;
        }
        entry.checked = now;
        entry.result = match result {
            Ok(()) => repo_config::OK.to_string(),
            Err(e) => {
                let why = if detail.is_empty() { repo_config::describe(e) } else { detail };
                failed.push(format!("{} ({})", entry.name, why));
                repo_config::code(e)
            }
        };
        report.push((entry.clone(), state));
    }
    repos.commit(next, hook)?;
    let mut rows = Vec::new();
    let mut lines = Vec::new();
    for (value, human) in damaged {
        rows.push(value);
        lines.push(format!("not updated: {}", human));
    }
    for (entry, state) in &report {
        let (value, human) = row(entry, state, now);
        rows.push(value);
        lines.push(if entry.result == repo_config::OK {
            format!("updated: {}", human)
        } else {
            format!(
                "update failed: {} (what was verified before the failure is saved)",
                human
            )
        });
    }
    let error = (!failed.is_empty()).then(|| {
        repos::error(
            "repository",
            format!("repository update failed: {}", failed.join("; ")),
        )
    });
    Ok(((Json::Array(rows), lines.join("\n")), error))
}

/// Case-insensitive containment (owner decision 8 of D-114).
fn matches(haystack: &str, needle: &str) -> bool {
    haystack.to_lowercase().contains(needle)
}

/// `spam search TEXT`: every package entry usable here whose name or
/// description contains TEXT, ignoring case, across all repositories of the
/// scope in list order. A repository that is unavailable now (failed update,
/// expired, incomplete) is skipped and reported (open question 8 of D-114).
pub fn search(target: &Target, query: &str) -> Result<Answer> {
    let (repos, loaded) = snapshot(target, fs::now()?)?;
    let needle = query.to_lowercase();
    let mut results = Vec::new();
    let mut lines = Vec::new();
    let mut skipped = Vec::new();
    for (i, entry) in loaded.entries.iter().enumerate() {
        let Some(targets) = loaded.verified(i) else {
            let reason = loaded.reason(i).unwrap_or(MetaError::NoMetadata);
            let message = match &loaded.states[i] {
                Err(why) => repos.damaged(entry, why),
                Ok(_) => repo_config::describe(reason),
            };
            skipped.push(database::object(&[
                ("repository", text(&entry.name)),
                ("reason", text(&repo_config::code(reason))),
                ("message", text(&message)),
            ]));
            lines.push(format!("skipped repository {}: {}", entry.name, message));
            continue;
        };
        let mut names: BTreeMap<&str, Vec<&Offer>> = BTreeMap::new();
        for t in &targets.packages {
            if t.usable_on(repos::ARCHITECTURE) && (matches(&t.name, &needle) || matches(&t.description, &needle)) {
                names.entry(t.name.as_str()).or_default();
            }
        }
        for name in names.keys() {
            let offers = targets.versions_for(name, repos::ARCHITECTURE);
            let Some(newest) = newest(&offers) else {
                continue;
            };
            results.push(database::object(&[
                ("name", text(name)),
                ("version", text(&newest.version)),
                ("versions", Json::Array(offers.iter().map(|t| text(&t.version)).collect())),
                ("repository", text(&entry.name)),
                ("description", text(&newest.description)),
            ]));
            lines.push(format!(
                "{} {} ({}): {}",
                name, newest.version, entry.name, newest.description
            ));
        }
    }
    if results.is_empty() {
        lines.push(format!("no package matches {}", query));
    }
    Ok((
        database::object(&[("results", Json::Array(results)), ("skipped", Json::Array(skipped))]),
        lines.join("\n"),
    ))
}

/// The newest offer, a release preferred (the bare-NAME install rule).
fn newest<'a>(offers: &[&'a Offer]) -> Option<&'a Offer> {
    let parsed: Vec<Version> = offers.iter().filter_map(|t| Version::parse(&t.version).ok()).collect();
    if parsed.len() != offers.len() {
        return None;
    }
    versions::newest(&parsed, 0..parsed.len()).map(|i| offers[i])
}

/// `spam info NAME[@SPEC]` for a package that is not installed: the entry
/// `install` would choose, from the repository selection would use (the first
/// that has the name; open question 6 of D-114), with every available version.
pub fn info(target: &Target, spec: &Spec) -> Result<Answer> {
    let (_repos, loaded) = snapshot(target, fs::now()?)?;
    let sources = loaded.sources();
    let not_found = || {
        Error::Missing(format!(
            "{} (not installed, and no configured repository has a matching version)",
            spec.text()
        ))
    };
    let (i, offers) = match repository::select(&sources, &spec.name, repos::ARCHITECTURE) {
        Selection::Found(i, offers) => (i, offers),
        Selection::Absent => return Err(not_found()),
        Selection::Unavailable(i, reason) => {
            return Err(repos::blocked(&loaded.entries[i], reason, &spec.name))
        }
        Selection::Unsupported(i) => return Err(repos::unsupported(&loaded.entries[i], &spec.name)),
    };
    let parsed: Vec<Version> = offers
        .iter()
        .map(|t| Version::parse(&t.version).map_err(|_| Error::Invalid("entry version")))
        .collect::<Result<_>>()?;
    let pick = match &spec.version {
        Some(v) => versions::select(&parsed, v),
        None => versions::newest(&parsed, 0..parsed.len()),
    }
    .ok_or_else(not_found)?;
    let t = offers[pick];
    let entry = &loaded.entries[i];
    let strings = |items: &[String]| Json::Array(items.iter().map(|s| text(s)).collect());
    let value = database::object(&[
        ("name", text(&t.name)),
        ("version", text(&t.version)),
        ("installed", Json::Bool(false)),
        ("repository", text(&entry.name)),
        ("description", text(&t.description)),
        ("architecture", strings(&t.architecture)),
        ("url", text(&t.url)),
        ("length", Json::from_u64(t.length)),
        ("sha256", text(&crate::repo_metadata::hex(&t.sha256))),
        (
            "keys",
            Json::Array(t.keys.iter().map(|k| text(&crate::repo_metadata::hex(k))).collect()),
        ),
        ("runtime", strings(&t.runtime)),
        ("build", strings(&t.build)),
        ("optional", strings(&t.optional)),
        ("provides", strings(&t.provides)),
        ("conflicts", strings(&t.conflicts)),
        ("versions", Json::Array(offers.iter().map(|o| text(&o.version)).collect())),
    ]);
    let human = format!(
        "{} {}\ninstalled: false\nrepository: {}\ndescription: {}\nversions: {}\nruntime: {}\nprovides: {}\nconflicts: {}",
        t.name,
        t.version,
        entry.name,
        t.description,
        offers.iter().map(|o| o.version.as_str()).collect::<Vec<_>>().join(", "),
        t.runtime.join(", "),
        t.provides.join(", "),
        t.conflicts.join(", ")
    );
    Ok((value, human))
}

/// `spam check` for the scope's repositories and cache: every configured
/// repository's state must load, the cache must hold only archives named by
/// their own SHA-256, and a writer removes `.tmp-` files of interrupted writes.
/// Returns what was removed.
pub fn check(target: &Target, repair: bool) -> Result<Vec<String>> {
    let policy = target.policy();
    let Some(root) = store::open_root(&target.state, policy, false, target.public)? else {
        return Ok(Vec::new());
    };
    let mut removed = Repos::open(&root, &target.shown_state(), policy, false)?.check(repair)?;
    removed.extend(
        crate::cache::Cache::open(&root, &target.shown_state(), policy, false)?.check(repair)?,
    );
    Ok(removed)
}
