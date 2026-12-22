//! One profile of a scope, backed by the scope's shared store objects and the
//! profile's own atomic generations (Stage 8 #8, D-093: `STATE/store/` is shared,
//! `STATE/profiles/NAME/{current,generations}` belong to one profile). Prepared
//! objects/generations are never active until current is renamed. Each new
//! generation records the one it replaced in `previous.json` (D-131); history,
//! rollback and the cleanup of old generations are in history.rs. Store objects
//! and abandoned generations are retained.
use crate::{
    aliases,
    database::{self, Database, File, Record, Tree},
    fs::{self, Error, Fd, Policy, Result},
    links::{self, LinkSync},
    package::{self, VerifiedPackage},
    resolver::{self, Package},
    scope::{self, Target},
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
    pub(crate) generations: Fd,
    _lock: Option<Fd>,
}
/// An ordinary user using the system scope: read-only, without the lock.
pub fn reader(policy: Policy) -> bool {
    policy == Policy::Shared && fs::uid() != 0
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
    if st.st_uid != policy.owner() || !policy.dir_ok(st.st_mode) {
        return Err(Error::Invalid(match policy {
            Policy::Private => "state root must be private and owned by the caller",
            Policy::Shared => "system state root must be owned by root with mode 0755",
        }));
    }
    if matches!(policy, Policy::Private) {
        root.no_access_acl()?;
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
    let lock = match root.open(".lock", ffi::O_RDWR) {
        Ok(fd) => fd,
        Err(Error::Io(ffi::ENOENT)) if create => {
            // Never unlink a rejected lock: another process may have opened it.
            root.check_lock_inheritance()?;
            let flags = ffi::O_RDWR | ffi::O_NOFOLLOW | ffi::O_CLOEXEC | ffi::O_NONBLOCK | ffi::O_CREAT;
            // SAFETY: one fixed leaf, no-follow; a mode is supplied for O_CREAT.
            Fd(fs::cvt(unsafe {
                ffi::openat(root.0, c".lock".as_ptr(), flags, 0o600u32)
            })?)
        }
        Err(e) => return Err(e),
    };
    let st = lock.stat()?;
    if st.st_mode & ffi::S_IFMT != ffi::S_IFREG
        || st.st_nlink != 1
        || st.st_uid != fs::uid()
        || st.st_mode & 0o7777 != 0o600
    {
        return Err(Error::Invalid("unsafe state lock"));
    }
    lock.no_access_acl()?;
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
/// The default profile's link record without creating or locking anything
/// (planning a first install into a missing or inactive profile).
pub fn peek_record(target: &Target, directory: &str) -> Result<links::Loaded> {
    let empty = Ok(links::Loaded::Read(links::Record::default()));
    let Some(root) = open_root(&target.state, target.policy(), false, target.public)? else {
        return empty;
    };
    match root.dir("profiles").and_then(|d| d.dir(scope::DEFAULT)) {
        Ok(home) => links::read_record(&home, directory),
        Err(Error::Io(ffi::ENOENT)) => empty,
        Err(e) => Err(e),
    }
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
/// A profile's pending generation pointer (`current.next`), left by a running
/// or interrupted operation: None when there is none. Refused when it is not one
/// SPAM writes (another link text, another owner, not a symbolic link).
pub fn pending(home: &Fd, policy: Policy) -> Result<Option<String>> {
    match home.readlink("current.next") {
        Ok(s) => {
            if !s
                .strip_prefix("generations/")
                .is_some_and(database::generation)
            {
                return Err(Error::Invalid("unexpected pending pointer"));
            }
            let st = lstat(home, "current.next")?;
            if st.st_uid != policy.owner() {
                return Err(Error::Invalid("foreign pending pointer"));
            }
            Ok(Some(s))
        }
        Err(Error::Io(ffi::ENOENT)) => Ok(None),
        Err(e) => Err(e),
    }
}
/// Remove a checked pending pointer under the scope lock (every writer does it
/// before planning; the pointer rename never happened, so nothing is lost).
/// Returns whether there was one.
pub fn recover_pointer(home: &Fd, policy: Policy) -> Result<bool> {
    if pending(home, policy)?.is_none() {
        return Ok(false);
    }
    home.unlink("current.next")?;
    home.sync()?;
    Ok(true)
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
    if st.st_uid != policy.owner() || st.st_nlink != 1 {
        return Err(Error::Invalid("unsafe generation pointer owner"));
    }
    read_generation(generations, id, policy)
}
/// Read the database of generation `id` (a checked managed directory) and
/// check that it names itself.
pub fn read_generation(generations: &Fd, id: &str, policy: Policy) -> Result<Database> {
    let dir = generations.managed_dir(id, false, policy)?;
    let db = Database::parse(&dir.read("database.json", database::MAX_DATABASE, true)?)?;
    if db.id != id {
        return Err(Error::Invalid("generation/database identity mismatch"));
    }
    Ok(db)
}
/// A scope opened for work that also needs the scope's repositories (Stage 8
/// #9 part 2, D-114): its root, its lock and, when the profile is active, the
/// profile's store. One process takes the scope lock once (a second `flock` on
/// another descriptor of the same file would see it as held), so the lock is
/// kept here until a store takes it over.
pub struct Opened {
    /// The profile's store when it is active (it then holds the lock).
    pub store: Option<Store>,
    /// Another descriptor of the scope root; None when the root does not exist.
    pub root: Option<Fd>,
    /// The scope lock while no store holds it (None for a lockless reader).
    pub lock: Option<Fd>,
}
impl Opened {
    /// Hand the held root and lock to a store of the (now existing) profile.
    pub fn into_store(self, target: &Target, access: Access) -> Result<Store> {
        if let Some(s) = self.store {
            return Ok(s);
        }
        match self.root {
            Some(root) => Store::locked(target, root, self.lock, access),
            None => Store::open(target, access)?.ok_or(Error::Invalid("missing writable store")),
        }
    }
}
/// `Store::open` that keeps the root and the lock (see `Opened`). Nothing is
/// created unless `access` is Create; with Write an existing scope is locked.
pub fn open_scope(target: &Target, access: Access) -> Result<Opened> {
    let create = access == Access::Create;
    let write = access != Access::Read;
    let policy = target.policy();
    let named = target.profile != scope::DEFAULT;
    let Some(root) = open_root(&target.state, policy, create && !named, target.public)? else {
        return if named {
            Err(no_profile(&target.profile))
        } else {
            Ok(Opened { store: None, root: None, lock: None })
        };
    };
    let lock = if reader(policy) {
        if write {
            return Err(Error::Permission(
                "the system scope can only be changed by root".to_string(),
            ));
        }
        None
    } else {
        Some(lock(&root, write)?)
    };
    // Decided under the lock: another process may have installed meanwhile.
    let presence = presence(&root, &target.profile)?;
    if presence == Presence::Absent && named {
        return Err(no_profile(&target.profile));
    }
    let shared = root.dir(".")?;
    if presence == Presence::Active || create {
        let store = Store::locked(target, root, lock, access)?;
        Ok(Opened { store: Some(store), root: Some(shared), lock: None })
    } else {
        Ok(Opened { store: None, root: Some(shared), lock })
    }
}
/// The directory of a profile that has no `Store` (no generation yet), for
/// its lockfile (D-135, review P3-3): the lockfile is seen whether or not the
/// profile has a generation. `root` is the scope root when the caller holds
/// it; otherwise the root is opened here, read only. None when the scope or
/// the profile directory does not exist.
pub fn bare_home(target: &Target, root: Option<&Fd>) -> Result<Option<Fd>> {
    let policy = target.policy();
    let opened;
    let root = match root {
        Some(r) => r,
        None => match open_root(&target.state, policy, false, target.public)? {
            Some(r) => {
                opened = r;
                &opened
            }
            None => return Ok(None),
        },
    };
    let profiles = match root.managed_dir("profiles", false, policy) {
        Ok(d) => d,
        Err(Error::Io(ffi::ENOENT)) => return Ok(None),
        Err(e) => return Err(e),
    };
    match profiles.managed_dir(&target.profile, false, policy) {
        Ok(d) => Ok(Some(d)),
        Err(Error::Io(ffi::ENOENT)) => Ok(None),
        Err(e) => Err(e),
    }
}
/// The lockfile of a profile without a generation (see `bare_home`).
pub fn bare_lockfile(target: &Target, root: Option<&Fd>) -> Result<Option<crate::lockfile::Lock>> {
    match bare_home(target, root)? {
        Some(home) => crate::lockfile::read(&home, target.policy(), &crate::lockfile::shown(&target.shown_profile())),
        None => Ok(None),
    }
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
        // An ordinary user reading the system scope cannot take its root-only
        // lock and needs none: it reads the `current` pointer once and works
        // from that generation, which is immutable once published (D-093 I).
        let lock = if reader(policy) {
            if write {
                return Err(Error::Permission(
                    "the system scope can only be changed by root".to_string(),
                ));
            }
            None
        } else {
            Some(lock(&root, write)?)
        };
        Self::locked(target, root, lock, access).map(Some)
    }
    /// Open a profile under a scope lock the caller already holds (`lock` is
    /// kept by the store; None only for a read-only system-scope reader).
    /// Everything is read after the lock was taken.
    pub fn locked(target: &Target, root: Fd, lock: Option<Fd>, access: Access) -> Result<Self> {
        let create = access == Access::Create;
        let write = access != Access::Read;
        let policy = target.policy();
        let named = target.profile != scope::DEFAULT;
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
        Ok(store)
    }
    fn policy(&self) -> Policy {
        self.target.policy()
    }
    /// The profile directory (`STATE/profiles/NAME`), for the lockfile.
    pub fn home(&self) -> &Fd {
        &self.home
    }
    /// The shown path of the profile's lockfile (D-135).
    pub fn lock_path(&self) -> String {
        crate::lockfile::shown(&self.target.shown_profile())
    }
    /// The profile's lockfile (D-135); None when it has none.
    pub fn lockfile(&self) -> Result<Option<crate::lockfile::Lock>> {
        crate::lockfile::read(&self.home, self.policy(), &self.lock_path())
    }
    /// A new descriptor for the state root (profile create/remove).
    pub fn root_dir(&self) -> Result<Fd> {
        self.root.dir(".")
    }
    /// Whether a pending pointer (`current.next`) exists: left by a running or
    /// interrupted operation. Read-only; only a writer recovers it.
    pub fn pending_pointer(&self) -> Result<bool> {
        match self.home.readlink("current.next") {
            Ok(_) => Ok(true),
            Err(Error::Io(ffi::ENOENT)) => Ok(false),
            Err(e) => Err(e),
        }
    }
    fn recover_pointer(&self) -> Result<()> {
        recover_pointer(&self.home, self.policy()).map(|_| ())
    }
    /// Fails when the profile's `current.next` is not a pending pointer SPAM
    /// writes (as `pending` checks it); a valid one changes nothing active.
    pub fn check_pending(&self) -> Result<()> {
        pending(&self.home, self.policy()).map(|_| ())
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
        resolver::graph_strict(&self.packages(db)?, &db.strict)
    }
    pub fn audit_record(&self, record: &Record) -> Result<()> {
        audit_object(&self.objects, &self.path, self.policy(), record)
    }
    /// `spam check`: audit every object of the scope's store that this profile's
    /// records did not already cover (the store is shared by all profiles).
    pub fn audit_store(&self) -> Result<()> {
        let covered: Vec<&str> = self.db.packages.iter().map(|p| p.archive.as_str()).collect();
        audit_objects(&self.objects, &self.path, self.policy(), &covered)
    }
    /// Audit every record, then (with an active generation) validate the expected
    /// alias trees' link graphs and compare `tree/` and `aliases/` exactly.
    pub fn audit(&self) -> Result<()> {
        for p in &self.db.packages {
            self.audit_record(p)?;
        }
        let graph = self.graph(&self.db)?;
        if !self.db.id.is_empty() {
            // Validated before the comparison: a link that would not resolve inside
            // its alias tree fails here even when the files on disk match.
            let layout = aliases::layout(&self.db, &graph)?;
            let root = self.current_tree()?;
            let owners = self.db.owners()?;
            let profile_shown = self.target.shown_profile();
            let tree_shown = format!("{}/current/tree", profile_shown);
            let aliases_shown = format!("{}/current/aliases", profile_shown);
            audit_profile(&root, "", &owners, &self.path, self.policy().owner(), &tree_shown)?;
            aliases::audit(&self.current_aliases()?, &layout, &self.path, &aliases_shown, self.policy())?;
        }
        Ok(())
    }
    /// Check one record's archive, store object, its own alias tree completely, its
    /// paths in every other alias tree containing it, the partial aliases naming it
    /// and, for a default version, its paths in the active tree.
    pub fn verify_package(&self, index: usize) -> Result<()> {
        let p = self
            .db
            .packages
            .get(index)
            .ok_or(Error::Invalid("record index"))?;
        self.audit_record(p)?;
        let graph = self.graph(&self.db)?;
        let layout = aliases::layout(&self.db, &graph)?;
        let dir = self.current_aliases()?;
        let exact = p.identity();
        let aliases_shown = format!("{}/current/aliases", self.target.shown_profile());
        for (alias, tree) in &layout.trees {
            if *alias == exact {
                aliases::audit_tree(&dir, alias, tree, &self.path, &aliases_shown, self.policy())?;
            } else if tree.members.contains(&index) {
                let root = aliases::open_tree(&dir, alias, self.policy())?;
                check_paths(&root, p, &self.path, self.policy().owner())
                    .map_err(|e| aliases::inside(alias, e))?;
            }
        }
        for (alias, target) in &layout.links {
            if *target == exact {
                aliases::check_entry(&dir, alias, target, self.policy())?;
            }
        }
        if self.db.is_default(p) {
            check_paths(&self.current_tree()?, p, &self.path, self.policy().owner()).map_err(|e| match e {
                Error::Dirty(path) => Error::Dirty(format!("{}/current/tree/{}", self.target.shown_profile(), path)),
                other => other,
            })?;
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
        stage_object(&self.objects, &self.path, self.policy(), raw, p, record, hook)
    }
    pub fn publish(&mut self, mut db: Database, hook: Hook) -> Result<()> {
        // The lock rule (D-135) at the one place every change commits.
        crate::lockfile::guard(&self.home, self.policy(), &self.lock_path(), &self.db, &db)?;
        db.owners()?;
        db.check_limits()?;
        // The state this generation replaces (D-131): the active one, read
        // under the lock; none for a profile's first state.
        let previous = (!self.db.id.is_empty()).then(|| self.db.id.clone());
        db.id = fs::random_name("g-")?;
        let encoded = db.encode()?;
        Database::parse(&encoded)?;
        for p in &db.packages {
            self.audit_record(p)?;
        }
        let graph = self.graph(&db)?;
        let owners = db.owners()?;
        let layout = aliases::layout(&db, &graph)?;
        // Refuse a foreign ~/.local/bin entry before anything is written.
        let links = self.link_plan(&db)?;
        let policy = self.policy();
        let generation = self.generations.mkdir_managed(&db.id, policy)?;
        hook("generation-created")?;
        generation.write_new_mode("database.json", &encoded, policy.file_mode())?;
        generation.write_new_mode(
            crate::history::PREVIOUS,
            &crate::history::encode_previous(previous.as_deref()),
            policy.file_mode(),
        )?;
        hook("database-written")?;
        let tree = generation.mkdir_managed("tree", policy)?;
        build_tree(&tree, &owners, &self.path)?;
        hook("tree-written")?;
        tree.sync()?;
        let aliases = generation.mkdir_managed("aliases", policy)?;
        aliases::build(&aliases, &layout, &self.path, policy, hook)?;
        hook("aliases-written")?;
        generation.sync()?;
        self.generations.sync()?;
        hook("generation-synced")?;
        if let Some(sync) = &links {
            // Write-ahead: every name that may be linked is recorded first.
            sync.record_intent(&self.home, self.policy())?;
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
            sync.apply(&self.home, self.policy(), hook).map_err(links::links_error)?;
        }
        Ok(())
    }
    /// The ~/.local/bin changes that bring the links to `db` (None without
    /// integration). Refused: a foreign entry at a name `db` newly provides,
    /// a link change while ~/.local/bin is unusable, a damaged record, or a
    /// record SPAM could not read back.
    pub fn link_plan(&self, db: &Database) -> Result<Option<LinkSync>> {
        self.links_for(db, false)
    }
    fn links_for(&self, db: &Database, check: bool) -> Result<Option<LinkSync>> {
        let Some(directory) = self.target.bin.clone() else {
            return Ok(None);
        };
        let loaded = links::read_record(&self.home, &directory)?;
        let current = links::desired(&self.db)?;
        LinkSync::plan(&directory, &self.path, loaded, &current, db, check).map(Some)
    }
    /// The repair `check` makes in ~/.local/bin, planned and not applied (None
    /// without integration): bring the links to the active generation after an
    /// interrupted operation, release names another entry took, adopt SPAM's
    /// exact links missing from the record and rebuild a damaged record.
    pub fn link_check(&self) -> Result<Option<LinkSync>> {
        self.links_for(&self.db, true)
    }
    /// Apply a `link_check` plan: the record ahead, then the links, as after a
    /// generation switch (checkpoints `links-intent`, `links-removed`,
    /// `links-added`, `links-recorded`).
    pub fn apply_link_repair(&self, sync: &LinkSync, hook: Hook) -> Result<()> {
        if sync.pending_work() {
            sync.record_intent(&self.home, self.policy())?;
            hook("links-intent")?;
            sync.apply(&self.home, self.policy(), hook)?;
        }
        Ok(())
    }
    /// `check`: `link_check` applied.
    pub fn repair_links(&self) -> Result<links::Report> {
        let Some(sync) = self.link_check()? else {
            return Ok(links::Report::default());
        };
        self.apply_link_repair(&sync, no_fault)?;
        Ok(sync.report())
    }
}
/// Whether `e` reports a missing store object or part of it (a missing object
/// directory, `package.slpkg` or `root/`), as `rollback` reports even when the
/// object of a target state is gone.
pub fn missing_object(e: &Error, state: &str, archive: &str) -> bool {
    match e {
        Error::Io(ffi::ENOENT) => true,
        Error::Dirty(m) => {
            let path = format!("{state}/store/{archive}");
            m == &format!("{path}: missing")
                || m.strip_prefix(&path)
                    .is_some_and(|rest| rest.starts_with('/') && rest.ends_with(": missing"))
        }
        _ => false,
    }
}
fn store_dir_error(path: &str, e: Error) -> Error {
    match e {
        Error::Io(ffi::ENOENT) => Error::Dirty(format!("{}: missing", path)),
        Error::Io(n) => Error::Dirty(format!("{}: {} (errno {})", path, fs::errno_text(n), n)),
        Error::Invalid(m) => Error::Dirty(format!("{}: {}", path, m)),
        other => other,
    }
}
fn open_object(objects: &Fd, state: &str, policy: Policy, digest: &str) -> Result<Fd> {
    database::unhex32(digest)?;
    objects
        .managed_dir(digest, false, policy)
        .map_err(|e| store_dir_error(&format!("{state}/store/{digest}"), e))
}
fn read_archive(object: &Fd, state: &str, digest: &str) -> Result<Vec<u8>> {
    object
        .read("package.slpkg", package::MAX_PACKAGE, true)
        .map_err(|e| store_dir_error(&format!("{state}/store/{digest}/package.slpkg"), e))
}
fn object_root(object: &Fd, state: &str, policy: Policy, digest: &str) -> Result<Fd> {
    object
        .managed_dir("root", false, policy)
        .map_err(|e| store_dir_error(&format!("{state}/store/{digest}/root"), e))
}
fn audit_object_entries(object: &Fd, state: &str, digest: &str) -> Result<()> {
    let shown = format!("{state}/store/{digest}");
    let actual = object.children(&shown).map_err(|e| store_dir_error(&shown, e))?;
    let expected = ["package.slpkg", "root"];
    if let Some(mismatch) = first_name_mismatch(&actual, &expected) {
        return Err(Error::Dirty(format!(
            "missing or unmanaged files in {shown}/: {mismatch}"
        )));
    }
    Ok(())
}
fn archive_error(state: &str, digest: &str, e: package::Error) -> Error {
    Error::Dirty(format!("{state}/store/{digest}/package.slpkg: {}", e.text()))
}
fn expected_record(state: &str, digest: &str, verified: &VerifiedPackage, key: &str) -> Result<Record> {
    Record::from_package(verified, digest, key).map_err(|_| {
        Error::Dirty(format!("{state}/store/{digest}/package.slpkg: the package metadata cannot be read"))
    })
}
fn check_archive(raw: &[u8], state: &str, digest: &str, identity: Option<&str>) -> Result<()> {
    if database::hex(&package::sha256(raw)) != digest {
        let owner = identity.map(|i| format!(" of {}", i)).unwrap_or_default();
        return Err(Error::Dirty(format!(
            "{state}/store/{digest}/package.slpkg: the archive checksum{} does not match its directory name",
            owner
        )));
    }
    Ok(())
}
/// Check the store object of `record` in `objects` (`STATE/store`, shown as
/// `state`): its archive's digest and signature, its manifest and its unpacked
/// `root/`. Messages name full paths.
pub fn audit_object(objects: &Fd, state: &str, policy: Policy, record: &Record) -> Result<()> {
    let object = open_object(objects, state, policy, &record.archive)?;
    let raw = read_archive(&object, state, &record.archive)?;
    check_archive(&raw, state, &record.archive, Some(&record.identity()))?;
    let verified = package::verify(&raw, &database::unhex32(&record.key)?)
        .map_err(|e| archive_error(state, &record.archive, e))?;
    let expected = expected_record(state, &record.archive, &verified, &record.key)?;
    if expected.name != record.name
        || expected.version != record.version
        || expected.files != record.files
    {
        return Err(Error::Dirty(format!(
            "{}/store/{}/package.slpkg: the database manifest does not match {}",
            state,
            record.archive,
            record.identity()
        )));
    }
    let root = object_root(&object, state, policy, &record.archive)?;
    let shown = format!("{}/store/{}/root", state, record.archive);
    audit_directory(&root, &record.files, policy.owner(), &shown)?;
    audit_object_entries(&object, state, &record.archive)
}
/// Check an object no profile record covers: its archive's SHA-256 equals its
/// directory name, its structure and checksums are valid (without a publisher
/// key), and its `root/` matches the archive's manifest.
fn audit_unprofiled_object(objects: &Fd, state: &str, policy: Policy, digest: &str) -> Result<()> {
    let object = open_object(objects, state, policy, digest)?;
    let raw = read_archive(&object, state, digest)?;
    check_archive(&raw, state, digest, None)?;
    let verified = package::inspect(&raw).map_err(|e| archive_error(state, digest, e))?;
    let expected = expected_record(state, digest, &verified, "")?;
    let root = object_root(&object, state, policy, digest)?;
    let shown = format!("{state}/store/{digest}/root");
    audit_directory(&root, &expected.files, policy.owner(), &shown)?;
    audit_object_entries(&object, state, digest)
}
/// A retained staging directory (`stage-` and 32 lowercase hex digits).
fn staging_name(name: &str) -> bool {
    name.strip_prefix("stage-").is_some_and(|hex| {
        hex.len() == 32
            && hex
                .bytes()
                .all(|b| b.is_ascii_digit() || (b'a'..=b'f').contains(&b))
    })
}
/// Audit every object directory in `objects` (`STATE/store/`, shown as
/// `state`), skipping digests in `covered` (already audited with their profile
/// record). Retained staging directories are ignored; any other entry is
/// unmanaged. `children()` bounds the iteration at 32,768 entries.
pub(crate) fn audit_objects(objects: &Fd, state: &str, policy: Policy, covered: &[&str]) -> Result<()> {
    let shown = format!("{state}/store");
    let names = objects.children(&shown).map_err(|e| store_dir_error(&shown, e))?;
    for name in names {
        if database::unhex32(&name).is_ok() {
            if covered.contains(&name.as_str()) {
                continue;
            }
            audit_unprofiled_object(objects, state, policy, &name)?;
            continue;
        }
        if staging_name(&name) {
            continue;
        }
        return Err(Error::Dirty(format!(
            "unmanaged entry {shown}/{}",
            crate::display::line(&name)
        )));
    }
    Ok(())
}
/// `spam check`: audit every object of the scope's store, also when the checked
/// profile has no active generation (or the state has none). A missing store is
/// empty.
pub fn audit_scope_store(target: &Target, root: Option<&Fd>) -> Result<()> {
    let policy = target.policy();
    let opened;
    let root = match root {
        Some(fd) => fd,
        None => match open_root(&target.state, policy, false, target.public)? {
            Some(fd) => {
                opened = fd;
                &opened
            }
            None => return Ok(()),
        },
    };
    let objects = match root.managed_dir("store", false, policy) {
        Ok(fd) => fd,
        Err(Error::Io(ffi::ENOENT)) => return Ok(()),
        Err(e) => return Err(store_dir_error(&format!("{}/store", target.shown_state()), e)),
    };
    audit_objects(&objects, &target.shown_state(), policy, &[])
}
fn detail(e: &Error) -> String {
    match e {
        Error::Dirty(m) | Error::Store(m) | Error::Build(m) => m.clone(),
        Error::Invalid(m) => m.to_string(),
        Error::Io(n) => format!("{} (errno {})", fs::errno_text(*n), n),
        Error::Package(p) => p.text().to_string(),
        other => crate::cli::message(other),
    }
}
fn reuse_error(state: &str, record: &Record, e: &Error) -> Error {
    let path = format!("{}/store/{}", state, record.archive);
    Error::Store(format!(
        "the store object {}/ of package {} is damaged: {}; remove {}/ so the next install fetches the archive again",
        path,
        record.identity(),
        detail(e),
        path
    ))
}
/// Prepare the store object of `record` in `objects` (`STATE/store`) privately
/// and publish it under its digest; an existing object is audited instead. The
/// caller holds the scope lock. A kill leaves an unused staging object, never a
/// partially valid object at its content-addressed final name.
pub fn stage_object(
    objects: &Fd,
    state: &str,
    policy: Policy,
    raw: &[u8],
    p: &VerifiedPackage,
    record: &Record,
    hook: Hook,
) -> Result<()> {
    hook("locked")?;
    database::unhex32(&record.archive)?;
    match objects.managed_dir(&record.archive, false, policy) {
        Ok(_) => return audit_object(objects, state, policy, record).map_err(|e| reuse_error(state, record, &e)),
        Err(Error::Io(ffi::ENOENT)) => {}
        Err(e) => return Err(reuse_error(state, record, &e)),
    }
    let name = fs::random_name("stage-")?;
    let dir = objects.mkdir_managed(&name, policy)?;
    hook("store-created")?;
    p.extract_at(dir.0, "root")
        .map_err(|e| Error::Dirty(format!("extraction: {:?}", e)))?;
    // Extraction leaves the package root 0700; a system store object must
    // be searchable by every user (its entries keep their package modes).
    dir.dir("root")?.mode(policy.dir_mode())?;
    hook("store-extracted")?;
    dir.write_new_mode("package.slpkg", raw, policy.file_mode())?;
    hook("archive-written")?;
    dir.sync()?;
    objects.rename(&name, objects, &record.archive)?;
    objects.sync()?;
    hook("store-published")?;
    Ok(())
}
fn commit_error(e: Error) -> Error {
    match e {
        Error::Io(n) => Error::CommitUncertain(n),
        _ => Error::CommitUncertain(ffi::EIO),
    }
}
/// Check `p`'s own paths in a merged tree (the active tree or an alias tree that
/// contains it): directories with its mode, files linked to its store object,
/// symlinks with its target.
fn check_paths(root: &Fd, p: &Record, state: &str, owner: u32) -> Result<()> {
    for f in &p.files {
        let (directory, leaf) = split_parent(&f.path);
        let fd = parent(root, directory)?;
        let st = lstat(&fd, leaf)?;
        if st.st_uid != owner {
            return Err(Error::Dirty(f.path.clone()));
        }
        if f.kind == "directory" {
            if st.st_mode & ffi::S_IFMT != ffi::S_IFDIR || st.st_mode & 0o7777 != f.mode {
                return Err(Error::Dirty(f.path.clone()));
            }
        } else {
            let expected = if f.kind == "file" {
                format!("{}/store/{}/root/{}", state, p.archive, f.path)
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
/// Build a merged tree (the active tree or one alias tree) in an empty directory:
/// real directories with their modes, files as links to their store objects,
/// package symlinks with their targets. Every directory is synced.
pub(crate) fn build_tree(root: &Fd, owners: &Tree, state: &str) -> Result<()> {
    for (path, (p, f)) in owners {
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
fn expected_file(root: &Fd, leaf: &str, file: &File, owner: u32) -> Result<()> {
    let st = lstat(root, leaf)?;
    if st.st_uid != owner || st.st_mode & 0o7777 != file.mode {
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
fn audit_directory(root: &Fd, files: &[File], owner: u32, shown_root: &str) -> Result<()> {
    let map = files.iter().map(|f| (f.path.as_str(), f)).collect();
    audit_payload(root, "", &map, owner, shown_root)
}
/// The first name by which the sorted `actual` and `expected` entries differ,
/// with whether it is unexpected or missing.
pub(crate) fn first_name_mismatch(actual: &[String], expected: &[&str]) -> Option<String> {
    let mut a = 0;
    let mut e = 0;
    while a < actual.len() && e < expected.len() {
        match actual[a].as_str().cmp(expected[e]) {
            core::cmp::Ordering::Equal => {
                a += 1;
                e += 1;
            }
            core::cmp::Ordering::Less => return Some(format!("unexpected entry {}", crate::display::line(&actual[a]))),
            core::cmp::Ordering::Greater => return Some(format!("missing entry {}", expected[e])),
        }
    }
    if let Some(name) = actual.get(a) {
        Some(format!("unexpected entry {}", crate::display::line(name)))
    } else {
        expected.get(e).map(|name| format!("missing entry {}", name))
    }
}
/// The directory as shown in audit errors: the root path or a subdirectory,
/// always ending in `/`.
fn shown_directory(shown_root: &str, prefix: &str) -> String {
    if prefix.is_empty() {
        format!("{}/", shown_root)
    } else {
        format!("{}/{}/", shown_root, prefix)
    }
}
fn shown_path(shown_root: &str, prefix: &str) -> String {
    if prefix.is_empty() {
        shown_root.to_string()
    } else {
        format!("{}/{}", shown_root, prefix)
    }
}
fn audit_payload(
    root: &Fd,
    prefix: &str,
    files: &alloc::collections::BTreeMap<&str, &File>,
    owner: u32,
    shown_root: &str,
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
    let actual = root.children(&shown_path(shown_root, prefix))?;
    if let Some(mismatch) = first_name_mismatch(&actual, &expected) {
        return Err(Error::Dirty(format!(
            "missing or unmanaged files in {}: {}",
            shown_directory(shown_root, prefix),
            mismatch
        )));
    }
    for name in actual {
        let path = if prefix.is_empty() {
            name.clone()
        } else {
            format!("{}/{}", prefix, name)
        };
        let file = files[path.as_str()];
        expected_file(root, &name, file, owner).map_err(|e| match e {
            Error::Dirty(path) => Error::Dirty(format!("{}/{}", shown_root, path)),
            other => other,
        })?;
        if file.kind == "directory" {
            audit_payload(&root.dir(&name)?, &path, files, owner, shown_root)?;
        }
    }
    Ok(())
}
/// Compare a merged tree on disk with its expected entries exactly; every entry
/// must belong to `owner` (the scope's owner, D-093). `shown_root` is the tree's
/// full path in messages (the active `.../current/tree` or an exact
/// `.../current/aliases/NAME`).
pub(crate) fn audit_profile(
    root: &Fd,
    prefix: &str,
    files: &Tree,
    state: &str,
    owner: u32,
    shown_root: &str,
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
    let actual = root.children(&shown_path(shown_root, prefix))?;
    if let Some(mismatch) = first_name_mismatch(&actual, &expected) {
        return Err(Error::Dirty(format!(
            "missing or unmanaged active paths in {}: {}",
            shown_directory(shown_root, prefix),
            mismatch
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
        if st.st_uid != owner {
            return Err(Error::Dirty(format!("{}/{}", shown_root, path)));
        }
        if file.kind == "directory" {
            if st.st_mode & ffi::S_IFMT != ffi::S_IFDIR || st.st_mode & 0o7777 != file.mode {
                return Err(Error::Dirty(format!("{}/{}", shown_root, path)));
            }
            audit_profile(&root.dir(&name)?, &path, files, state, owner, shown_root)?;
        } else {
            let target = if file.kind == "file" {
                format!("{}/store/{}/root/{}", state, package.archive, path)
            } else {
                file.target.clone()
            };
            if st.st_mode & ffi::S_IFMT != ffi::S_IFLNK || root.readlink(&name)? != target {
                return Err(Error::Dirty(format!("{}/{}", shown_root, path)));
            }
        }
    }
    Ok(())
}
