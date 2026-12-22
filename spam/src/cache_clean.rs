//! `spam cache clean` (Stage 8 #12 part 7, D-138; owners' answer 5 of
//! 2026-12-06: it removes downloaded archives and build caches only).
//!
//! `STATE/cache/` (cache.rs) holds verified archives named `<SHA-256>.slpkg`
//! and `.tmp-<32 hex>` files of an interrupted write; both are copies a
//! repository serves again, and this command removes them. Nothing else is
//! touched: not `repositories/` (trusted metadata and its rollback protection),
//! `store/`, `profiles/` (generations, pending pointers, link records), keys or
//! the lock, or the `STATE/build/` work area. In private scopes also inspect
//! build-cache under its own directory lock before deleting from either cache.
//!
//! Every entry is inspected before anything is removed. One entry that is not
//! what spam writes (another name, a symbolic link, a hard link, a directory, a
//! device, a FIFO or a socket, another owner, or an archive of another mode),
//! or a cache directory that is not a directory of the scope's owner and mode,
//! refuses the whole command (`modified`) and nothing is removed.
//!
//! Removal holds the scope lock, which every writer of the download cache holds (an
//! install from its planning to its commit), so no running operation writes the
//! cache meanwhile; a lock-free reader (a dry-run install) that already opened
//! a file keeps reading it, and one that finds it gone reads the repository's
//! copy. Each file goes with one `unlinkat` of its name, which never follows a
//! link, after its device and inode are checked again. A kill leaves some files
//! removed and the others in place, which every command accepts. Checkpoints:
//! `locked` (not in a dry run), `cache-listed` (whenever the cache directory
//! exists), `checked`, one `cache-file-removed` per file, `cache-synced`.
use crate::{
    cache::DIRECTORY,
    database,
    fs::{self, Error, Fd, Policy, Result},
    json::Json,
    repo_config, repos,
    scope::Target,
    store::{self, Hook},
};
use alloc::{
    format,
    string::{String, ToString},
    vec::Vec,
};
use sloplibc::ffi;

/// A file spam writes into the cache.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Kind {
    /// `<SHA-256>.slpkg`: a verified archive.
    Archive,
    /// `.tmp-<32 hex>`: an interrupted write of an archive.
    Interrupted,
}

impl Kind {
    pub fn action(self) -> &'static str {
        match self {
            Self::Archive => "remove-cached-archive",
            Self::Interrupted => "remove-interrupted-write",
        }
    }
}

/// Classify one cache entry by its name and `lstat` fields; Err says why it is
/// not a file spam wrote. An archive must be a single-link regular file of the
/// scope's owner and file mode; an interrupted write a single-link regular file
/// of the scope's owner (its mode is set after it is created, so a kill can
/// leave the creation mode, as `spam check` accepts).
pub fn classify(
    name: &str,
    mode: u32,
    links: u64,
    owner: u32,
    policy: Policy,
) -> core::result::Result<Kind, &'static str> {
    classify_entry(name, mode, links, owner, policy, false)
}

fn classify_entry(name: &str, mode: u32, links: u64, owner: u32, policy: Policy, build: bool)
    -> core::result::Result<Kind, &'static str>
{
    let interrupted = if build {
        name.strip_prefix(".spam-build-").is_some_and(|h| {
            h.len() == 32 && h.bytes().all(|b| b.is_ascii_hexdigit() && !b.is_ascii_uppercase())
        })
    } else { repos::leftover(name) };
    let kind = if interrupted {
        Kind::Interrupted
    } else if name.strip_suffix(".slpkg").and_then(repo_config::digest).is_some() {
        Kind::Archive
    } else {
        return Err("not a name spam writes into the cache");
    };
    if mode & ffi::S_IFMT != ffi::S_IFREG {
        return Err("not a regular file (a symbolic link, a directory, a device, a FIFO or a socket)");
    }
    if links != 1 {
        return Err("a file with more than one hard link");
    }
    if owner != policy.owner() {
        return Err("owned by another user than the scope's owner");
    }
    if kind == Kind::Archive && mode & 0o7777 != policy.file_mode() {
        return Err("a cached archive without the scope's file mode");
    }
    Ok(kind)
}

/// One file to remove.
pub struct Entry {
    directory: &'static str,
    pub name: String,
    pub kind: Kind,
    pub size: u64,
    device: u64,
    inode: u64,
}

/// The inspected cache of a scope; a real run holds the scope lock until it is
/// dropped.
pub struct Cleaning {
    /// Common base for the summary; plan entries are always state-relative.
    pub path: String,
    pub entries: Vec<Entry>,
    dirs: Vec<(&'static str, String, Fd)>,
    lock: Option<Fd>,
}

/// Open and inspect the scope's cache. A real run (`dry` false) takes the scope
/// lock first (`busy` when it is held); a dry run takes no lock and creates
/// nothing, as every other dry run. A missing state or cache directory is an
/// empty cache.
pub fn prepare(target: &Target, dry: bool, hook: Hook) -> Result<Cleaning> {
    let policy = target.policy();
    if store::reader(policy) {
        return Err(Error::Permission(
            "the system scope's cache can only be cleaned by root".to_string(),
        ));
    }
    let mut cleaning = Cleaning {
        path: target.shown_state(),
        entries: Vec::new(),
        dirs: Vec::new(),
        lock: None,
    };
    if let Some(root) = store::open_root(&target.state, policy, false, target.public)? {
        if !dry {
            cleaning.lock = Some(store::lock(&root, true)?);
            hook("locked")?;
        }
        inspect(&mut cleaning, &root, DIRECTORY, policy, dry, hook)?;
        if policy == Policy::Private {
            inspect(&mut cleaning, &root, "build-cache", policy, dry, hook)?;
        }
    }
    if !cleaning.entries.iter().any(|e| e.directory == "build-cache") {
        cleaning.path.push_str("/cache");
    }
    Ok(cleaning)
}

/// Lock only for reads, publication or cleanup. Never hold this over a script.
pub(crate) fn lock_build(dir: &Fd) -> Result<()> {
    lock_directory(dir, 2) // LOCK_EX: wait even if the script already finished.
}

fn lock_directory(dir: &Fd, operation: i32) -> Result<()> {
    loop {
        // SAFETY: live directory descriptor, exclusive flock with optional LOCK_NB.
        if unsafe { ffi::flock(dir.0, operation) } == 0 {
            return Ok(());
        }
        match ffi::errno() {
            ffi::EINTR => continue,
            ffi::EAGAIN => return Err(Error::Busy),
            n => return Err(Error::Io(n)),
        }
    }
}

fn inspect(cleaning: &mut Cleaning, root: &Fd, directory: &'static str, policy: Policy, dry: bool, hook: Hook) -> Result<()> {
    let build = directory == "build-cache";
    let path = format!("{}/{}", cleaning.path, directory);
    let Some(dir) = open_dir(root, directory, &path, policy)? else { return Ok(()) };
    if build && !dry {
        lock_directory(&dir, 6)?; // LOCK_EX | LOCK_NB: cleanup reports busy.
    }
    let names = match dir.children(&path) {
        Ok(names) => names,
        Err(Error::TooManyEntries(_)) => {
            return Err(repos::error(
                "invalid",
                format!(
                    "{} holds more than 32,768 entries, the most spam reads from one directory; nothing was removed. Move files out of that directory by hand until it holds at most 32,768, then run spam cache clean again; spam check cannot read it either until then (D-138)",
                    path
                ),
            ));
        }
        Err(e) => return Err(e),
    };
    // Between the listing and the inspection of each name (also in a dry run,
    // which holds no lock, so a name may vanish here).
    hook("cache-listed")?;
    for name in names {
        let st = match fs::lstat(&dir, &name) {
            Ok(st) => st,
            // A dry run holds no lock: a writer removed or renamed the name
            // since the listing, so it is not in the cache the run shows.
            // A real run holds the lock every writer of the cache holds, so a
            // vanished name stays an error there.
            Err(Error::Io(ffi::ENOENT)) if dry => continue,
            Err(e) => return Err(e),
        };
        let kind = classify_entry(&name, st.st_mode, st.st_nlink, st.st_uid, policy, build).map_err(|why| {
            Error::Dirty(format!(
                "{}/{} is {}; spam cache clean removes only what spam writes into the cache, so nothing was removed",
                path, name, why
            ))
        })?;
        cleaning.entries.push(Entry {
            directory,
            name,
            kind,
            size: u64::try_from(st.st_size).unwrap_or(0),
            device: st.st_dev,
            inode: st.st_ino,
        });
    }
    cleaning.dirs.push((directory, path, dir));
    Ok(())
}

/// `STATE/cache` when it is a directory of the scope's owner and mode, opened
/// without following a link; None when it does not exist.
fn open_dir(root: &Fd, directory: &str, shown: &str, policy: Policy) -> Result<Option<Fd>> {
    let st = match fs::lstat(root, directory) {
        Ok(st) => st,
        Err(Error::Io(ffi::ENOENT)) => return Ok(None),
        Err(e) => return Err(e),
    };
    let refused = || {
        Error::Dirty(format!(
            "{} is not a directory of the scope's owner and mode (a symbolic link, a file, another owner or mode); nothing was removed",
            shown
        ))
    };
    if st.st_mode & ffi::S_IFMT != ffi::S_IFDIR || st.st_uid != policy.owner() || !policy.dir_ok(st.st_mode) {
        return Err(refused());
    }
    let dir = root.dir(directory)?;
    let opened = dir.stat()?;
    if opened.st_dev != st.st_dev || opened.st_ino != st.st_ino {
        return Err(refused());
    }
    if matches!(policy, Policy::Private) {
        dir.no_access_acl()?;
    }
    Ok(Some(dir))
}

impl Cleaning {
    pub fn bytes(&self) -> u64 {
        let mut total: u64 = 0;
        for e in &self.entries {
            total = total.saturating_add(e.size);
        }
        total
    }

    /// One action per file in name order within each directory.
    pub fn changes(&self) -> Json {
        let mut plan = Vec::new();
        for e in &self.entries {
            plan.push(database::object(&[
                ("action", Json::String(if e.directory == "build-cache" && e.kind == Kind::Archive {
                    "remove-cached-build"
                } else { e.kind.action() }.to_string())),
                ("path", Json::String(format!("{}/{}", e.directory, e.name))),
                ("size", Json::from_u64(e.size)),
            ]));
        }
        Json::Array(plan)
    }

    /// Remove the inspected files (the scope lock is held). A file whose device
    /// or inode changed since the inspection is refused and stays.
    pub fn apply(&self, hook: Hook) -> Result<()> {
        if self.lock.is_none() {
            return Err(Error::Invalid("cache clean without the scope lock"));
        }
        hook("checked")?;
        for e in &self.entries {
            let (_, path, dir) = self.dirs.iter().find(|(d, _, _)| *d == e.directory).ok_or(Error::Invalid("cache directory"))?;
            let st = fs::lstat(dir, &e.name)?;
            if st.st_dev != e.device || st.st_ino != e.inode {
                return Err(Error::Dirty(format!(
                    "{}/{} changed while spam cache clean held the scope lock; it was left alone",
                    path, e.name
                )));
            }
            dir.unlink(&e.name)?;
            hook("cache-file-removed")?;
        }
        for (_, _, dir) in &self.dirs {
            dir.sync()?;
        }
        hook("cache-synced")
    }
}
