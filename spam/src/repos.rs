//! A scope's configured repositories on disk (Stage 8 #9 part 2, D-114):
//!
//! ```text
//! STATE/repositories/
//! ├── list.json          the ordered list and the retained states of removed
//! │                      repositories (repo_config.rs); replaced atomically
//! ├── s-<32 hex>.json    a trusted metadata state (repo_trust::TrustedState),
//! │                      written once under a new name, never modified
//! └── .tmp-<32 hex>      an interrupted write (removed by `spam check`)
//! ```
//!
//! The list is the only thing ever replaced, and its rename is the single
//! commit point of `repo add`, `repo remove` and `repo update`: a new trusted
//! state is first written (and synced) under a new name, then a new list that
//! names it replaces the old one. A kill at any point leaves the old list and
//! the states it names, or the new ones. After a commit that ends a successful
//! update (`repo update`, `update` or `repo add`), every state file the
//! committed list no longer names is deleted (owners' answer of 2026-12-07);
//! a kill before or during that leaves unnamed files, which the next successful
//! update deletes. Every change happens under the scope lock; a reader (also an
//! ordinary user reading the system scope without the lock) reads the list once
//! and the immutable files it names, and reads the list again when a named file
//! is gone (`repo_cli::snapshot`).
use crate::{
    fs::{self, Error, Fd, Policy, Result},
    package,
    repo_config::{self, Entry, List, Retained},
    repo_metadata::{self, Error as MetaError, Targets},
    repo_trust::{self, TrustedState},
    repository::Source,
    store::Hook,
};
use alloc::{
    format,
    string::{String, ToString},
    vec::Vec,
};
use sloplibc::ffi;

pub const DIRECTORY: &str = "repositories";
pub const LIST: &str = "list.json";
/// The architecture SPAM installs for (the `install` rule: x86_64 or `any`).
pub const ARCHITECTURE: &str = "x86_64";

/// A repository error for the CLI: (error code, message).
pub fn error(code: &'static str, message: String) -> Error {
    Error::Repo(code, message)
}

/// The configured repositories of one scope.
pub struct Repos {
    /// `STATE/repositories`, None while it does not exist (no repository yet).
    dir: Option<Fd>,
    policy: Policy,
    /// The shown path of `STATE/repositories`, for messages.
    path: String,
    pub list: List,
}

fn state_file(name: &str) -> String {
    format!("{}.json", name)
}

impl Repos {
    /// Open `STATE/repositories` below an open state root. A missing directory
    /// is an empty list, created only with `create`.
    /// `state` is the shown state path (messages name files below it).
    pub fn open(root: &Fd, state: &str, policy: Policy, create: bool) -> Result<Repos> {
        let path = format!("{}/{}", state, DIRECTORY);
        let dir = match root.managed_dir(DIRECTORY, create, policy) {
            Ok(fd) => Some(fd),
            Err(Error::Io(ffi::ENOENT)) => None,
            Err(e) => return Err(e),
        };
        let list = match &dir {
            None => List::default(),
            Some(d) => match read_checked(d, LIST, repo_config::MAX_LIST, policy) {
                Ok(bytes) => List::parse(&bytes)
                    .map_err(|m| error("invalid", format!("{}/{}: {}", path, LIST, m)))?,
                Err(Unusable::Missing) => List::default(),
                Err(why) => {
                    return Err(error(
                        "invalid",
                        format!("the repository list {}/{} cannot be used: {}", path, LIST, why.text()),
                    ))
                }
            },
        };
        Ok(Repos { dir, policy, path, list })
    }

    /// No repository directory at all.
    pub fn none(state: &str, policy: Policy) -> Repos {
        Repos {
            dir: None,
            policy,
            path: format!("{}/{}", state, DIRECTORY),
            list: List::default(),
        }
    }

    fn dir(&self) -> Result<&Fd> {
        self.dir
            .as_ref()
            .ok_or(Error::Invalid("missing repositories directory"))
    }

    /// The trusted state of a configured repository, or why it cannot be used
    /// (the message `damaged` gives). It must be a single-link regular file of
    /// the scope's owner and mode, have the SHA-256 the list recorded, load as a
    /// trusted state (D-091) and belong to that repository name.
    pub fn load_state(&self, entry: &Entry) -> core::result::Result<TrustedState, String> {
        self.load_file(&entry.name, &entry.state, &entry.state_sha256)
    }

    /// `load_state` for the retained state of a removed repository.
    pub fn load_retained(&self, kept: &Retained) -> core::result::Result<TrustedState, String> {
        self.load_file(&kept.name, &kept.state, &kept.state_sha256)
    }

    fn load_file(&self, name: &str, state: &str, sha256: &[u8; 32]) -> core::result::Result<TrustedState, String> {
        let Some(dir) = &self.dir else {
            return Err(Unusable::Missing.text().to_string());
        };
        let bytes = read_checked(dir, &state_file(state), repo_trust::MAX_STATE, self.policy)
            .map_err(|why| why.text().to_string())?;
        if package::sha256(&bytes) != *sha256 {
            return Err("its SHA-256 differs from the one the repository list recorded".to_string());
        }
        let loaded = TrustedState::load(&bytes)
            .map_err(|_| "its content is not a valid trusted metadata state".to_string())?;
        if loaded.repository() != name {
            return Err("it belongs to another repository".to_string());
        }
        Ok(loaded)
    }

    /// The shown path of a state file.
    pub fn shown(&self, state: &str) -> String {
        format!("{}/{}", self.path, state_file(state))
    }

    /// `load_state` as a CLI error (`invalid`, naming the repository and file).
    pub fn state(&self, entry: &Entry) -> Result<TrustedState> {
        self.load_state(entry)
            .map_err(|why| error("invalid", self.damaged(entry, &why)))
    }

    /// The message for a damaged state: the repository, the file, why, and what
    /// to do (and what that costs).
    pub fn damaged(&self, entry: &Entry, why: &str) -> String {
        format!(
            "the trusted metadata state of repository {} ({}/{}) cannot be used: {}; {}",
            entry.name,
            self.path,
            state_file(&entry.state),
            why,
            READD
        )
    }

    /// Write a new trusted-state file (exclusive create, synced) and return the
    /// name the list refers to it by and its SHA-256.
    pub fn write_state(&self, state: &TrustedState, hook: Hook) -> Result<(String, [u8; 32])> {
        let dir = self.dir()?;
        let name = fs::random_name("s-")?;
        let bytes = state.to_bytes();
        dir.write_new_mode(&state_file(&name), &bytes, self.policy.file_mode())?;
        hook("repo-state-written")?;
        Ok((name, package::sha256(&bytes)))
    }

    /// Replace the list: the commit point. Errors after the rename are
    /// commit-uncertain (the change may be visible), as for a generation switch.
    pub fn commit(&mut self, list: List, hook: Hook) -> Result<()> {
        let bytes = list.encode().map_err(|m| error("invalid", m.to_string()))?;
        let dir = self.dir()?;
        dir.replace(LIST, &bytes, self.policy.file_mode(), &|| {
            hook("repo-list-written")?;
            hook("before-commit")
        })?;
        if let Err(e) = hook("committed").and_then(|()| dir.sync()) {
            return Err(uncertain(e));
        }
        self.list = list;
        hook("commit-synced").map_err(uncertain)
    }

    /// After a commit that ended a successful update: delete every state file
    /// the committed list no longer names. Only spam's own files: a name
    /// `s-<32 hex>.json` that is a single-link regular file of the scope's owner
    /// and file mode; anything else is left alone (`check` reports it). One
    /// `repo-state-removed` checkpoint per deleted file. Returns how many.
    pub fn remove_unnamed(&self, hook: Hook) -> Result<usize> {
        let dir = self.dir()?;
        let named: Vec<String> = self.list.states().map(state_file).collect();
        let mut removed = 0;
        for name in dir.children()? {
            let Some(stem) = name.strip_suffix(".json") else {
                continue;
            };
            if !repo_config::valid_state(stem) || named.contains(&name) || check_owner(dir, &name, self.policy).is_err() {
                continue;
            }
            dir.unlink(&name)?;
            dir.sync()?;
            removed += 1;
            hook("repo-state-removed")?;
        }
        Ok(removed)
    }

    /// `spam check`: the list and every state it names (configured or retained)
    /// must load; the directory may hold only the list, `s-*.json` states and
    /// interrupted `.tmp-` writes, which a writer (`repair`) removes. Returns
    /// the removed names.
    pub fn check(&self, repair: bool) -> Result<Vec<String>> {
        let Some(dir) = &self.dir else {
            return Ok(Vec::new());
        };
        for entry in &self.list.entries {
            let _loaded = self.state(entry)?;
        }
        for kept in &self.list.retained {
            if let Err(why) = self.load_retained(kept) {
                return Err(error(
                    "invalid",
                    format!(
                        "the retained trusted metadata state of the removed repository {} ({}) cannot be used: {}; repo add of it with the same root fingerprint starts fresh and drops it",
                        kept.name,
                        self.shown(&kept.state),
                        why
                    ),
                ));
            }
        }
        let tidy = |name: &str| self.tidy(dir, name, repair);
        let mut removed = Vec::new();
        for name in dir.children()? {
            if name == LIST {
                continue;
            }
            if let Some(stem) = name.strip_suffix(".json") {
                if repo_config::valid_state(stem) {
                    check_owner(dir, &name, self.policy)?;
                    continue;
                }
            }
            if leftover(&name) {
                if tidy(&name)? {
                    removed.push(format!("{}/{}", DIRECTORY, name));
                }
                continue;
            }
            return Err(Error::Dirty(format!("unmanaged entry {}/{}", self.path, name)));
        }
        Ok(removed)
    }
}

impl Repos {
    fn tidy(&self, dir: &Fd, name: &str, repair: bool) -> Result<bool> {
        remove_leftover(dir, name, &self.path, self.policy, repair)
    }
}

/// What `remove and add again` costs (review of PR #124, item 2).
pub const READD: &str = "remove the repository and add it again (it then starts fresh, because this state cannot be used: its rollback protection is forgotten, and adding it again trusts any unexpired release the repository directory then serves, even an older one)";

/// Why a repository file cannot be used.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Unusable {
    Missing,
    /// A symbolic link, a hard link or not a regular file.
    NotPlain,
    /// Another owner or mode than the scope's.
    Owner,
    /// Larger than its bound.
    TooLarge,
    /// Reading it failed (errno).
    Io(i32),
}

impl Unusable {
    pub fn text(self) -> &'static str {
        match self {
            Unusable::Missing => "the file is missing",
            Unusable::NotPlain => "it is a symbolic link, a hard link or not a regular file",
            Unusable::Owner => "it has another owner or mode than the scope's files",
            Unusable::TooLarge => "it is larger than its bound",
            Unusable::Io(n) => fs::errno_text(n),
        }
    }
}

/// Read a state file: a single-link regular file of the scope's owner and file
/// mode, at most `max` bytes, opened without following symbolic links; the
/// checks use the descriptor that is read.
pub fn read_checked(dir: &Fd, name: &str, max: usize, policy: Policy) -> core::result::Result<Vec<u8>, Unusable> {
    let fd = match dir.open(name, 0) {
        Ok(fd) => fd,
        Err(Error::Io(ffi::ENOENT)) => return Err(Unusable::Missing),
        Err(Error::Io(fs::ELOOP | fs::ENXIO)) => return Err(Unusable::NotPlain),
        Err(Error::Io(n)) => return Err(Unusable::Io(n)),
        Err(_) => return Err(Unusable::NotPlain),
    };
    let st = fd.stat().map_err(|e| match e {
        Error::Io(n) => Unusable::Io(n),
        _ => Unusable::NotPlain,
    })?;
    if st.st_mode & ffi::S_IFMT != ffi::S_IFREG || st.st_nlink != 1 {
        return Err(Unusable::NotPlain);
    }
    if st.st_uid != policy.owner() || st.st_mode & 0o7777 != policy.file_mode() {
        return Err(Unusable::Owner);
    }
    if st.st_size < 0 || st.st_size as u64 > max as u64 {
        return Err(Unusable::TooLarge);
    }
    fd.read_to_end(max).map_err(|e| match e {
        Error::Io(n) => Unusable::Io(n),
        _ => Unusable::TooLarge,
    })
}

/// A `.tmp-` entry of an interrupted write: a writer (`repair`) removes it when
/// it is a plain file of the scope's owner; anything else under that name (a
/// directory, a symbolic link, another owner) is reported and left alone.
/// Returns whether it was removed.
pub fn remove_leftover(dir: &Fd, name: &str, shown: &str, policy: Policy, repair: bool) -> Result<bool> {
    let st = fs::lstat(dir, name)?;
    if st.st_mode & ffi::S_IFMT != ffi::S_IFREG || st.st_nlink != 1 || st.st_uid != policy.owner() {
        return Err(Error::Dirty(format!(
            "{}/{} is not an interrupted write of spam (not a plain file of the scope's owner); it was left alone",
            shown, name
        )));
    }
    if repair {
        dir.unlink(name)?;
        dir.sync()?;
    }
    Ok(repair)
}

/// An interrupted atomic write (`Fd::replace`).
pub fn leftover(name: &str) -> bool {
    name.strip_prefix(".tmp-")
        .is_some_and(|h| h.len() == 32 && h.bytes().all(|b| b.is_ascii_hexdigit()))
}

/// A state file must belong to the scope's owner and carry the scope's file mode.
fn check_owner(dir: &Fd, name: &str, policy: Policy) -> Result<()> {
    // Retained states are not read, only checked like the named ones.
    let st = fs::lstat(dir, name)?;
    if st.st_mode & ffi::S_IFMT != ffi::S_IFREG
        || st.st_nlink != 1
        || st.st_uid != policy.owner()
        || st.st_mode & 0o7777 != policy.file_mode()
    {
        return Err(Error::Dirty(format!(
            "{}/{} has an unexpected owner, mode or type",
            DIRECTORY, name
        )));
    }
    Ok(())
}


/// A failure deleting superseded state files after a committed change: the
/// change stands; the files stay until the next successful update.
pub fn cleanup_failed(e: Error) -> Error {
    let why = match e {
        Error::Io(n) => fs::errno_text(n).to_string(),
        Error::Repo(_, m) => m,
        _ => "an internal step failed".to_string(),
    };
    error(
        "cleanup",
        format!(
            "the change is committed, but deleting superseded trusted-state files failed ({}); the next successful update deletes them",
            why
        ),
    )
}

fn uncertain(e: Error) -> Error {
    match e {
        Error::Io(n) => Error::CommitUncertain(n),
        _ => Error::CommitUncertain(ffi::EIO),
    }
}

/// The repositories of a scope as selection sees them at `now`. A repository
/// whose state cannot be used (`damaged`) is, like one never updated,
/// unavailable with unknown names: it blocks every name after it (D-091
/// decision 14; review of PR #124, item 3).
pub struct Loaded {
    pub entries: Vec<Entry>,
    pub states: Vec<core::result::Result<TrustedState, String>>,
    pub now: u64,
}

/// Why a repository cannot be used now: its last update failed (owner-open
/// question 2 of D-114: a failed update makes it unavailable until an update
/// succeeds), or its trusted metadata is incomplete, expired or from the future.
pub fn unavailable(entry: &Entry, state: &TrustedState, now: u64) -> Option<MetaError> {
    if entry.result != repo_config::OK {
        return Some(repo_config::parse_code(&entry.result).unwrap_or(MetaError::NoMetadata));
    }
    state.targets(now).err()
}

impl Loaded {
    pub fn load(repos: &Repos, now: u64) -> Loaded {
        Loaded {
            entries: repos.list.entries.clone(),
            states: repos.list.entries.iter().map(|e| repos.load_state(e)).collect(),
            now,
        }
    }

    /// Why repository `i` is unavailable now (`State` for a damaged state).
    pub fn reason(&self, i: usize) -> Option<MetaError> {
        match (self.entries.get(i), self.states.get(i)) {
            (Some(entry), Some(Ok(state))) => unavailable(entry, state, self.now),
            _ => Some(MetaError::State),
        }
    }

    /// Every configured repository in order, as `repository::select` takes them.
    pub fn sources(&self) -> Vec<Source<'_>> {
        self.entries
            .iter()
            .zip(&self.states)
            .map(|(entry, state)| match state {
                Err(_) => Source::Unavailable { reason: MetaError::State, last: None },
                Ok(state) => match unavailable(entry, state, self.now) {
                    None => match state.targets(self.now) {
                        Ok(t) => Source::Verified(t),
                        Err(reason) => Source::Unavailable {
                            reason,
                            last: state.last_targets(),
                        },
                    },
                    Some(reason) => Source::Unavailable {
                        reason,
                        last: state.last_targets(),
                    },
                },
            })
            .collect()
    }

    /// The verified targets of repository `i` (None when unavailable).
    pub fn verified(&self, i: usize) -> Option<&Targets> {
        let (entry, state) = (self.entries.get(i)?, self.states.get(i)?.as_ref().ok()?);
        match unavailable(entry, state, self.now) {
            None => state.targets(self.now).ok(),
            Some(_) => None,
        }
    }
}

/// The CLI error for selection ending at an unavailable repository (D-091
/// decision 11): the name may be one it listed, or its names are unknown.
pub fn blocked(entry: &Entry, reason: MetaError, name: &str) -> Error {
    error(
        "unavailable",
        format!(
            "repository {} is unavailable ({}); it lists or may list {}, so no later repository is used for it (run spam repo update)",
            entry.name,
            repo_config::describe(reason),
            name
        ),
    )
}

/// The CLI error for a name listed only in entries this version does not read.
pub fn unsupported(entry: &Entry, name: &str) -> Error {
    error(
        "unsupported",
        format!(
            "repository {} lists {} only in entries of a kind this version does not read (such as build recipes, Stage 8 work item 11)",
            entry.name, name
        ),
    )
}

/// "VERSION (REASON)" for each removal record (D-130).
pub fn removal_list(records: &[&repo_metadata::Removed]) -> Vec<String> {
    records.iter().map(|r| format!("{} ({})", r.version, r.reason)).collect()
}

/// The not-found error for a name the first repository that has it removed
/// entirely (D-130, review finding P2-2): no later repository supplies it.
pub fn removed(entry: &Entry, name: &str, list: &[String]) -> Error {
    Error::Missing(format!(
        "{} (repository {} removed every version of it: {}; a later repository's package of that name is not used)",
        name,
        entry.name,
        list.join(", ")
    ))
}

/// Summary fields of a trusted state for `repo list`/`add`/`update`.
pub fn versions(state: &TrustedState) -> [(&'static str, u64); 4] {
    use repo_metadata::Role;
    [
        ("root", state.floor(Role::Root).version),
        ("timestamp", state.floor(Role::Timestamp).version),
        ("snapshot", state.floor(Role::Snapshot).version),
        ("targets", state.floor(Role::Targets).version),
    ]
}
