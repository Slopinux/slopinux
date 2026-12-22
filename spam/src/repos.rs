//! A scope's configured repositories on disk (Stage 8 #9 part 2, D-114):
//!
//! ```text
//! STATE/repositories/
//! ├── list.json          the ordered list and the retained states of removed
//! │                      repositories (repo_config.rs); replaced atomically
//! ├── s-<32 hex>.json    a trusted metadata state (repo_trust::TrustedState),
//! │                      written once under a new name, never modified
//! ├── c-<32 hex>.pem     the CA certificates of an `https://` repository, a copy
//! │                      of its `--ca` file (D-120), written once, never modified
//! └── .tmp-<32 hex>      an interrupted write (removed by `spam check`)
//! ```
//!
//! A CA file belongs to the one list entry that names it (with its SHA-256); it
//! is written before the commit of `repo add` and deleted after the commit of
//! `repo remove`. One that no list names (a `repo add` or `repo remove`
//! interrupted between the CA file and the commit) is removed by `spam check`
//! as a writer and by the next successful update, like an unnamed state.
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
    collections::BTreeSet,
    format,
    rc::Rc,
    string::{String, ToString},
    vec::Vec,
};
use sloplibc::ffi;
use sloptls::TrustAnchors;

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

fn ca_file(name: &str) -> String {
    format!("{}.pem", name)
}

/// The largest CA file (sloptls's trust-anchor file limit, D-115).
pub const MAX_CA: usize = sloptls::limits::MAX_ANCHOR_FILE;

/// Why a repository's stored files cannot be used: its trusted state, or (an
/// `https://` repository) its stored CA certificates (`ca`). Either makes the
/// repository *damaged*: it blocks every name after it, like a repository never
/// updated, and nothing is fetched from it (D-120: never "unverified").
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Damage {
    pub ca: bool,
    pub why: String,
}

impl Damage {
    fn state(why: String) -> Damage {
        Damage { ca: false, why }
    }

    fn ca(why: String) -> Damage {
        Damage { ca: true, why }
    }

    /// The file is missing (a reader retries: a writer may have committed a
    /// newer list in between).
    pub fn missing(&self) -> bool {
        self.why == Unusable::Missing.text()
    }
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

    /// The trusted state of a configured repository, or why it or its stored
    /// CA certificates cannot be used (the message `damaged` gives). The state
    /// must be a single-link regular file of the scope's owner and mode, have
    /// the SHA-256 the list recorded, load as a trusted state (D-091) and belong
    /// to that repository name; an `https://` repository's CA file must pass
    /// `ca_bytes` (it is not parsed here: commands that open no connection do
    /// not need it, D-120).
    pub fn load_state(&self, entry: &Entry) -> core::result::Result<TrustedState, Damage> {
        let state = self.load_file(&entry.name, &entry.state, &entry.state_sha256).map_err(Damage::state)?;
        self.ca_bytes(entry)?;
        Ok(state)
    }

    /// The stored CA file of an `https://` repository (None for any other): a
    /// single-link regular file of the scope's owner and mode, opened without
    /// following symbolic links, at most `MAX_CA` bytes, with the SHA-256 the
    /// list recorded. An `https://` entry without one (which `List::parse`
    /// refuses) is damaged too.
    fn ca_bytes(&self, entry: &Entry) -> core::result::Result<Option<Vec<u8>>, Damage> {
        let Some(ca) = &entry.ca else {
            return if repo_config::is_https(&entry.url) {
                Err(Damage::ca("the repository list names no CA file for this https:// repository".to_string()))
            } else {
                Ok(None)
            };
        };
        let dir = self.dir.as_ref().ok_or_else(|| Damage::ca(Unusable::Missing.text().to_string()))?;
        let bytes = read_checked(dir, &ca_file(&ca.file), MAX_CA, self.policy).map_err(|why| Damage::ca(why.text().to_string()))?;
        if package::sha256(&bytes) != ca.sha256 {
            return Err(Damage::ca("its SHA-256 differs from the one the repository list recorded".to_string()));
        }
        Ok(Some(bytes))
    }

    /// The CA certificates an `https://` repository's servers are verified
    /// against, parsed once for the command and shared by every connection
    /// (`Rc`); None for any other repository (D-120). Certificates of the file
    /// that sloptls skips are not reported here (they were shown at `repo add`
    /// and do not change while the stored copy is unchanged). A CA file that
    /// fails `ca_bytes` or no longer yields a usable certificate makes the
    /// repository damaged: nothing is fetched from it, never without
    /// verification.
    pub fn anchors(&self, entry: &Entry) -> core::result::Result<Option<Rc<TrustAnchors>>, Damage> {
        let Some(bytes) = self.ca_bytes(entry)? else {
            return Ok(None);
        };
        let (anchors, _skipped) = TrustAnchors::from_pem(&bytes).map_err(|e| Damage::ca(ca_error(&e)))?.into_parts();
        Ok(Some(Rc::new(anchors)))
    }

    /// The trusted state alone (`load_state` without the CA file): what
    /// `repo remove` keeps as retained, since a new `repo add` gives a new CA
    /// file anyway (D-120).
    pub fn load_state_only(&self, entry: &Entry) -> core::result::Result<TrustedState, String> {
        self.load_file(&entry.name, &entry.state, &entry.state_sha256)
    }

    /// Remove the CA file of a repository the committed list no longer names
    /// (`repo remove`, after its commit). Checkpoint `repo-ca-removed`.
    pub fn remove_ca(&self, ca: &repo_config::Ca, hook: Hook) -> Result<()> {
        let dir = self.dir()?;
        match dir.unlink(&ca_file(&ca.file)) {
            Ok(()) | Err(Error::Io(ffi::ENOENT)) => {}
            Err(e) => return Err(e),
        }
        dir.sync()?;
        hook("repo-ca-removed")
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

    /// The message for a damaged repository: the repository, the file, why, and
    /// what to do (and what that costs).
    pub fn damaged(&self, entry: &Entry, damage: &Damage) -> String {
        match (&entry.ca, damage.ca) {
            (Some(ca), true) => format!(
                "the stored CA certificates of repository {} ({}/{}) cannot be used: {}; replace them with spam repo set-ca {} FILE, or {}",
                entry.name,
                self.path,
                ca_file(&ca.file),
                damage.why,
                entry.name,
                READD_CA
            ),
            (None, true) => format!(
                "the stored CA certificates of repository {} cannot be used: {}; replace them with spam repo set-ca {} FILE, or {}",
                entry.name, damage.why, entry.name, READD_CA
            ),
            _ => format!(
                "the trusted metadata state of repository {} ({}/{}) cannot be used: {}; remove the repository and add it again{} ({})",
                entry.name,
                self.path,
                state_file(&entry.state),
                damage.why,
                if repo_config::is_https(&entry.url) { " with --ca FILE" } else { "" },
                READD
            ),
        }
    }

    /// Write the CA file of a new `https://` repository (exclusive create with
    /// the scope's mode, synced, no symbolic link followed) and return how the
    /// list names it. Checkpoint `repo-ca-written`.
    pub fn write_ca(&self, bytes: &[u8], hook: Hook) -> Result<repo_config::Ca> {
        let dir = self.dir()?;
        let name = fs::random_name("c-")?;
        dir.write_new_mode(&ca_file(&name), bytes, self.policy.file_mode())?;
        hook("repo-ca-written")?;
        Ok(repo_config::Ca { file: name, sha256: package::sha256(bytes) })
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
    ///
    /// The same for CA files (D-120): every `c-<32 hex>.pem` that no entry names
    /// (checkpoint `repo-ca-removed`), so `repo remove` deletes the removed
    /// repository's CA file this way after its commit.
    pub fn remove_unnamed(&self, hook: Hook) -> Result<usize> {
        let Some(dir) = &self.dir else { return Ok(0) };
        let named: Vec<String> = self.list.states().map(state_file).collect();
        let cas: Vec<String> = self.list.entries.iter().filter_map(|e| e.ca.as_ref()).map(|c| ca_file(&c.file)).collect();
        let mut removed = 0;
        for name in dir.children(&self.path)? {
            if let Some(stem) = name.strip_suffix(".pem") {
                if !repo_config::valid_ca(stem) || cas.contains(&name) || check_owner(dir, &name, self.policy).is_err() {
                    continue;
                }
                dir.unlink(&name)?;
                dir.sync()?;
                removed += 1;
                hook("repo-ca-removed")?;
                continue;
            }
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

    /// `spam check`: the list and every state and CA file it names (configured
    /// or retained) must load; the directory may hold only the list, `s-*.json`
    /// states, the `c-*.pem` CA files the list names, and interrupted writes:
    /// `.tmp-` files and CA files no list names (a `repo add` or `repo remove`
    /// interrupted between the CA file and the commit), which a writer
    /// (`repair`) removes (checkpoint `leftover-removed` after each). Returns
    /// the names of the interrupted writes found (removed when `repair`).
    pub fn check(&self, repair: bool, hook: Hook) -> Result<Vec<String>> {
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
        let mut removed = Vec::new();
        for name in dir.children(&self.path)? {
            if name == LIST {
                continue;
            }
            if let Some(stem) = name.strip_suffix(".json") {
                if repo_config::valid_state(stem) {
                    check_owner(dir, &name, self.policy)?;
                    continue;
                }
            }
            if let Some(stem) = name.strip_suffix(".pem") {
                if repo_config::valid_ca(stem) {
                    let named = self.list.entries.iter().any(|e| e.ca.as_ref().is_some_and(|c| c.file == stem));
                    if named {
                        check_owner(dir, &name, self.policy)?;
                    } else {
                        remove_leftover(dir, &name, &self.path, self.policy, repair, hook)?;
                        removed.push(format!("{}/{}", DIRECTORY, name));
                    }
                    continue;
                }
            }
            if leftover(&name) {
                remove_leftover(dir, &name, &self.path, self.policy, repair, hook)?;
                removed.push(format!("{}/{}", DIRECTORY, name));
                continue;
            }
            return Err(Error::Dirty(format!("unmanaged entry {}/{}", self.path, name)));
        }
        Ok(removed)
    }
}

/// The other remedy for damaged CA certificates (D-120), after `repo set-ca`
/// (owners' answer 178.b). `repo remove` keeps the trusted state and `repo add`
/// with the same name and root fingerprint resumes from it, so only the CA
/// file changes.
pub const READD_CA: &str = "remove the repository and add it again with --ca FILE (the same name and --root-sha256 resume its trusted state)";

/// A CA file that sloptls refuses as a whole, in words: the reason and, when it
/// has one, the line of the file.
pub fn ca_error(e: &sloptls::AnchorError) -> String {
    if e.line == 0 {
        e.kind.message().to_string()
    } else {
        format!("line {}: {}", e.line, e.kind.message())
    }
}

/// What `remove and add again` costs (review of PR #124, item 2).
const READD: &str = "it then starts fresh, because this state cannot be used: its rollback protection is forgotten, and adding it again trusts any unexpired release the repository directory then serves, even an older one";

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
/// Checkpoint `leftover-removed` after a removal.
pub fn remove_leftover(dir: &Fd, name: &str, shown: &str, policy: Policy, repair: bool, hook: Hook) -> Result<()> {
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
        hook("leftover-removed")?;
    }
    Ok(())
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


/// A failure deleting superseded state or CA files after a committed change:
/// the change stands; the files stay until the next successful update.
pub fn cleanup_failed(e: Error) -> Error {
    let why = match e {
        Error::TooManyEntries(_) => crate::cli::message(&e),
        Error::Io(n) => fs::errno_text(n).to_string(),
        Error::Repo(_, m) => m,
        _ => "an internal step failed".to_string(),
    };
    error(
        "cleanup",
        format!(
            "the change is committed, but deleting superseded trusted-state or CA files failed ({}); the next successful update deletes them",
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

/// Names claimed by a scope's configured repositories, for `spam remove`'s
/// still-needed check (D-114; issue #180). `all`: a configured repository's
/// names are unknown (damaged, or unavailable with no last trusted targets),
/// so every affected requirement name is treated as claimed.
pub struct Claims {
    pub names: BTreeSet<String>,
    pub all: bool,
}

impl Claims {
    pub fn contains(&self, name: &str) -> bool {
        self.all || self.names.contains(name)
    }
}

/// The repositories of a scope as selection sees them at `now`. A repository
/// whose state cannot be used (`damaged`) is, like one never updated,
/// unavailable with unknown names: it blocks every name after it (D-091
/// decision 14; review of PR #124, item 3).
pub struct Loaded {
    pub entries: Vec<Entry>,
    pub states: Vec<core::result::Result<TrustedState, Damage>>,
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

    /// The names the configured repositories claim as packages for `spam
    /// remove`'s claimed-name rule (D-114; issue #180): every usable package
    /// entry of a repository in its current targets, or in its last trusted
    /// targets while it is unavailable. `all` is true when a configured
    /// repository's metadata cannot be read (damaged or never updated) or it
    /// has no last trusted targets: like selection's blocking rule (D-091
    /// decision 14), such a repository may list any name.
    pub fn claims(&self) -> Claims {
        let mut names = BTreeSet::new();
        let mut all = false;
        for (entry, state) in self.entries.iter().zip(&self.states) {
            let targets = match state {
                Ok(state) => match unavailable(entry, state, self.now) {
                    None => state.targets(self.now).ok(),
                    Some(_) => state.last_targets(),
                },
                Err(_) => None,
            };
            match targets {
                Some(targets) => {
                    for t in &targets.packages {
                        if t.usable_on(ARCHITECTURE) {
                            names.insert(t.name.clone());
                        }
                    }
                }
                None => all = true,
            }
        }
        Claims { names, all }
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

/// Selection found the name but no compatible binary in this repository.
pub fn unsupported(loaded: &Loaded, i: usize, name: &str) -> Error {
    let Some(entry) = loaded.entries.get(i) else {
        return Error::Invalid("repository position");
    };
    if loaded.verified(i).is_some_and(|t| t.recipes.iter().any(|r| r.name == name)) {
        return error(
            "unsupported",
            format!(
                "repository {} lists a recipe for {} but has no matching binary; installation from source is not implemented yet",
                entry.name, name
            ),
        );
    }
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
