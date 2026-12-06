//! One profile of a scope, backed by the scope's shared store objects and the
//! profile's own atomic generations (Stage 8 #8, D-093: `STATE/store/` is shared,
//! `STATE/profiles/NAME/{current,generations}` belong to one profile). Prepared
//! objects/generations are never active until current is renamed. Old and
//! abandoned objects are retained; cleanup/history policy belongs to later items.
use crate::{
    aliases,
    database::{self, Database, File, Record},
    fs::{self, Error, Fd, Policy, Result},
    links,
    package::{self, VerifiedPackage},
    resolver::{self, Package},
    scope::{self, Target},
    versions,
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
    /// The normalised state path (store links are built from it).
    pub path: String,
    pub target: Target,
    pub db: Database,
    root: Fd,
    objects: Fd,
    /// `STATE/profiles/NAME`: the profile's `current`, `generations/` and,
    /// for the integrated default profile, the link record.
    home: Fd,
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
use fs::lstat;
/// How a command opens the state directory.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Access {
    /// Queries and dry runs: nothing is created or recovered.
    Read,
    /// Mutations of already installed records: a missing or inactive profile is
    /// None and nothing is created, but an existing one is locked and a stale
    /// pending pointer is recovered before planning.
    Write,
    /// Installing archives: the state directory (and the default profile) is
    /// created when missing. A named profile must already exist.
    Create,
}
/// The state path as stored and linked: absolute, single slashes, no trailing one.
pub fn normal(path: &str) -> String {
    scope::normal(path)
}
/// Entries of the state root that only the layout before profiles had (D-093).
const OLD_LAYOUT: [&str; 3] = ["current", "current.next", "generations"];
/// Open the state root and refuse the layout of development builds before #8.
/// A missing root is None unless `create`.
pub fn open_root(path: &str, policy: Policy, create: bool, public: bool) -> Result<Option<Fd>> {
    let root = match fs::absolute_with(path, create, policy, public) {
        Ok(fd) => fd,
        Err(Error::Io(ffi::ENOENT)) if !create => return Ok(None),
        Err(e) => return Err(e),
    };
    let st = root.stat()?;
    if st.st_uid != fs::uid() || !policy.dir_ok(st.st_mode) {
        return Err(Error::Invalid(match policy {
            Policy::Private => "state root must be private and owned by the caller",
            Policy::Shared => "system state root must be owned by root with mode 0755",
        }));
    }
    for old in OLD_LAYOUT {
        match lstat(&root, old) {
            Ok(_) => return Err(Error::OldLayout(format!("{}/{}", normal(path), old))),
            Err(Error::Io(ffi::ENOENT)) => {}
            Err(e) => return Err(e),
        }
    }
    Ok(Some(root))
}
/// Take the scope-wide state lock (one lock for every profile and the shared
/// store). Nonblocking: a held lock is `Busy`, never a wait.
pub fn lock(root: &Fd, create: bool) -> Result<Fd> {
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
    Ok(lock)
}
/// Whether a profile directory exists and whether it has an active generation.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Presence {
    Absent,
    Inactive,
    Active,
}
pub fn presence(root: &Fd, profile: &str) -> Result<Presence> {
    let dir = match root.dir("profiles").and_then(|d| d.dir(profile)) {
        Ok(fd) => fd,
        Err(Error::Io(ffi::ENOENT)) => return Ok(Presence::Absent),
        Err(e) => return Err(e),
    };
    match dir.readlink("current") {
        Ok(_) => Ok(Presence::Active),
        Err(Error::Io(ffi::ENOENT)) => Ok(Presence::Inactive),
        Err(e) => Err(e),
    }
}
pub fn no_profile(name: &str) -> Error {
    Error::Missing(format!(
        "profile {} (create it with spam profile create {})",
        name, name
    ))
}
/// Read a profile's active database (empty when it has no `current`).
pub fn load(home: &Fd, generations: &Fd, policy: Policy) -> Result<Database> {
    let target = match home.readlink("current") {
        Ok(s) => s,
        Err(Error::Io(ffi::ENOENT)) => return Ok(Database::empty()),
        Err(e) => return Err(e),
    };
    let id = target
        .strip_prefix("generations/")
        .filter(|s| database::generation(s))
        .ok_or(Error::Invalid("unsafe current generation pointer"))?;
    let st = lstat(home, "current")?;
    if st.st_uid != fs::uid() || st.st_nlink != 1 {
        return Err(Error::Invalid("unsafe generation pointer owner"));
    }
    let dir = generations.managed_dir(id, false, policy)?;
    let db = Database::parse(&dir.read("database.json", database::MAX_DATABASE, true)?)?;
    if db.id != id {
        return Err(Error::Invalid("generation/database identity mismatch"));
    }
    Ok(db)
}
impl Store {
    /// A missing or inactive default profile returns None unless `access` is
    /// Create. A named profile must exist (`spam profile create`); an existing
    /// one without a generation is None. A profile containing an active
    /// pointer but missing internals is corruption, not empty.
    pub fn open(target: &Target, access: Access) -> Result<Option<Self>> {
        let create = access == Access::Create;
        let write = access != Access::Read;
        let policy = target.policy();
        let named = target.profile != scope::DEFAULT;
        // A named profile is checked before anything can be created.
        let Some(root) = open_root(&target.state, policy, create && !named, target.public)? else {
            return if named {
                Err(no_profile(&target.profile))
            } else {
                Ok(None)
            };
        };
        match presence(&root, &target.profile)? {
            Presence::Absent if named => return Err(no_profile(&target.profile)),
            Presence::Active => {}
            _ if !create => return Ok(None),
            _ => {}
        }
        let lock = lock(&root, write)?;
        let missing = |what: &'static str| {
            move |e: Error| {
                if create {
                    e
                } else {
                    Error::Dirty(format!("missing {}: {:?}", what, e))
                }
            }
        };
        let profiles = root
            .managed_dir("profiles", create, policy)
            .map_err(missing("profiles"))?;
        let home = match profiles.managed_dir(&target.profile, create && !named, policy) {
            Err(Error::Io(ffi::ENOENT)) => return Err(no_profile(&target.profile)),
            other => other?,
        };
        let objects = root
            .managed_dir("store", create, policy)
            .map_err(missing("store"))?;
        let generations = home
            .managed_dir("generations", create, policy)
            .map_err(missing("generations"))?;
        // Re-read current AFTER acquiring the lock: another writer may have
        // published while this process was opening the lock file.
        let db = load(&home, &generations, policy)?;
        let store = Self {
            path: normal(&target.state),
            target: target.clone(),
            db,
            root,
            objects,
            home,
            generations,
            _lock: lock,
        };
        if write {
            store.recover_pointer()?;
            store.home.sync()?;
            store.root.sync()?;
        }
        Ok(Some(store))
    }
    fn policy(&self) -> Policy {
        self.target.policy()
    }
    /// A new descriptor for the state root (profile create/remove).
    pub fn root_dir(&self) -> Result<Fd> {
        self.root.dir(".")
    }
    fn recover_pointer(&self) -> Result<()> {
        match self.home.readlink("current.next") {
            Ok(s) => {
                if !s
                    .strip_prefix("generations/")
                    .is_some_and(database::generation)
                {
                    return Err(Error::Invalid("unexpected pending pointer"));
                }
                let st = lstat(&self.home, "current.next")?;
                if st.st_uid != fs::uid() {
                    return Err(Error::Invalid("foreign pending pointer"));
                }
                self.home.unlink("current.next")?;
                self.home.sync()
            }
            Err(Error::Io(ffi::ENOENT)) => Ok(()),
            Err(e) => Err(e),
        }
    }
    pub fn object(&self, digest: &str) -> Result<Fd> {
        database::unhex32(digest)?;
        self.objects.managed_dir(digest, false, self.policy())
    }
    pub fn current_tree(&self) -> Result<Fd> {
        self.current_dir("tree")
    }
    pub fn current_aliases(&self) -> Result<Fd> {
        self.current_dir("aliases")
    }
    fn current_dir(&self, leaf: &str) -> Result<Fd> {
        if self.db.id.is_empty() {
            return Err(Error::Missing("no active generation".to_string()));
        }
        self.generations
            .managed_dir(&self.db.id, false, self.policy())?
            .managed_dir(leaf, false, self.policy())
    }
    pub fn metadata(&self, record: &Record) -> Result<Package> {
        let object = self.object(&record.archive)?;
        let raw = object.read("package.slpkg", package::MAX_PACKAGE, true)?;
        if database::hex(&package::sha256(&raw)) != record.archive {
            return Err(Error::Dirty(format!("archive checksum: {}", record.identity())));
        }
        let verified = package::verify(&raw, &database::unhex32(&record.key)?)?;
        let p = Package::parse(verified.metadata(), record.with_optional)?;
        if p.name != record.name || p.version.to_string() != record.version {
            return Err(Error::Dirty(format!("database identity: {}", record.identity())));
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
            return Err(Error::Dirty(format!("archive checksum: {}", record.identity())));
        }
        let verified = package::verify(&raw, &database::unhex32(&record.key)?)?;
        let expected = Record::from_package(&verified, &record.archive, &record.key)?;
        if expected.name != record.name
            || expected.version != record.version
            || expected.files != record.files
        {
            return Err(Error::Dirty(format!("database manifest: {}", record.identity())));
        }
        let root = object.managed_dir("root", false, self.policy())?;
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
            aliases::audit(&self.current_aliases()?, &self.db, &self.path, self.policy())?;
        }
        self.graph(&self.db)?;
        Ok(())
    }
    /// Check one record's archive, store object, alias entries and, for a default
    /// version, its paths in the active tree.
    pub fn verify_package(&self, index: usize) -> Result<()> {
        let p = self
            .db
            .packages
            .get(index)
            .ok_or(Error::Invalid("record index"))?;
        self.audit_record(p)?;
        let dir = self.current_aliases()?;
        let exact = p.identity();
        for (alias, link) in versions::table(&self.db)? {
            let points_here = match &link {
                versions::Link::Store(archive) => alias == exact && *archive == p.archive,
                versions::Link::Entry(entry) => *entry == exact,
            };
            if points_here {
                aliases::check_entry(&dir, &alias, &aliases::target(&link, &self.path))?;
            }
        }
        if !self.db.is_default(p) {
            return Ok(());
        }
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
        let dir = self.objects.mkdir_mode(&name, self.policy().dir_mode())?;
        hook("store-created")?;
        p.extract_at(dir.0, "root")
            .map_err(|e| Error::Dirty(format!("extraction: {:?}", e)))?;
        // Extraction leaves the package root 0700; a system store object must
        // be searchable by every user (its entries keep their package modes).
        dir.dir("root")?.mode(self.policy().dir_mode())?;
        hook("store-extracted")?;
        dir.write_new_mode("package.slpkg", raw, self.policy().file_mode())?;
        hook("archive-written")?;
        dir.sync()?;
        self.objects.rename(&name, &self.objects, &record.archive)?;
        self.objects.sync()?;
        hook("store-published")?;
        Ok(())
    }
    pub fn publish(&mut self, mut db: Database, hook: Hook) -> Result<()> {
        db.owners()?;
        db.check_limits()?;
        db.id = fs::random_name("g-")?;
        let encoded = db.encode()?;
        Database::parse(&encoded)?;
        for p in &db.packages {
            self.audit_record(p)?;
        }
        self.graph(&db)?;
        // Refuse a foreign ~/.local/bin entry before anything is written.
        let links = self.link_plan(&db)?;
        let policy = self.policy();
        let generation = self.generations.mkdir_mode(&db.id, policy.dir_mode())?;
        hook("generation-created")?;
        generation.write_new_mode("database.json", &encoded, policy.file_mode())?;
        hook("database-written")?;
        let tree = generation.mkdir_mode("tree", policy.dir_mode())?;
        build_tree(&tree, &db, &self.path)?;
        hook("tree-written")?;
        tree.sync()?;
        let aliases = generation.mkdir_mode("aliases", policy.dir_mode())?;
        aliases::build(&aliases, &db, &self.path)?;
        hook("aliases-written")?;
        generation.sync()?;
        self.generations.sync()?;
        hook("generation-synced")?;
        if let Some(sync) = &links {
            // Write-ahead: every name that may be linked is recorded first.
            sync.record_intent(self)?;
            hook("links-intent")?;
        }
        self.recover_pointer()?;
        self.home
            .link("current.next", &format!("generations/{}", db.id))?;
        hook("pointer-created")?;
        self.home.sync()?;
        hook("pointer-prepared")?;
        hook("before-commit")?;
        self.home.rename("current.next", &self.home, "current")?;
        // From here the operation may already be visible. Never report it as an
        // ordinary pre-commit failure or attempt to discard its new generation.
        if let Err(e) = hook("committed") {
            return Err(commit_error(e));
        }
        if let Err(e) = self.home.sync() {
            return Err(commit_error(e));
        }
        self.db = db;
        if let Err(e) = hook("commit-synced") {
            return Err(commit_error(e));
        }
        // The links are a second, non-atomic step after the commit point. A
        // failure leaves the new generation active and is repaired by `check`
        // or the next mutation (see links.rs).
        if let Some(sync) = links {
            sync.apply(self, hook).map_err(links_error)?;
        }
        Ok(())
    }
    /// The ~/.local/bin changes that bring the links to `db` (None without
    /// integration). A foreign or tampered entry refuses the operation.
    pub fn link_plan(&self, db: &Database) -> Result<Option<LinkSync>> {
        let Some(directory) = self.target.bin.clone() else {
            return Ok(None);
        };
        let recorded = links::read_record(&self.home, &directory)?;
        LinkSync::plan(&directory, &self.path, recorded, db).map(Some)
    }
    /// `check`: bring ~/.local/bin to the active generation after an
    /// interrupted operation. Returns the repaired changes ("add NAME",
    /// "remove NAME"); a foreign or tampered entry is an error.
    pub fn repair_links(&self) -> Result<Vec<String>> {
        let Some(sync) = self.link_plan(&self.db)? else {
            return Ok(Vec::new());
        };
        let mut done: Vec<String> = sync.plan.remove.iter().map(|n| format!("remove {}", n)).collect();
        done.extend(sync.plan.add.iter().map(|n| format!("add {}", n)));
        if sync.plan.changes() || sync.recorded != sync.desired {
            sync.record_intent(self)?;
            sync.apply(self, no_fault)?;
        }
        Ok(done)
    }
}
/// A planned ~/.local/bin update for one database.
pub struct LinkSync {
    pub directory: String,
    pub plan: links::Plan,
    state: String,
    recorded: alloc::collections::BTreeSet<String>,
    desired: alloc::collections::BTreeSet<String>,
}
impl LinkSync {
    /// Observe the directory and decide. Without state (a dry run on a missing
    /// profile) pass an empty record.
    pub fn plan(
        directory: &str,
        state: &str,
        recorded: alloc::collections::BTreeSet<String>,
        db: &Database,
    ) -> Result<Self> {
        let desired = links::desired(db)?;
        let mut observed = alloc::collections::BTreeMap::new();
        if let Some(dir) = links::open_dir(directory, false)? {
            for name in recorded.union(&desired) {
                observed.insert(name.clone(), links::observe(&dir, name, state)?);
            }
        }
        let plan = links::decide(&recorded, &desired, &observed)
            .map_err(|r| links::refusal(directory, r))?;
        Ok(Self {
            directory: directory.to_string(),
            plan,
            state: state.to_string(),
            recorded,
            desired,
        })
    }
    fn record_intent(&self, store: &Store) -> Result<()> {
        let intent: alloc::collections::BTreeSet<String> =
            self.recorded.union(&self.desired).cloned().collect();
        if intent != self.recorded {
            links::write_record(&store.home, &self.directory, &intent, store.policy())?;
        }
        Ok(())
    }
    fn apply(&self, store: &Store, hook: Hook) -> Result<()> {
        let dir = links::open_dir(&self.directory, !self.plan.add.is_empty())?;
        if let Some(dir) = &dir {
            links::remove(dir, &self.plan.remove, &self.state)?;
        }
        hook("links-removed")?;
        if let Some(dir) = &dir {
            links::add(dir, &self.plan.add, &self.state)?;
        }
        hook("links-added")?;
        links::write_record(&store.home, &self.directory, &self.desired, store.policy())?;
        hook("links-recorded")
    }
    /// The plan entries for the transaction output.
    pub fn changes(&self) -> Vec<crate::json::Json> {
        let entry = |action: &str, name: &String| {
            database::object(&[
                ("action", crate::json::Json::String(action.to_string())),
                ("name", crate::json::Json::String(name.clone())),
                (
                    "path",
                    crate::json::Json::String(format!("{}/{}", normal(&self.directory), name)),
                ),
            ])
        };
        let mut out: Vec<_> = self.plan.remove.iter().map(|n| entry("unlink", n)).collect();
        out.extend(self.plan.add.iter().map(|n| entry("link", n)));
        out
    }
}
fn links_error(e: Error) -> Error {
    match e {
        Error::Io(n) => Error::LinksIncomplete(n),
        _ => Error::LinksIncomplete(ffi::EIO),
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
