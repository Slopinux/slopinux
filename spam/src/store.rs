//! Single default profile backed by immutable store objects and atomic generations.
//! Prepared objects/generations are never active until current is renamed. Old and
//! abandoned objects are retained; cleanup/history policy belongs to later items.
use crate::{
    database::{self, Database, File, Reason, Record},
    fs::{self, Error, Fd, Result},
    package::{self, VerifiedPackage},
    resolver::{self, Package},
};
use alloc::{
    format,
    string::{String, ToString},
    vec::Vec,
};
use sloplibc::ffi;
pub type Hook = fn(&str) -> Result<()>;
pub fn no_fault(_step: &str) -> Result<()> {
    Ok(())
}
pub struct Store {
    pub path: String,
    pub db: Database,
    root: Fd,
    objects: Fd,
    generations: Fd,
    _lock: Fd,
}
fn split_parent(path: &str) -> (&str, &str) {
    path.rsplit_once('/').unwrap_or(("", path))
}
fn parent(root: &Fd, path: &str) -> Result<Fd> {
    let mut fd = root.dir(".")?;
    if !path.is_empty() {
        for p in path.split('/') {
            fd = fd.dir(p)?;
        }
    }
    Ok(fd)
}
fn lstat(root: &Fd, path: &str) -> Result<ffi::Stat> {
    let path = fs::cstr(path)?;
    let mut st = core::mem::MaybeUninit::zeroed();
    // SAFETY: st has the C ABI size/alignment, and path is terminated.
    fs::cvt(unsafe { ffi::fstatat(root.0, path.as_ptr(), st.as_mut_ptr(), 0x100) })?;
    // SAFETY: fstatat succeeded and initialised st.
    Ok(unsafe { st.assume_init() })
}
impl Store {
    /// A missing, inactive state returns None for reads and dry runs. A directory
    /// containing an active pointer but missing internals is corruption, not empty.
    pub fn open(path: &str, create: bool) -> Result<Option<Self>> {
        let root = match fs::absolute(path, create) {
            Ok(fd) => fd,
            Err(Error::Io(ffi::ENOENT)) if !create => return Ok(None),
            Err(e) => return Err(e),
        };
        let st = root.stat()?;
        if st.st_uid != fs::uid() || st.st_mode & 0o077 != 0 {
            return Err(Error::Invalid(
                "state root must be private and owned by the caller",
            ));
        }
        let active = match root.readlink("current") {
            Ok(s) => Some(s),
            Err(Error::Io(ffi::ENOENT)) => None,
            Err(e) => return Err(e),
        };
        if !create && active.is_none() {
            return Ok(None);
        }
        let lockname = fs::cstr(".lock")?;
        let flags = ffi::O_RDWR
            | ffi::O_NOFOLLOW
            | ffi::O_CLOEXEC
            | ffi::O_NONBLOCK
            | if create { ffi::O_CREAT } else { 0 };
        // SAFETY: one fixed leaf, no-follow; a mode is supplied for O_CREAT.
        let lock = Fd(fs::cvt(unsafe {
            ffi::openat(root.0, lockname.as_ptr(), flags, 0o600u32)
        })?);
        let st = lock.stat()?;
        if st.st_mode & ffi::S_IFMT != ffi::S_IFREG
            || st.st_nlink != 1
            || st.st_uid != fs::uid()
            || st.st_mode & 0o077 != 0
        {
            return Err(Error::Invalid("unsafe state lock"));
        }
        // SAFETY: lock is an open regular file; LOCK_EX|LOCK_NB never hangs.
        if unsafe { ffi::flock(lock.0, 6) } != 0 {
            return Err(if ffi::errno() == ffi::EAGAIN {
                Error::Busy
            } else {
                Error::Io(ffi::errno())
            });
        }
        let objects = root.private_dir("store", create).map_err(|e| {
            if !create {
                Error::Dirty(format!("missing store: {:?}", e))
            } else {
                e
            }
        })?;
        let generations = root.private_dir("generations", create).map_err(|e| {
            if !create {
                Error::Dirty(format!("missing generations: {:?}", e))
            } else {
                e
            }
        })?;
        let mut store = Self {
            path: format!(
                "/{}",
                path.split('/')
                    .filter(|s| !s.is_empty())
                    .collect::<Vec<_>>()
                    .join("/")
            ),
            db: Database::empty(),
            root,
            objects,
            generations,
            _lock: lock,
        };
        // Re-read current AFTER acquiring the lock: another writer may have
        // published while this process was opening the lock file.
        store.db = store.load()?;
        if create {
            store.recover_pointer()?;
            store.root.sync()?;
        }
        Ok(Some(store))
    }
    fn load(&self) -> Result<Database> {
        let target = match self.root.readlink("current") {
            Ok(s) => s,
            Err(Error::Io(ffi::ENOENT)) => return Ok(Database::empty()),
            Err(e) => return Err(e),
        };
        let id = target
            .strip_prefix("generations/")
            .filter(|s| database::generation(s))
            .ok_or(Error::Invalid("unsafe current generation pointer"))?;
        let st = lstat(&self.root, "current")?;
        if st.st_uid != fs::uid() || st.st_nlink != 1 {
            return Err(Error::Invalid("unsafe generation pointer owner"));
        }
        let dir = self.generations.private_dir(id, false)?;
        let db = Database::parse(&dir.read("database.json", database::MAX_DATABASE, true)?)?;
        if db.id != id {
            return Err(Error::Invalid("generation/database identity mismatch"));
        }
        Ok(db)
    }
    fn recover_pointer(&self) -> Result<()> {
        match self.root.readlink("current.next") {
            Ok(s) => {
                if !s
                    .strip_prefix("generations/")
                    .is_some_and(database::generation)
                {
                    return Err(Error::Invalid("unexpected pending pointer"));
                }
                let st = lstat(&self.root, "current.next")?;
                if st.st_uid != fs::uid() {
                    return Err(Error::Invalid("foreign pending pointer"));
                }
                self.root.unlink("current.next")?;
                self.root.sync()
            }
            Err(Error::Io(ffi::ENOENT)) => Ok(()),
            Err(e) => Err(e),
        }
    }
    pub fn object(&self, digest: &str) -> Result<Fd> {
        database::unhex32(digest)?;
        self.objects.private_dir(digest, false)
    }
    pub fn current_tree(&self) -> Result<Fd> {
        if self.db.id.is_empty() {
            return Err(Error::Missing("no active generation".to_string()));
        }
        self.generations
            .private_dir(&self.db.id, false)?
            .private_dir("tree", false)
    }
    pub fn metadata(&self, record: &Record) -> Result<Package> {
        let object = self.object(&record.archive)?;
        let raw = object.read("package.slpkg", package::MAX_PACKAGE, true)?;
        if database::hex(&package::sha256(&raw)) != record.archive {
            return Err(Error::Dirty(format!("archive checksum: {}", record.name)));
        }
        let verified = package::verify(&raw, &database::unhex32(&record.key)?)?;
        let p = Package::parse(verified.metadata(), record.with_optional)?;
        if p.name != record.name || p.version.to_string() != record.version {
            return Err(Error::Dirty(format!("database identity: {}", record.name)));
        }
        Ok(p)
    }
    pub fn packages(&self, db: &Database) -> Result<Vec<Package>> {
        db.packages.iter().map(|p| self.metadata(p)).collect()
    }
    pub fn graph(&self, db: &Database) -> Result<resolver::Graph> {
        resolver::graph(&self.packages(db)?)
    }
    pub fn audit_record(&self, record: &Record) -> Result<()> {
        let object = self.object(&record.archive)?;
        let raw = object.read("package.slpkg", package::MAX_PACKAGE, true)?;
        if database::hex(&package::sha256(&raw)) != record.archive {
            return Err(Error::Dirty(format!("archive checksum: {}", record.name)));
        }
        let verified = package::verify(&raw, &database::unhex32(&record.key)?)?;
        let expected = Record::from_package(&verified, &record.archive, &record.key)?;
        if expected.name != record.name
            || expected.version != record.version
            || expected.files != record.files
        {
            return Err(Error::Dirty(format!("database manifest: {}", record.name)));
        }
        let root = object.private_dir("root", false)?;
        audit_directory(&root, &record.files)?;
        Ok(())
    }
    pub fn audit(&self) -> Result<()> {
        for p in &self.db.packages {
            self.audit_record(p)?;
        }
        if !self.db.id.is_empty() {
            let root = self.current_tree()?;
            let owners = self.db.owners()?;
            audit_profile(&root, "", &owners, &self.path)?;
        }
        self.graph(&self.db)?;
        Ok(())
    }
    pub fn verify_package(&self, name: &str) -> Result<()> {
        let p = self
            .db
            .packages
            .iter()
            .find(|p| p.name == name)
            .ok_or_else(|| Error::Missing(name.to_string()))?;
        self.audit_record(p)?;
        let root = self.current_tree()?;
        for f in &p.files {
            let (directory, leaf) = split_parent(&f.path);
            let fd = parent(&root, directory)?;
            let st = lstat(&fd, leaf)?;
            if st.st_uid != fs::uid() {
                return Err(Error::Dirty(f.path.clone()));
            }
            if f.kind == "directory" {
                if st.st_mode & ffi::S_IFMT != ffi::S_IFDIR || st.st_mode & 0o7777 != f.mode {
                    return Err(Error::Dirty(f.path.clone()));
                }
            } else {
                let expected = if f.kind == "file" {
                    format!("{}/store/{}/root/{}", self.path, p.archive, f.path)
                } else {
                    f.target.clone()
                };
                if st.st_mode & ffi::S_IFMT != ffi::S_IFLNK || fd.readlink(leaf)? != expected {
                    return Err(Error::Dirty(f.path.clone()));
                }
            }
        }
        Ok(())
    }
    pub fn plan_install(&self, record: Record) -> Result<Database> {
        self.audit()?;
        let mut db = self.db.clone();
        if let Some(old) = db.packages.iter_mut().find(|p| p.name == record.name) {
            let protected = old.protected;
            *old = record;
            old.protected = protected;
        } else {
            if db.packages.len() == database::MAX_PACKAGES {
                return Err(Error::Invalid("package limit"));
            }
            db.packages.push(record);
            db.packages.sort_by(|a, b| a.name.cmp(&b.name));
        }
        db.owners()?;
        if db.packages.iter().map(|p| p.files.len()).sum::<usize>() > database::MAX_FILES {
            return Err(Error::Invalid("installed file limit"));
        }
        Ok(db)
    }
    pub fn plan_remove(&self, name: &str) -> Result<Database> {
        self.audit()?;
        let mut db = self.db.clone();
        let at = db
            .packages
            .iter()
            .position(|p| p.name == name)
            .ok_or_else(|| Error::Missing(name.to_string()))?;
        db.packages.remove(at);
        self.graph(&db)?;
        Ok(db)
    }
    pub fn plan_autoremove(&self) -> Result<Database> {
        self.audit()?;
        let graph = self.graph(&self.db)?;
        let roots: Vec<_> = self
            .db
            .packages
            .iter()
            .enumerate()
            .filter(|(_, p)| p.reason == Reason::Explicit || p.protected)
            .map(|(i, _)| i)
            .collect();
        let live = graph.reachable(&roots);
        let mut db = self.db.clone();
        db.packages = db
            .packages
            .into_iter()
            .enumerate()
            .filter(|(i, _)| live[*i])
            .map(|(_, p)| p)
            .collect();
        self.graph(&db)?;
        Ok(db)
    }
    pub fn plan_reason(
        &self,
        name: &str,
        reason: Option<Reason>,
        protected: Option<bool>,
    ) -> Result<Database> {
        self.audit()?;
        let mut db = self.db.clone();
        let p = db
            .packages
            .iter_mut()
            .find(|p| p.name == name)
            .ok_or_else(|| Error::Missing(name.to_string()))?;
        if let Some(reason) = reason {
            p.reason = reason;
        }
        if let Some(protected) = protected {
            p.protected = protected;
        }
        Ok(db)
    }
    /// Prepare a store object privately; a kill leaves an unused staging object,
    /// never a partially valid object at its content-addressed final name.
    pub fn stage(
        &self,
        raw: &[u8],
        p: &VerifiedPackage,
        record: &Record,
        hook: Hook,
    ) -> Result<()> {
        hook("locked")?;
        match self.object(&record.archive) {
            Ok(_) => {
                self.audit_record(record)?;
                return Ok(());
            }
            Err(Error::Io(ffi::ENOENT)) => {}
            Err(e) => return Err(e),
        }
        let name = fs::random_name("stage-")?;
        let dir = self.objects.mkdir(&name)?;
        hook("store-created")?;
        p.extract_at(dir.0, "root")
            .map_err(|e| Error::Dirty(format!("extraction: {:?}", e)))?;
        hook("store-extracted")?;
        dir.write_new("package.slpkg", raw)?;
        hook("archive-written")?;
        dir.sync()?;
        self.objects.rename(&name, &self.objects, &record.archive)?;
        self.objects.sync()?;
        hook("store-published")?;
        Ok(())
    }
    pub fn publish(&mut self, mut db: Database, hook: Hook) -> Result<()> {
        db.owners()?;
        db.id = fs::random_name("g-")?;
        let encoded = db.encode()?;
        Database::parse(&encoded)?;
        for p in &db.packages {
            self.audit_record(p)?;
        }
        self.graph(&db)?;
        let generation = self.generations.mkdir(&db.id)?;
        hook("generation-created")?;
        generation.write_new("database.json", &encoded)?;
        hook("database-written")?;
        let tree = generation.mkdir("tree")?;
        build_tree(&tree, &db, &self.path)?;
        hook("tree-written")?;
        tree.sync()?;
        generation.sync()?;
        self.generations.sync()?;
        hook("generation-synced")?;
        self.recover_pointer()?;
        self.root
            .link("current.next", &format!("generations/{}", db.id))?;
        hook("pointer-created")?;
        self.root.sync()?;
        hook("pointer-prepared")?;
        hook("before-commit")?;
        self.root.rename("current.next", &self.root, "current")?;
        // From here the operation may already be visible. Never report it as an
        // ordinary pre-commit failure or attempt to discard its new generation.
        if let Err(e) = hook("committed") {
            return Err(commit_error(e));
        }
        if let Err(e) = self.root.sync() {
            return Err(commit_error(e));
        }
        self.db = db;
        if let Err(e) = hook("commit-synced") {
            return Err(commit_error(e));
        }
        Ok(())
    }
}
fn commit_error(e: Error) -> Error {
    match e {
        Error::Io(n) => Error::CommitUncertain(n),
        _ => Error::CommitUncertain(ffi::EIO),
    }
}
fn build_tree(root: &Fd, db: &Database, state: &str) -> Result<()> {
    let owners = db.owners()?;
    for (path, (p, f)) in &owners {
        let (dir, leaf) = split_parent(path);
        let fd = parent(root, dir)?;
        if f.kind == "directory" {
            fd.mkdir(leaf)?;
        } else if f.kind == "file" {
            fd.link(
                leaf,
                &format!("{}/store/{}/root/{}", state, p.archive, path),
            )?;
        } else {
            fd.link(leaf, &f.target)?;
        }
    }
    for (path, (_, f)) in owners.iter().rev() {
        if f.kind == "directory" {
            let fd = parent(root, path)?;
            fd.mode(f.mode)?;
            fd.sync()?;
        }
    }
    root.sync()
}
fn expected_file(root: &Fd, leaf: &str, file: &File) -> Result<()> {
    let st = lstat(root, leaf)?;
    if st.st_uid != fs::uid() || st.st_mode & 0o7777 != file.mode {
        return Err(Error::Dirty(file.path.clone()));
    }
    match file.kind.as_str() {
        "file" => {
            if st.st_mode & ffi::S_IFMT != ffi::S_IFREG
                || st.st_nlink != 1
                || st.st_size < 0
                || st.st_size as u64 != file.size as u64
            {
                return Err(Error::Dirty(file.path.clone()));
            }
            let bytes = root.read(leaf, file.size, false)?;
            if database::hex(&package::sha256(&bytes)) != file.hash {
                return Err(Error::Dirty(file.path.clone()));
            }
        }
        "directory" => {
            if st.st_mode & ffi::S_IFMT != ffi::S_IFDIR {
                return Err(Error::Dirty(file.path.clone()));
            }
        }
        "symlink" => {
            if st.st_mode & ffi::S_IFMT != ffi::S_IFLNK || root.readlink(leaf)? != file.target {
                return Err(Error::Dirty(file.path.clone()));
            }
        }
        _ => return Err(Error::Invalid("unknown stored entry")),
    }
    Ok(())
}
fn audit_directory(root: &Fd, files: &[File]) -> Result<()> {
    let map = files.iter().map(|f| (f.path.as_str(), f)).collect();
    audit_payload(root, "", &map)
}
fn audit_payload(
    root: &Fd,
    prefix: &str,
    files: &alloc::collections::BTreeMap<&str, &File>,
) -> Result<()> {
    let expected: Vec<&str> = files
        .keys()
        .filter_map(|p| {
            let (dir, leaf) = split_parent(p);
            if dir == prefix {
                Some(leaf)
            } else {
                None
            }
        })
        .collect();
    let actual = root.children()?;
    if actual.iter().map(String::as_str).collect::<Vec<_>>() != expected {
        return Err(Error::Dirty(format!(
            "missing or unmanaged files in store/{}",
            prefix
        )));
    }
    for name in actual {
        let path = if prefix.is_empty() {
            name.clone()
        } else {
            format!("{}/{}", prefix, name)
        };
        let file = files[path.as_str()];
        expected_file(root, &name, file)?;
        if file.kind == "directory" {
            audit_payload(&root.dir(&name)?, &path, files)?;
        }
    }
    Ok(())
}
fn audit_profile(
    root: &Fd,
    prefix: &str,
    files: &alloc::collections::BTreeMap<&str, (&Record, &File)>,
    state: &str,
) -> Result<()> {
    let expected: Vec<&str> = files
        .keys()
        .filter_map(|p| {
            let (dir, leaf) = split_parent(p);
            if dir == prefix {
                Some(leaf)
            } else {
                None
            }
        })
        .collect();
    let actual = root.children()?;
    if actual.iter().map(String::as_str).collect::<Vec<_>>() != expected {
        return Err(Error::Dirty(format!(
            "missing or unmanaged active paths in {}",
            prefix
        )));
    }
    for name in actual {
        let path = if prefix.is_empty() {
            name.clone()
        } else {
            format!("{}/{}", prefix, name)
        };
        let (package, file) = files[path.as_str()];
        let st = lstat(root, &name)?;
        if st.st_uid != fs::uid() {
            return Err(Error::Dirty(path));
        }
        if file.kind == "directory" {
            if st.st_mode & ffi::S_IFMT != ffi::S_IFDIR || st.st_mode & 0o7777 != file.mode {
                return Err(Error::Dirty(path));
            }
            audit_profile(&root.dir(&name)?, &path, files, state)?;
        } else {
            let target = if file.kind == "file" {
                format!("{}/store/{}/root/{}", state, package.archive, path)
            } else {
                file.target.clone()
            };
            if st.st_mode & ffi::S_IFMT != ffi::S_IFLNK || root.readlink(&name)? != target {
                return Err(Error::Dirty(path));
            }
        }
    }
    Ok(())
}
