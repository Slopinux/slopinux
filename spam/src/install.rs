//! Plan a whole local dependency transaction before staging any store objects.
//! Installing never replaces another installed version (Stage 8 #7, D-090): it
//! adds a version, and only a different archive of the same name@version replaces
//! that one record.
use crate::{
    aliases,
    database::{self, Database, Reason, Record},
    fs::{self, Error, Policy, Result},
    package,
    resolver::{self, Package},
    scope::Target,
    store::{Access, Hook, Store},
    versions::{self, Spec},
};
use alloc::{
    format,
    string::{String, ToString},
    vec::Vec,
};
/// What `install` was asked for: a local archive, or NAME[@SPEC] chosen from the
/// installed versions and `--with` archives (repositories arrive with #9).
pub enum Request {
    File(String),
    Package(Spec),
}
#[derive(Clone)]
struct Candidate {
    record: Record,
    metadata: Package,
    raw: Option<Vec<u8>>,
}
pub struct Prepared {
    /// The opened profile; None when it is missing or has no generation yet.
    /// Nothing is created while planning: a refusal (including a foreign
    /// ~/.local/bin entry) changes nothing, also on a first install (D-093).
    pub store: Option<Store>,
    target: Target,
    pub db: Database,
    candidates: Vec<Candidate>,
    selected: Vec<usize>,
}
fn installable(p: &package::VerifiedPackage, policy: Policy) -> Result<()> {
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
    ) -> Result<Self> {
        // Verify all supplied candidates, including unused ones. No untrusted
        // archive can expand the trusted key set or silently be ignored as valid.
        let files: Vec<&str> = match request {
            Request::File(path) => core::iter::once(path.as_str())
                .chain(paths.iter().map(String::as_str))
                .collect(),
            Request::Package(_) => paths.iter().map(String::as_str).collect(),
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
            installable(&verified, target.policy())?;
            let mut record = Record::from_package(
                &verified,
                &database::hex(&package::sha256(&raw)),
                &database::hex(key),
            )?;
            record.with_optional = optional;
            let metadata = Package::parse(verified.metadata(), optional)?;
            supplied.push(Candidate {
                record,
                metadata,
                raw: Some(raw),
            });
        }
        let file = match request {
            Request::File(_) => Some(supplied.remove(0)),
            Request::Package(_) => None,
        };
        supplied.sort_by(|a, b| {
            b.metadata
                .version
                .cmp(&a.metadata.version)
                .then(a.record.name.cmp(&b.record.name))
                .then(a.record.archive.cmp(&b.record.archive))
        });
        // Planning never creates anything: a missing or inactive profile is
        // planned as empty and created only by commit, after every check that
        // can refuse the install has passed.
        let access = if dry { Access::Read } else { Access::Write };
        let store = Store::open(target, access)?;
        let mut installed = Vec::new();
        if let Some(s) = &store {
            s.audit()?;
            for record in &s.db.packages {
                installed.push(Candidate {
                    record: record.clone(),
                    metadata: s.metadata(record)?,
                    raw: None,
                });
            }
        }
        let mut root = match (file, request) {
            (Some(c), _) => c,
            (None, Request::Package(spec)) => choose(spec, &installed, &mut supplied)?,
            (None, Request::File(_)) => return Err(Error::Invalid("missing archive")),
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
        let selected = resolver::solve(&metadata, root_index, &keep)?;
        let mut db = store
            .as_ref()
            .map(|s| s.db.clone())
            .unwrap_or_else(Database::empty);
        let old = db.selections.clone();
        db.packages = selected
            .iter()
            .map(|&i| candidates[i].record.clone())
            .collect();
        for p in &db.packages {
            versions::check_component(&p.name, &p.version)?;
        }
        db.selections = versions::reselect(&old, &db.packages, Some((&root_name, &root_version)))?;
        db.sort();
        db.owners()?;
        db.check_limits()?;
        // Every alias tree of the new generation (D-090 amendment) is validated
        // here, before any store object is staged.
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
        aliases::layout(&db, &resolver::graph(&metadata)?)?;
        // Check the final schema/size before any staging. Generation is assigned
        // by publish, so use a valid temporary id only for this pure validation.
        let id = core::mem::replace(&mut db.id, "g-00000000000000000000000000000000".to_string());
        Database::parse(&db.encode()?)?;
        db.id = id;
        Ok(Self {
            store,
            target: target.clone(),
            db,
            candidates,
            selected,
        })
    }
    pub fn changed(&self) -> bool {
        self.store.as_ref().is_none_or(|s| {
            s.db.packages != self.db.packages || s.db.selections != self.db.selections
        })
    }
    pub fn commit(&mut self, hook: Hook) -> Result<()> {
        if self.store.is_none() {
            // Planned against a missing or inactive profile: create it now and
            // take the lock. If another process installed in between, the plan
            // is stale; nothing of this install was written, so try again.
            let s = Store::open(&self.target, Access::Create)?
                .ok_or(Error::Invalid("missing writable store"))?;
            if !s.db.packages.is_empty() || !s.db.selections.is_empty() {
                return Err(Error::Busy);
            }
            self.store = Some(s);
        }
        let s = self
            .store
            .as_mut()
            .ok_or(Error::Invalid("missing writable store"))?;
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
/// The newest installed or supplied version matching SPEC (exact, or a partial
/// series by the alias rules; bare NAME: newest, release preferred). An installed
/// archive wins over a supplied archive of the same version.
fn choose(spec: &Spec, installed: &[Candidate], supplied: &mut Vec<Candidate>) -> Result<Candidate> {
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
            "{} (no installed version or --with archive matches; repositories are not available yet)",
            spec.text()
        ))
    })?;
    Ok(match pool[pick] {
        (true, i) => installed[i].clone(),
        (false, i) => supplied.remove(i),
    })
}
