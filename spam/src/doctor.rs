//! `spam doctor [--fix --yes]` (Stage 8 #12, D-136): check every profile of the
//! scope, store objects no active profile covers (D-184), the default profile's
//! ~/.local/bin links and the scope's repositories and cache, and report every
//! problem found instead of stopping at the first (owners' answer 11). The
//! checks are `spam check`'s own (store.rs, links.rs, repos.rs, cache.rs), run
//! once per area; doctor adds no check of its own beyond the repository
//! availability `repo list` shows and the leftovers it names.
//!
//! `--fix` makes only the repairs `spam check` (or every change of a profile)
//! already makes, each under the scope lock and after the same validation:
//! removing a profile's checked pending pointer `current.next`, bringing
//! ~/.local/bin to the active generation of a clean default profile, and
//! removing `.tmp-` files of interrupted writes in `repositories/` and `cache/`
//! when the rest of that directory passes. Everything else is reported with what
//! the user can do. Nothing is fetched: repositories are judged by their stored
//! state.
use crate::{
    cli,
    fs::{Error, Fd, Result},
    links,
    repo_cli,
    scope::{self, Target},
    store::{self, Access, Hook, Presence, Store},
};
use alloc::{
    format,
    string::{String, ToString},
    vec::Vec,
};
use sloplibc::ffi;

/// One problem.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Finding {
    /// `state`, `profile`, `store`, `links`, `repository`, `repositories` or `cache`.
    pub area: &'static str,
    /// The profile or repository it concerns ("" for the scope).
    pub name: String,
    /// The error code `spam check` would give, `interrupted` for the leftover
    /// of an interrupted command, `links` for a link `spam check` repairs, or a
    /// repository's reason code as `repo list` shows it.
    pub code: String,
    pub message: String,
    /// The repair `--fix` makes (None: `--fix` does not repair it).
    pub fix: Option<String>,
    /// What the user can do when `--fix` does not repair it.
    pub remedy: Option<String>,
    /// Whether `--fix` repaired it in this run.
    pub fixed: bool,
}

/// Everything doctor found.
#[derive(Debug, Default)]
pub struct Report {
    pub findings: Vec<Finding>,
    /// Facts that are not problems (warnings `spam check` also passes with,
    /// retained leftovers nothing removes yet).
    pub notes: Vec<String>,
    /// Profiles checked: name and number of installed packages.
    pub profiles: Vec<(String, usize)>,
    pub repositories: Vec<String>,
    /// An ordinary user reading the system scope: nothing could be repaired.
    pub read_only: bool,
    /// Store object digests covered by active profiles (not reported again).
    used_objects: Vec<String>,
}
impl Report {
    /// Problems not repaired in this run.
    pub fn remaining(&self) -> usize {
        self.findings.iter().filter(|f| !f.fixed).count()
    }
    /// Problems `--fix` would repair (not yet repaired).
    pub fn repairable(&self) -> usize {
        self.findings.iter().filter(|f| !f.fixed && f.fix.is_some()).count()
    }
    /// A finding for an error about `path` (empty when unknown): the message
    /// names the path unless the error's own text already does.
    fn error(&mut self, area: &'static str, name: &str, path: &str, e: &Error) {
        let remedy = remedy(e);
        let text = cli::message(e);
        let message = if path.is_empty() || text.contains(path) {
            text
        } else {
            format!("{}: {}", path, text)
        };
        self.findings.push(Finding {
            area,
            name: name.to_string(),
            code: cli::code(e).to_string(),
            message,
            fix: None,
            remedy,
            fixed: false,
        });
    }
}

const BY_HAND: &str = "spam changes nothing in this state until it is clean: restore or move away the entry named in the message by hand (spam never deletes or overwrites files it does not manage), then run spam doctor again";

/// What the user can do about a problem `--fix` does not repair.
fn remedy(e: &Error) -> Option<String> {
    match e {
        Error::Dirty(_) => Some(BY_HAND.to_string()),
        Error::Busy => Some("another spam command is running: wait for it and run spam doctor again".to_string()),
        _ => None,
    }
}

/// Run every check; with `apply`, make the repairs (the caller holds no lock;
/// this takes the scope lock for the whole run, except for an ordinary user
/// reading the system scope, who cannot repair).
pub fn run(target: &Target, apply: bool, hook: Hook) -> Result<Report> {
    let policy = target.policy();
    let reader = store::reader(policy);
    let mut r = Report { read_only: reader, ..Report::default() };
    if apply && reader {
        return Err(Error::Permission(
            "the system scope can only be repaired by root".to_string(),
        ));
    }
    let root = match store::open_root(&target.state, policy, false, target.public) {
        Ok(Some(root)) => root,
        // No state directory: nothing installed, nothing configured.
        Ok(None) => return Ok(r),
        Err(e) => {
            r.error("state", "", &target.shown_state(), &e);
            return Ok(r);
        }
    };
    let _lock = if reader {
        None
    } else {
        // Without --fix a missing lock file is not created: then no spam has
        // ever changed this state, and doctor reads without the lock.
        match store::lock(&root, apply) {
            Ok(lock) => Some(lock),
            Err(Error::Io(ffi::ENOENT)) if !apply => None,
            Err(Error::Busy) => return Err(Error::Busy),
            Err(e) => {
                r.error("state", "", &format!("{}/.lock", target.shown_state()), &e);
                return Ok(r);
            }
        }
    };
    if apply {
        hook("locked")?;
    }
    profiles(&mut r, target, &root, apply, hook)?;
    let used = core::mem::take(&mut r.used_objects);
    store_objects(&mut r, target, &root, &used);
    repositories(&mut r, target, apply, hook)?;
    Ok(r)
}

fn store_objects(r: &mut Report, target: &Target, root: &Fd, used: &[String]) {
    let policy = target.policy();
    let objects = match root.managed_dir("store", false, policy) {
        Ok(fd) => fd,
        Err(Error::Io(ffi::ENOENT)) => return,
        Err(e) => {
            r.error("store", "", &format!("{}/store", target.shown_state()), &e);
            return;
        }
    };
    let covered: Vec<&str> = used.iter().map(String::as_str).collect();
    if let Err(e) = store::audit_objects(&objects, &target.shown_state(), policy, &covered) {
        r.error("store", "", &format!("{}/store", target.shown_state()), &e);
    }
}

fn profiles(r: &mut Report, target: &Target, root: &Fd, apply: bool, hook: Hook) -> Result<()> {
    let policy = target.policy();
    let shown = format!("{}/profiles", target.shown_state());
    match root.dir("profiles") {
        Err(Error::Io(ffi::ENOENT)) => return Ok(()),
        Err(e) => {
            r.error("profile", "", &shown, &e);
            return Ok(());
        }
        Ok(_) => {}
    }
    let profiles = match root.managed_dir("profiles", false, policy) {
        Ok(fd) => fd,
        Err(e) => {
            r.error("profile", "", &shown, &e);
            return Ok(());
        }
    };
    let mut names = match profiles.children(&shown) {
        Ok(names) => names,
        Err(e) => {
            r.error("profile", "", &shown, &e);
            return Ok(());
        }
    };
    names.sort();
    for name in names {
        if name.starts_with(".create-") {
            r.notes.push(format!(
                "{}/{}: left by an interrupted profile create; spam ignores it and deletes nothing (no cleanup command exists yet)",
                shown, name
            ));
            continue;
        }
        if name.starts_with(".removed-") {
            continue; // a removed profile, retained by design (D-093)
        }
        if name.starts_with('.') || !scope::valid_profile(&name) {
            r.error(
                "profile",
                "",
                "",
                &Error::Dirty(format!("unmanaged entry in profiles: {}/{}", shown, name)),
            );
            continue;
        }
        profile(r, target, root, &profiles, &name, apply, hook)?;
    }
    Ok(())
}

fn profile(
    r: &mut Report,
    target: &Target,
    root: &Fd,
    profiles: &Fd,
    name: &str,
    apply: bool,
    hook: Hook,
) -> Result<()> {
    let policy = target.policy();
    let mut t = target.clone();
    t.profile = name.to_string();
    if name != scope::DEFAULT {
        t.bin = None;
    }
    let shown = t.shown_profile();
    let home = match profiles.managed_dir(name, false, policy) {
        Ok(home) => home,
        Err(e) => {
            r.profiles.push((name.to_string(), 0));
            r.error("profile", name, &shown, &e);
            return Ok(());
        }
    };
    // A pending pointer spam does not write leaves the profile unclean:
    // ~/.local/bin is then not checked, as after a failed audit.
    let mut clean = true;
    match store::pending(&home, policy) {
        Ok(None) => {}
        Ok(Some(_)) => {
            let mut f = Finding {
                area: "profile",
                name: name.to_string(),
                code: "interrupted".to_string(),
                message: format!(
                    "{}/current.next: the pending generation pointer of an interrupted operation{} (the generation it names was never activated)",
                    shown,
                    if r.read_only { " or of root's running operation" } else { "" }
                ),
                fix: Some("remove current.next (every later change of this profile does the same)".to_string()),
                remedy: r.read_only.then(|| "run spam doctor --fix --yes as root".to_string()),
                fixed: false,
            };
            if apply {
                store::recover_pointer(&home, policy)?;
                hook("pointer-removed")?;
                f.fixed = true;
            }
            r.findings.push(f);
        }
        Err(e) => {
            r.error("profile", name, &format!("{}/current.next", shown), &e);
            clean = false;
        }
    }
    let active = match store::presence(root, name) {
        Ok(p) => p == Presence::Active,
        Err(e) => {
            r.profiles.push((name.to_string(), 0));
            r.error("profile", name, &shown, &e);
            return Ok(());
        }
    };
    if !active {
        r.profiles.push((name.to_string(), 0));
        if let Err(e) = home.managed_dir("generations", false, policy) {
            r.error("profile", name, &format!("{}/generations", shown), &e);
        }
        return Ok(());
    }
    let opened = root
        .dir(".")
        .and_then(|fd| Store::locked(&t, fd, None, Access::Read));
    let s = match opened {
        Ok(s) => s,
        Err(e) => {
            r.profiles.push((name.to_string(), 0));
            r.error("profile", name, &shown, &e);
            return Ok(());
        }
    };
    r.profiles.push((name.to_string(), s.db.packages.len()));
    r.used_objects.extend(s.db.packages.iter().map(|p| p.archive.clone()));
    if let Err(e) = s.audit() {
        r.error("profile", name, &shown, &e);
        clean = false;
    }
    if !clean {
        if t.bin.is_some() {
            r.notes.push(
                "~/.local/bin was not checked: the default profile has the problem above (links are repaired only in a clean profile, as by spam check)"
                    .to_string(),
            );
        }
        return Ok(());
    }
    if let Ok(gone) = repo_cli::gone(&t, &s.db) {
        for mut g in gone {
            g.profile = Some(name.to_string());
            r.notes.push(g.text());
        }
    }
    if !r.read_only {
        links(r, &s, apply, hook)?;
    }
    Ok(())
}

/// ~/.local/bin of a clean default profile (user scope, default state only).
fn links(r: &mut Report, s: &Store, apply: bool, hook: Hook) -> Result<()> {
    let sync = match s.link_check() {
        Ok(Some(sync)) => sync,
        Ok(None) => return Ok(()),
        Err(e) => {
            r.error("links", scope::DEFAULT, s.target.bin.as_deref().unwrap_or(""), &e);
            return Ok(());
        }
    };
    let report: links::Report = sync.report();
    let directory = scope::normal(&sync.directory);
    let first = r.findings.len();
    for item in &report.repaired {
        r.findings.push(Finding {
            area: "links",
            name: scope::DEFAULT.to_string(),
            code: "links".to_string(),
            message: format!(
                "~/.local/bin ({}) is not in step with the default profile's active generation: {}",
                directory, item
            ),
            fix: Some(item.clone()),
            remedy: None,
            fixed: false,
        });
    }
    for (link, path, why) in &report.released {
        r.findings.push(Finding {
            area: "links",
            name: scope::DEFAULT.to_string(),
            code: "links".to_string(),
            message: format!(
                "{} is recorded as spam's link but is not ({}); spam leaves the entry alone",
                path, why
            ),
            fix: Some(format!("release {} (drop it from links.json)", link)),
            remedy: None,
            fixed: false,
        });
    }
    for path in &report.occupied {
        r.notes.push(format!(
            "not linked: {} (another entry has the name; remove it and run spam doctor --fix --yes to link it)",
            path
        ));
    }
    r.notes.extend(report.warnings.iter().cloned());
    if apply && sync.pending_work() {
        s.apply_link_repair(&sync, hook)?;
        for f in &mut r.findings[first..] {
            f.fixed = true;
        }
    }
    Ok(())
}

/// Repository availability (stored state only), then the repository and cache
/// directories as `spam check` checks them.
fn repositories(r: &mut Report, target: &Target, apply: bool, hook: Hook) -> Result<()> {
    // The messages of damaged repository states: the check of repositories/
    // fails on the first of them with the same error, reported once here.
    let mut states = Vec::new();
    match repo_cli::health(target) {
        Ok(list) => {
            for h in list {
                if let Some((code, message)) = h.problem {
                    let damaged = code == crate::repo_config::code(crate::repo_metadata::Error::State);
                    if damaged {
                        states.push(message.clone());
                    }
                    r.findings.push(Finding {
                        area: "repository",
                        name: h.name.clone(),
                        code,
                        message: format!("repository {}: {}", h.name, message),
                        fix: None,
                        remedy: Some(if damaged && h.ca_damage {
                            format!(
                                "spam repo set-ca {} FILE (or spam repo remove {} and spam repo add it again with --ca FILE; see the message)",
                                h.name, h.name
                            )
                        } else if damaged {
                            format!(
                                "spam repo remove {} and spam repo add it again{} (see the message: it starts fresh)",
                                h.name, if h.https { " with --ca FILE" } else { "" }
                            )
                        } else {
                            format!("spam repo update {} (contacts the repository)", h.name)
                        }),
                        fixed: false,
                    });
                }
                r.repositories.push(h.name);
            }
        }
        Err(e) => r.error("repositories", "", &format!("{}/repositories", target.shown_state()), &e),
    }
    let shown = target.shown_state();
    leftovers(r, "repositories", &shown, &states, apply, |repair| {
        repo_cli::check_repositories(target, repair, hook)
    })?;
    leftovers(r, "cache", &shown, &[], apply, |repair| repo_cli::check_cache(target, repair, hook))
}

/// One directory's check result: its first problem, or the `.tmp-` files of
/// interrupted writes found, which `apply` removes with a second, repairing pass
/// (only when the whole directory passed the first). An error that is one of
/// `reported` (a damaged repository state) is not reported again.
fn leftovers(
    r: &mut Report,
    area: &'static str,
    state: &str,
    reported: &[String],
    apply: bool,
    check: impl Fn(bool) -> Result<Vec<String>>,
) -> Result<()> {
    let found = match check(false) {
        Ok(found) => found,
        Err(e) => {
            if !reported.contains(&cli::message(&e)) {
                r.error(area, "", &format!("{}/{}", state, area), &e);
            }
            return Ok(());
        }
    };
    if found.is_empty() {
        return Ok(());
    }
    let removed = if apply { check(true)? } else { Vec::new() };
    for file in found {
        let fixed = removed.contains(&file);
        r.findings.push(Finding {
            area,
            name: String::new(),
            code: "interrupted".to_string(),
            // Without the lock a reader cannot tell a leftover from a file
            // root is writing right now.
            message: format!(
                "{}/{}: left by an interrupted write{}",
                state,
                file,
                if r.read_only { " or being written by root's running operation" } else { "" }
            ),
            fix: Some(format!("remove {} (spam check does the same)", file)),
            remedy: r.read_only.then(|| "run spam doctor --fix --yes as root".to_string()),
            fixed,
        });
    }
    Ok(())
}
