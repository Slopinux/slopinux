//! `spam import FILE` planning (Stage 8 #12 part 3, D-135): install every
//! `NAME@VERSION` of an export file (export.rs) from the configured
//! repositories, all or nothing, in one generation switch.
//!
//! Each name goes through the same path as `install NAME`: D-091 selection
//! (the first available repository that lists the name decides it, an
//! unavailable one stops the import), the signed entry's metadata for
//! discovery and the resolver, the claimed-name rule, then fetching and every
//! archive check of `install::fetch_selected`. The export file only names what
//! to install; it never adds a repository, a key or an archive. The version is
//! the exported one exactly (not a series); the profile must be empty; under a
//! lockfile (lockfile.rs) only locked entries are considered.
use crate::{
    cache::Cache,
    database::{self, Database, Reason},
    export::Line,
    fs::{self, Error, Result},
    install::{self, Candidate, Prepared},
    lockfile,
    repo_install::{self, Downloads},
    repos::{self, Loaded, Repos},
    resolver::MAX_CANDIDATES,
    scope::Target,
    store::{self, Access},
    versions,
};
use alloc::{collections::BTreeSet, format, string::String, vec::Vec};

/// The refusal of an import into a profile with `installed` package versions
/// (D-135 (h)); also for a file that lists no package (review P3-4).
pub fn occupied(target: &Target, installed: usize) -> Error {
    repos::error(
        "exists",
        format!(
            "profile {} already has {} installed package version(s); spam import installs only into a profile without packages (nothing was changed)",
            target.profile, installed
        ),
    )
}

/// The refusal of an import whose `listed` packages and their dependencies are
/// more than a profile holds (`database::MAX_PACKAGES`).
fn too_many(listed: usize) -> Error {
    repos::error(
        "invalid",
        format!(
            "nothing was changed: an import of {} listed package(s) is refused, because with their dependencies they are more than {} package versions (the limit of package versions in a profile)",
            listed,
            database::MAX_PACKAGES
        ),
    )
}

/// Plan the import of `wanted` (non-empty, as `export::parse` returns it).
pub fn plan(target: &Target, wanted: &[Line], dry: bool, downloads: Downloads) -> Result<Prepared> {
    let access = if dry { Access::Read } else { Access::Write };
    let opened = store::open_scope(target, access)?;
    let (store, scope_root, lock) = (opened.store, opened.root, opened.lock);
    let lock_path = lockfile::shown(&target.shown_profile());
    let locked;
    if let Some(s) = &store {
        s.audit()?;
        // Conservative (D-135): import only fills an empty profile; it never
        // merges with, replaces or removes what is installed.
        if !s.db.packages.is_empty() {
            return Err(occupied(target, s.db.packages.len()));
        }
        locked = s.lockfile()?;
    } else {
        // Also a profile without a generation (review of D-135, P3-3).
        locked = store::bare_lockfile(target, scope_root.as_ref())?;
    }
    let no_repository = || {
        repos::error(
            "not-found",
            "no repository is configured in this scope; spam import installs from repositories (spam repo add adds one)"
                .into(),
        )
    };
    let Some(root) = &scope_root else {
        return Err(no_repository());
    };
    let repos = Repos::open(root, &target.shown_state(), target.policy(), false)?;
    if repos.list.entries.is_empty() {
        return Err(no_repository());
    }
    let loaded = Loaded::load(&repos, fs::now()?);
    let sources = loaded.sources();
    let stop = |stop| repo_install::stopped(stop, &loaded);
    let mut considered = 0usize;
    let mut missing: Vec<String> = Vec::new();
    let mut roots: Vec<Candidate> = Vec::new();
    for line in wanted {
        let offers = match repo_install::requested(&sources, &line.name, repos::ARCHITECTURE) {
            Ok(offers) => offers,
            Err(repo_install::Stop::Removed(i, _, list)) => {
                let entry = loaded.entries.get(i).ok_or(Error::Invalid("repository position"))?;
                missing.push(format!(
                    "{} (repository {} removed every version of it: {}; a later repository's package of that name is not used)",
                    versions::identity(&line.name, &line.version),
                    entry.name,
                    list.join(", ")
                ));
                continue;
            }
            Err(other) => return Err(stop(other)),
        };
        // The bound `install NAME` applies to this name (as for upgrade, review
        // of D-134, P2-2): every entry of the name; the profile has no package.
        if offers.len() > MAX_CANDIDATES {
            return Err(stop(repo_install::Stop::Limit));
        }
        let exact: Vec<_> = offers.iter().filter(|o| o.target.version == line.version).collect();
        if exact.is_empty() {
            missing.push(versions::identity(&line.name, &line.version));
            continue;
        }
        let mut pool = Vec::new();
        for offer in exact {
            if locked.as_ref().is_none_or(|l| install::offered(l, offer.target)) {
                pool.push(install::placeholder(&loaded, offer.repository, offer.target, false)?);
            }
        }
        if pool.is_empty() {
            if let Some(l) = &locked {
                return Err(lockfile::refused(&line.name, &line.version, None, l, &lock_path));
            }
        }
        // Only the chosen version's entries become candidates of the plan.
        considered += pool.len();
        if considered > MAX_CANDIDATES {
            return Err(stop(repo_install::Stop::Limit));
        }
        install::sort_candidates(&mut pool);
        let mut root = pool.remove(0);
        root.record.reason = Reason::Explicit;
        roots.push(root);
    }
    // All or nothing (D-135): every missing name is reported, nothing installed.
    if !missing.is_empty() {
        return Err(repos::error(
            "not-found",
            format!(
                "nothing was imported: the repository that decides each name offers no {} (spam search NAME and spam info NAME show what is offered)",
                missing.join(", ")
            ),
        ));
    }
    let mut claimed: BTreeSet<String> = BTreeSet::new();
    let mut supplied: Vec<Candidate> = Vec::new();
    let mut withheld = Vec::new();
    for root in &roots {
        let found = repo_install::discover(&sources, &root.metadata, repos::ARCHITECTURE, &[], false, considered)
            .map_err(stop)?;
        claimed.extend(found.claimed);
        for offer in &found.offers {
            let known = |c: &Candidate| {
                c.record.name == offer.target.name
                    && c.record.version == offer.target.version
                    && c.record.archive == database::hex(&offer.target.sha256)
            };
            if supplied.iter().any(known) || roots.iter().any(known) {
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
    }
    // A listed package found as another one's dependency is that root only once.
    supplied.retain(|c| !roots.iter().any(|r| r.record.identity() == c.record.identity()));
    install::sort_candidates(&mut supplied);
    let mut candidates = supplied;
    let first = candidates.len();
    candidates.extend(roots);
    let metadata: Vec<_> = candidates.iter().map(|c| c.metadata.clone()).collect();
    // One root at a time, keeping everything selected so far (as upgrade does).
    let order: Vec<usize> = (first..candidates.len()).collect();
    // More than a profile holds (the resolver's bound): said with the numbers.
    let limit = |e: Error| if crate::upgrade::package_limit(&e) { too_many(wanted.len()) } else { e };
    let selected = install::solve_each(&metadata, &order, &[], &claimed).map_err(|e| {
        install::outside_lock(
            limit(e),
            &metadata,
            &withheld,
            |all| install::solve_each(all, &order, &[], &claimed),
            &lock_path,
        )
    })?;
    // Include dependencies, but count each selected archive only once.
    let total = selected.iter().try_fold(0u64, |sum, &i| {
        let length = candidates[i].offer.as_ref().map_or(0, |(_, target)| target.length);
        sum.checked_add(length).ok_or(Error::Invalid("candidate size overflow"))
    })?;
    if total > crate::package::MAX_PACKAGE as u64 {
        return Err(repos::error(
            "invalid",
            format!(
                "nothing was imported: the selected archives including dependencies total {} bytes, over the {} MiB import limit; use a smaller export or install packages individually",
                total,
                crate::package::MAX_PACKAGE / (1024 * 1024)
            ),
        ));
    }
    let cache = Cache::open(root, &target.shown_state(), target.policy(), false)?;
    let tls_warnings = install::fetch_selected(
        &mut candidates,
        &selected,
        Some((&repos, &loaded, &cache)),
        downloads,
        dry,
        target.policy(),
    )?;
    let before = store.as_ref().map(|s| s.db.clone()).unwrap_or_else(Database::empty);
    let mut db = before.clone();
    db.packages = selected.iter().map(|&i| candidates[i].record.clone()).collect();
    db.selections = versions::reselect(&before.selections, &db.packages, None)?;
    let db = install::finish(db, &candidates, &selected)?;
    lockfile::check(locked.as_ref(), &before, &db, &lock_path)?;
    Ok(Prepared {
        store,
        target: target.clone(),
        db,
        candidates,
        selected,
        scope_root,
        lock,
        tls_warnings,
        requested: None,
    })
}
