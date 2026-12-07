//! A scope's configured repositories on disk (Stage 8 #9 part 2, D-114):
//!
//! ```text
//! STATE/repositories/
//! ├── list.json          the ordered list (repo_config.rs); replaced atomically
//! ├── s-<32 hex>.json    a trusted metadata state (repo_trust::TrustedState),
//! │                      written once under a new name, never modified
//! └── .tmp-<32 hex>      an interrupted write (removed by `spam check`)
//! ```
//!
//! The list is the only thing ever replaced, and its rename is the single
//! commit point of `repo add`, `repo remove` and `repo update`: a new trusted
//! state is first written (and synced) under a new name, then a new list that
//! names it replaces the old one. A kill at any point leaves the old list and
//! the states it names, or the new ones. States no list names any more are
//! retained, like old generations, until cleanup (#12). Every change happens
//! under the scope lock; a reader (also an ordinary user reading the system
//! scope without the lock) reads the list once and the immutable files it names.
use crate::{
    fs::{self, Error, Fd, Policy, Result},
    repo_config::{self, Entry, List},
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
    pub list: List,
}

fn state_file(name: &str) -> String {
    format!("{}.json", name)
}

impl Repos {
    /// Open `STATE/repositories` below an open state root. A missing directory
    /// is an empty list, created only with `create`.
    pub fn open(root: &Fd, policy: Policy, create: bool) -> Result<Repos> {
        let dir = match root.managed_dir(DIRECTORY, create, policy) {
            Ok(fd) => Some(fd),
            Err(Error::Io(ffi::ENOENT)) => None,
            Err(e) => return Err(e),
        };
        let list = match &dir {
            None => List::default(),
            Some(d) => match d.read(LIST, repo_config::MAX_LIST, true) {
                Ok(bytes) => {
                    check_owner(d, LIST, policy)?;
                    List::parse(&bytes).map_err(|m| error("invalid", m.to_string()))?
                }
                Err(Error::Io(ffi::ENOENT)) => List::default(),
                Err(e) => return Err(e),
            },
        };
        Ok(Repos { dir, policy, list })
    }

    /// No repository directory at all.
    pub fn none(policy: Policy) -> Repos {
        Repos {
            dir: None,
            policy,
            list: List::default(),
        }
    }

    fn dir(&self) -> Result<&Fd> {
        self.dir
            .as_ref()
            .ok_or(Error::Invalid("missing repositories directory"))
    }

    /// The trusted state of a configured repository, checked on load (D-091) and
    /// required to belong to that repository name.
    pub fn state(&self, entry: &Entry) -> Result<TrustedState> {
        let dir = self.dir()?;
        let name = state_file(&entry.state);
        let bytes = dir.read(&name, repo_trust::MAX_STATE, true)?;
        check_owner(dir, &name, self.policy)?;
        let state = TrustedState::load(&bytes).map_err(|_| damaged(entry))?;
        if state.repository() != entry.name {
            return Err(damaged(entry));
        }
        Ok(state)
    }

    /// Write a new trusted-state file (exclusive create, synced) and return the
    /// name the list refers to it by.
    pub fn write_state(&self, state: &TrustedState, hook: Hook) -> Result<String> {
        let dir = self.dir()?;
        let name = fs::random_name("s-")?;
        dir.write_new_mode(&state_file(&name), &state.to_bytes(), self.policy.file_mode())?;
        hook("repo-state-written")?;
        Ok(name)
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

    /// `spam check`: the list and every state it names must load; the directory
    /// may hold only the list, `s-*.json` states (named or retained) and
    /// interrupted `.tmp-` writes, which a writer (`repair`) removes. Returns
    /// the removed names.
    pub fn check(&self, repair: bool) -> Result<Vec<String>> {
        let Some(dir) = &self.dir else {
            return Ok(Vec::new());
        };
        for entry in &self.list.entries {
            let _loaded = self.state(entry)?;
        }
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
                if repair {
                    dir.unlink(&name)?;
                    dir.sync()?;
                    removed.push(format!("{}/{}", DIRECTORY, name));
                }
                continue;
            }
            return Err(Error::Dirty(format!("unmanaged entry {}/{}", DIRECTORY, name)));
        }
        Ok(removed)
    }
}

/// An interrupted atomic write (`Fd::replace`).
pub fn leftover(name: &str) -> bool {
    name.strip_prefix(".tmp-")
        .is_some_and(|h| h.len() == 32 && h.bytes().all(|b| b.is_ascii_hexdigit()))
}

/// A state file must belong to the scope's owner and carry the scope's file mode.
fn check_owner(dir: &Fd, name: &str, policy: Policy) -> Result<()> {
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

fn damaged(entry: &Entry) -> Error {
    error(
        "invalid",
        format!(
            "the trusted metadata state of repository {} is damaged; remove the repository and add it again",
            entry.name
        ),
    )
}

fn uncertain(e: Error) -> Error {
    match e {
        Error::Io(n) => Error::CommitUncertain(n),
        _ => Error::CommitUncertain(ffi::EIO),
    }
}

/// The repositories of a scope as selection sees them at `now`.
pub struct Loaded {
    pub entries: Vec<Entry>,
    pub states: Vec<TrustedState>,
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
    pub fn load(repos: &Repos, now: u64) -> Result<Loaded> {
        let mut states = Vec::with_capacity(repos.list.entries.len());
        for entry in &repos.list.entries {
            states.push(repos.state(entry)?);
        }
        Ok(Loaded {
            entries: repos.list.entries.clone(),
            states,
            now,
        })
    }

    /// Every configured repository in order, as `repository::select` takes them.
    pub fn sources(&self) -> Vec<Source<'_>> {
        self.entries
            .iter()
            .zip(&self.states)
            .map(|(entry, state)| match unavailable(entry, state, self.now) {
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
            })
            .collect()
    }

    /// The verified targets of repository `i` (None when unavailable).
    pub fn verified(&self, i: usize) -> Option<&Targets> {
        let (entry, state) = (self.entries.get(i)?, self.states.get(i)?);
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
