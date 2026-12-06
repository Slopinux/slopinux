//! Plan a whole local dependency transaction before staging any store objects.
use crate::{
    database::{self, Database, Reason, Record},
    fs::{self, Error, Result},
    package,
    resolver::{self, Package},
    store::{Hook, Store},
};
use alloc::{
    string::{String, ToString},
    vec::Vec,
};
struct Candidate {
    record: Record,
    metadata: Package,
    raw: Option<Vec<u8>>,
}
pub struct Prepared {
    pub store: Option<Store>,
    pub db: Database,
    candidates: Vec<Candidate>,
    selected: Vec<usize>,
}
fn installable(p: &package::VerifiedPackage) -> Result<()> {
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
        match &e.content {
            package::Content::File(_) if e.mode & 0o400 == 0 => {
                return Err(Error::Invalid(
                    "user-profile files must be owner-readable for verification",
                ))
            }
            package::Content::Directory if e.mode & 0o500 != 0o500 => {
                return Err(Error::Invalid(
                    "user-profile directories must be owner-readable and searchable",
                ))
            }
            _ => {}
        }
    }
    Ok(())
}
impl Prepared {
    pub fn prepare(
        state: &str,
        path: &str,
        paths: &[String],
        key: &[u8; 32],
        optional: bool,
        dry: bool,
    ) -> Result<Self> {
        // Verify all supplied candidates, including unused ones. No untrusted
        // archive can expand the trusted key set or silently be ignored as valid.
        let mut candidates = Vec::new();
        let mut bytes = 0usize;
        for path in core::iter::once(path).chain(paths.iter().map(String::as_str)) {
            let raw = fs::read_external(path, package::MAX_PACKAGE, false)?;
            bytes = bytes
                .checked_add(raw.len())
                .ok_or(Error::Invalid("candidate size overflow"))?;
            if bytes > package::MAX_PACKAGE {
                return Err(Error::Invalid("local candidate archives exceed 128 MiB"));
            }
            let verified = package::verify(&raw, key)?;
            installable(&verified)?;
            let mut record = Record::from_package(
                &verified,
                &database::hex(&package::sha256(&raw)),
                &database::hex(key),
            )?;
            record.with_optional = optional;
            let metadata = Package::parse(verified.metadata(), optional)?;
            candidates.push(Candidate {
                record,
                metadata,
                raw: Some(raw),
            });
        }
        let mut root = candidates.remove(0);
        let store = Store::open(state, !dry)?;
        let mut installed = Vec::new();
        let mut keep = Vec::new();
        if let Some(s) = &store {
            s.audit()?;
            for record in &s.db.packages {
                keep.push(record.name.clone());
                installed.push(Candidate {
                    record: record.clone(),
                    metadata: s.metadata(record)?,
                    raw: None,
                });
            }
        }
        for c in candidates.iter_mut().chain(core::iter::once(&mut root)) {
            if let Some(old) = installed.iter().find(|i| i.record.name == c.record.name) {
                c.record.reason = old.record.reason;
                c.record.protected = old.record.protected;
                c.record.with_optional |= old.record.with_optional;
                c.metadata.with_optional = c.record.with_optional;
            } else {
                c.record.reason = Reason::Dependency;
            }
        }
        root.record.reason = Reason::Explicit;
        candidates.sort_by(|a, b| {
            b.metadata
                .version
                .cmp(&a.metadata.version)
                .then(a.record.name.cmp(&b.record.name))
                .then(a.record.archive.cmp(&b.record.archive))
        });
        installed.extend(candidates);
        let root_index = installed.len();
        installed.push(root);
        let metadata: Vec<_> = installed.iter().map(|c| c.metadata.clone()).collect();
        let selected = resolver::solve(&metadata, root_index, &keep)?;
        let mut db = store
            .as_ref()
            .map(|s| s.db.clone())
            .unwrap_or_else(Database::empty);
        db.packages = selected
            .iter()
            .map(|&i| installed[i].record.clone())
            .collect();
        db.packages.sort_by(|a, b| a.name.cmp(&b.name));
        db.owners()?;
        if db.packages.iter().map(|p| p.files.len()).sum::<usize>() > database::MAX_FILES {
            return Err(Error::Invalid("installed file limit"));
        }
        // Check the final schema/size before any staging. Generation is assigned
        // by publish, so use a valid temporary id only for this pure validation.
        let id = core::mem::replace(&mut db.id, "g-00000000000000000000000000000000".to_string());
        Database::parse(&db.encode()?)?;
        db.id = id;
        Ok(Self {
            store,
            db,
            candidates: installed,
            selected,
        })
    }
    pub fn changed(&self) -> bool {
        self.store
            .as_ref()
            .is_none_or(|s| s.db.packages != self.db.packages)
    }
    pub fn commit(&mut self, hook: Hook) -> Result<()> {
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
