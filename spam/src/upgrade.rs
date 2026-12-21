//! `spam outdated` and `spam upgrade [NAME]` (Stage 8 #12 part 2, D-134).
//!
//! Owners' answers (relayed by the project member who forwards the owners'
//! decisions, 2026-12-06): an upgrade removes the old version unless it is
//! pinned, protected or still needed (6); `spam update` refreshes repository
//! metadata (7, `repo_cli::update`); `spam outdated` is the only update notice
//! and nothing runs in the background (15). Everything else here is the
//! agent's choice awaiting the owners, recorded in D-134.
//!
//! Neither command refreshes metadata: both compare the profile's installed
//! versions with the repositories' metadata as the last `spam update` left it,
//! and say when that was. A name's repository is the one install would use
//! (D-091 selection: the first available repository that lists it), so an
//! upgrade can never take a package of that name from another repository. An
//! upgrade takes the version `newer` chooses, the one place versions are
//! chosen, and installs it like `install NAME` does (discovery, the resolver,
//! fetching, checks, one generation switch).
use crate::{
    cache::Cache,
    database::{self, Database, Record},
    fs::{self, Error, Result},
    install::{self, Candidate, Prepared},
    lockfile::Lock,
    json::Json,
    package,
    query::Answer,
    repo_config,
    repo_install::{self, Downloads},
    repos::{self, Loaded, Repos},
    repository::{self, Selection},
    resolver::{self, MAX_CANDIDATES},
    scope::Target,
    store::{self, Access},
    version::Version,
    versions::{self, Spec},
};
use alloc::{
    collections::BTreeSet,
    format,
    string::{String, ToString},
    vec::Vec,
};

/// How an installed name compares with what its repository offers.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Status {
    /// No newer version is offered.
    Current,
    /// A newer version is offered and `upgrade` takes it.
    Outdated,
    /// A newer version is offered, but the name is pinned: it is held.
    Pinned,
    /// A newer version is offered by a repository the installed version did not
    /// come from (a local archive, or another repository): it is held.
    Source,
    /// No configured repository lists the name.
    Absent,
    /// The first repository that has the name removed every version of it
    /// (D-130; `message` says so). Reported as `not-offered`, but a full
    /// upgrade holds it (D-134, owner decision 2026-12-16).
    Removed,
    /// The repository that decides the name is unavailable (D-091 decision 11).
    Unavailable,
    /// The name is listed only in entries this version does not read.
    Unsupported,
    /// A newer version is offered, but not in the profile's lockfile: it is
    /// held (D-135).
    Locked,
}

impl Status {
    pub fn text(self) -> &'static str {
        match self {
            Status::Current => "current",
            Status::Outdated => "outdated",
            Status::Pinned => "pinned",
            Status::Source => "other-source",
            Status::Absent | Status::Removed => "not-offered",
            Status::Unavailable => "unavailable",
            Status::Unsupported => "unsupported",
            Status::Locked => "locked",
        }
    }

    /// Whether a full `spam upgrade` lists the name under `held` (D-134).
    /// `Absent` (no repository lists the name) is not held; only a repository
    /// that removed every version of an installed name is (owner decision
    /// 2026-12-16).
    pub fn held(self) -> bool {
        matches!(
            self,
            Status::Pinned | Status::Source | Status::Unsupported | Status::Locked | Status::Removed
        )
    }
}

/// One installed name of the profile compared with its repository.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Row {
    pub name: String,
    /// The newest installed version (the one an upgrade replaces).
    pub installed: String,
    pub default: String,
    pub pinned: bool,
    /// Where the newest installed version came from (None: a local archive).
    pub from: Option<String>,
    /// The repository selection uses for the name (None: none lists it).
    pub repository: Option<String>,
    /// Its newest version by the bare-NAME install rule (a release preferred).
    pub available: Option<String>,
    pub status: Status,
    pub message: Option<String>,
}

/// The version an upgrade takes from `offered`: the one `install NAME` would
/// choose (the newest, a release preferred), and only when it is newer than
/// every installed version of the name, so an upgrade never goes back to an
/// older version, and a pre-release only when the newest installed version is
/// a pre-release itself (D-134 (c)). None: nothing to upgrade. This is the only
/// place an upgrade chooses a version; under a lockfile it is given only the
/// locked offers (`compare`, D-135).
pub fn newer(installed: &[Version], offered: &[Version]) -> Option<usize> {
    let pick = versions::newest(offered, 0..offered.len())?;
    let top = installed.iter().max()?;
    if offered[pick].is_prerelease() && !top.is_prerelease() {
        return None;
    }
    installed.iter().all(|v| offered[pick] > *v).then_some(pick)
}

/// Compare every installed name of `db` with the repositories as `loaded`
/// sees them now. Pure apart from the given state. Under `lock` (D-135) an
/// upgrade may take only a locked offer: a newer version outside the lock is
/// `Locked`, and `available` is the locked version an upgrade would take.
pub fn compare(db: &Database, loaded: &Loaded, lock: Option<&Lock>) -> Result<Vec<Row>> {
    let sources = loaded.sources();
    let mut rows = Vec::new();
    for selection in &db.selections {
        let name = selection.name.as_str();
        let (indices, installed) = versions::installed(db, name)?;
        let newest = (0..installed.len())
            .max_by(|&a, &b| installed[a].cmp(&installed[b]))
            .ok_or(Error::Invalid("database selection without records"))?;
        let record = &db.packages[indices[newest]];
        let mut row = Row {
            name: name.to_string(),
            installed: record.version.clone(),
            default: selection.default.clone(),
            pinned: selection.pinned,
            from: record.repository.clone(),
            repository: None,
            available: None,
            status: Status::Absent,
            message: None,
        };
        let entry = |i: usize| loaded.entries.get(i).ok_or(Error::Invalid("repository position"));
        match repository::select(&sources, name, repos::ARCHITECTURE) {
            Selection::Absent => {}
            // The first repository that has the name removed every version of
            // it (D-130): still not offered, never taken from a later
            // repository, named as install NAME names it, and held by a full
            // upgrade (D-134, owner decision 2026-12-16).
            Selection::Removed(i, records) => {
                let e = entry(i)?;
                row.status = Status::Removed;
                row.repository = Some(e.name.clone());
                row.message = Some(format!(
                    "repository {} removed every version of it: {}; a later repository's package of that name is not used",
                    e.name,
                    repos::removal_list(&records).join(", ")
                ));
            }
            Selection::Unavailable(i, reason) => {
                let e = entry(i)?;
                row.repository = Some(e.name.clone());
                row.status = Status::Unavailable;
                row.message = Some(format!(
                    "repository {} is unavailable ({}); it lists or may list {}, so no later repository is used for it (run spam update)",
                    e.name,
                    repo_config::describe(reason),
                    name
                ));
            }
            Selection::Unsupported(i) => {
                let e = entry(i)?;
                row.repository = Some(e.name.clone());
                row.status = Status::Unsupported;
                row.message = Some(format!(
                    "repository {} lists {} only in entries of a kind this version does not read (such as build recipes)",
                    e.name, name
                ));
            }
            Selection::Found(i, offers) => {
                let e = entry(i)?;
                let offered = offers
                    .iter()
                    .map(|t| Version::parse(&t.version).map_err(|_| Error::Invalid("package version")))
                    .collect::<Result<Vec<_>>>()?;
                row.repository = Some(e.name.clone());
                row.available = versions::newest(&offered, 0..offered.len()).map(|k| offered[k].as_str().to_string());
                let within = match lock {
                    None => newer(&installed, &offered),
                    Some(l) => {
                        let keep: Vec<usize> =
                            (0..offers.len()).filter(|&k| install::offered(l, offers[k])).collect();
                        let allowed: Vec<Version> = keep.iter().map(|&k| offered[k].clone()).collect();
                        newer(&installed, &allowed).map(|k| keep[k])
                    }
                };
                row.status = match newer(&installed, &offered) {
                    None => {
                        held_back(&mut row, &installed, &offered);
                        Status::Current
                    }
                    Some(_) if selection.pinned => {
                        row.message = Some(format!(
                            "{} is pinned; run spam unpin {} to upgrade it",
                            versions::identity(name, &selection.default),
                            name
                        ));
                        Status::Pinned
                    }
                    Some(_) if record.repository.as_deref() != Some(e.name.as_str()) => {
                        row.message = Some(format!(
                            "{} came from {}, not from repository {}, which now has the name; an upgrade takes a newer version only from the repository the installed version came from (spam install {} adds that repository's version beside it)",
                            record.identity(),
                            record
                                .repository
                                .as_deref()
                                .map_or("a local archive".to_string(), |r| format!("repository {}", r)),
                            e.name,
                            name
                        ));
                        Status::Source
                    }
                    Some(_) => match (within, lock) {
                        (Some(k), _) => {
                            row.available = Some(offered[k].as_str().to_string());
                            Status::Outdated
                        }
                        (None, Some(l)) => {
                            row.message = Some(format!(
                                "{} is not in the lockfile of the profile (locked: {}); spam unlock removes the lock",
                                versions::identity(name, row.available.as_deref().unwrap_or("")),
                                l.versions(name).join(", ")
                            ));
                            Status::Locked
                        }
                        (None, None) => Status::Current,
                    },
                };
            }
        }
        rows.push(row);
    }
    Ok(rows)
}

/// `available` is never older than the newest installed version (review of
/// D-134, P3-1). When the version an upgrade would choose (a release
/// preferred) is older than what is installed (a pre-release is installed and
/// an older release is listed), it shows the newest listed version instead.
/// When the shown version is newer than the installed one although no upgrade
/// takes it, the message says why (choice (c)). Display only: `newer` still
/// decides.
fn held_back(row: &mut Row, installed: &[Version], offered: &[Version]) {
    let (Some(top), Some(highest)) = (installed.iter().max(), offered.iter().max()) else {
        return;
    };
    let Some(pick) = row.available.as_deref().and_then(|p| Version::parse(p).ok()) else {
        return;
    };
    let shown = if pick >= *top { pick } else { highest.clone() };
    row.available = Some(shown.as_str().to_string());
    if shown > *top {
        let id = versions::identity(&row.name, shown.as_str());
        row.message = Some(format!(
            "{} is a pre-release: an upgrade replaces a release only by a release, and a pre-release by a newer pre-release only while the repository lists no release at all (D-134 (c)); spam install {} adds it",
            id, id
        ));
    }
}

fn text(s: &str) -> Json {
    Json::String(s.to_string())
}

fn optional(value: Option<&str>) -> Json {
    value.map_or(Json::Null, text)
}

/// A row as JSON.
pub fn row_json(row: &Row) -> Json {
    database::object(&[
        ("name", text(&row.name)),
        ("installed", text(&row.installed)),
        ("default", text(&row.default)),
        ("pinned", Json::Bool(row.pinned)),
        ("from", optional(row.from.as_deref())),
        ("repository", optional(row.repository.as_deref())),
        ("available", optional(row.available.as_deref())),
        ("status", text(row.status.text())),
        ("message", optional(row.message.as_deref())),
    ])
}

/// A row in words (`outdated`'s human lines).
fn row_text(row: &Row) -> String {
    let what = format!("{} {}", row.name, row.installed);
    crate::display::line(&match row.status {
        Status::Outdated => format!(
            "{} -> {} (repository {})",
            what,
            row.available.as_deref().unwrap_or(""),
            row.repository.as_deref().unwrap_or("")
        ),
        Status::Pinned | Status::Source | Status::Locked => format!(
            "{} held ({} available): {}",
            what,
            row.available.as_deref().unwrap_or(""),
            row.message.as_deref().unwrap_or("")
        ),
        Status::Unavailable | Status::Unsupported => {
            format!("{} unknown: {}", what, row.message.as_deref().unwrap_or(""))
        }
        Status::Current => match &row.message {
            Some(m) => format!("{} current: {}", what, m),
            None => format!("{} current", what),
        },
        Status::Absent | Status::Removed => match &row.message {
            Some(m) => format!("{} not offered: {}", what, m),
            None => format!("{} not offered by any configured repository", what),
        },
    })
}

/// `N seconds/minutes/hours/days ago`.
fn ago(seconds: u64) -> String {
    let (n, unit) = match seconds {
        0..=119 => (seconds, "second"),
        120..=7199 => (seconds / 60, "minute"),
        7200..=172_799 => (seconds / 3600, "hour"),
        _ => (seconds / 86_400, "day"),
    };
    format!("{} {}{} ago", n, unit, if n == 1 { "" } else { "s" })
}

/// When each configured repository's metadata was last updated, and how that
/// ended: neither `outdated` nor `upgrade` refreshes metadata (D-134 (h)).
pub fn ages(loaded: &Loaded) -> (Json, Vec<String>) {
    let mut rows = Vec::new();
    let mut lines = Vec::new();
    for (i, e) in loaded.entries.iter().enumerate() {
        let reason = loaded.reason(i);
        rows.push(database::object(&[
            ("name", text(&e.name)),
            ("checked", Json::from_u64(e.checked)),
            ("last_update", text(&e.result)),
            ("status", text(if reason.is_none() { "ok" } else { "unavailable" })),
        ]));
        lines.push(crate::display::line(&format!(
            "repository {}: metadata from the last spam update at {} ({}){}",
            e.name,
            crate::date::format(e.checked),
            ago(loaded.now.saturating_sub(e.checked)),
            match reason {
                None => String::new(),
                Some(r) => format!(", unavailable: {}", repo_config::describe(r)),
            }
        )));
    }
    if lines.is_empty() {
        lines.push("no repositories configured".to_string());
    }
    (Json::Array(rows), lines)
}

/// `spam outdated`: every installed name of the profile with its status, and
/// the age of each repository's metadata. Read-only: the installed state is
/// read as every query reads it, the repositories without the lock.
pub fn outdated(target: &Target) -> Result<Answer> {
    let store = store::Store::open(target, Access::Read)?;
    let db = store.as_ref().map(|s| s.db.clone()).unwrap_or_else(Database::empty);
    let lock = match &store {
        Some(s) => s.lockfile()?,
        None => None,
    };
    let (_repos, loaded) = crate::repo_cli::snapshot(target, fs::now()?)?;
    let rows = compare(&db, &loaded, lock.as_ref())?;
    let (repositories, mut lines) = ages(&loaded);
    let mut shown = 0;
    for row in rows
        .iter()
        .filter(|r| !matches!(r.status, Status::Current | Status::Absent | Status::Removed))
    {
        lines.push(row_text(row));
        shown += 1;
    }
    for row in rows.iter().filter(|r| {
        r.status == Status::Removed
            || matches!(r.status, Status::Current | Status::Absent) && r.message.is_some()
    }) {
        lines.push(row_text(row));
    }
    let count = rows.iter().filter(|r| r.status == Status::Outdated).count();
    if count > 0 && db.packages.len() + count > database::MAX_PACKAGES {
        lines.push(format!(
            "a full spam upgrade of these {} is refused: with the {} installed package version(s) it would plan more than {} package versions at once{}",
            count,
            db.packages.len(),
            database::MAX_PACKAGES,
            if count == 1 { "" } else { "; spam upgrade NAME upgrades one name at a time" }
        ));
    }
    lines.push(match (count, shown) {
        (0, 0) => "no installed package has a newer version in its repository".to_string(),
        (0, _) => "no package can be upgraded now".to_string(),
        (n, _) => format!("{} package(s) can be upgraded with spam upgrade", n),
    });
    let value = database::object(&[
        ("packages", Json::Array(rows.iter().map(row_json).collect())),
        ("repositories", repositories),
        ("profile", text(&target.profile)),
        ("scope", text(target.kind.text())),
    ]);
    Ok((value, lines.join("\n")))
}

/// One planned upgrade: the name, the replaced version and the new one.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Step {
    pub name: String,
    pub from: String,
    pub to: String,
    pub repository: String,
}

/// An old version the upgrade keeps, and why (`protected` or `needed`).
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Kept {
    pub name: String,
    pub version: String,
    pub reason: &'static str,
    pub message: String,
}

/// A planned upgrade. `prepared` is None when the profile has no installed
/// package (nothing to upgrade, nothing opened for writing).
pub struct Upgrade {
    pub prepared: Option<Prepared>,
    pub rows: Vec<Row>,
    pub steps: Vec<Step>,
    pub kept: Vec<Kept>,
    pub repositories: (Json, Vec<String>),
}

/// The refusal of an upgrade whose repository archives together exceed the
/// one-install bound (`package::MAX_PACKAGE`, 128 MiB; issue #198).
/// `install::fetch_selected` and `repo_install::fetch_all` enforce the same
/// bound, but their error names an install and gives no way out; this check
/// runs first with the signed lengths, before any archive is read, and, for a
/// full upgrade with multiple roots, points to `spam upgrade NAME`. `single` is
/// true when the upgrade named a package or a full upgrade has one outdated
/// root: `upgrade NAME` plans the same set, so there is no hint to give.
pub fn archive_limit(lengths: &[u64], single: bool) -> Result<()> {
    let mut total: u64 = 0;
    for &length in lengths {
        total = total.checked_add(length).ok_or(Error::Invalid("candidate size overflow"))?;
    }
    if total <= package::MAX_PACKAGE as u64 {
        return Ok(());
    }
    Err(repos::error(
        "invalid",
        format!(
            "nothing was changed: an upgrade is refused, because its repository archives total {} bytes, more than the {} MiB limit of archives in one install{}",
            total,
            package::MAX_PACKAGE / (1024 * 1024),
            if single { "" } else { "; spam upgrade NAME upgrades one name at a time" }
        ),
    ))
}

/// The refusal of an upgrade that would plan more package versions than a
/// profile may hold (review of D-134, P2-1): the old versions stay in the plan
/// until every new version is solved (choice (o)), so the installed versions
/// and the new ones are counted together. `single` as in `archive_limit`.
fn too_many(installed: usize, upgraded: usize, single: bool) -> Error {
    repos::error(
        "invalid",
        format!(
            "nothing was changed: an upgrade of {} package(s) is refused, because while it is planned the {} installed package version(s) and the new versions are counted together, and that is more than {} (the limit of package versions in a profile){}",
            upgraded,
            installed,
            database::MAX_PACKAGES,
            if single { "" } else { "; spam upgrade NAME upgrades one name at a time" }
        ),
    )
}

/// Whether `e` is the resolver's or the graph's package limit.
pub(crate) fn package_limit(e: &Error) -> bool {
    matches!(e, Error::Invalid("package limit")) || matches!(e, Error::Dependency(m) if m == "package limit")
}

/// The error `upgrade NAME` gives for a name it does not upgrade.
fn refused(row: &Row) -> Option<Error> {
    let message = row.message.clone().unwrap_or_default();
    match row.status {
        Status::Current | Status::Outdated => None,
        Status::Pinned => Some(Error::Pinned(message)),
        Status::Source => Some(repos::error("unsupported", message)),
        Status::Locked => Some(repos::error("locked", message)),
        Status::Unsupported => Some(repos::error("unsupported", message)),
        Status::Unavailable => Some(repos::error("unavailable", message)),
        Status::Absent | Status::Removed => Some(match &row.message {
            // Installed, but its repository removed every version of it (D-130):
            // the refusal names the package as installed (D-134).
            Some(m) => repos::error("not-found", format!("{} is installed, but {}", row.name, m)),
            None => repos::error("not-found", format!("{} is installed, but no configured repository lists it", row.name)),
        }),
    }
}

/// Plan `spam upgrade [NAME]` (D-134): under the scope lock (kept until the
/// commit, as for `install NAME`), compare every installed name (or NAME) with
/// its repository, choose each new version with `newer`, discover and resolve
/// its dependencies as `install NAME` does, then remove each replaced version
/// unless it is protected or still needed (owners' answer 6; pinned names are
/// not upgraded at all). A name whose repository is unavailable refuses the
/// whole upgrade; pinned names, names from another source and names whose
/// repository removed every version are held.
pub fn plan(target: &Target, name: Option<&str>, dry: bool, downloads: Downloads) -> Result<Upgrade> {
    let access = if dry { Access::Read } else { Access::Write };
    let opened = store::open_scope(target, access)?;
    let (store, scope_root, lock) = (opened.store, opened.root, opened.lock);
    let (Some(s), Some(root)) = (&store, &scope_root) else {
        if let Some(n) = name {
            return Err(Error::Missing(n.to_string()));
        }
        return Ok(Upgrade {
            prepared: None,
            rows: Vec::new(),
            steps: Vec::new(),
            kept: Vec::new(),
            repositories: (Json::Array(Vec::new()), Vec::new()),
        });
    };
    s.audit()?;
    let locked = s.lockfile()?;
    let lock_path = s.lock_path();
    let repos = Repos::open(root, &target.shown_state(), target.policy(), false)?;
    let loaded = Loaded::load(&repos, fs::now()?);
    let rows = compare(&s.db, &loaded, locked.as_ref())?;
    let repositories = ages(&loaded);
    let wanted: Vec<&Row> = match name {
        Some(n) => {
            let row = rows.iter().find(|r| r.name == n).ok_or_else(|| Error::Missing(n.to_string()))?;
            if let Some(e) = refused(row) {
                return Err(e);
            }
            alloc::vec![row]
        }
        None => {
            // Conservative (D-134 (k)): an unavailable repository that may
            // decide an installed name refuses the whole upgrade.
            let blocked: Vec<String> = rows
                .iter()
                .filter(|r| r.status == Status::Unavailable)
                .map(|r| r.message.clone().unwrap_or_default())
                .collect();
            if !blocked.is_empty() {
                return Err(repos::error(
                    "unavailable",
                    format!("nothing was upgraded: {}", blocked.join("; ")),
                ));
            }
            rows.iter().collect()
        }
    };
    let roots: Vec<&Row> = wanted.into_iter().filter(|r| r.status == Status::Outdated).collect();
    let single = name.is_some() || roots.len() == 1;
    let limit = |e: Error| if package_limit(&e) { too_many(s.db.packages.len(), roots.len(), single) } else { e };
    if s.db.packages.len() + roots.len() > database::MAX_PACKAGES {
        return Err(too_many(s.db.packages.len(), roots.len(), single));
    }
    let mut installed = Vec::new();
    for record in &s.db.packages {
        installed.push(Candidate {
            record: record.clone(),
            metadata: s.metadata(record)?,
            raw: None,
            offer: None,
            cache: false,
        });
    }
    let sources = loaded.sources();
    let stop = |stop| repo_install::stopped(stop, &loaded);
    let mut claimed: BTreeSet<String> = BTreeSet::new();
    let mut supplied: Vec<Candidate> = Vec::new();
    let mut picked: Vec<(Candidate, usize)> = Vec::new();
    let mut steps = Vec::new();
    let installed_metadata: Vec<_> = installed.iter().map(|c| c.metadata.clone()).collect();
    let mut considered = installed.len();
    let mut withheld = Vec::new();
    for row in &roots {
        let old = installed
            .iter()
            .position(|c| c.record.name == row.name && c.record.version == row.installed)
            .ok_or(Error::Invalid("upgraded record"))?;
        let version = row.available.clone().ok_or(Error::Invalid("upgrade version"))?;
        let offers = repo_install::requested(&sources, &row.name, repos::ARCHITECTURE).map_err(stop)?;
        // The bound `install NAME` applies to this name (review of D-134,
        // P2-2): the installed versions and every entry of the name.
        if installed.len() + offers.len() > MAX_CANDIDATES {
            return Err(stop(repo_install::Stop::Limit));
        }
        let with_optional = installed[old].record.with_optional;
        let mut pool = Vec::new();
        for offer in &offers {
            if offer.target.version == version && locked.as_ref().is_none_or(|l| install::offered(l, offer.target)) {
                pool.push(install::placeholder(&loaded, offer.repository, offer.target, with_optional)?);
            }
        }
        // Only the chosen version's entries become candidates of the plan.
        considered += pool.len();
        if considered > MAX_CANDIDATES {
            return Err(stop(repo_install::Stop::Limit));
        }
        install::sort_candidates(&mut pool);
        let spec = Spec {
            name: row.name.clone(),
            version: Some(version.clone()),
        };
        let mut chosen = install::choose(&spec, &[], &mut pool)?;
        // The new version keeps the replaced record's base reason and optional
        // selection; protection belongs to the old record (D-134 (e)).
        chosen.record.reason = installed[old].record.reason;
        chosen.record.protected = false;
        chosen.record.with_optional = with_optional;
        chosen.metadata.with_optional = with_optional;
        let found = repo_install::discover(
            &sources,
            &chosen.metadata,
            repos::ARCHITECTURE,
            &installed_metadata,
            false,
            considered,
        )
        .map_err(stop)?;
        claimed.extend(found.claimed);
        for offer in &found.offers {
            let known = |c: &Candidate| {
                c.record.name == offer.target.name
                    && c.record.version == offer.target.version
                    && c.record.archive == database::hex(&offer.target.sha256)
            };
            if supplied.iter().any(known) || picked.iter().any(|(c, _)| known(c)) {
                continue;
            }
            if locked.as_ref().is_some_and(|l| !install::offered(l, offer.target)) {
                install::withhold(&mut withheld, &loaded, offer.repository, offer.target, false);
                continue;
            }
            considered += 1;
            if considered > MAX_CANDIDATES {
                return Err(stop(repo_install::Stop::Limit));
            }
            supplied.push(install::placeholder(&loaded, offer.repository, offer.target, false)?);
        }
        steps.push(Step {
            name: row.name.clone(),
            from: row.installed.clone(),
            to: version,
            repository: row.repository.clone().unwrap_or_default(),
        });
        picked.push((chosen, old));
    }
    // A root found as another root's dependency is that root only once.
    supplied.retain(|c| !picked.iter().any(|(p, _)| p.record.identity() == c.record.identity()));
    install::sort_candidates(&mut supplied);
    let mut candidates = installed;
    let keep: Vec<usize> = (0..candidates.len()).collect();
    candidates.extend(supplied);
    let mut roots_at = Vec::new();
    for (c, old) in picked {
        roots_at.push((candidates.len(), old));
        candidates.push(c);
    }
    let metadata: Vec<_> = candidates.iter().map(|c| c.metadata.clone()).collect();
    // One root at a time: each solve keeps everything selected so far, and the
    // claimed-name rule applies to every package it adds (D-114).
    let order: Vec<usize> = roots_at.iter().map(|&(i, _)| i).collect();
    let mut selected = install::solve_each(&metadata, &order, &keep, &claimed).map_err(|e| {
        install::outside_lock(
            limit(e),
            &metadata,
            &withheld,
            |all| install::solve_each(all, &order, &keep, &claimed),
            &lock_path,
        )
    })?;
    let mut db = s.db.clone();
    let kept = removals(&mut db, &candidates, &mut selected, &roots_at, &loaded.claims()).map_err(limit)?;
    let lengths: Vec<u64> = selected
        .iter()
        .filter_map(|&i| candidates[i].offer.as_ref().map(|(_, target)| target.length))
        .collect();
    archive_limit(&lengths, single)?;
    let cache = if roots_at.is_empty() {
        None
    } else {
        Some(Cache::open(root, &target.shown_state(), target.policy(), false)?)
    };
    let tls_warnings = install::fetch_selected(
        &mut candidates,
        &selected,
        cache.as_ref().map(|c| (&repos, &loaded, c)),
        downloads,
        dry,
        target.policy(),
    )?;
    db.packages = selected.iter().map(|&i| candidates[i].record.clone()).collect();
    db.selections = versions::reselect(&s.db.selections, &db.packages, None)?;
    // The default follows the upgrade when the replaced version was the
    // default (D-134 (f)); a default chosen with `use` stays otherwise.
    for &(root_index, old) in &roots_at {
        let (new, old) = (&candidates[root_index].record, &candidates[old].record);
        if s.db.is_default(old) {
            if let Some(sel) = db.selections.iter_mut().find(|x| x.name == new.name) {
                sel.default = new.version.clone();
            }
        }
    }
    let db = install::finish(db, &candidates, &selected)?;
    crate::lockfile::check(locked.as_ref(), &s.db, &db, &lock_path)?;
    let prepared = Prepared {
        store,
        target: target.clone(),
        db,
        candidates,
        selected,
        scope_root,
        lock,
        tls_warnings,
        requested: None,
    };
    Ok(Upgrade {
        prepared: Some(prepared),
        rows,
        steps,
        kept,
        repositories,
    })
}

/// Why the replaced version `old` is still needed under install's claimed-name
/// rule (review of D-134, P2-3): another selected package requires its name at
/// a version that no other selected package *of that name* satisfies, and the
/// name is claimed by a repository (`claimed`; issue #180). A package that
/// only provides the name does not count: the name of an upgraded package is
/// listed by its repository, and install never lets a capability stand in for
/// such a name (D-114).
fn needed_by_name(
    candidates: &[Candidate],
    selected: &[usize],
    old: usize,
    claimed: &repos::Claims,
) -> Option<String> {
    let o = &candidates[old].metadata;
    if !claimed.contains(&o.name) {
        return None;
    }
    for &i in selected.iter().filter(|&&i| i != old) {
        let p = &candidates[i].metadata;
        for r in p.requirements() {
            if r.name != o.name || !r.constraint.matches(&o.version) {
                continue;
            }
            let other = selected.iter().any(|&j| {
                j != old && candidates[j].metadata.name == o.name && r.constraint.matches(&candidates[j].metadata.version)
            });
            if !other {
                return Some(format!(
                    "{}@{} requires {} and only {}@{} of that name satisfies it",
                    p.name,
                    p.version.as_str(),
                    r.text(),
                    o.name,
                    o.version.as_str()
                ));
            }
        }
    }
    None
}

/// Remove each replaced version from `selected` unless it is protected or
/// still needed (owners' answer 6): needed means another remaining package
/// requires its name at a version only it satisfies, counting only packages of
/// that name (install's claimed-name rule, `needed_by_name`), or the dependency
/// graph of the remaining packages cannot be built without it under the same
/// claimed-name rule (`resolver::graph_claimed`; issue #180). Repeated until
/// nothing changes, so a version needed only by another replaced version goes
/// too. Returns the kept ones.
fn removals(
    db: &mut Database,
    candidates: &[Candidate],
    selected: &mut Vec<usize>,
    roots: &[(usize, usize)],
    claimed: &repos::Claims,
) -> Result<Vec<Kept>> {
    let mut pending: Vec<usize> = roots.iter().map(|&(_, old)| old).collect();
    let mut kept: Vec<Kept> = Vec::new();
    for &old in &pending {
        let r: &Record = &candidates[old].record;
        if r.protected || db.is_pinned(r) {
            kept.push(Kept {
                name: r.name.clone(),
                version: r.version.clone(),
                reason: if r.protected { "protected" } else { "pinned" },
                message: format!(
                    "{} is {}; it stays installed",
                    r.identity(),
                    if r.protected { "protected" } else { "pinned" }
                ),
            });
        }
    }
    pending.retain(|&old| !kept.iter().any(|k| k.name == candidates[old].record.name));
    let mut needed: Vec<(usize, String)> = Vec::new();
    loop {
        let mut progress = false;
        needed.clear();
        for &old in &pending {
            if !selected.contains(&old) {
                continue;
            }
            if let Some(why) = needed_by_name(candidates, selected, old, claimed) {
                needed.push((old, why));
                continue;
            }
            let rest: Vec<_> = selected
                .iter()
                .filter(|&&i| i != old)
                .map(|&i| candidates[i].metadata.clone())
                .collect();
            let strict = resolver::after_removal(&rest, &db.strict, &candidates[old].metadata, claimed);
            match resolver::graph_strict(&rest, &strict) {
                Ok(_) => {
                    db.strict = strict;
                    selected.retain(|&i| i != old);
                    progress = true;
                }
                Err(Error::Dependency(why)) => needed.push((old, why)),
                Err(e) => return Err(e),
            }
        }
        if !progress {
            break;
        }
    }
    for (old, why) in needed {
        let r = &candidates[old].record;
        kept.push(Kept {
            name: r.name.clone(),
            version: r.version.clone(),
            reason: "needed",
            message: format!("{} is still needed: {}", r.identity(), why),
        });
    }
    kept.sort_by(|a, b| a.name.cmp(&b.name));
    Ok(kept)
}
