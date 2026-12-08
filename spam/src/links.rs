//! `~/.local/bin` integration (Stage 8 #8, D-093). Only the user scope's default
//! profile at its default state directory has it. Every link SPAM creates is
//! `~/.local/bin/NAME -> STATE/profiles/default/current/tree/bin/NAME`, a stable
//! path through the `current` pointer, so a generation switch needs relinking
//! only for added and removed names.
//!
//! SPAM records in `profiles/default/links.json` the names whose link it has
//! created (`links`) apart from the names it only intends to create (`pending`),
//! and never touches any other entry. The record is written ahead: before the
//! pointer rename, `links` holds every link SPAM has and keeps until the links
//! are updated and `pending` every name it is about to link; afterwards the
//! record holds exactly the linked names. A crash anywhere therefore leaves every
//! SPAM-created link in `links`, and a pending name is SPAM's only if the
//! generation that wants it was committed and the entry is exactly SPAM's link.
//!
//! One rule decides every name (`decide`, D-093 owner answers a and b): an entry
//! that is not exactly SPAM's link is never created over, changed or removed. A
//! recorded or pending name occupied by such an entry is released (dropped from
//! the record, reported); only an operation that newly wants an occupied name is
//! refused (decision 4). SPAM's exact link that is not recorded is adopted for a
//! name the resulting generation provides.
use crate::{
    database::{self, Database},
    fs::{self, Error, Fd, Policy, Result},
    json::{self, Json},
    scope,
    store::Hook,
};
use alloc::{
    collections::{BTreeMap, BTreeSet},
    format,
    string::{String, ToString},
    vec::Vec,
};
use sloplibc::ffi;

pub const RECORD: &str = "links.json";
const PENDING: &str = "links.json.next";
pub const RECORD_FORMAT: u64 = 1;
pub const MAX_RECORD: usize = 1024 * 1024;
/// Most names in one record (`links` and `pending` together).
pub const MAX_LINKS: usize = 4096;

/// What occupies `~/.local/bin/NAME`.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Entry {
    Missing,
    /// Exactly SPAM's link: a symlink owned by the caller whose text is byte
    /// for byte the text SPAM creates for that name (`scope::link_text`).
    Ours,
    /// Anything else: a file, directory, or a link with another text or owner.
    Other,
}

/// The names SPAM has linked (`links`) and is about to link (`pending`).
#[derive(Debug, Clone, Default, PartialEq, Eq)]
pub struct Record {
    pub links: BTreeSet<String>,
    pub pending: BTreeSet<String>,
}

/// Why a name was dropped from the record while another entry occupies it.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Release {
    /// SPAM had created this link; it was changed or replaced since.
    Replaced,
    /// SPAM intended to create this link (an interrupted operation) but the
    /// name is taken by an entry SPAM did not create.
    Occupied,
}
impl Release {
    pub fn text(self) -> &'static str {
        match self {
            Self::Replaced => "replaced",
            Self::Occupied => "occupied",
        }
    }
}

/// The link changes that bring `~/.local/bin` to the desired names.
#[derive(Debug, Clone, Default, PartialEq, Eq)]
pub struct Plan {
    /// Desired names whose link is missing (new, or a repair).
    pub add: Vec<String>,
    /// SPAM's links that are no longer desired.
    pub remove: Vec<String>,
    /// SPAM's links, desired and in place.
    pub keep: Vec<String>,
    /// SPAM's exact links that are not recorded, for desired names: recorded.
    pub adopt: Vec<String>,
    /// Recorded or pending names that are not desired and hold no entry to
    /// manage: dropped from the record silently.
    pub forget: Vec<String>,
    /// Recorded or pending names occupied by another entry: dropped from the
    /// record, the entry left alone.
    pub release: Vec<(String, Release)>,
    /// Desired names occupied by another entry and therefore not linked.
    pub occupied: Vec<String>,
}
impl Plan {
    /// Whether a link is created or removed.
    pub fn changes(&self) -> bool {
        !self.add.is_empty() || !self.remove.is_empty()
    }
    /// The record before the pointer rename: SPAM's links stay in `links`
    /// until removed; names about to be linked are `pending`, and so is an
    /// adopted name the active generation (`current`) does not provide yet.
    pub fn intent(&self, current: &BTreeSet<String>) -> Record {
        let mut r = Record::default();
        r.links.extend(self.keep.iter().cloned());
        r.links.extend(self.remove.iter().cloned());
        for n in &self.adopt {
            if current.contains(n) {
                r.links.insert(n.clone());
            } else {
                r.pending.insert(n.clone());
            }
        }
        r.pending.extend(self.add.iter().cloned());
        r
    }
    /// The record after the links were updated.
    pub fn result(&self) -> Record {
        let mut r = Record::default();
        r.links.extend(self.keep.iter().cloned());
        r.links.extend(self.add.iter().cloned());
        r.links.extend(self.adopt.iter().cloned());
        r
    }
}

/// Why the links cannot be brought to the desired state.
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum Refusal {
    /// A name this operation newly wants is taken by an entry SPAM did not
    /// create (decision 4).
    Foreign(String),
}

/// Pure link planning. `current` are the names the active generation provides,
/// `desired` those the resulting generation provides (equal for `check`).
/// `observed` holds the entry for each name of `links ∪ pending ∪ desired`; an
/// absent key means `Missing`. Names are examined in sorted order and the first
/// refusal is returned.
pub fn decide(
    record: &Record,
    current: &BTreeSet<String>,
    desired: &BTreeSet<String>,
    observed: &BTreeMap<String, Entry>,
) -> core::result::Result<Plan, Refusal> {
    let mut plan = Plan::default();
    let names: BTreeSet<&String> = record
        .links
        .iter()
        .chain(&record.pending)
        .chain(desired)
        .collect();
    for name in names {
        let entry = observed.get(name).copied().unwrap_or(Entry::Missing);
        let (linked, pending) = (record.links.contains(name), record.pending.contains(name));
        let (wanted, provided) = (desired.contains(name), current.contains(name));
        // A pending name is SPAM's link only if the generation that wanted it
        // was committed (it is active now) and the entry is exactly SPAM's.
        let held = linked || (pending && provided && entry == Entry::Ours);
        let list = match entry {
            Entry::Ours if held && wanted => &mut plan.keep,
            Entry::Ours if held => &mut plan.remove,
            Entry::Ours if wanted => &mut plan.adopt,
            Entry::Missing if wanted => &mut plan.add,
            Entry::Ours | Entry::Missing => &mut plan.forget,
            Entry::Other => {
                if wanted && !provided {
                    return Err(Refusal::Foreign(name.clone()));
                }
                if linked || pending {
                    let why = if linked { Release::Replaced } else { Release::Occupied };
                    plan.release.push((name.clone(), why));
                }
                if wanted {
                    plan.occupied.push(name.clone());
                }
                continue;
            }
        };
        list.push(name.clone());
    }
    Ok(plan)
}

/// A name that can be a link in ~/.local/bin: one package path component.
pub fn valid_name(name: &str) -> bool {
    !name.contains('/') && crate::package::valid_path(name)
}

/// The names to link for `db`: every NAME for which a lookup of
/// `current/tree/bin/NAME` ends at a regular file of the merged tree (default
/// versions only). `bin` and NAME are resolved through the tree's validated link
/// graph (`database::resolve`), so `bin -> sbin`, `bin -> usr/bin` or a chain of
/// links name the files of the directory they reach, and a `bin/` entry linking
/// to a file elsewhere is a name. Not names: directories, links resolving to a
/// directory (and everything below either), dangling links (PR #110 re-review).
/// This is the one definition of "the names the default profile provides in
/// `bin/`": the link plan, the unusable-directory rule, `check` and the
/// foreign-entry refusal all use it.
///
/// One link budget (PR #110 re-review, P3): starting a program as
/// `~/.local/bin/NAME` is one kernel path lookup, and Linux follows at most 40
/// symbolic links in one lookup (`MAXSYMLINKS`), counting each link wherever it
/// is. On that lookup the kernel follows exactly these links:
///
/// 1. `~/.local/bin/NAME` itself (SPAM's link, absolute text through STATE);
/// 2. `STATE/profiles/default/current` -> `generations/g-HEX`;
/// 3. every link of the merged tree on the way from `tree/bin` to the file:
///    `bin` itself and any chain it starts, NAME and any chain it starts,
///    counted by `database::resolve_within`;
/// 4. the tree's entry for a regular file, a link into
///    `STATE/store/DIGEST/root/PATH`.
///
/// No other link: every component of `~/.local/bin` and of STATE is a real
/// directory (SPAM refuses symbolic links there), `generations/g-HEX`, `tree/`,
/// its directories and the store object directories are real directories, and
/// the store file is a regular file. So the merged tree may add at most
/// 40 - 3 = 37 links on the whole path `bin/NAME`, counted in one budget; a
/// longer lookup is treated like any name that does not resolve to a regular
/// file (not linked).
pub fn desired(db: &Database) -> Result<BTreeSet<String>> {
    let tree = db.owners()?;
    let is_dir = |path: &str| path.is_empty() || tree.get(path).is_some_and(|(_, f)| f.kind == "directory");
    let Some(bin) = database::resolve(&tree, "bin").filter(|p| is_dir(p)) else {
        return Ok(BTreeSet::new());
    };
    let prefix = if bin.is_empty() { String::new() } else { format!("{}/", bin) };
    // Candidates are the entries of the directory `bin` reaches; each one is
    // then checked by ONE lookup of `bin/NAME` from the tree root, so the links
    // of `bin` and of NAME share one budget (never a fresh one per segment).
    Ok(tree
        .keys()
        .filter_map(|path| path.strip_prefix(prefix.as_str()))
        .filter(|leaf| !leaf.is_empty() && !leaf.contains('/'))
        .filter(|leaf| {
            database::resolve_within(&tree, &format!("bin/{}", leaf), TREE_LINKS)
                .and_then(|target| tree.get(target.as_str()))
                .is_some_and(|(_, f)| f.kind == "file")
        })
        .map(ToString::to_string)
        .collect())
}

/// Linux's limit on symbolic links followed in one path lookup (`MAXSYMLINKS`).
pub const KERNEL_LINK_LIMIT: usize = 40;
/// Links on the lookup of `~/.local/bin/NAME` outside the merged tree: the
/// generated link, `current`, and the tree's link of a regular file into the
/// store (see `desired`).
pub const OUTSIDE_TREE_LINKS: usize = 3;
/// Links the merged tree may add on the whole path `bin/NAME`.
pub const TREE_LINKS: usize = KERNEL_LINK_LIMIT - OUTSIDE_TREE_LINKS;

/// The refusal for a record `parse_record` would not accept back.
pub const TOO_MANY: &str = "too many executables for ~/.local/bin: spam records at most 4096 linked names in at most 1 MiB (links.json)";

fn names_json(names: &BTreeSet<String>) -> Json {
    Json::Array(names.iter().map(|n| Json::String(n.clone())).collect())
}

/// Encode the record: format, the link directory it belongs to, sorted
/// `links` and `pending`. Refuses (TOO_MANY) anything `parse_record` would not
/// accept back: more than MAX_LINKS names or more than MAX_RECORD bytes.
pub fn encode_record(directory: &str, record: &Record) -> Result<Vec<u8>> {
    if record.links.len() + record.pending.len() > MAX_LINKS {
        return Err(Error::Links(TOO_MANY.to_string()));
    }
    let value = Json::Object(
        [
            ("directory".to_string(), Json::String(directory.to_string())),
            ("format".to_string(), Json::from_u64(RECORD_FORMAT)),
            ("links".to_string(), names_json(&record.links)),
            ("pending".to_string(), names_json(&record.pending)),
        ]
        .into_iter()
        .collect(),
    );
    let mut bytes = json::to_string(&value).into_bytes();
    bytes.push(b'\n');
    if bytes.len() > MAX_RECORD {
        return Err(Error::Links(TOO_MANY.to_string()));
    }
    Ok(bytes)
}

fn parse_names(value: &Json, key: &str) -> Result<BTreeSet<String>> {
    let Some(Json::Array(list)) = value.get(key) else {
        return Err(Error::Invalid("malformed link record"));
    };
    if list.len() > MAX_LINKS {
        return Err(Error::Invalid("too many recorded links"));
    }
    let mut names = BTreeSet::new();
    let mut last: Option<&str> = None;
    for item in list {
        let name = item
            .as_str()
            .filter(|n| valid_name(n))
            .ok_or(Error::Invalid("invalid recorded link name"))?;
        if last.is_some_and(|l| l >= name) {
            return Err(Error::Invalid("recorded links must be sorted and unique"));
        }
        last = Some(name);
        names.insert(name.to_string());
    }
    Ok(names)
}

/// Parse a record. It must name exactly `directory` and hold at most MAX_LINKS
/// strictly sorted, valid names in `links` and `pending` together, none in both.
pub fn parse_record(bytes: &[u8], directory: &str) -> Result<Record> {
    if bytes.len() > MAX_RECORD {
        return Err(Error::Invalid("link record too large"));
    }
    let value = json::parse(bytes).map_err(|_| Error::Invalid("malformed link record"))?;
    if !matches!(&value, Json::Object(m) if m.len() == 4) {
        return Err(Error::Invalid("malformed link record"));
    }
    if value.get("format").and_then(Json::as_u64) != Some(RECORD_FORMAT) {
        return Err(Error::Invalid("unsupported link record format"));
    }
    if value.get("directory").and_then(Json::as_str) != Some(directory) {
        return Err(Error::Invalid("link record belongs to another directory"));
    }
    let record = Record {
        links: parse_names(&value, "links")?,
        pending: parse_names(&value, "pending")?,
    };
    if record.links.len() + record.pending.len() > MAX_LINKS {
        return Err(Error::Invalid("too many recorded links"));
    }
    if !record.links.is_disjoint(&record.pending) {
        return Err(Error::Invalid("a recorded link cannot also be pending"));
    }
    Ok(record)
}

/// Linux errno values the FFI crate does not declare.
const ENOTDIR: i32 = 20;
const EACCES: i32 = 13;
const ELOOP: i32 = 40;

/// Why the link directory (or a directory above it) cannot be used, from an
/// error opening it; None for any other error.
fn unusable(e: &Error) -> Option<&'static str> {
    match e {
        Error::Io(ELOOP | ENOTDIR) | Error::Invalid(fs::SYMLINK_COMPONENT) => {
            Some("it or a directory above it is a symbolic link or not a directory")
        }
        Error::Io(EACCES) => Some("it or a directory above it cannot be examined (permission denied)"),
        Error::Invalid("unsafe state path ancestor") => {
            Some("a directory above it is owned by another user or writable by group or others")
        }
        _ => None,
    }
}

/// Open the link directory. Its ancestors follow the state-path rules; the
/// directory itself must belong to the caller and not be group/other writable.
/// A missing directory is None unless `create` (created 0700). An unusable
/// directory is `Error::LinkDirectory(reason)`.
pub fn open_dir(path: &str, create: bool) -> Result<Option<Fd>> {
    let (parent, leaf) = path
        .rsplit_once('/')
        .filter(|(_, leaf)| valid_name(leaf))
        .ok_or(Error::Invalid("invalid ~/.local/bin path"))?;
    let reason = |e: Error| match unusable(&e) {
        Some(why) => Error::LinkDirectory(why.to_string()),
        None => e,
    };
    let parent = match fs::absolute_with(if parent.is_empty() { "/" } else { parent }, create, Policy::Private, false) {
        Ok(fd) => fd,
        Err(Error::Io(ffi::ENOENT)) if !create => return Ok(None),
        Err(e) => return Err(reason(e)),
    };
    let fd = match parent.dir(leaf) {
        Ok(fd) => fd,
        Err(Error::Io(ffi::ENOENT)) if create => parent.mkdir_mode(leaf, 0o700)?,
        Err(Error::Io(ffi::ENOENT)) => return Ok(None),
        Err(e) => return Err(reason(e)),
    };
    let st = fd.stat()?;
    if st.st_uid != fs::uid() {
        return Err(Error::LinkDirectory("it is not owned by you".to_string()));
    }
    if st.st_mode & 0o022 != 0 {
        return Err(Error::LinkDirectory("it is writable by group or others".to_string()));
    }
    Ok(Some(fd))
}

/// Classify one entry of the link directory.
pub fn observe(dir: &Fd, name: &str, state: &str) -> Result<Entry> {
    let st = match fs::lstat(dir, name) {
        Ok(st) => st,
        Err(Error::Io(ffi::ENOENT)) => return Ok(Entry::Missing),
        Err(e) => return Err(e),
    };
    if st.st_mode & ffi::S_IFMT == ffi::S_IFLNK
        && st.st_uid == fs::uid()
        && dir.readlink(name).ok().as_deref() == Some(&scope::link_text(state, name))
    {
        Ok(Entry::Ours)
    } else {
        Ok(Entry::Other)
    }
}

/// The record as read: missing is empty; a record SPAM cannot read back is
/// `Damaged` with the reason (mutations refuse it, `check` rebuilds it).
#[derive(Debug)]
pub enum Loaded {
    Read(Record),
    Damaged(&'static str),
}

/// Read the record from the profile directory.
pub fn read_record(profile: &Fd, directory: &str) -> Result<Loaded> {
    match profile.read(RECORD, MAX_RECORD, true) {
        Ok(bytes) => Ok(match parse_record(&bytes, directory) {
            Ok(r) => Loaded::Read(r),
            Err(Error::Invalid(why)) => Loaded::Damaged(why),
            Err(e) => return Err(e),
        }),
        Err(Error::Io(ffi::ENOENT)) => Ok(Loaded::Read(Record::default())),
        Err(Error::Io(ELOOP)) => Ok(Loaded::Damaged("the link record is a symbolic link")),
        Err(Error::Invalid(why)) => Ok(Loaded::Damaged(why)),
        Err(e) => Err(e),
    }
}

/// The refusal of a mutation while the record is damaged.
pub fn damaged(profile: &str, why: &str) -> Error {
    Error::Links(format!(
        "the ~/.local/bin link record {}/{} is damaged ({}); run spam check to rebuild it from the links in ~/.local/bin",
        profile, RECORD, why
    ))
}

/// Replace the record atomically (write, sync, rename, sync the directory).
pub fn write_record(profile: &Fd, directory: &str, record: &Record, policy: Policy) -> Result<()> {
    let bytes = encode_record(directory, record)?;
    match profile.unlink(PENDING) {
        Ok(()) | Err(Error::Io(ffi::ENOENT)) => {}
        Err(e) => return Err(e),
    }
    profile.write_new_mode(PENDING, &bytes, policy.file_mode())?;
    profile.rename(PENDING, profile, RECORD)?;
    profile.sync()
}

/// Remove links that are still exactly SPAM's; anything else is left alone and
/// reported as changed.
pub fn remove(dir: &Fd, names: &[String], state: &str) -> Result<()> {
    for name in names {
        match observe(dir, name, state)? {
            Entry::Ours => dir.unlink(name)?,
            Entry::Missing => {}
            Entry::Other => return Err(Error::Dirty(name.clone())),
        }
    }
    dir.sync()
}

/// Create missing links; an existing entry is never replaced.
pub fn add(dir: &Fd, names: &[String], state: &str) -> Result<()> {
    for name in names {
        match observe(dir, name, state)? {
            Entry::Missing => dir.link(name, &scope::link_text(state, name))?,
            Entry::Ours => {}
            Entry::Other => return Err(Error::Conflict(name.clone())),
        }
    }
    dir.sync()
}

/// Turn a refusal into the command error, naming the full path.
pub fn refusal(directory: &str, r: Refusal) -> Error {
    match r {
        Refusal::Foreign(n) => Error::Conflict(format!(
            "{}/{} (an existing entry not created by spam; move it away first)",
            directory, n
        )),
    }
}

/// A planned ~/.local/bin update for one database.
pub struct LinkSync {
    pub directory: String,
    pub plan: Plan,
    state: String,
    /// The record as read (empty when it was damaged and is being rebuilt).
    pub recorded: Record,
    intent: Record,
    result: Record,
    /// Why ~/.local/bin cannot be used; then no link is observed or changed.
    pub unusable: Option<String>,
    /// The damaged record `check` rebuilds.
    pub rebuilt: Option<&'static str>,
}
impl LinkSync {
    /// Observe the directory and decide. `current` are the names of the active
    /// generation (empty without one). Refused: a name this operation newly
    /// wants that a foreign entry occupies, any link change while ~/.local/bin
    /// is unusable, and a record SPAM could not read back (TOO_MANY). Nothing
    /// is written here.
    pub fn plan(
        directory: &str,
        state: &str,
        loaded: Loaded,
        current: &BTreeSet<String>,
        db: &Database,
        check: bool,
    ) -> Result<Self> {
        let desired = desired(db)?;
        let (recorded, rebuilt) = match loaded {
            Loaded::Read(r) => (r, None),
            Loaded::Damaged(why) if check => (Record::default(), Some(why)),
            Loaded::Damaged(why) => {
                return Err(damaged(&scope::profile_path(state, scope::DEFAULT), why))
            }
        };
        let mut sync = Self {
            directory: directory.to_string(),
            plan: Plan::default(),
            state: state.to_string(),
            intent: recorded.clone(),
            result: recorded.clone(),
            recorded,
            unusable: None,
            rebuilt,
        };
        let dir = match open_dir(directory, false) {
            Ok(dir) => dir,
            Err(Error::LinkDirectory(why)) => {
                // Only an operation that changes the names the profile
                // provides would add or remove a link (D-093 answer c).
                if desired != *current {
                    return Err(Error::LinkDirectory(format!(
                        "~/.local/bin ({}) cannot hold spam's links: {}; spam creates and removes links only in a real directory that you own and only you can write, so this operation, which would add or remove links there, is refused (fix the directory and retry)",
                        directory, why
                    )));
                }
                // Nothing is observed, changed or rewritten, not even a
                // damaged record: it is rebuilt once the directory is usable.
                sync.unusable = Some(why);
                sync.rebuilt = None;
                return Ok(sync);
            }
            Err(e) => return Err(e),
        };
        let mut observed = BTreeMap::new();
        if let Some(dir) = dir {
            let names: BTreeSet<&String> = sync
                .recorded
                .links
                .iter()
                .chain(&sync.recorded.pending)
                .chain(&desired)
                .collect();
            for name in names {
                observed.insert(name.clone(), observe(&dir, name, state)?);
            }
        }
        sync.plan = decide(&sync.recorded, current, &desired, &observed)
            .map_err(|r| refusal(directory, r))?;
        sync.intent = sync.plan.intent(current);
        sync.result = sync.plan.result();
        // Refuse here, before anything is staged, what could not be read back.
        encode_record(directory, &sync.intent)?;
        encode_record(directory, &sync.result)?;
        Ok(sync)
    }
    /// Whether anything (a link or the record) would change.
    pub fn pending_work(&self) -> bool {
        self.plan.changes() || self.intent != self.recorded || self.result != self.recorded || self.rebuilt.is_some()
    }
    /// Write the record ahead of the pointer rename.
    pub fn record_intent(&self, profile: &Fd, policy: Policy) -> Result<()> {
        if self.unusable.is_none() && (self.intent != self.recorded || self.rebuilt.is_some()) {
            write_record(profile, &self.directory, &self.intent, policy)?;
        }
        Ok(())
    }
    /// After the pointer rename: remove and add links, then record the result.
    pub fn apply(&self, profile: &Fd, policy: Policy, hook: Hook) -> Result<()> {
        let dir = match self.unusable {
            Some(_) => None,
            None => open_dir(&self.directory, !self.plan.add.is_empty())?,
        };
        if let Some(dir) = &dir {
            remove(dir, &self.plan.remove, &self.state)?;
        }
        hook("links-removed")?;
        if let Some(dir) = &dir {
            add(dir, &self.plan.add, &self.state)?;
        }
        hook("links-added")?;
        if self.unusable.is_none() && self.result != self.intent {
            write_record(profile, &self.directory, &self.result, policy)?;
        }
        hook("links-recorded")
    }
    fn path(&self, name: &str) -> String {
        format!("{}/{}", scope::normal(&self.directory), name)
    }
    /// The plan entries for the transaction output.
    pub fn changes(&self) -> Vec<Json> {
        let entry = |action: &str, name: &String| {
            crate::database::object(&[
                ("action", Json::String(action.to_string())),
                ("name", Json::String(name.clone())),
                ("path", Json::String(self.path(name))),
            ])
        };
        let mut out: Vec<_> = self.plan.remove.iter().map(|n| entry("unlink", n)).collect();
        out.extend(self.plan.add.iter().map(|n| entry("link", n)));
        out.extend(self.plan.adopt.iter().map(|n| entry("adopt", n)));
        out.extend(self.released());
        if let Some(why) = &self.unusable {
            out.push(crate::database::object(&[
                ("action", Json::String("links-skipped".to_string())),
                ("path", Json::String(scope::normal(&self.directory))),
                (
                    "reason",
                    Json::String(format!(
                        "~/.local/bin cannot hold spam's links: {}; this operation changes no link",
                        why
                    )),
                ),
            ]));
        }
        out
    }
    /// The released names with their reasons.
    pub fn released(&self) -> Vec<Json> {
        self.plan
            .release
            .iter()
            .map(|(n, why)| {
                crate::database::object(&[
                    ("action", Json::String("release".to_string())),
                    ("name", Json::String(n.clone())),
                    ("path", Json::String(self.path(n))),
                    ("reason", Json::String(why.text().to_string())),
                ])
            })
            .collect()
    }
    /// `check`'s report: what was repaired ("rebuild …", then "remove NAME",
    /// "add NAME", "adopt NAME" in name order), released names, desired names
    /// another entry occupies, and warnings.
    pub fn report(&self) -> Report {
        let mut repaired = Vec::new();
        if let Some(why) = self.rebuilt {
            repaired.push(format!("rebuild links.json ({})", why));
        }
        let mut actions: Vec<(&String, &str)> = self.plan.remove.iter().map(|n| (n, "remove")).collect();
        actions.extend(self.plan.add.iter().map(|n| (n, "add")));
        actions.extend(self.plan.adopt.iter().map(|n| (n, "adopt")));
        actions.sort();
        repaired.extend(actions.iter().map(|(n, a)| format!("{} {}", a, n)));
        let released = self
            .plan
            .release
            .iter()
            .map(|(n, why)| (n.clone(), self.path(n), why.text()))
            .collect();
        let occupied = self.plan.occupied.iter().map(|n| self.path(n)).collect();
        let warnings = self
            .unusable
            .iter()
            .map(|why| {
                format!(
                    "~/.local/bin ({}) cannot hold spam's links: {}; links were neither checked nor changed",
                    scope::normal(&self.directory),
                    why
                )
            })
            .collect();
        Report {
            repaired,
            released,
            occupied,
            warnings,
        }
    }
}
/// What `check` found and did in ~/.local/bin.
#[derive(Debug, Default)]
pub struct Report {
    pub repaired: Vec<String>,
    /// (name, path, reason)
    pub released: Vec<(String, String, &'static str)>,
    pub occupied: Vec<String>,
    pub warnings: Vec<String>,
}
pub fn links_error(e: Error) -> Error {
    match e {
        Error::Io(n) => Error::LinksIncomplete(n),
        _ => Error::LinksIncomplete(ffi::EIO),
    }
}
