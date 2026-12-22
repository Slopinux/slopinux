//! Plan a whole local dependency transaction before staging any store objects.
//! Installing never replaces another installed version (Stage 8 #7, D-090): it
//! adds a version, and only a different archive of the same name@version replaces
//! that one record.
use crate::{
    aliases,
    cache::Cache,
    database::{self, Database, Reason, Record},
    fs::{self, Error, Fd, Policy, Result},
    package, repo_install,
    repos::{self, Loaded, Repos},
    resolver::{self, Package},
    scope::Target,
    store::{self, Access, Hook, Store},
    versions::{self, Spec},
};
use alloc::{
    format,
    string::{String, ToString},
    vec::Vec,
};
/// What `install` was asked for: a local archive, or NAME[@SPEC] chosen from the
/// installed versions and `--with` archives or, without `--with`, from the
/// installed versions and the scope's configured repositories (D-114).
pub enum Request {
    File(String),
    Package(Spec),
    /// Only repository candidates can supply the requested package.
    Binary(Spec),
    /// Locally signed build output and its expected digest. Resolve its
    /// runtime dependencies from the configured repositories.
    Built(String, String),
}
#[derive(Clone)]
pub(crate) struct Candidate {
    pub(crate) record: Record,
    pub(crate) metadata: Package,
    pub(crate) raw: Option<Vec<u8>>,
    /// A repository entry not fetched yet: (repository position, its entry).
    /// The record is a placeholder (no files) until the resolver selects it.
    pub(crate) offer: Option<(usize, crate::repo_metadata::Target)>,
    /// Fetched from a repository (not read from the cache): kept in the cache
    /// when the install commits.
    pub(crate) cache: bool,
}
/// One optional dependency shown at install (owners' answer 15, D-134).
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Recommendation {
    /// The package that names it, as `name@version`.
    pub package: String,
    /// The optional requirement in its normal form (`name@CONSTRAINT`).
    pub requirement: String,
    /// Whether a package of the planned state satisfies it already.
    pub installed: bool,
}
pub struct Prepared {
    /// The opened profile; None when it is missing or has no generation yet.
    /// Nothing is created while planning: a refusal (including a foreign
    /// ~/.local/bin entry) changes nothing, also on a first install (D-093).
    pub store: Option<Store>,
    pub(crate) target: Target,
    pub db: Database,
    pub(crate) candidates: Vec<Candidate>,
    pub(crate) selected: Vec<usize>,
    /// The scope root and lock held since planning when the profile had no
    /// generation yet (`store::open_scope`); `commit` hands them to the store.
    pub(crate) scope_root: Option<Fd>,
    pub(crate) lock: Option<Fd>,
    /// Servers whose certificate was refused while another server delivered an
    /// archive, as `REPOSITORY: server: reason` (D-120; `install --json`'s
    /// `tls_warnings`, owners' answer 184.b).
    pub tls_warnings: Vec<String>,
    /// The identity (`name@version`) of the requested package, whose optional
    /// dependencies are shown as recommendations even when it was already
    /// installed (owners' answer 15, D-134).
    pub(crate) requested: Option<String>,
}
/// The architecture and permission checks every installed or staged archive
/// passes (also a build's dependencies, D-139).
pub(crate) fn installable(p: &package::VerifiedPackage, policy: Policy) -> Result<()> {
    let meta =
        crate::toml::parse(p.metadata().as_bytes()).map_err(|_| Error::Invalid("metadata"))?;
    let arches = meta
        .get("package")
        .and_then(|v| v.get("architecture"))
        .and_then(crate::toml::Value::as_array)
        .ok_or(Error::Invalid("architecture"))?;
    if !arches
        .iter()
        .any(|a| matches!(a.as_str(), Some("x86_64" | "any")))
    {
        return Err(Error::Invalid("package architecture is not x86_64 or any"));
    }
    for e in p.entries() {
        permitted(&e.content, e.mode, policy)?;
    }
    Ok(())
}
/// The permission subset a scope installs (D-097, D-093 decision 10). A user
/// profile needs owner-readable files and owner-readable/searchable
/// directories. The system scope needs every file readable and every directory
/// readable and searchable by all users, and nothing writable by group or
/// others (system files are on every user's PATH).
pub fn permitted(content: &package::Content, mode: u32, policy: Policy) -> Result<()> {
    let (file, directory) = match policy {
        Policy::Private => (0o400, 0o500),
        Policy::Shared => (0o444, 0o555),
    };
    match content {
        package::Content::File(_) if mode & file != file => Err(Error::Invalid(match policy {
            Policy::Private => "user-profile files must be owner-readable for verification",
            Policy::Shared => "system-scope files must be readable by every user",
        })),
        package::Content::Directory if mode & directory != directory => {
            Err(Error::Invalid(match policy {
                Policy::Private => {
                    "user-profile directories must be owner-readable and searchable"
                }
                Policy::Shared => {
                    "system-scope directories must be readable and searchable by every user"
                }
            }))
        }
        package::Content::File(_) | package::Content::Directory
            if policy == Policy::Shared && mode & 0o022 != 0 =>
        {
            Err(Error::Invalid(
                "system-scope files and directories must not be writable by group or others",
            ))
        }
        _ => Ok(()),
    }
}
impl Prepared {
    pub fn prepare(
        target: &Target,
        request: &Request,
        paths: &[String],
        key: Option<&[u8; 32]>,
        optional: bool,
        dry: bool,
        downloads: repo_install::Downloads,
    ) -> Result<Self> {
        // Verify all supplied candidates, including unused ones. No untrusted
        // archive can expand the trusted key set or silently be ignored as valid.
        let files: Vec<&str> = match request {
            Request::File(path) | Request::Built(path, _) => core::iter::once(path.as_str())
                .chain(paths.iter().map(String::as_str))
                .collect(),
            Request::Package(_) | Request::Binary(_) => paths.iter().map(String::as_str).collect(),
        };
        if !files.is_empty() && key.is_none() {
            return Err(Error::Invalid("local archives require --key FILE"));
        }
        let mut supplied = Vec::new();
        let mut bytes = 0usize;
        for path in files {
            let key = key.ok_or(Error::Invalid("missing key"))?;
            let raw = fs::read_external(path, package::MAX_PACKAGE, false)?;
            bytes = bytes
                .checked_add(raw.len())
                .ok_or(Error::Invalid("candidate size overflow"))?;
            if bytes > package::MAX_PACKAGE {
                return Err(Error::Invalid("local candidate archives exceed 128 MiB"));
            }
            let verified = package::verify(&raw, key)?;
            let digest = database::hex(&package::sha256(&raw));
            if matches!(request, Request::Built(_, expected) if expected != &digest) {
                return Err(Error::Invalid("the built package changed before installation"));
            }
            installable(&verified, target.policy())?;
            let mut record = Record::from_package(
                &verified,
                &digest,
                &database::hex(key),
            )?;
            record.with_optional = optional;
            let metadata = Package::parse(verified.metadata(), optional)?;
            supplied.push(Candidate {
                record,
                metadata,
                raw: Some(raw),
                offer: None,
                cache: false,
            });
        }
        let mut file = match request {
            Request::File(_) | Request::Built(..) => Some(supplied.remove(0)),
            Request::Package(_) | Request::Binary(_) => None,
        };
        // Planning never creates anything: a missing or inactive profile is
        // planned as empty and created only by commit, after every check that
        // can refuse the install has passed. NAME without --with also consults
        // the scope's repositories, read under the scope lock that is then
        // kept until the commit.
        let access = if dry { Access::Read } else { Access::Write };
        let by_name = !matches!(request, Request::File(_)) && paths.is_empty();
        let (store, scope_root, lock) = if by_name {
            let o = store::open_scope(target, access)?;
            (o.store, o.root, o.lock)
        } else {
            (Store::open(target, access)?, None, None)
        };
        let mut installed = Vec::new();
        // The profile's lockfile (D-135): repository versions outside it are not
        // considered, and an archive outside it is refused.
        let lock_path = crate::lockfile::shown(&target.shown_profile());
        let locked = match &store {
            Some(s) => s.lockfile()?,
            // Also a profile without a generation (review of D-135, P3-3).
            None => store::bare_lockfile(target, scope_root.as_ref())?,
        };
        if let Some(s) = &store {
            s.audit()?;
            for record in &s.db.packages {
                installed.push(Candidate {
                    record: record.clone(),
                    metadata: s.metadata(record)?,
                    raw: None,
                    offer: None,
                    cache: false,
                });
            }
        }
        if let Some(l) = &locked {
            for c in supplied.iter().chain(file.iter()) {
                let r = &c.record;
                if !locked_archive(l, &installed, r) {
                    return Err(crate::lockfile::refused(&r.name, &r.version, Some(&r.archive), l, &lock_path));
                }
            }
        }
        let mut withheld: Vec<Package> = Vec::new();
        // NAME from repositories: the requested name's entries are selected and
        // one version is chosen first (with the installed ones); discovery then
        // follows only what that version can need (maintainer finding P2).
        let mut claimed = alloc::collections::BTreeSet::new();
        let mut chosen = None;
        let repositories = match (&scope_root, request) {
            (Some(root), _) if by_name => {
                let repos = Repos::open(root, &target.shown_state(), target.policy(), false)?;
                if repos.list.entries.is_empty() {
                    None
                } else {
                    let loaded = Loaded::load(&repos, fs::now()?);
                    let sources = loaded.sources();
                    let stop = |stop| repo_install::stopped(stop, &loaded);
                    let (picked, considered) = if let Request::Package(spec) | Request::Binary(spec) = request {
                        // --binary excludes installed copies only for the requested
                        // package. Dependencies still use the full installed set.
                        let existing = if matches!(request, Request::Binary(_)) { &[][..] } else { installed.as_slice() };
                        let mut offers = repo_install::requested(&sources, &spec.name, repos::ARCHITECTURE).map_err(stop)?;
                        let considered = installed.len() + offers.len();
                        if considered > resolver::MAX_CANDIDATES {
                            return Err(stop(repo_install::Stop::Limit));
                        }
                        // D-114, 190.b: parse relations only for the chosen version.
                        if let Some(l) = &locked {
                            let all = chosen_version(spec, existing, &offers)?;
                            offers.retain(|o| offered(l, o.target));
                            if let (None, Some(v)) = (chosen_version(spec, existing, &offers)?, all) {
                                return Err(crate::lockfile::refused(&spec.name, &v, None, l, &lock_path));
                            }
                        }
                        let version = chosen_version(spec, existing, &offers)?;
                        let mut pool = Vec::new();
                        for offer in &offers {
                            if version.as_deref() == Some(offer.target.version.as_str()) {
                                pool.push(placeholder(&loaded, offer.repository, offer.target, optional)?);
                            }
                        }
                        sort_candidates(&mut pool);
                        (choose(spec, existing, &mut pool)?, considered)
                    } else {
                        (file.take().ok_or(Error::Invalid("missing build output"))?, installed.len() + 1)
                    };
                    let metadata: Vec<Package> = installed.iter().map(|c| c.metadata.clone()).collect();
                    let found = repo_install::discover(
                        &sources,
                        &picked.metadata,
                        repos::ARCHITECTURE,
                        &metadata,
                        optional,
                        considered,
                    )
                    .map_err(stop)?;
                    claimed = found.claimed;
                    for offer in &found.offers {
                        if locked.as_ref().is_some_and(|l| !offered(l, offer.target)) {
                            withhold(&mut withheld, &loaded, offer.repository, offer.target, optional);
                            continue;
                        }
                        supplied.push(placeholder(&loaded, offer.repository, offer.target, optional)?);
                    }
                    chosen = Some(picked);
                    let cache = Cache::open(root, &target.shown_state(), target.policy(), false)?;
                    Some((repos, loaded, cache))
                }
            }
            _ => None,
        };
        sort_candidates(&mut supplied);
        let mut root = match (file, chosen, request) {
            (Some(c), _, _) => c,
            (None, Some(c), _) => c,
            (None, None, Request::Package(spec)) => choose(spec, &installed, &mut supplied)?,
            (None, None, Request::Binary(spec)) => return Err(Error::Missing(spec.text())),
            (None, None, Request::File(_) | Request::Built(..)) => return Err(Error::Invalid("missing archive")),
        };
        // Reason, protection and optional selection belong to one installed
        // record; only a replacement archive of that same name@version inherits.
        for c in supplied.iter_mut().chain(core::iter::once(&mut root)) {
            if let Some(old) = installed
                .iter()
                .find(|i| i.record.identity() == c.record.identity())
            {
                c.record.reason = old.record.reason;
                c.record.protected = old.record.protected;
                c.record.with_optional |= old.record.with_optional;
            } else {
                c.record.reason = Reason::Dependency;
            }
            c.metadata.with_optional = c.record.with_optional;
        }
        root.record.reason = Reason::Explicit;
        root.record.with_optional |= optional;
        root.metadata.with_optional = root.record.with_optional;
        let root_identity = root.record.identity();
        let (root_name, root_version) = (root.record.name.clone(), root.record.version.clone());
        let mut candidates: Vec<Candidate> = installed
            .into_iter()
            .filter(|c| c.record.identity() != root_identity)
            .collect();
        let keep: Vec<usize> = (0..candidates.len()).collect();
        candidates.extend(supplied);
        let root_index = candidates.len();
        candidates.push(root);
        let metadata: Vec<_> = candidates.iter().map(|c| c.metadata.clone()).collect();
        let selected = resolver::solve_claimed(&metadata, root_index, &keep, &claimed).map_err(|e| {
            outside_lock(
                e,
                &metadata,
                &withheld,
                |all| resolver::solve_claimed(all, root_index, &keep, &claimed),
                &lock_path,
            )
        })?;
        let tls_warnings = fetch_selected(
            &mut candidates,
            &selected,
            repositories.as_ref().map(|(r, l, c)| (r, l, c)),
            downloads,
            dry,
            target.policy(),
        )?;
        let mut db = store
            .as_ref()
            .map(|s| s.db.clone())
            .unwrap_or_else(Database::empty);
        let old = db.selections.clone();
        db.packages = selected
            .iter()
            .map(|&i| candidates[i].record.clone())
            .collect();
        db.selections = versions::reselect(&old, &db.packages, Some((&root_name, &root_version)))?;
        let db = finish(db, &candidates, &selected)?;
        let before = store.as_ref().map(|s| s.db.clone()).unwrap_or_else(Database::empty);
        crate::lockfile::check(locked.as_ref(), &before, &db, &lock_path)?;
        Ok(Self {
            store,
            target: target.clone(),
            db,
            candidates,
            selected,
            scope_root,
            lock,
            tls_warnings,
            requested: Some(root_identity),
        })
    }
    /// Optional dependencies shown as recommendations (owners' answer 15,
    /// D-134): for the requested package (also when it was installed already)
    /// and every record this plan adds or replaces, unless its optional
    /// dependencies are selected (`--with-optional`), each optional
    /// requirement, and whether a package of the planned state satisfies it.
    /// Computed from signed metadata only; nothing is installed for them.
    pub fn recommendations(&self) -> Vec<Recommendation> {
        let old = self.store.as_ref().map(|s| &s.db.packages);
        let planned: Vec<&Candidate> = self
            .selected
            .iter()
            .map(|&i| &self.candidates[i])
            .filter(|c| self.db.packages.iter().any(|r| r.identity() == c.record.identity()))
            .collect();
        let mut out = Vec::new();
        for c in &planned {
            let identity = c.record.identity();
            let changed = old.is_none_or(|old| !old.contains(&c.record));
            if c.record.with_optional || !(changed || self.requested.as_deref() == Some(identity.as_str())) {
                continue;
            }
            for req in &c.metadata.optional {
                out.push(Recommendation {
                    package: identity.clone(),
                    requirement: req.text(),
                    installed: planned.iter().any(|p| p.metadata.satisfies(req)),
                });
            }
        }
        out
    }
    pub fn changed(&self) -> bool {
        self.store.as_ref().is_none_or(|s| {
            s.db.packages != self.db.packages || s.db.selections != self.db.selections
        })
    }
    pub fn commit(&mut self, hook: Hook) -> Result<()> {
        if self.store.is_none() {
            // Planned against a missing or inactive profile: create it now and
            // take the lock (or use the one held since planning). If another
            // process installed in between, the plan is stale; nothing of this
            // install was written, so try again.
            let s = match self.scope_root.take() {
                Some(root) => Store::locked(&self.target, root, self.lock.take(), Access::Create)?,
                None => Store::open(&self.target, Access::Create)?
                    .ok_or(Error::Invalid("missing writable store"))?,
            };
            if !s.db.packages.is_empty() || !s.db.selections.is_empty() {
                return Err(Error::Busy);
            }
            self.store = Some(s);
        }
        let s = self
            .store
            .as_mut()
            .ok_or(Error::Invalid("missing writable store"))?;
        // The lock rule (D-135) before anything is cached or staged.
        crate::lockfile::guard(s.home(), self.target.policy(), &s.lock_path(), &s.db, &self.db)?;
        // Archives fetched from a repository are kept in the scope's cache
        // (owner decision 7 of D-114) before anything is staged.
        if self.selected.iter().any(|&i| self.candidates[i].cache) {
            let root = s.root_dir()?;
            let cache = Cache::open(&root, &self.target.shown_state(), self.target.policy(), true)?;
            for &i in &self.selected {
                let c = &self.candidates[i];
                if let (true, Some(raw)) = (c.cache, &c.raw) {
                    cache.put(raw, hook)?;
                }
            }
        }
        for &i in &self.selected {
            let c = &self.candidates[i];
            if let Some(raw) = &c.raw {
                let p = package::verify(raw, &database::unhex32(&c.record.key)?)?;
                s.stage(raw, &p, &c.record, hook)?;
            }
        }
        s.publish(self.db.clone(), hook)?;
        self.db = s.db.clone();
        Ok(())
    }
}
/// Whether a supplied archive may be installed under `lock` (D-135): it is
/// locked, or it is an installed record exactly (name, version and archive).
fn locked_archive(lock: &crate::lockfile::Lock, installed: &[Candidate], r: &Record) -> bool {
    lock.allows(&r.name, &r.version, &r.archive)
        || installed
            .iter()
            .any(|i| i.record.name == r.name && i.record.version == r.version && i.record.archive == r.archive)
}
/// Whether a repository entry is locked (D-135): its name, version and archive
/// digest are a lock entry.
pub(crate) fn offered(lock: &crate::lockfile::Lock, entry: &crate::repo_metadata::Target) -> bool {
    lock.allows(&entry.name, &entry.version, &database::hex(&entry.sha256))
}
/// Keep the resolver metadata of a repository entry the lock left out (D-135),
/// once per name and version, for `outside_lock`. An entry whose metadata
/// cannot be read is not kept (the first error then stands).
pub(crate) fn withhold(withheld: &mut Vec<Package>, loaded: &Loaded, position: usize, entry: &crate::repo_metadata::Target, optional: bool) {
    if withheld.iter().any(|p| p.name == entry.name && p.version.as_str() == entry.version) {
        return;
    }
    if let Ok(c) = placeholder(loaded, position, entry, optional) {
        withheld.push(c.metadata);
    }
}
/// Solve `roots` one at a time, each solve keeping everything selected so far
/// (upgrade and import).
pub(crate) fn solve_each(
    metadata: &[Package],
    roots: &[usize],
    keep: &[usize],
    claimed: &alloc::collections::BTreeSet<String>,
) -> Result<Vec<usize>> {
    let mut selected = keep.to_vec();
    for &root in roots {
        selected = resolver::solve_claimed(metadata, root, &selected, claimed)?;
    }
    Ok(selected)
}
/// A resolver failure `e` after the lock left out the repository entries
/// `withheld` (D-135). It is the lock's refusal (`locked`) only when the lock
/// is what forbids the request: `retry`, the same solve over `metadata` with
/// `withheld` appended, succeeds (review P3-2). When that solve fails too, its
/// own error is returned: it is what fails also without the lock. A retry that
/// stops for another reason (a limit) keeps `e`.
pub(crate) fn outside_lock(
    e: Error,
    metadata: &[Package],
    withheld: &[Package],
    retry: impl FnOnce(&[Package]) -> Result<Vec<usize>>,
    path: &str,
) -> Error {
    if withheld.is_empty() || !matches!(e, Error::Dependency(_) | Error::Missing(_)) {
        return e;
    }
    let mut all = metadata.to_vec();
    all.extend(withheld.iter().cloned());
    match (retry(&all), e) {
        (Ok(_), Error::Dependency(why) | Error::Missing(why)) => repos::error(
            "locked",
            format!(
                "{}; the profile is locked by {}, so repository versions outside the lock were not considered; nothing was changed (spam unlock removes the lock)",
                why, path
            ),
        ),
        (Err(other @ (Error::Dependency(_) | Error::Missing(_))), _) => other,
        (_, e) => e,
    }
}
/// Fetch the chosen repository archives of `selected` (cache, local repository
/// or HTTP, the HTTP ones in parallel), check each against its signed entry and
/// replace its placeholder by the real record, which keeps the placeholder's
/// reason, protection, optional selection and repository. At most 128 MiB of
/// archives together.
pub(crate) fn fetch_selected(
    candidates: &mut [Candidate],
    selected: &[usize],
    repositories: Option<(&Repos, &Loaded, &Cache)>,
    downloads: repo_install::Downloads,
    dry: bool,
    policy: Policy,
) -> Result<Vec<String>> {
    let chosen: Vec<(usize, usize, crate::repo_metadata::Target)> = selected
        .iter()
        .filter_map(|&i| candidates[i].offer.clone().map(|(position, entry)| (i, position, entry)))
        .collect();
    let (archives, tls_warnings) = if chosen.is_empty() {
        (Vec::new(), Vec::new())
    } else {
        let Some((repos, loaded, cache)) = repositories else {
            return Err(Error::Invalid("repository candidate without repositories"));
        };
        let wanted: Vec<(usize, &crate::repo_metadata::Target)> =
            chosen.iter().map(|(_, position, entry)| (*position, entry)).collect();
        repo_install::fetch_all(repos, &loaded.entries, cache, &wanted, downloads, !dry)?
    };
    let mut fetched = 0usize;
    let indices: Vec<usize> = chosen.iter().map(|c| c.0).collect();
    for (i, (archive, cached)) in indices.into_iter().zip(archives) {
        fetched = fetched
            .checked_add(archive.bytes.len())
            .ok_or(Error::Invalid("candidate size overflow"))?;
        if fetched > package::MAX_PACKAGE {
            return Err(Error::Invalid("repository archives of one install exceed 128 MiB"));
        }
        installable(&archive.package, policy)?;
        let old = &candidates[i];
        let mut record = Record::from_package(
            &archive.package,
            &database::hex(&package::sha256(&archive.bytes)),
            &database::hex(&archive.key),
        )?;
        record.reason = old.record.reason;
        record.protected = old.record.protected;
        record.with_optional = old.record.with_optional;
        record.repository = old.record.repository.clone();
        let metadata = Package::parse(archive.package.metadata(), record.with_optional)?;
        if record.identity() != old.record.identity() {
            return Err(Error::Invalid("fetched archive identity differs from its entry"));
        }
        candidates[i] = Candidate {
            record,
            metadata,
            raw: Some(archive.bytes),
            offer: None,
            cache: !cached,
        };
    }
    Ok(tls_warnings)
}
/// Validate a planned database whose records and selections are set: identity
/// lengths, the merged tree, the bounds, every alias tree of the new generation
/// (D-090 amendment) and the final schema, all before any store object is
/// staged. Every record must be one of the `selected` candidates.
pub(crate) fn finish(mut db: Database, candidates: &[Candidate], selected: &[usize]) -> Result<Database> {
    for p in &db.packages {
        versions::check_component(&p.name, &p.version)?;
    }
    db.sort();
    db.owners()?;
    db.check_limits()?;
    let metadata = db
        .packages
        .iter()
        .map(|r| {
            selected
                .iter()
                .map(|&i| &candidates[i])
                .find(|c| c.record.identity() == r.identity())
                .map(|c| c.metadata.clone())
                .ok_or(Error::Invalid("planned record without metadata"))
        })
        .collect::<Result<Vec<_>>>()?;
    let graph = resolver::planned_graph(&metadata, &mut db.strict)?;
    aliases::layout(&db, &graph)?;
    // Generation is assigned by publish, so use a valid temporary id only for
    // this pure validation.
    let id = core::mem::replace(&mut db.id, "g-00000000000000000000000000000000".to_string());
    Database::parse(&db.encode()?)?;
    db.id = id;
    Ok(db)
}
/// A not yet fetched repository entry as a candidate: its record is a
/// placeholder with the entry's identity, digest and first publisher key and no
/// files; the resolver uses only its metadata, from the signed entry.
pub(crate) fn placeholder(
    loaded: &Loaded,
    position: usize,
    entry: &crate::repo_metadata::Target,
    optional: bool,
) -> Result<Candidate> {
    let repository = loaded
        .entries
        .get(position)
        .ok_or(Error::Invalid("repository position"))?;
    let key = entry.keys.first().ok_or(Error::Invalid("entry without keys"))?;
    Ok(Candidate {
        record: Record {
            name: entry.name.clone(),
            version: entry.version.clone(),
            archive: database::hex(&entry.sha256),
            key: database::hex(key),
            reason: Reason::Dependency,
            protected: false,
            with_optional: optional,
            files: Vec::new(),
            repository: Some(repository.name.clone()),
        },
        metadata: repo_install::package(entry, optional)?,
        raw: None,
        offer: Some((position, entry.clone())),
        cache: false,
    })
}
/// The version `choose` would pick among the installed versions of the name and
/// the repository `offers`, decided on versions alone (owners' answer 190.b):
/// candidates in `choose`'s order (installed first, then the offers newest first,
/// equal versions by archive digest), the first of each version kept. None when
/// nothing matches (then `choose` reports it).
fn chosen_version(
    spec: &Spec,
    installed: &[Candidate],
    offers: &[repo_install::Offer],
) -> Result<Option<String>> {
    let mut listed = Vec::with_capacity(offers.len());
    for offer in offers {
        let version = crate::version::Version::parse(&offer.target.version)
            .map_err(|_| Error::Invalid("package version"))?;
        listed.push((version, &offer.target.sha256));
    }
    listed.sort_by(|a, b| b.0.cmp(&a.0).then(a.1.cmp(b.1)));
    let mut found: Vec<crate::version::Version> = Vec::new();
    let stored = installed
        .iter()
        .filter(|c| c.record.name == spec.name)
        .map(|c| &c.metadata.version);
    for version in stored.chain(listed.iter().map(|(v, _)| v)) {
        if !found.iter().any(|v| v.as_str() == version.as_str()) {
            found.push(version.clone());
        }
    }
    let pick = match &spec.version {
        Some(v) => versions::select(&found, v),
        None => versions::newest(&found, 0..found.len()),
    };
    Ok(pick.map(|i| found[i].as_str().to_string()))
}
/// Newest version first; equal versions by name and archive digest.
pub(crate) fn sort_candidates(list: &mut [Candidate]) {
    list.sort_by(|a, b| {
        b.metadata
            .version
            .cmp(&a.metadata.version)
            .then(a.record.name.cmp(&b.record.name))
            .then(a.record.archive.cmp(&b.record.archive))
    });
}
/// The newest installed or supplied version matching SPEC (exact, or a partial
/// series by the alias rules; bare NAME: newest, release preferred). An installed
/// archive wins over a supplied archive of the same version.
pub(crate) fn choose(spec: &Spec, installed: &[Candidate], supplied: &mut Vec<Candidate>) -> Result<Candidate> {
    let mut pool: Vec<(bool, usize)> = Vec::new();
    let mut found: Vec<crate::version::Version> = Vec::new();
    for (from_store, list) in [(true, installed), (false, supplied.as_slice())] {
        for (i, c) in list.iter().enumerate() {
            if c.record.name == spec.name
                && !found
                    .iter()
                    .any(|v| v.as_str() == c.metadata.version.as_str())
            {
                pool.push((from_store, i));
                found.push(c.metadata.version.clone());
            }
        }
    }
    let pick = match &spec.version {
        Some(v) => versions::select(&found, v),
        None => versions::newest(&found, 0..found.len()),
    }
    .ok_or_else(|| {
        Error::Missing(format!(
            "{} (no installed version, --with archive or configured repository has a matching version)",
            spec.text()
        ))
    })?;
    Ok(match pool[pick] {
        (true, i) => installed[i].clone(),
        (false, i) => supplied.remove(i),
    })
}
