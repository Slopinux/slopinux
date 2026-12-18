//! Package-state history, rollback and cleanup (Stage 8 #12 part 1, D-131).
//!
//! A state is a published generation `generations/g-HEX/`. Since D-131 every new
//! generation records, in `previous.json`, the generation that was active when it
//! was committed (`null` for a profile's first state). The history of a profile is
//! that chain, walked from `current`: as long as nobody edits a `previous.json`
//! (trusted like `database.json`), only states that were really active appear in
//! it, never a generation an interrupted operation abandoned. A generation
//! written before D-131 has no record; the walk ends there. Every listed state
//! is checked on the way (its directory, record and database); a damaged one
//! refuses `history`, `rollback` and `clean` alike (`invalid`, D-131).
//!
//! `rollback` publishes a NEW generation whose database (packages, reasons,
//! protection, default versions and pins) equals a listed earlier state, through
//! the same `Store::publish` every other mutation uses, so it is itself a state in
//! the history and can be undone. `clean` removes listed states older than the
//! current one and the `KEEP` states before it. Each removed generation is first
//! renamed to `.clean-g-HEX` (one rename: it leaves the history at once), then
//! removed entry by entry without following any link; an interrupted removal is
//! finished by the next `clean`. Store objects, generations the history does not
//! list, retired and staged profiles are never removed here.
use crate::{
    database::{self, Database},
    fs::{self, Error, Fd, Policy, Result},
    json::{self, Json},
    query,
    store::{self, Hook, Store},
};
use alloc::{
    collections::BTreeSet,
    format,
    string::{String, ToString},
    vec::Vec,
};
use sloplibc::ffi;

/// The record of the state a generation replaced.
pub const PREVIOUS: &str = "previous.json";
/// `previous.json` is at most this long (its longest form is 50 bytes).
pub const MAX_PREVIOUS: usize = 256;
/// The format of `previous.json`.
pub const FORMAT: u64 = 1;
/// How many states before the current one `clean` keeps (owners' answer 4 of
/// 2026-12-06; the current state is kept in addition, D-131).
pub const KEEP: usize = 3;
/// The prefix of a generation `clean` has taken out of the history and is removing.
pub const RETIRED: &str = ".clean-";
/// Bounds of one generation's removal: directory levels below it and entries.
const MAX_DEPTH: usize = 256;
const MAX_ENTRIES: usize = 262_144;
/// Linux error numbers met while reading a listed state.
const ENXIO: i32 = 6;
const EACCES: i32 = 13;
const ENOTDIR: i32 = 20;
const ELOOP: i32 = 40;
/// `clean` above the shared directory reader's bound (`Fd::children`).
fn oversized(shown: &str) -> Error {
    Error::History(format!(
        "spam clean reads at most 32,768 entries of a profile's generations directory ({}) and this one has more (earlier states and generations abandoned by interrupted operations); nothing was removed. A generation that spam history does not list and that is not the current one is not used by spam and can be moved out of that directory by hand (D-131)",
        shown
    ))
}

/// `previous.json` of a new generation: `{"format":1,"previous":ID-or-null}`.
pub fn encode_previous(previous: Option<&str>) -> Vec<u8> {
    let value = database::object(&[
        ("format", Json::from_u64(FORMAT)),
        (
            "previous",
            previous.map_or(Json::Null, |id| Json::String(id.to_string())),
        ),
    ]);
    json::to_string(&value).into_bytes()
}

/// Parse `previous.json`: Ok(None) for a first state, Ok(Some(ID)) otherwise.
/// Exactly the two keys, format 1, and a well-formed generation ID or null.
pub fn parse_previous(bytes: &[u8]) -> Result<Option<String>> {
    let bad = Error::Invalid("invalid previous.json (the history record of a generation)");
    if bytes.len() > MAX_PREVIOUS {
        return Err(bad);
    }
    let v = json::parse(bytes).map_err(|_| Error::Invalid("invalid previous.json (the history record of a generation)"))?;
    match &v {
        Json::Object(map) if map.len() == 2 => {}
        _ => return Err(bad),
    }
    if v.get("format").and_then(Json::as_u64) != Some(FORMAT) {
        return Err(bad);
    }
    match v.get("previous") {
        Some(Json::Null) => Ok(None),
        Some(Json::String(id)) if database::generation(id) => Ok(Some(id.clone())),
        _ => Err(bad),
    }
}

/// What lies before a listed state.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Earlier {
    /// The next state of the list.
    Listed,
    /// Nothing: the profile's first state.
    None,
    /// The recorded previous state's generation directory no longer exists
    /// (`clean` removes earlier states; also when it is gone for another reason).
    Removed,
    /// The generation has no `previous.json`: made before D-131.
    Unrecorded,
}
impl Earlier {
    pub fn text(self) -> &'static str {
        match self {
            Self::Listed => "listed",
            Self::None => "none",
            Self::Removed => "removed",
            Self::Unrecorded => "unrecorded",
        }
    }
}

/// One state of the history, newest first.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct State {
    pub id: String,
    /// The recorded previous generation, if any.
    pub previous: Option<String>,
    pub earlier: Earlier,
}

/// How many of `states` listed states (newest first, the current one first)
/// `clean` keeps: the current state and `KEEP` before it.
pub fn kept(states: usize) -> usize {
    states.min(KEEP + 1)
}

/// What `clean` will do.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Cleanup {
    /// Listed states that stay, newest first.
    pub kept: Vec<String>,
    /// Listed states to remove, newest first (they are removed oldest first).
    pub remove: Vec<String>,
    /// `.clean-g-HEX` directories an interrupted `clean` left to finish.
    pub retired: Vec<String>,
    /// Generations the history does not list (abandoned by an interrupted
    /// operation, or made before D-131): reported, never removed.
    pub unlisted: Vec<String>,
}
impl Cleanup {
    pub fn changes(&self) -> bool {
        !self.remove.is_empty() || !self.retired.is_empty()
    }
    /// The plan entries: finishing retired removals first, then each state
    /// in the order it is removed (oldest first).
    pub fn plan(&self) -> Json {
        let mut plan: Vec<Json> = self
            .retired
            .iter()
            .map(|name| {
                database::object(&[
                    ("action", Json::String("finish-removal".to_string())),
                    ("generation", Json::String(name[RETIRED.len()..].to_string())),
                ])
            })
            .collect();
        plan.extend(self.remove.iter().rev().map(|id| {
            database::object(&[
                ("action", Json::String("remove-state".to_string())),
                ("generation", Json::String(id.clone())),
            ])
        }));
        Json::Array(plan)
    }
}

/// What reading a file of a listed state found.
enum Read {
    Bytes(Vec<u8>),
    /// The file does not exist (its generation directory does).
    Missing,
    /// The generation directory itself is gone: `clean` (root's, during a
    /// lock-free read of the system scope) retired it after it was opened.
    Gone,
}

impl Store {
    /// A damaged listed state or record (code `invalid`): names the path.
    fn damaged(&self, path: &str, why: &str) -> Error {
        Error::History(format!(
            "profiles/{}/generations/{} {}; spam history, rollback and clean refuse a damaged history (D-131)",
            self.target.profile, path, why
        ))
    }

    /// Whether the generation directory `id` no longer exists under its name.
    fn gone(&self, id: &str) -> bool {
        matches!(fs::lstat(&self.generations, id), Err(Error::Io(ffi::ENOENT)))
    }

    /// Read `name` of the listed generation `id` (opened as `dir`).
    fn read_listed(&self, dir: &Fd, id: &str, name: &str, max: usize) -> Result<Read> {
        let path = format!("{}/{}", id, name);
        match dir.read(name, max, true) {
            Ok(bytes) => Ok(Read::Bytes(bytes)),
            // A lock-free reader: `clean` renames a generation before it touches
            // anything inside it, so a file that vanished or became unreadable
            // in a generation whose name is gone was removed by that clean.
            Err(Error::Io(ffi::ENOENT | EACCES)) if self.gone(id) => Ok(Read::Gone),
            Err(Error::Io(ffi::ENOENT)) => Ok(Read::Missing),
            Err(Error::Io(ELOOP | ENXIO)) => {
                Err(self.damaged(&path, "is a symbolic link, a FIFO or a socket, not a regular file"))
            }
            Err(Error::Invalid(why)) => Err(self.damaged(&path, why)),
            Err(e) => Err(e),
        }
    }

    /// The history of this profile: the chain of `previous.json` records from
    /// the active generation, newest first. Empty without an active generation.
    pub fn states(&self) -> Result<Vec<State>> {
        self.walk(&mut |_, _| Ok(()))
    }

    /// Walk the chain from the active generation, newest first, and hand every
    /// listed state's database to `visit`. Every listed state must be sound: a
    /// directory (not a link), a valid record or none (made before D-131), and a
    /// database that names it. Anything else, or a loop, is `invalid`; nothing
    /// is skipped. The list ends at the first state without a record, at the
    /// first state, or where the recorded previous generation directory is gone
    /// (`Earlier::Removed`).
    fn walk(&self, visit: &mut dyn FnMut(&State, Database) -> Result<()>) -> Result<Vec<State>> {
        let policy = self.target.policy();
        let mut out: Vec<State> = Vec::new();
        let mut seen = BTreeSet::new();
        let mut next = (!self.db.id.is_empty()).then(|| self.db.id.clone());
        while let Some(id) = next.take() {
            if !seen.insert(id.clone()) {
                return Err(Error::Invalid("the history records of this profile form a loop"));
            }
            let found = match self.generations.managed_dir(&id, false, policy) {
                Ok(dir) => self.listed(&dir, &id, &out, visit)?,
                // Gone, or opened just before root's `clean` renamed it and made
                // it 0700 (a lock-free reader of the system scope).
                Err(_) if !out.is_empty() && self.gone(&id) => None,
                Err(Error::Io(ELOOP | ENOTDIR)) => {
                    return Err(self.damaged(&id, "(a state listed by spam history) is a symbolic link or not a directory"))
                }
                Err(e) => return Err(e),
            };
            match found {
                Some(state) => {
                    next = state.previous.clone();
                    out.push(state);
                }
                None => {
                    if let Some(last) = out.last_mut() {
                        last.earlier = Earlier::Removed;
                    }
                }
            }
        }
        Ok(out)
    }

    /// Read and check one listed generation; None when it turned out to be gone.
    fn listed(
        &self,
        dir: &Fd,
        id: &str,
        out: &[State],
        visit: &mut dyn FnMut(&State, Database) -> Result<()>,
    ) -> Result<Option<State>> {
        let record = format!("{}/{}", id, PREVIOUS);
        let (previous, earlier) = match self.read_listed(dir, id, PREVIOUS, MAX_PREVIOUS)? {
            Read::Bytes(bytes) => match parse_previous(&bytes) {
                Ok(None) => (None, Earlier::None),
                Ok(Some(p)) => (Some(p), Earlier::Listed),
                Err(_) => return Err(self.damaged(&record, "(the history record of a listed state) is invalid")),
            },
            Read::Missing => (None, Earlier::Unrecorded),
            Read::Gone if !out.is_empty() => return Ok(None),
            Read::Gone => return Err(Error::Io(ffi::ENOENT)),
        };
        let db = if out.is_empty() {
            // The active state: Store::open has read and checked it.
            self.db.clone()
        } else {
            let path = format!("{}/database.json", id);
            let bytes = match self.read_listed(dir, id, "database.json", database::MAX_DATABASE)? {
                Read::Bytes(bytes) => bytes,
                Read::Missing => return Err(self.damaged(&path, "of a state listed by spam history is missing")),
                Read::Gone => return Ok(None),
            };
            let db = Database::parse(&bytes).map_err(|e| match e {
                Error::Invalid(why) => self.damaged(&path, why),
                e => e,
            })?;
            if db.id != id {
                return Err(self.damaged(&path, "names another state than its generation"));
            }
            db
        };
        let state = State {
            id: id.to_string(),
            previous,
            earlier,
        };
        visit(&state, db)?;
        Ok(Some(state))
    }

    /// Read one listed state's database.
    pub fn state_database(&self, id: &str) -> Result<Database> {
        store::read_generation(&self.generations, id, self.target.policy())
    }

    /// `spam history`: every listed state, newest first, with its package count
    /// and its changes against the state before it (None when that state is not
    /// available: removed or not recorded). One walk; only the newer state's
    /// database is kept while the next one is read.
    pub fn history(&self) -> Result<Vec<(State, usize, Option<Json>)>> {
        let mut rows: Vec<(usize, Option<Json>)> = Vec::new();
        let mut newer: Option<Database> = None;
        let states = self.walk(&mut |_, db| {
            if let (Some(n), Some(row)) = (newer.take(), rows.last_mut()) {
                row.1 = Some(query::changes(&db, &n));
            }
            rows.push((db.packages.len(), None));
            newer = Some(db);
            Ok(())
        })?;
        if let (Some(last), Some(n), Some(row)) = (states.last(), newer, rows.last_mut()) {
            if last.earlier == Earlier::None {
                row.1 = Some(query::changes(&Database::empty(), &n));
            }
        }
        Ok(states
            .into_iter()
            .zip(rows)
            .map(|(s, (count, changes))| (s, count, changes))
            .collect())
    }

    /// Plan `spam rollback [ID]`: a new database equal to a listed earlier state
    /// (the one before the current state without ID). The current state is
    /// audited like before every mutation; every store object of the target
    /// state is audited (present, signed, unmodified) before anything is staged.
    /// Returns the planned database and the restored state's ID.
    pub fn plan_rollback(&self, target: Option<&str>) -> Result<(Database, String)> {
        self.audit()?;
        let states = self.states()?;
        let current = states
            .first()
            .ok_or_else(|| Error::NoState("no package state to roll back from".to_string()))?;
        let id = match target {
            Some(id) => {
                if !states.iter().any(|s| s.id == id) {
                    return Err(Error::NoState(format!(
                        "state {} is not listed by spam history for profile {}",
                        id, self.target.profile
                    )));
                }
                id.to_string()
            }
            None => match current.earlier {
                Earlier::Listed => states[1].id.clone(),
                Earlier::None => {
                    return Err(Error::NoState(format!(
                        "no earlier state: {} is the first state of profile {}",
                        current.id, self.target.profile
                    )))
                }
                Earlier::Removed => {
                    return Err(Error::NoState(format!(
                        "the state before {} ({}) no longer exists",
                        current.id,
                        current.previous.as_deref().unwrap_or("")
                    )))
                }
                Earlier::Unrecorded => {
                    return Err(Error::NoState(format!(
                        "no earlier state is recorded: {} was made by a spam build before history existed",
                        current.id
                    )))
                }
            },
        };
        let old = self.state_database(&id)?;
        for p in &old.packages {
            self.audit_record(p).map_err(|e| {
                if store::missing_object(&e, &self.path, &p.archive) {
                    Error::NoState(format!(
                        "the store object of {} ({}) that state {} uses is missing",
                        p.identity(),
                        p.archive,
                        id
                    ))
                } else {
                    e
                }
            })?;
        }
        let mut db = self.db.clone();
        db.packages = old.packages;
        db.selections = old.selections;
        Ok((self.validated(db)?, id))
    }

    /// Plan `spam clean`: audit the current state, list every entry of
    /// `generations/` and inspect everything that would be removed. Anything
    /// unexpected refuses the whole clean before anything is removed.
    pub fn plan_clean(&self) -> Result<Cleanup> {
        self.audit()?;
        // Every listed state, also each one to be removed, is checked here.
        let states = self.states()?;
        let keep = kept(states.len());
        let listed: BTreeSet<&str> = states.iter().map(|s| s.id.as_str()).collect();
        let mut plan = Cleanup {
            kept: states[..keep].iter().map(|s| s.id.clone()).collect(),
            remove: states[keep..].iter().map(|s| s.id.clone()).collect(),
            retired: Vec::new(),
            unlisted: Vec::new(),
        };
        let generations_shown = format!("{}/generations", self.target.shown_profile());
        let names = match self.generations.children(&generations_shown) {
            Err(Error::TooManyEntries(_)) => return Err(oversized(&generations_shown)),
            other => other?,
        };
        for name in names {
            if database::generation(&name) {
                if !listed.contains(name.as_str()) {
                    plan.unlisted.push(name);
                }
            } else if name
                .strip_prefix(RETIRED)
                .is_some_and(database::generation)
            {
                plan.retired.push(name);
            } else {
                return Err(Error::Dirty(format!("unmanaged entry in generations: {}", name)));
            }
        }
        let policy = self.target.policy();
        for id in &plan.remove {
            inspect(&self.generations, id, &generations_shown, policy, false)?;
        }
        for name in &plan.retired {
            inspect(&self.generations, name, &generations_shown, policy, true)?;
        }
        Ok(plan)
    }

    /// Carry out a planned `clean` (checkpoints `checked`, then per generation
    /// `generation-retired`, `generation-emptying` after its first entry is
    /// removed, and `generation-removed`).
    pub fn apply_clean(&self, plan: &Cleanup, hook: Hook) -> Result<()> {
        let policy = self.target.policy();
        let generations_shown = format!("{}/generations", self.target.shown_profile());
        hook("checked")?;
        for name in &plan.retired {
            remove_tree(&self.generations, name, &generations_shown, policy, hook)?;
            self.generations.sync()?;
            hook("generation-removed")?;
        }
        for id in plan.remove.iter().rev() {
            let retired = format!("{}{}", RETIRED, id);
            self.generations.rename(id, &self.generations, &retired)?;
            self.generations.sync()?;
            hook("generation-retired")?;
            remove_tree(&self.generations, &retired, &generations_shown, policy, hook)?;
            self.generations.sync()?;
            hook("generation-removed")?;
        }
        Ok(())
    }
}

/// Open a directory entry `name` of `parent` that lstat showed as the directory
/// `st`, without following a link, and check it is that same directory.
fn open_same(parent: &Fd, name: &str, st: &ffi::Stat) -> Result<Fd> {
    let dir = parent.dir(name)?;
    let now = dir.stat()?;
    if now.st_dev != st.st_dev || now.st_ino != st.st_ino {
        return Err(Error::Dirty(format!("generation entry changed while it was examined: {}", name)));
    }
    Ok(dir)
}

/// Check, before anything is removed, that generation directory `name` of
/// `generations` holds only what SPAM writes there: at its top the regular,
/// single-link files `database.json` and `previous.json` and the directories
/// `tree` and `aliases`; below those only directories and symbolic links. Every
/// entry belongs to the scope's owner and lies on the same file system as the
/// generation (no mount point is crossed). `partial`: a retired generation whose
/// removal was interrupted may lack any of them.
fn inspect(generations: &Fd, name: &str, shown_generations: &str, policy: Policy, partial: bool) -> Result<()> {
    let owner = policy.owner();
    let st = fs::lstat(generations, name)?;
    if st.st_mode & ffi::S_IFMT != ffi::S_IFDIR || st.st_uid != owner {
        return Err(Error::Dirty(format!("generations/{} is not a directory owned by the scope's owner", name)));
    }
    let dir = open_same(generations, name, &st)?;
    let dev = st.st_dev;
    let shown = format!("{}/{}", shown_generations, name);
    let mut count = 0usize;
    let mut names = BTreeSet::new();
    for child in dir.children(&shown)? {
        let cst = fs::lstat(&dir, &child)?;
        let path = format!("generations/{}/{}", name, child);
        if cst.st_uid != owner || cst.st_dev != dev {
            return Err(Error::Dirty(format!("{}: foreign owner or another file system", path)));
        }
        match child.as_str() {
            "database.json" | "previous.json"
                if cst.st_mode & ffi::S_IFMT == ffi::S_IFREG && cst.st_nlink == 1 => {}
            "tree" | "aliases" if cst.st_mode & ffi::S_IFMT == ffi::S_IFDIR => {
                let sub = open_same(&dir, &child, &cst)?;
                inspect_links(&sub, &path, &format!("{}/{}", shown, child), owner, dev, 1, &mut count)?;
            }
            _ => return Err(Error::Dirty(format!("unexpected entry {}", path))),
        }
        names.insert(child);
    }
    let complete = names.contains("database.json") && names.contains("tree") && names.contains("aliases");
    if !(partial || complete) {
        return Err(Error::Dirty(format!("generations/{} is incomplete", name)));
    }
    Ok(())
}

/// Below `tree/` and `aliases/`: only directories and symbolic links, owned by
/// `owner` on device `dev`, within the depth and entry bounds.
fn inspect_links(dir: &Fd, path: &str, shown: &str, owner: u32, dev: u64, depth: usize, count: &mut usize) -> Result<()> {
    if depth > MAX_DEPTH {
        return Err(Error::Invalid("a generation is nested too deeply to be removed"));
    }
    for child in dir.children(shown)? {
        *count += 1;
        if *count > MAX_ENTRIES {
            return Err(Error::Invalid("a generation has too many entries to be removed"));
        }
        let st = fs::lstat(dir, &child)?;
        let here = format!("{}/{}", path, child);
        if st.st_uid != owner || st.st_dev != dev {
            return Err(Error::Dirty(format!("{}: foreign owner or another file system", here)));
        }
        match st.st_mode & ffi::S_IFMT {
            ffi::S_IFLNK => {}
            ffi::S_IFDIR => {
                let sub = open_same(dir, &child, &st)?;
                inspect_links(&sub, &here, &format!("{}/{}", shown, child), owner, dev, depth + 1, count)?;
            }
            _ => return Err(Error::Dirty(format!("unexpected entry {}", here))),
        }
    }
    Ok(())
}

/// Remove the directory `name` of `parent` and everything below it. Links are
/// removed, never followed; every directory is opened without following a link
/// and checked to be the one lstat saw; every entry must belong to the scope's
/// owner and lie on the parent's file system, else the removal stops (the
/// already removed part of a retired generation stays removed).
fn remove_tree(parent: &Fd, name: &str, shown_generations: &str, policy: Policy, hook: Hook) -> Result<()> {
    let owner = policy.owner();
    let st = fs::lstat(parent, name)?;
    if st.st_mode & ffi::S_IFMT != ffi::S_IFDIR || st.st_uid != owner {
        return Err(Error::Dirty(format!("generations/{} is not a directory owned by the scope's owner", name)));
    }
    let dir = open_same(parent, name, &st)?;
    let shown = format!("{}/{}", shown_generations, name);
    empty(&dir, &shown, owner, st.st_dev, 0, Some(hook))?;
    drop(dir);
    parent.remove_dir(name)
}

/// Remove everything below `dir`. `first`: the checkpoint `generation-emptying`
/// after the first entry of a generation is gone (a fault there leaves a
/// half-removed generation, which is never a listed one: it was renamed first).
fn empty(dir: &Fd, shown: &str, owner: u32, dev: u64, depth: usize, mut first: Option<Hook>) -> Result<()> {
    if depth > MAX_DEPTH + 1 {
        return Err(Error::Invalid("a generation is nested too deeply to be removed"));
    }
    // A package directory may lack the owner's write bit; this directory is
    // being removed, so it is made writable for its owner first.
    dir.mode(0o700)?;
    for child in dir.children(shown)? {
        let st = fs::lstat(dir, &child)?;
        if st.st_uid != owner || st.st_dev != dev {
            return Err(Error::Dirty(format!("{}: foreign owner or another file system", child)));
        }
        match st.st_mode & ffi::S_IFMT {
            ffi::S_IFDIR => {
                let sub = open_same(dir, &child, &st)?;
                empty(&sub, &format!("{}/{}", shown, child), owner, dev, depth + 1, None)?;
                drop(sub);
                dir.remove_dir(&child)?;
            }
            ffi::S_IFLNK | ffi::S_IFREG => dir.unlink(&child)?,
            _ => return Err(Error::Dirty(format!("unexpected entry {}", child))),
        }
        if let Some(hook) = first.take() {
            hook("generation-emptying")?;
        }
    }
    dir.sync()
}
