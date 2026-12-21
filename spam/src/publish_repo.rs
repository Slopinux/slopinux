//! The repository directory side of the publisher commands (Stage 8 #9 part 3,
//! D-116): locking, cleanup of interrupted runs, verifying what is there from the
//! publisher's root fingerprint, the pending release, and the write order.
//!
//! **Trust.** The directory may have been changed by anyone between runs (it may
//! be writable by others). Every command except `create` starts from the SHA-256
//! of a root metadata file the publisher holds (`--root-sha256`, the fingerprint
//! `create` printed, as clients use it): root files are hashed from version 1 up
//! to that one, the chain from it is walked with the client's rules
//! (`repo_trust::next_root`), and `repository.json`, its snapshot and its targets
//! are verified under the newest root with the client's rules (signatures,
//! version, length and SHA-256 bindings), not their expiry, which a renewal
//! repairs. Nothing is signed on top of anything that did not verify, and a
//! pending release is checked document by document (`publish::check_pending`)
//! before anyone adds a signature to it. Every read is bounded and no-follow
//! (`LocalDirectory` over the locked directory's descriptor).
//!
//! **Write order** (each file is written under a temporary name, synced, renamed
//! into place and its directory synced; clients read a repository file by file,
//! later over HTTP):
//!
//! 1. content-addressed archives in `packages/` and `recipes/`, never replaced;
//! 2. the pending release (`pending/`, written whole as a temporary directory and
//!    renamed), the write-ahead record that lets any later run finish the commit;
//! 3. new versioned targets, then snapshot files (`metadata/ROLE/N.json`), which
//!    nothing references yet;
//! 4. `repository.json` (the timestamp, the entry point), replaced by rename;
//! 5. the new root file `metadata/root/N+1.json`, which clients find by
//!    existence: last, because the files of step 3 and 4 are signed under both
//!    the old and the new root (`publish` module documentation), so a client
//!    that walks to the new root and one that does not both accept them;
//! 6. `pending/` renamed to `.old-<hex>` and removed.
//!
//! A client therefore always sees either the complete old release or the
//! complete new one: before step 4 nothing it reads has changed; after it, every
//! file the new timestamp references exists and verifies under the old root and,
//! after step 5, under the new one. An interrupted command leaves `pending/`;
//! every command then refuses until `spam repo sign` finishes it (it repeats the
//! steps, skipping files already in place with identical content).
//!
//! **Locking.** The directory itself is held with `flock(LOCK_EX|LOCK_NB)` for the
//! whole command; a second publisher command on the same directory fails `busy`.
//! The kernel releases the lock when the process ends, also on SIGKILL.
use crate::{
    fs::{self, Error, Fd, Result},
    keyfile::Seed,
    package, recipe_archive,
    publish::{self, Base, Create, Plan, Release, Status, ORDER},
    repo_config,
    repo_metadata::{hex, Document, Error as MetaError, Key, RecipeTarget, Removed, Role, Root, Target, Targets, MAX_ROOT, MAX_TIMESTAMP},
    repo_sign::Envelope,
    repo_trust::{self, Verified, MAX_ROOT_STEPS},
    repository::{self, FetchError, LocalDirectory, Transport},
    store::Hook,
};
use alloc::{
    collections::{BTreeMap, BTreeSet},
    format,
    string::{String, ToString},
    vec::Vec,
};
use sloplibc::ffi;

/// The mode of every directory and file the commands create in a repository:
/// readable by everyone (a web server, other users), writable by the publisher.
pub const DIR_MODE: u32 = 0o755;
pub const FILE_MODE: u32 = 0o644;
const PENDING: &str = "pending";

fn refuse(code: &'static str, message: String) -> Error {
    Error::Repo(code, message)
}

fn verification(e: MetaError) -> Error {
    refuse(
        "repository",
        format!(
            "the repository's metadata does not verify ({}); SPAM signs nothing on top of metadata it cannot verify",
            repo_config::describe(e)
        ),
    )
}

fn io(what: &str, e: Error) -> Error {
    match e {
        Error::Io(n) => refuse("io", format!("{}: {} (errno {})", what, fs::errno_text(n), n)),
        Error::Invalid(m) => refuse("repository", format!("{}: {}", what, m)),
        other => other,
    }
}

/// Whether `name` is `prefix` followed by exactly 32 lowercase hex digits (the
/// temporary names `fs::random_name` makes).
fn temporary(name: &str, prefix: &str) -> bool {
    name.strip_prefix(prefix)
        .is_some_and(|rest| rest.len() == 32 && rest.bytes().all(|b| b.is_ascii_digit() || (b'a'..=b'f').contains(&b)))
}

/// The names a release directory (`pending/`, or one being written or removed)
/// may contain.
fn release_file(name: &str) -> bool {
    matches!(name, "plan.json" | "base.json") || ORDER.iter().any(|r| name == format!("{}.json", r.name())) || temporary(name, ".tmp-")
}

/// A repository directory opened and locked by a publisher command.
pub struct Opened {
    pub path: String,
    dir: Fd,
    /// Device and inode of the directory (private keys must not be inside).
    pub id: (u64, u64),
    /// Leftovers of interrupted runs removed when it was opened.
    pub removed: Vec<String>,
}

/// Opens (with `create`, creates with mode 0755 if missing; its parent must
/// exist) the directory at the absolute `path`, every component without following
/// symbolic links, locks the directory and removes leftovers of interrupted runs.
pub fn open(path: &str, create: bool) -> Result<Opened> {
    repo_config::directory(path).map_err(|r| refuse("usage", r.message().to_string()))?;
    let parts: Vec<&str> = path.split('/').filter(|c| !c.is_empty()).collect();
    let mut fd = fs::absolute("/", false)?;
    for (i, part) in parts.iter().enumerate() {
        fd = match fd.dir(part) {
            Ok(next) => next,
            Err(Error::Io(ffi::ENOENT)) if create && i + 1 == parts.len() => fd.mkdir_mode(part, DIR_MODE).map_err(|e| io(path, e))?,
            Err(Error::Io(40 | 20)) => return Err(refuse("repository", format!("{}: {}", path, fs::SYMLINK_COMPONENT))),
            Err(e) => return Err(io(path, e)),
        };
    }
    let st = fd.stat().map_err(|e| io(path, e))?;
    if st.st_uid != fs::uid() || st.st_mode & 0o022 != 0 {
        return Err(refuse("repository", format!("{}: directory must be owned by the publisher and not writable by group or others", path)));
    }
    // SAFETY: Opened owns this directory descriptor until publication finishes.
    // LOCK_EX|LOCK_NB never blocks; replacing a child cannot change this lock.
    if unsafe { ffi::flock(fd.0, 6) } != 0 {
        return Err(match ffi::errno() {
            ffi::EAGAIN => refuse("busy", format!("another publisher command holds the lock on {}", path)),
            errno => io(path, Error::Io(errno)),
        });
    }
    let mut opened = Opened {
        path: path.to_string(),
        dir: fd,
        id: (st.st_dev, st.st_ino),
        removed: Vec::new(),
    };
    opened.cleanup()?;
    Ok(opened)
}

/// Removes a release directory `name` below `parent` if it holds only release
/// files; returns whether it did.
fn remove_release_dir(parent: &Fd, name: &str, shown: &str) -> Result<bool> {
    let dir = parent.dir(name)?;
    let children = dir.children(shown)?;
    if !children.iter().all(|c| release_file(c)) {
        return Ok(false);
    }
    for child in &children {
        if fs::lstat(&dir, child)?.st_mode & ffi::S_IFMT != ffi::S_IFREG {
            return Ok(false);
        }
    }
    for child in &children {
        dir.unlink(child)?;
    }
    dir.sync()?;
    let c = fs::cstr(name)?;
    // SAFETY: terminated leaf name; removes only an (now empty) directory.
    fs::cvt(unsafe { ffi::unlinkat(parent.0, c.as_ptr(), ffi::AT_REMOVEDIR) })?;
    parent.sync()?;
    Ok(true)
}

impl Opened {
    /// A transport reading through this directory's own descriptor.
    fn transport(&self) -> Result<LocalDirectory> {
        Ok(LocalDirectory::from_fd(self.dir.dir(".")?))
    }

    /// Removes what an interrupted run left: temporary files (`.tmp-` and 32 hex
    /// digits) in the repository, its metadata, package and pending directories,
    /// and temporary or retired release directories that hold only release files.
    fn cleanup(&mut self) -> Result<()> {
        for name in self.dir.children(&self.path)? {
            let st = fs::lstat(&self.dir, &name)?;
            let kind = st.st_mode & ffi::S_IFMT;
            if kind == ffi::S_IFREG && temporary(&name, ".tmp-") {
                self.dir.unlink(&name)?;
                self.removed.push(name);
            } else if kind == ffi::S_IFDIR
                && (temporary(&name, ".tmp-") || temporary(&name, ".old-"))
                && remove_release_dir(&self.dir, &name, &format!("{}/{}", self.path, name))?
            {
                self.removed.push(name);
            }
        }
        for sub in ["metadata/root", "metadata/snapshot", "metadata/targets", "packages", "recipes", PENDING] {
            let parts: Vec<&str> = sub.split('/').collect();
            let Ok(Some(d)) = self.sub(&parts, false) else {
                continue;
            };
            let shown = format!("{}/{}", self.path, sub);
            for name in d.children(&shown)? {
                if temporary(&name, ".tmp-") && fs::lstat(&d, &name)?.st_mode & ffi::S_IFMT == ffi::S_IFREG {
                    d.unlink(&name)?;
                    self.removed.push(format!("{}/{}", sub, name));
                }
            }
        }
        if !self.removed.is_empty() {
            self.dir.sync()?;
        }
        Ok(())
    }

    /// Whether the directory is empty apart from a legacy `.lock` (`create`).
    fn empty(&self) -> Result<bool> {
        Ok(self.dir.children(&self.path)?.iter().all(|n| n == ".lock"))
    }

    fn sub(&self, parts: &[&str], create: bool) -> Result<Option<Fd>> {
        let mut d = self.dir.dir(".")?;
        for part in parts {
            d = match d.dir(part) {
                Ok(next) => next,
                Err(Error::Io(ffi::ENOENT)) if create => d.mkdir_mode(part, DIR_MODE)?,
                Err(Error::Io(ffi::ENOENT)) => return Ok(None),
                Err(e) => return Err(e),
            };
        }
        Ok(Some(d))
    }

    fn exists(&self, path: &str) -> bool {
        fs::lstat(&self.dir, path).is_ok()
    }

    /// Puts `bytes` at `parts/leaf` unless a file with exactly these bytes is
    /// there: written under a temporary name, synced and renamed (never over
    /// different content: that is refused). Returns whether it wrote.
    fn put(&self, parts: &[&str], leaf: &str, bytes: &[u8]) -> Result<bool> {
        let shown = format!("{}/{}", parts.join("/"), leaf);
        let d = self.sub(parts, true)?.ok_or(Error::Invalid("directory"))?;
        match d.read(leaf, bytes.len(), false) {
            Ok(existing) if existing == bytes => return Ok(false),
            Err(Error::Io(ffi::ENOENT)) => {}
            Ok(_) | Err(Error::Invalid(_)) | Err(Error::Io(40)) => {
                return Err(refuse(
                    "repository",
                    format!("{} already exists with other content (an interrupted or foreign release, or tampering); nothing was replaced", shown),
                ))
            }
            Err(e) => return Err(io(&shown, e)),
        }
        d.replace(leaf, bytes, FILE_MODE, &|| Ok(())).map_err(|e| io(&shown, e))?;
        d.sync()?;
        Ok(true)
    }

    /// The pending release, if `pending/` exists: its plan, its base timestamp
    /// file (`base.json`) and the documents created so far, read bounded and
    /// no-follow. Unknown entries are refused.
    fn read_pending(&self) -> Result<Option<(Release, Option<Vec<u8>>)>> {
        let dir = match self.dir.dir(PENDING) {
            Ok(d) => d,
            Err(Error::Io(ffi::ENOENT)) => return Ok(None),
            Err(e) => return Err(io("pending", e)),
        };
        let bad = |what: &str| refuse("repository", format!("the pending release in pending/ cannot be used: {}", what));
        let shown = format!("{}/{}", self.path, PENDING);
        for name in dir.children(&shown)? {
            if !release_file(&name) {
                return Err(bad(&format!("it contains an unknown entry {}", name)));
            }
        }
        let read = |name: &str, max: usize| -> Result<Option<Vec<u8>>> {
            match dir.read(name, max, false) {
                Ok(bytes) => Ok(Some(bytes)),
                Err(Error::Io(ffi::ENOENT)) => Ok(None),
                Err(_) => Err(bad(&format!("{} is not a bounded single-link regular file", name))),
            }
        };
        let plan = read("plan.json", publish::MAX_PLAN)?
            .and_then(|b| Plan::parse(&b))
            .ok_or_else(|| bad("plan.json is missing or malformed"))?;
        let base = read("base.json", MAX_TIMESTAMP)?;
        if base.is_some() != plan.base.is_some() {
            return Err(bad("base.json does not match the plan"));
        }
        let mut release = Release::new(plan);
        for role in ORDER {
            if let Some(bytes) = read(&format!("{}.json", role.name()), role.max_size())? {
                release.files.insert(role, bytes);
            }
        }
        Ok(Some((release, base)))
    }

    /// Whether clients can already read part of the pending release: its new
    /// timestamp is `repository.json`, or its new root file is in place (review
    /// round 4). Unreferenced versioned targets and snapshot files are not read
    /// by clients, so a release stopped after writing only those is untouched.
    fn published(&self, release: &Release, base: Option<&Base>) -> Result<bool> {
        let mut t = self.transport()?;
        for role in [Role::Timestamp, Role::Root] {
            let Some(bytes) = release.files.get(&role) else {
                continue;
            };
            let Some(path) = file_path(release, base, role) else {
                continue;
            };
            match t.fetch(&path, role.max_size()) {
                Ok(live) if live == *bytes => return Ok(true),
                Ok(_) | Err(FetchError::NotFound | FetchError::TooLarge) => {}
                Err(e) => return Err(verification(MetaError::Transport(role, e))),
            }
        }
        Ok(false)
    }

    /// The release's versioned targets and snapshot files already in place with
    /// its exact bytes (an interrupted commit), as paths in the repository.
    fn written(&self, release: &Release, base: Option<&Base>) -> Result<Vec<String>> {
        let mut t = self.transport()?;
        let mut found = Vec::new();
        for role in [Role::Targets, Role::Snapshot] {
            let (Some(bytes), Some(path)) = (release.files.get(&role), file_path(release, base, role)) else {
                continue;
            };
            match t.fetch(&path, role.max_size()) {
                Ok(live) if live == *bytes => found.push(path),
                Ok(_) | Err(FetchError::NotFound | FetchError::TooLarge) => {}
                Err(e) => return Err(verification(MetaError::Transport(role, e))),
            }
        }
        Ok(found)
    }

    /// Writes a new pending release: a temporary directory with every file,
    /// renamed to `pending`.
    fn write_pending(&self, release: &Release, base: Option<&[u8]>, hook: Hook) -> Result<()> {
        let temporary = fs::random_name(".tmp-")?;
        let d = self.dir.mkdir_mode(&temporary, DIR_MODE)?;
        d.write_new_mode("plan.json", &release.plan.to_bytes(), FILE_MODE)?;
        if let Some(bytes) = base {
            d.write_new_mode("base.json", bytes, FILE_MODE)?;
        }
        for (role, bytes) in &release.files {
            d.write_new_mode(&format!("{}.json", role.name()), bytes, FILE_MODE)?;
        }
        d.sync()?;
        self.dir.rename(&temporary, &self.dir, PENDING)?;
        self.dir.sync()?;
        hook("pending-written")
    }

    /// Replaces the changed documents of the pending release, lower roles first
    /// (a snapshot is only ever written after the targets file it names).
    fn update_pending(&self, release: &Release, changed: &[Role], hook: Hook) -> Result<()> {
        let d = self.dir.dir(PENDING)?;
        for role in ORDER.iter().filter(|r| changed.contains(r)) {
            if let Some(bytes) = release.files.get(role) {
                d.replace(&format!("{}.json", role.name()), bytes, FILE_MODE, &|| Ok(()))?;
                d.sync()?;
                hook("pending-signed")?;
            }
        }
        Ok(())
    }

    /// Puts a complete release in place in the safe order (module documentation)
    /// and removes `pending/`. Repeating it after an interruption is safe.
    fn commit(&self, release: &Release, base: Option<&Base>, hook: Hook) -> Result<()> {
        for (role, label) in [(Role::Targets, "targets-written"), (Role::Snapshot, "snapshot-written")] {
            if let Some(bytes) = release.files.get(&role) {
                let leaf = format!("{}.json", release.next(base, role)?);
                self.put(&["metadata", role.name()], &leaf, bytes)?;
                hook(label)?;
            }
        }
        if let Some(bytes) = release.files.get(&Role::Timestamp) {
            let current = self.dir.read(repository::TIMESTAMP_PATH, MAX_TIMESTAMP, false).ok();
            if current.as_deref() != Some(&bytes[..]) {
                self.dir
                    .replace(repository::TIMESTAMP_PATH, bytes, FILE_MODE, &|| Ok(()))
                    .map_err(|e| io(repository::TIMESTAMP_PATH, e))?;
                self.dir.sync()?;
            }
            hook("timestamp-written")?;
        }
        if let Some(bytes) = release.files.get(&Role::Root) {
            let leaf = format!("{}.json", release.next(base, Role::Root)?);
            self.put(&["metadata", "root"], &leaf, bytes)?;
            hook("root-written")?;
        }
        let retired = fs::random_name(".old-")?;
        self.dir.rename(PENDING, &self.dir, &retired)?;
        self.dir.sync()?;
        hook("pending-retired")?;
        remove_release_dir(&self.dir, &retired, &format!("{}/{}", self.path, retired))?;
        hook("pending-removed")
    }
}

/// The root chain from the root file whose SHA-256 is `anchor` to the newest:
/// files before it are only hashed (as `repo add` does); it must be at its own
/// version's path and meet its own threshold; every later root must meet the
/// previous root's threshold and its own (`repo_trust::next_root`).
fn chain<T: Transport + ?Sized>(t: &mut T, anchor: &[u8; 32], now: u64) -> Result<Vec<Verified<Root>>> {
    let none = || {
        refuse(
            "repository",
            format!(
                "no root metadata file of this repository has the SHA-256 {} (give the fingerprint spam repo create printed)",
                hex(anchor)
            ),
        )
    };
    for version in 1..=MAX_ROOT_STEPS {
        let bytes = match t.fetch(&repository::root_path(version), MAX_ROOT) {
            Ok(bytes) => bytes,
            Err(FetchError::NotFound) => return Err(none()),
            Err(e) => return Err(verification(MetaError::Transport(Role::Root, e))),
        };
        if package::sha256(&bytes) != *anchor {
            continue;
        }
        let envelope = Envelope::parse(&bytes, Role::Root).map_err(verification)?;
        let doc = Root::parse(&envelope.document).map_err(verification)?;
        if doc.header.version != version {
            return Err(verification(MetaError::Version(Role::Root)));
        }
        if !envelope.meets(Role::Root, &doc.root) {
            return Err(verification(MetaError::Signature(Role::Root)));
        }
        repo_trust::clock(now, doc.header.issued).map_err(clock)?;
        let reference = crate::repo_metadata::MetaRef::describe(version, &bytes);
        let mut roots = alloc::vec![Verified { bytes, doc, reference }];
        loop {
            let last = roots.last().ok_or_else(none)?;
            let next = last.doc.header.version + 1;
            let bytes = match t.fetch(&repository::root_path(next), MAX_ROOT) {
                Ok(bytes) => bytes,
                Err(FetchError::NotFound) => return Ok(roots),
                Err(e) => return Err(verification(MetaError::Transport(Role::Root, e))),
            };
            if roots.len() as u64 > MAX_ROOT_STEPS {
                return Err(verification(MetaError::TooManyRoots));
            }
            let accepted = repo_trust::next_root(&last.doc, bytes, next, now).map_err(|e| match e {
                MetaError::Clock => clock(e),
                other => verification(other),
            })?;
            roots.push(accepted);
        }
    }
    Err(none())
}

fn clock(_: MetaError) -> Error {
    refuse(
        "clock",
        "this computer's clock is more than 300 seconds behind the repository's newest metadata; fix the clock before signing".to_string(),
    )
}

/// The base a release extends: `timestamp` (the bytes of `repository.json`, or
/// of `pending/base.json`), its snapshot and its targets, verified under `root`
/// with the client's rules except expiry.
fn base<T: Transport + ?Sized>(t: &mut T, root: &Verified<Root>, timestamp: Vec<u8>, now: u64) -> Result<Base> {
    let name = root.doc.header.repository.clone();
    let timestamp: Verified<crate::repo_metadata::Timestamp> =
        repo_trust::verify(timestamp, &root.doc.timestamp, &name).map_err(verification)?;
    let listed = timestamp.doc.snapshot;
    let snapshot: Verified<crate::repo_metadata::Snapshot> = repo_trust::bound(t, &repository::snapshot_path(listed.version), &listed, Role::Snapshot, &root.doc.snapshot, &name)
        .map_err(verification)?;
    let listed = snapshot.doc.targets;
    let targets: Verified<Targets> = repo_trust::bound(t, &repository::targets_path(listed.version), &listed, Role::Targets, &root.doc.targets, &name)
        .map_err(verification)?;
    let newest = [
        root.doc.header.issued,
        timestamp.doc.header.issued,
        snapshot.doc.header.issued,
        targets.doc.header.issued,
    ]
    .into_iter()
    .max()
    .unwrap_or(0);
    repo_trust::clock(now, newest).map_err(clock)?;
    Ok(Base { root: root.clone(), timestamp, snapshot, targets })
}

/// What a command starts from: the verified base (None for a pending `create`),
/// the pending release if there is one, and the newest root file in place.
struct Start {
    base: Option<Base>,
    pending: Option<Release>,
    newest: Option<Verified<Root>>,
}

fn pending_error(path: &str) -> Error {
    refuse(
        "pending",
        format!(
            "a release is pending in {}/pending (an incomplete or interrupted command): finish it with spam repo sign {} --root-sha256 HEX [--signing-key FILE …] first (spam repo sign shows what it still needs)",
            path, path
        ),
    )
}

impl Opened {
    fn start(&self, anchor: &[u8; 32], now: u64) -> Result<Start> {
        let mut t = self.transport()?;
        let Some((release, base_bytes)) = self.read_pending()? else {
            let roots = chain(&mut t, anchor, now)?;
            let newest = roots.last().cloned().ok_or(Error::Invalid("root chain"))?;
            let timestamp = match t.fetch(repository::TIMESTAMP_PATH, MAX_TIMESTAMP) {
                Ok(bytes) => bytes,
                Err(FetchError::NotFound) => return Err(verification(MetaError::Missing(Role::Timestamp))),
                Err(e) => return Err(verification(MetaError::Transport(Role::Timestamp, e))),
            };
            let base = base(&mut t, &newest, timestamp, now)?;
            // Versioned files beyond the current ones belong to an interrupted,
            // foreign or rolled-back release: refuse to reuse their versions.
            for role in [Role::Targets, Role::Snapshot] {
                let v = match role {
                    Role::Targets => base.targets.doc.header.version,
                    _ => base.snapshot.doc.header.version,
                };
                // At the largest version no newer file can exist (review round 4, P3).
                let Some(next) = v.checked_add(1) else {
                    continue;
                };
                let path = if role == Role::Targets { repository::targets_path(next) } else { repository::snapshot_path(next) };
                if self.exists(&path) {
                    return Err(refuse(
                        "repository",
                        format!(
                            "{} exists but repository.json does not reference it: an interrupted or foreign release, or repository.json was rolled back; nothing was signed (move it away only if no client can have seen it)",
                            path
                        ),
                    ));
                }
            }
            return Ok(Start { base: Some(base), pending: None, newest: Some(newest) });
        };
        let check = |t: &mut LocalDirectory, base: Option<&Base>| {
            publish::check_pending(&release, base, &mut |added| match added {
                publish::Addition::Recipe(entry) => {
                    let bad = || refuse("untrusted", format!("the pending recipe {} {} does not verify", entry.name, entry.version));
                    let bytes = t.fetch(&entry.path(), entry.length as usize).map_err(|_| bad())?;
                    recipe_archive::verify_target(&bytes, entry).map(|_| ()).map_err(|_| bad())
                }
                publish::Addition::Package(entry) => repository::fetch_package(t, entry).map(|_| ()).map_err(|e| {
                    refuse(
                        "untrusted",
                        format!("the archive of the pending entry {} {} does not verify: {}", entry.name, entry.version, repo_config::describe(e)),
                    )
                })
            })
        };
        let Some(base_bytes) = base_bytes else {
            // A pending `create`: its root file must be complete and is the anchor.
            let root = release.files.get(&Role::Root).cloned().ok_or_else(|| pending_error(&self.path))?;
            if package::sha256(&root) != *anchor {
                return Err(refuse(
                    "repository",
                    format!(
                        "the root metadata of the repository being created in {}/pending does not have the SHA-256 {} (give the fingerprint spam repo create printed)",
                        self.path,
                        hex(anchor)
                    ),
                ));
            }
            if !release.complete_role(None, Role::Root) {
                return Err(refuse("repository", "the pending repository's root metadata is not complete".to_string()));
            }
            match t.fetch(&repository::root_path(1), MAX_ROOT) {
                Ok(live) if live != root => return Err(verification(MetaError::Binding(Role::Root))),
                Err(e) if e != FetchError::NotFound => return Err(verification(MetaError::Transport(Role::Root, e))),
                _ => {}
            }
            if self.exists(&repository::root_path(2)) {
                return Err(verification(MetaError::Version(Role::Root)));
            }
            check(&mut t, None)?;
            let doc = Root::parse(&Envelope::parse(&root, Role::Root).map_err(verification)?.document).map_err(verification)?;
            let reference = crate::repo_metadata::MetaRef::describe(1, &root);
            return Ok(Start {
                base: None,
                newest: Some(Verified { bytes: root, doc, reference }),
                pending: Some(release),
            });
        };
        let roots = chain(&mut t, anchor, now)?;
        let plan = &release.plan;
        let base_root = roots.iter().find(|r| r.doc.header.version == plan.root).cloned().ok_or_else(|| {
            refuse(
                "repository",
                format!(
                    "the pending release extends root version {}: give the fingerprint of that root or an older one",
                    plan.root
                ),
            )
        })?;
        let newest = roots.last().cloned().ok_or(Error::Invalid("root chain"))?;
        if newest.doc.header.version != plan.root
            && !(newest.doc.header.version == plan.root + 1 && release.files.get(&Role::Root) == Some(&newest.bytes))
        {
            return Err(refuse("repository", "a newer root than the pending release's is in place; the release cannot be used".to_string()));
        }
        if Some(package::sha256(&base_bytes)) != plan.base {
            return Err(refuse("repository", "pending/base.json is not the file the release was made from".to_string()));
        }
        let live = t.fetch(repository::TIMESTAMP_PATH, MAX_TIMESTAMP).ok();
        if live.as_ref() != Some(&base_bytes) && live.as_ref() != release.files.get(&Role::Timestamp) {
            return Err(refuse(
                "repository",
                "repository.json changed since the pending release was made (it is neither the release's base nor its new timestamp)".to_string(),
            ));
        }
        let base = base(&mut t, &base_root, base_bytes, now)?;
        check(&mut t, Some(&base))?;
        Ok(Start { base: Some(base), pending: Some(release), newest: Some(newest) })
    }
}

/// What a publisher command did, for the CLI's output.
pub struct Report {
    pub repository: String,
    pub directory: String,
    /// The release is in place (clients see it).
    pub committed: bool,
    pub status: Vec<Status>,
    pub added: Vec<Target>,
    pub recipes: Vec<RecipeTarget>,
    /// The removal records this run added (`spam repo unpublish`, D-130).
    pub unpublished: Vec<Removed>,
    /// The fingerprint to hand out: the SHA-256 of the newest root file in
    /// place after the command (for an uncommitted `create`, of its complete
    /// root file, which becomes `metadata/root/1.json`), and its version.
    pub root_sha256: [u8; 32],
    pub root_version: u64,
    pub removed: Vec<String>,
}

/// The repository as a client would read it: the directory, with some files
/// replaced (`put`) or absent (`hide`).
struct View<'a> {
    inner: &'a mut LocalDirectory,
    put: BTreeMap<String, Vec<u8>>,
    hide: Vec<String>,
}

impl Transport for View<'_> {
    fn fetch(&mut self, path: &str, max: usize) -> core::result::Result<Vec<u8>, FetchError> {
        if self.hide.iter().any(|h| h == path) {
            return Err(FetchError::NotFound);
        }
        match self.put.get(path) {
            Some(bytes) if bytes.len() > max => Err(FetchError::TooLarge),
            Some(bytes) => Ok(bytes.clone()),
            None => self.inner.fetch(path, max),
        }
    }
}

/// Where the release's file of `role` goes; None for a role without a next
/// version (`Release::exhausted` refuses those before any file is placed).
fn file_path(release: &Release, base: Option<&Base>, role: Role) -> Option<String> {
    let v = release.version(base, role)?;
    Some(match role {
        Role::Root => repository::root_path(v),
        Role::Targets => repository::targets_path(v),
        Role::Snapshot => repository::snapshot_path(v),
        Role::Timestamp => repository::TIMESTAMP_PATH.to_string(),
    })
}

/// A reader's refusal of the assembled release, as the publisher's error: an
/// expired role is named with its date and what to do (the stored document of a
/// pending release cannot be re-dated: it is given up by removing `pending`, and
/// the `leftovers` it already wrote, as the owners decided, and made again; a
/// role the release does not renew needs its own date), anything else is
/// `repository`.
fn reader_refusal(e: MetaError, release: &Release, base: Option<&Base>, path: &str, leftovers: &[String]) -> Error {
    if let MetaError::Expired(role) = e {
        let in_release = release.files.get(&role).and_then(|b| {
            let doc = Envelope::parse(b, role).ok()?.document;
            json_expires(&doc)
        });
        let in_base = base.map(|b| match role {
            Role::Root => b.root.doc.header.expires,
            Role::Timestamp => b.timestamp.doc.header.expires,
            Role::Snapshot => b.snapshot.doc.header.expires,
            Role::Targets => b.targets.doc.header.expires,
        });
        // Versioned files the release already wrote (an interruption after
        // `targets-written` or `snapshot-written`): nothing references them, and
        // every later command refuses while they are there (`Opened::start`).
        let also = if leftovers.is_empty() {
            String::new()
        } else {
            let files: Vec<String> = leftovers.iter().map(|f| format!("{}/{}", path, f)).collect();
            format!(
                " and {} (written by this release; repository.json never referenced them, so no client has read them)",
                files.join(" and ")
            )
        };
        return match in_release {
            Some(at) => refuse(
                "expired",
                format!(
                    "the release cannot be put in place: its {} metadata expired at {} while the release waited for signatures, and clients refuse expired metadata; nothing was changed. A signed document cannot be re-dated: remove {}/pending{} and run the command again with new dates",
                    role.name(),
                    crate::date::format(at),
                    path,
                    also
                ),
            ),
            None => refuse(
                "expired",
                format!(
                    "the release cannot be put in place: the repository's {} metadata expired at {} and this release does not renew it, so clients would refuse the result; nothing was changed. Renew it too (--expires {}=DATE)",
                    role.name(),
                    in_base.map(crate::date::format).unwrap_or_default(),
                    role.name()
                ),
            ),
        };
    }
    refuse(
        "repository",
        format!(
            "the release would not be accepted by clients ({}); nothing was changed",
            repo_config::describe(e)
        ),
    )
}

/// The `expires` member of a document's JSON text.
fn json_expires(document: &str) -> Option<u64> {
    crate::json::parse(document.as_bytes()).ok()?.get("expires")?.as_u64()
}

/// The header of the release's document of `role`, if it has one.
fn release_header(release: &Release, role: Role) -> Option<crate::repo_metadata::Header> {
    release.files.get(&role).and_then(|bytes| publish::header_of(role, bytes))
}

/// When the newest document of the release or of its base was created: the
/// largest `issued` among them (signatures added later do not change it). The
/// command that started the commit read the release with the clients' code at a
/// later time and found nothing expired, so at this time nothing had expired.
fn newest_issued(release: &Release, base: Option<&Base>) -> u64 {
    let mut times: Vec<u64> = ORDER.iter().filter_map(|r| release_header(release, *r)).map(|h| h.issued).collect();
    if let Some(b) = base {
        times.extend([b.root.doc.header.issued, b.timestamp.doc.header.issued, b.snapshot.doc.header.issued, b.targets.doc.header.issued]);
    }
    times.into_iter().max().unwrap_or(0)
}

/// The error after an expired, partly published release was put in place
/// (review round 4): which roles clients now find expired and the renewal that
/// repairs them: a new version of each, and of every role that references one
/// (`publish::closure`, as `repo sign` makes it), signed by each role's keys
/// under the root now in place.
fn renewal(release: &Release, base: Option<&Base>, path: &str, anchor: &str, now: u64) -> Error {
    let mut expired = Vec::new();
    for role in ORDER {
        let at = match (release_header(release, role), base) {
            (Some(h), _) => Some(h.expires),
            (None, Some(b)) => Some(match role {
                Role::Root => b.root.doc.header.expires,
                Role::Timestamp => b.timestamp.doc.header.expires,
                Role::Snapshot => b.snapshot.doc.header.expires,
                Role::Targets => b.targets.doc.header.expires,
            }),
            (None, None) => None,
        };
        if let Some(at) = at.filter(|at| *at <= now) {
            expired.push((role, at));
        }
    }
    let listed: Vec<String> = expired.iter().map(|(r, at)| format!("{} at {}", r.name(), crate::date::format(*at))).collect();
    let renewed = publish::closure(&expired.iter().map(|(r, _)| *r).collect::<Vec<_>>());
    let options: Vec<String> = renewed.iter().map(|r| format!("--expires {}=DATE", r.name())).collect();
    let root = release.new_root(base);
    let keys: Vec<String> = renewed
        .iter()
        .filter_map(|r| {
            let set = root.as_ref()?.keys(*r).clone();
            let listed: Vec<String> = set.keys.iter().map(|k| hex(k)).collect();
            Some(format!("{} ({} of {})", r.name(), set.threshold, listed.join(", ")))
        })
        .collect();
    refuse(
        "expired",
        format!(
            "the pending release was put in place as it was signed, because its publication had already started (clients may already need its files); its metadata has expired ({}), so clients refuse the repository until it is renewed: run spam repo sign {} --root-sha256 {} {} with a --signing-key FILE for the private keys of each role renewed: {}",
            listed.join(", "),
            path,
            anchor,
            options.join(" "),
            keys.join("; ")
        ),
    )
}

/// The last check before anything of a complete release is written or put in
/// place (review round 2, R1 and the maintainer's expiry finding): the repository
/// as it will be is read with the client's own code, `repo_trust::update`, at
/// `now`, (1) by a client that trusts the base release (it walks to any new root,
/// applies recovery and every rollback rule from the base's floors) and (2) by a
/// fresh client added with the publisher's fingerprint. Both must accept it and
/// get usable, unexpired targets. Whatever the pending area held, nothing reaches
/// clients unless readers accept it. Returns the readers' refusal, if any; the
/// caller changes nothing after one, except for a published release that only
/// expired (`finish`), whose signed files are put in place as they are.
fn refused_by_readers(repo: &Opened, base: Option<&Base>, release: &Release, anchor: &[u8; 32], now: u64) -> Result<Option<MetaError>> {
    let mut inner = repo.transport()?;
    Ok(read_as_clients(&mut inner, base, release, anchor, now).err())
}

fn read_as_clients(inner: &mut LocalDirectory, base: Option<&Base>, release: &Release, anchor: &[u8; 32], now: u64) -> core::result::Result<(), MetaError> {
    let name = release.plan.repository.clone();
    let mut put = BTreeMap::new();
    for (role, bytes) in &release.files {
        put.insert(file_path(release, base, *role).ok_or(MetaError::Version(*role))?, bytes.clone());
    }
    if let Some(b) = base {
        put.entry(repository::TIMESTAMP_PATH.to_string()).or_insert_with(|| b.timestamp.bytes.clone());
        // The client at the base release: what it trusted when the base was new.
        let then = [
            b.root.doc.header.issued,
            b.timestamp.doc.header.issued,
            b.snapshot.doc.header.issued,
            b.targets.doc.header.issued,
        ]
        .into_iter()
        .max()
        .unwrap_or(0);
        let mut old = View {
            inner: &mut *inner,
            put: [(repository::TIMESTAMP_PATH.to_string(), b.timestamp.bytes.clone())].into_iter().collect(),
            hide: release.files.keys().filter_map(|r| file_path(release, base, *r)).filter(|p| p != repository::TIMESTAMP_PATH).collect(),
        };
        let anchored = repo_trust::bootstrap(&name, &package::sha256(&b.root.bytes), &mut old, then)?;
        let at_base = repo_trust::update(&anchored, &mut old, then).state;
        let mut new = View { inner: &mut *inner, put: put.clone(), hide: Vec::new() };
        let update = repo_trust::update(&at_base, &mut new, now);
        update.result?;
        update.state.targets(now)?;
    }
    let mut new = View { inner, put, hide: Vec::new() };
    let fresh = repo_trust::bootstrap(&name, anchor, &mut new, now)?;
    let update = repo_trust::update(&fresh, &mut new, now);
    update.result?;
    update.state.targets(now)?;
    Ok(())
}

/// What every publisher command signs with, and when.
pub struct Signing<'a> {
    /// The expiry date given for each document this run creates.
    pub expires: &'a BTreeMap<Role, u64>,
    /// The signing keys read for this run.
    pub seeds: &'a [&'a Seed],
    /// The current time: `issued` of new documents, expiry and clock checks.
    pub now: u64,
    /// The checkpoint hook (fault injection in tests; `no_fault` otherwise).
    pub hook: Hook,
}

/// The one key change of `rotate-key`: in `role`, `old` is replaced by `new`.
pub struct KeyChange {
    pub role: Role,
    pub old: Key,
    pub new: Key,
}

/// What the commands share: signs what the run can, writes the archives and the
/// pending release, and commits once every threshold is met. `anchor` is the
/// publisher's fingerprint (None for `create`, whose own root is the anchor).
fn finish(
    repo: &Opened,
    start: Start,
    fresh: Option<Release>,
    create: &Create,
    archives: &[(String, &[u8])],
    anchor: Option<&[u8; 32]>,
    signing: &Signing,
) -> Result<Report> {
    let (seeds, hook) = (signing.seeds, signing.hook);
    let base = start.base.as_ref();
    let (mut release, new) = match (fresh, start.pending) {
        (Some(r), _) => (r, true),
        (None, Some(r)) => (r, false),
        (None, None) => return Err(Error::Invalid("no release")),
    };
    let changed = publish::sign(&mut release, base, create, seeds)?;
    if new {
        let first = release.plan.roles.iter().find(|r| **r != Role::Root);
        for role in release.plan.roles.iter().filter(|r| **r == Role::Root).chain(first) {
            if !release.files.contains_key(role) {
                return Err(refuse(
                    "usage",
                    format!("this command must create the new {} metadata (--expires {}=DATE)", role.name(), role.name()),
                ));
            }
        }
    }
    if new && release.plan.base.is_none() && !release.complete_role(base, Role::Root) {
        return Err(refuse(
            "usage",
            "spam repo create needs the signing keys of the whole root threshold in one run: the root file's SHA-256 is the repository's fingerprint and changes with every signature".to_string(),
        ));
    }
    let complete = release.complete(base);
    let mut renew = None;
    if complete {
        // `create` has no fingerprint yet: its own root file is the anchor.
        let own = release.files.get(&Role::Root).map(|b| package::sha256(b)).unwrap_or([0; 32]);
        let anchor = anchor.unwrap_or(&own);
        if let Some(e) = refused_by_readers(repo, base, &release, anchor, signing.now)? {
            // Review round 4 (the maintainer's P2): a pending release whose
            // publication has started is not given up when it expires, since
            // clients may already need its signed files (a lost-key rotation's
            // repository.json needs its root). If expiry is the only reason the
            // readers refuse it (they accept it at the time its newest document
            // was created), its files are put in place as they are and the
            // publisher is told to renew. An untouched release is still given up
            // (owners' answer 13).
            let published = matches!(e, MetaError::Expired(_)) && !new && repo.published(&release, base)?;
            if !published {
                let leftovers = if new { Vec::new() } else { repo.written(&release, base)? };
                return Err(reader_refusal(e, &release, base, &repo.path, &leftovers));
            }
            // Defence in depth: no test reaches this refusal. A published release
            // was complete and passed `check_pending` and, when its commit started,
            // the readers at a later time; whoever wrote repository.json without
            // that (someone who can write the directory copying pending files)
            // can only copy a complete release the holders signed, and no such
            // release is known that the readers refuse for a reason other than
            // the time. Should one exist, it is refused here, not put in place.
            if let Some(other) = refused_by_readers(repo, base, &release, anchor, newest_issued(&release, base))? {
                return Err(reader_refusal(other, &release, base, &repo.path, &[]));
            }
            renew = Some(hex(anchor));
        }
    }
    for (name, bytes) in archives {
        // Paths are derived locally from digests, never from CLI operands.
        let (dir, leaf) = name.split_once('/').ok_or(Error::Invalid("archive path"))?;
        repo.put(&[dir], leaf, bytes)?;
        hook("archive-written")?;
    }
    let base_bytes = base.map(|b| b.timestamp.bytes.clone());
    if new {
        repo.write_pending(&release, base_bytes.as_deref(), hook)?;
    } else {
        repo.update_pending(&release, &changed, hook)?;
    }
    let committed = complete;
    if committed {
        repo.commit(&release, base, hook)?;
    }
    if let Some(anchor) = renew {
        return Err(renewal(&release, base, &repo.path, &anchor, signing.now));
    }
    let (root_sha256, root_version) = match (committed || release.plan.base.is_none(), release.files.get(&Role::Root)) {
        (true, Some(bytes)) => (package::sha256(bytes), release.next(base, Role::Root)?),
        _ => start
            .newest
            .as_ref()
            .map(|r| (package::sha256(&r.bytes), r.doc.header.version))
            .unwrap_or(([0; 32], 0)),
    };
    // Every entry the release adds or removes, whichever command made it
    // (review finding P2-1): a holder who signs or completes someone else's
    // pending release sees what it changes.
    let (added, unpublished, recipes) = publish::changes(&release, base);
    Ok(Report {
        repository: release.plan.repository.clone(),
        directory: repo.path.clone(),
        committed,
        status: release.status(base),
        added,
        recipes,
        unpublished,
        root_sha256,
        root_version,
        removed: repo.removed.clone(),
    })
}

/// Expiry dates must lie in the future (D-116 open question: the conservative
/// reading of "the publisher decides" refuses metadata that is already expired).
fn future(expires: &BTreeMap<Role, u64>, now: u64) -> Result<()> {
    for (role, &at) in expires {
        if at <= now {
            return Err(refuse(
                "invalid",
                format!("the expiry date of the {} metadata ({}) is not in the future", role.name(), crate::date::format(at)),
            ));
        }
    }
    Ok(())
}

/// The role keys and thresholds of a new repository.
pub struct NewRoles {
    pub keys: BTreeMap<Role, (Vec<Key>, u64)>,
}

/// `spam repo create DIR --name NAME …`: a new repository with root version 1 and
/// an empty release (targets, snapshot and timestamp version 1).
pub fn create(repo: &Opened, name: &str, roles: &NewRoles, signing: &Signing) -> Result<Report> {
    let (expires, now) = (signing.expires, signing.now);
    future(expires, now)?;
    if !repo.empty()? {
        return Err(refuse(
            "exists",
            format!("{} is not empty: spam repo create writes only into a new or empty directory", repo.path),
        ));
    }
    let keys = |role: Role| -> Result<crate::repo_metadata::RoleKeys> {
        let (keys, threshold) = roles.keys.get(&role).cloned().ok_or_else(|| refuse("usage", format!("no --role-key {}=FILE given", role.name())))?;
        Ok(crate::repo_metadata::RoleKeys { keys, threshold })
    };
    let header = crate::repo_metadata::Header { repository: name.to_string(), version: 1, issued: now, expires: now + 1 };
    let root = Root {
        header: header.clone(),
        root: keys(Role::Root)?,
        timestamp: keys(Role::Timestamp)?,
        snapshot: keys(Role::Snapshot)?,
        targets: keys(Role::Targets)?,
    };
    if publish::shares_keys(&root) {
        return Err(refuse(
            "invalid",
            "one key is given for several roles: each role needs its own keys (D-116 open question)".to_string(),
        ));
    }
    let plan = Plan { repository: name.to_string(), base: None, root: 0, roles: ORDER.to_vec() };
    let make = Create {
        issued: now,
        expires: expires.clone(),
        root: Some(root),
        targets: Some(Targets { header, packages: Vec::new(), recipes: Vec::new(), unread: Vec::new(), removed: Vec::new() }),
    };
    let start = Start { base: None, pending: None, newest: None };
    finish(repo, start, Some(Release::new(plan)), &make, &[], None, signing)
}

/// Builds the targets entry of an archive from the archive itself
/// (`repository::describe`): it must verify with one of `keys`, and only that
/// key is listed as its publisher key.
pub fn entry_for(archive: &[u8], keys: &[Key]) -> Result<Target> {
    let path = publish::archive_path(&package::sha256(archive));
    for key in keys {
        match repository::describe(archive, &path, core::slice::from_ref(key)) {
            Ok(entry) if !publish::own_architectures_valid(&entry) => {
                return Err(refuse(
                    "invalid",
                    format!(
                        "the archive's architecture list ({}) names an architecture twice or any together with others, which repository metadata does not allow",
                        entry.architecture.join(", ")
                    ),
                ))
            }
            Ok(entry) => return Ok(entry),
            Err(MetaError::PackageKey) => continue,
            Err(e) => return Err(refuse("untrusted", repo_config::describe(e))),
        }
    }
    Err(refuse("untrusted", "the archive is not signed by any --publisher-key given".to_string()))
}

/// `spam repo publish DIR FILE.slpkg …`: new targets with the archives' entries
/// (and, when given their dates, snapshot and timestamp).
pub fn publish(repo: &Opened, anchor: &[u8; 32], archives: Vec<(Target, Vec<u8>)>, signing: &Signing) -> Result<Report> {
    publish_with_recipes(repo, anchor, archives, Vec::new(), signing)
}

/// Only a verified archive can supply a recipe entry to a fresh release.
pub(crate) struct RecipeArchive(RecipeTarget, Vec<u8>);

pub(crate) fn recipe_for(bytes: Vec<u8>, keys: &[Key]) -> Result<RecipeArchive> {
    for key in keys {
        match recipe_archive::verify(&bytes, core::slice::from_ref(key)) {
            Ok(verified) => {
                let recipe = verified.recipe;
                let target = RecipeTarget {
                    name: recipe.name,
                    version: recipe.version,
                    architecture: recipe.target,
                    length: bytes.len() as u64,
                    sha256: package::sha256(&bytes),
                    keys: alloc::vec![*key],
                };
                return Ok(RecipeArchive(target, bytes));
            }
            Err(recipe_archive::Error::Signature) => continue,
            Err(_) => return Err(refuse("untrusted", "invalid recipe archive".to_string())),
        }
    }
    Err(refuse("untrusted", "the recipe is not signed by any --publisher-key given".to_string()))
}

pub(crate) fn publish_with_recipes(
    repo: &Opened, anchor: &[u8; 32], archives: Vec<(Target, Vec<u8>)>, recipes: Vec<RecipeArchive>, signing: &Signing,
) -> Result<Report> {
    let (expires, now) = (signing.expires, signing.now);
    future(expires, now)?;
    let start = repo.start(anchor, now)?;
    if start.pending.is_some() {
        return Err(pending_error(&repo.path));
    }
    let base = start.base.as_ref().ok_or(Error::Invalid("base"))?;
    let mut targets = base.targets.doc.clone();
    for (entry, _) in &archives {
        // Owners' answer 154.a (D-130): a removed name and version is never
        // published again, on any architecture.
        if let Some(gone) = targets.removal(&entry.name, &entry.version) {
            return Err(refuse(
                "exists",
                format!(
                    "{} {} was removed from the repository ({}) and a removed name and version is never published again; publish another version",
                    gone.name, gone.version, gone.reason
                ),
            ));
        }
        if let Some(old) = targets.packages.iter().find(|e| publish::clash(e, entry)) {
            return Err(refuse(
                "exists",
                format!(
                    "{} {} is already in the repository for {} and this archive is {} {} for {}: one version (build metadata aside) may be published once per architecture, any overlaps every architecture; a published version is never replaced (D-116 open question)",
                    old.name,
                    old.version,
                    old.architecture.join(", "),
                    entry.name,
                    entry.version,
                    entry.architecture.join(", ")
                ),
            ));
        }
        targets.packages.push(entry.clone());
    }
    let mut files: Vec<_> = archives.iter().map(|(entry, data)| (publish::archive_path(&entry.sha256), data.as_slice())).collect();
    for RecipeArchive(entry, data) in &recipes {
        if !publish::paired(&targets, entry) {
            return Err(refuse("invalid", format!("recipe {} {} needs a matching binary for {}", entry.name, entry.version, entry.architecture)));
        }
        if targets.recipes.iter().any(|r| r.name == entry.name && r.version == entry.version
            && (r.architecture == entry.architecture || r.architecture == "any" || entry.architecture == "any")) {
            return Err(refuse("exists", format!("recipe {} {} overlaps an existing recipe", entry.name, entry.version)));
        }
        files.push((entry.path(), data.as_slice()));
        targets.recipes.push(entry.clone());
    }
    let plan = Plan {
        repository: base.root.doc.header.repository.clone(),
        base: Some(package::sha256(&base.timestamp.bytes)),
        root: base.root.doc.header.version,
        roles: publish::closure(&[Role::Targets]),
    };
    let make = Create { issued: now, expires: expires.clone(), root: None, targets: Some(targets) };
    finish(repo, start, Some(Release::new(plan)), &make, &files, Some(anchor), signing)
}

/// What `spam repo unpublish` removes (D-130): the operands, the reason stored
/// with each removal, and whether removing what other entries depend on is
/// allowed (`--ignore-dependents`).
pub struct Removal<'a> {
    pub operands: &'a [publish::Unpublish],
    pub reason: &'a str,
    pub dependents: bool,
}

/// `spam repo unpublish DIR NAME[@VERSION] …` (D-130): new targets without the
/// matching entries and with a removal record for each (and, when given their
/// dates, snapshot and timestamp), signed and committed exactly as `publish`
/// does (owners' answer 157.a). The archives stay in `packages/` until
/// `spam repo clean` (answer 153.c).
pub fn unpublish(repo: &Opened, anchor: &[u8; 32], removal: &Removal, signing: &Signing) -> Result<Report> {
    let (expires, now) = (signing.expires, signing.now);
    future(expires, now)?;
    let start = repo.start(anchor, now)?;
    if start.pending.is_some() {
        return Err(pending_error(&repo.path));
    }
    let base = start.base.as_ref().ok_or(Error::Invalid("base"))?;
    // The report's `unpublished` comes from the release itself (`publish::changes`).
    let (targets, _) = publish::unpublished(&base.targets.doc, removal.operands, removal.reason, removal.dependents)?;
    let plan = Plan {
        repository: base.root.doc.header.repository.clone(),
        base: Some(package::sha256(&base.timestamp.bytes)),
        root: base.root.doc.header.version,
        roles: publish::closure(&[Role::Targets]),
    };
    let make = Create { issued: now, expires: expires.clone(), root: None, targets: Some(targets) };
    finish(repo, start, Some(Release::new(plan)), &make, &[], Some(anchor), signing)
}

/// The archive digests `spam repo clean` may delete (D-130): those of removal
/// records that no current package entry has and no skipped entry mentions,
/// each once, in record order.
pub fn deletable(targets: &Targets) -> Vec<[u8; 32]> {
    let mut out: Vec<[u8; 32]> = Vec::new();
    for record in &targets.removed {
        let digest = hex(&record.sha256);
        let used = targets.packages.iter().any(|p| p.sha256 == record.sha256) || targets.unread.iter().any(|u| u.mentions(&digest));
        if !used && !out.contains(&record.sha256) {
            out.push(record.sha256);
        }
    }
    out
}

/// What `spam repo clean` did.
pub struct Cleaned {
    pub repository: String,
    pub directory: String,
    /// Archive files deleted under packages/ and recipes/.
    pub deleted: Vec<String>,
    /// Unsafe entries or recipes whose bytes could not be confirmed.
    pub left: Vec<String>,
    /// Leftovers of interrupted runs removed when the directory was opened.
    pub removed: Vec<String>,
}

// Removal records identify binaries only. Recover the exact recipe digest
// from an older targets document signed under the *current* targets policy.
// Never infer withdrawal from the absence of a digest in current metadata.
fn withdrawn_recipes(repo: &Opened, base: &Base, dir: &Fd) -> Result<BTreeSet<[u8; 32]>> {
    let current = &base.targets.doc;
    let mut found = BTreeSet::new();
    if current.removed.is_empty() {
        return Ok(found);
    }
    let mut candidates = BTreeSet::new();
    for leaf in dir.children("recipes")? {
        if let Some(hash) = leaf.strip_suffix(".slrecipe").and_then(repo_config::digest) {
            candidates.insert(hash);
        }
    }
    for r in &current.recipes { candidates.remove(&r.sha256); }
    for p in &current.packages { candidates.remove(&p.sha256); }
    if !current.unread.is_empty() {
        candidates.retain(|d| {
            let digest = hex(d);
            !current.unread.iter().any(|u| u.mentions(&digest))
        });
    }
    if candidates.is_empty() { return Ok(found); }
    let Some(history) = repo.sub(&["metadata", "targets"], false)? else { return Ok(found) };
    let mut versions: Vec<u64> = history.children("metadata/targets")?.iter()
        .filter_map(|s| s.strip_suffix(".json")?.parse().ok())
        .filter(|v| *v > 0 && *v < current.header.version).collect();
    versions.sort_unstable();
    versions.dedup();
    let removed: BTreeSet<_> = current.removed.iter()
        .map(|r| (&r.name, &r.version, &r.architecture, r.sha256)).collect();
    for version in versions.into_iter().rev() {
        let leaf = format!("{}.json", version);
        let Ok(bytes) = history.read(&leaf, crate::repo_metadata::MAX_TARGETS, false) else { continue };
        let Ok(old) = repo_trust::verify::<Targets>(bytes, &base.root.doc.targets, &current.header.repository) else { continue };
        if old.doc.header.version != version { continue; }
        let mut pairs = BTreeSet::new();
        for p in &old.doc.packages {
            if removed.contains(&(&p.name, &p.version, &p.architecture, p.sha256)) {
                for arch in &p.architecture {
                    pairs.insert((&p.name, &p.version, arch.as_str()));
                }
            }
        }
        for r in &old.doc.recipes {
            if (pairs.contains(&(&r.name, &r.version, r.architecture.as_str()))
                || pairs.contains(&(&r.name, &r.version, "any"))) && candidates.remove(&r.sha256) {
                found.insert(r.sha256);
            }
        }
        if candidates.is_empty() { break; }
    }
    Ok(found)
}

/// `spam repo clean DIR --root-sha256 HEX` (D-130, owners' answer 153.c): the
/// separate, explicit step that deletes the archives of removed entries. The
/// repository is verified from the fingerprint as by every publisher command;
/// only `packages/<SHA-256>.slpkg` files whose SHA-256 a signed removal record
/// names and no current entry (package or unread) names are deleted, one
/// `unlink` and a directory sync each (checkpoint `archive-removed`). Also
/// clean historical pairs proven by withdrawn_recipes. Nothing
/// else is touched: no metadata changes and no key is needed. Refused while a
/// release is pending.
pub fn clean(repo: &Opened, anchor: &[u8; 32], now: u64, hook: Hook) -> Result<Cleaned> {
    let start = repo.start(anchor, now)?;
    if start.pending.is_some() {
        return Err(pending_error(&repo.path));
    }
    let base = start.base.as_ref().ok_or(Error::Invalid("base"))?;
    let targets = &base.targets.doc;
    let mut cleaned = Cleaned {
        repository: base.root.doc.header.repository.clone(),
        directory: repo.path.clone(),
        deleted: Vec::new(),
        left: Vec::new(),
        removed: repo.removed.clone(),
    };
    if let Some(recipes) = repo.sub(&["recipes"], false)? {
        for hash in withdrawn_recipes(repo, base, &recipes)? {
            let leaf = format!("{}.slrecipe", hex(&hash));
            let shown = format!("recipes/{}", leaf);
            let st = fs::lstat(&recipes, &leaf)?;
            if st.st_mode & ffi::S_IFMT != ffi::S_IFREG || st.st_nlink != 1
                || !recipes.read(&leaf, package::MAX_PACKAGE, false).is_ok_and(|b| package::sha256(&b) == hash)
            {
                cleaned.left.push(shown);
                continue;
            }
            let again = fs::lstat(&recipes, &leaf)?;
            if (again.st_dev, again.st_ino, again.st_nlink) != (st.st_dev, st.st_ino, 1) {
                cleaned.left.push(shown);
                continue;
            }
            recipes.unlink(&leaf).map_err(|e| io(&shown, e))?;
            recipes.sync()?;
            cleaned.deleted.push(shown);
            hook("archive-removed")?;
        }
    }
    let Some(packages) = repo.sub(&["packages"], false)? else { return Ok(cleaned) };
    for sha256 in deletable(targets) {
        let digest = hex(&sha256);
        let leaf = format!("{}.slpkg", digest);
        let shown = format!("packages/{}", leaf);
        match fs::lstat(&packages, &leaf) {
            Err(Error::Io(ffi::ENOENT)) => {}
            Ok(st) if st.st_mode & ffi::S_IFMT == ffi::S_IFREG => {
                packages.unlink(&leaf).map_err(|e| io(&shown, e))?;
                packages.sync()?;
                cleaned.deleted.push(shown);
                hook("archive-removed")?;
            }
            Ok(_) => cleaned.left.push(shown),
            Err(e) => return Err(io(&shown, e)),
        }
    }
    Ok(cleaned)
}

/// `spam repo sign DIR`: with a pending release, adds signatures and creates the
/// documents whose dates are given, committing once complete; without one,
/// renews the roles whose expiry dates are given (new versions, same content).
pub fn sign(repo: &Opened, anchor: &[u8; 32], signing: &Signing) -> Result<Report> {
    let (expires, now) = (signing.expires, signing.now);
    future(expires, now)?;
    let start = repo.start(anchor, now)?;
    if start.pending.is_some() {
        let make = Create { issued: now, expires: expires.clone(), root: None, targets: None };
        return finish(repo, start, None, &make, &[], Some(anchor), signing);
    }
    if expires.is_empty() {
        return Err(refuse(
            "usage",
            "nothing to sign: no release is pending; to renew metadata give --expires ROLE=DATE for each role to re-sign".to_string(),
        ));
    }
    let base = start.base.as_ref().ok_or(Error::Invalid("base"))?;
    let roles: Vec<Role> = expires.keys().copied().collect();
    let plan = Plan {
        repository: base.root.doc.header.repository.clone(),
        base: Some(package::sha256(&base.timestamp.bytes)),
        root: base.root.doc.header.version,
        roles: publish::closure(&roles),
    };
    let make = Create {
        issued: now,
        expires: expires.clone(),
        root: plan.roles.contains(&Role::Root).then(|| base.root.doc.clone()),
        targets: plan.roles.contains(&Role::Targets).then(|| base.targets.doc.clone()),
    };
    finish(repo, start, Some(Release::new(plan)), &make, &[], Some(anchor), signing)
}

/// `spam repo rotate-key DIR --role ROLE --old OLD --new NEW`: root version N+1
/// with OLD replaced by NEW in ROLE (threshold unchanged); for another role than
/// root, that role's metadata (and what references it) re-signed under the old
/// and the new keys.
pub fn rotate(repo: &Opened, anchor: &[u8; 32], change: &KeyChange, signing: &Signing) -> Result<Report> {
    let (expires, now) = (signing.expires, signing.now);
    let (role, old, new) = (change.role, &change.old, &change.new);
    future(expires, now)?;
    let start = repo.start(anchor, now)?;
    if start.pending.is_some() {
        return Err(pending_error(&repo.path));
    }
    let base = start.base.as_ref().ok_or(Error::Invalid("base"))?;
    let root = publish::rotated(&base.root.doc, role, old, new)?;
    let plan = Plan {
        repository: base.root.doc.header.repository.clone(),
        base: Some(package::sha256(&base.timestamp.bytes)),
        root: base.root.doc.header.version,
        roles: publish::closure(&[Role::Root, role]),
    };
    let make = Create {
        issued: now,
        expires: expires.clone(),
        root: Some(root),
        targets: plan.roles.contains(&Role::Targets).then(|| base.targets.doc.clone()),
    };
    finish(repo, start, Some(Release::new(plan)), &make, &[], Some(anchor), signing)
}

/// The text of a role list for messages.
pub fn role_list(roles: &[Role]) -> String {
    roles.iter().map(|r| r.name()).collect::<Vec<_>>().join(", ")
}
