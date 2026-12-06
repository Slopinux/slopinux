//! `~/.local/bin` integration (Stage 8 #8, D-093). Only the user scope's default
//! profile at its default state directory has it. Every link SPAM creates is
//! `~/.local/bin/NAME -> STATE/profiles/default/current/tree/bin/NAME`, a stable
//! path through the `current` pointer, so a generation switch needs relinking
//! only for added and removed names.
//!
//! SPAM records the names it created in `profiles/default/links.json` and never
//! touches any other entry. The record is written ahead: before the pointer
//! rename it becomes (old record ∪ new names), and only after the links are
//! updated does it become exactly the new names. A crash anywhere therefore
//! leaves every SPAM-created link recorded, and `decide` repairs the rest.
use crate::{
    database::Database,
    fs::{self, Error, Fd, Policy, Result},
    store::Hook,
    json::{self, Json},
    scope,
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
pub const MAX_LINKS: usize = 4096;

/// What occupies `~/.local/bin/NAME`.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Entry {
    Missing,
    /// A symlink owned by the caller whose text is exactly SPAM's link text.
    Ours,
    /// Anything else: a file, directory, or a link with another text or owner.
    Other,
}

/// The link changes that bring `~/.local/bin` to the desired names.
#[derive(Debug, Clone, Default, PartialEq, Eq)]
pub struct Plan {
    /// Desired names whose link is missing (new, or a repair).
    pub add: Vec<String>,
    /// Recorded links that are no longer desired.
    pub remove: Vec<String>,
    /// Recorded, desired and in place.
    pub keep: Vec<String>,
    /// Recorded names that are neither desired nor present: dropped from the record.
    pub forget: Vec<String>,
}
impl Plan {
    pub fn changes(&self) -> bool {
        !self.add.is_empty() || !self.remove.is_empty()
    }
}

/// Why the links cannot be brought to the desired state without touching an
/// entry SPAM does not own.
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum Refusal {
    /// A desired name is taken by an entry SPAM did not create.
    Foreign(String),
    /// An entry SPAM created was replaced or changed by someone else.
    Tampered(String),
}

/// Pure link planning. `observed` holds the entry for each name of
/// `recorded ∪ desired`; an absent key means `Missing`. Names are examined in
/// sorted order and the first refusal is returned.
pub fn decide(
    recorded: &BTreeSet<String>,
    desired: &BTreeSet<String>,
    observed: &BTreeMap<String, Entry>,
) -> core::result::Result<Plan, Refusal> {
    let mut plan = Plan::default();
    for name in recorded.union(desired) {
        let entry = observed.get(name).copied().unwrap_or(Entry::Missing);
        let (wanted, ours) = (desired.contains(name), recorded.contains(name));
        let list = match (wanted, ours, entry) {
            (true, true, Entry::Ours) => &mut plan.keep,
            (true, _, Entry::Missing) => &mut plan.add,
            (true, false, _) => return Err(Refusal::Foreign(name.clone())),
            (_, true, Entry::Other) => return Err(Refusal::Tampered(name.clone())),
            (false, true, Entry::Ours) => &mut plan.remove,
            (false, true, Entry::Missing) => &mut plan.forget,
            (false, false, _) => continue,
        };
        list.push(name.clone());
    }
    Ok(plan)
}

/// A name that can be a link in ~/.local/bin: one package path component.
pub fn valid_name(name: &str) -> bool {
    !name.contains('/') && crate::package::valid_path(name)
}

/// The names to link for `db`: non-directory entries directly in the merged
/// tree's `bin/` (default versions only).
pub fn desired(db: &Database) -> Result<BTreeSet<String>> {
    Ok(db
        .owners()?
        .iter()
        .filter(|(_, (_, f))| f.kind != "directory")
        .filter_map(|(path, _)| path.strip_prefix("bin/"))
        .filter(|leaf| !leaf.contains('/'))
        .map(ToString::to_string)
        .collect())
}

/// Encode the record: format, the link directory it belongs to, sorted names.
pub fn encode_record(directory: &str, names: &BTreeSet<String>) -> Vec<u8> {
    let value = Json::Object(
        [
            ("directory".to_string(), Json::String(directory.to_string())),
            ("format".to_string(), Json::from_u64(RECORD_FORMAT)),
            (
                "links".to_string(),
                Json::Array(names.iter().map(|n| Json::String(n.clone())).collect()),
            ),
        ]
        .into_iter()
        .collect(),
    );
    let mut bytes = json::to_string(&value).into_bytes();
    bytes.push(b'\n');
    bytes
}

/// Parse a record. It must name exactly `directory`, and hold at most
/// MAX_LINKS strictly sorted, valid names.
pub fn parse_record(bytes: &[u8], directory: &str) -> Result<BTreeSet<String>> {
    if bytes.len() > MAX_RECORD {
        return Err(Error::Invalid("link record too large"));
    }
    let value = json::parse(bytes).map_err(|_| Error::Invalid("malformed link record"))?;
    if !matches!(&value, Json::Object(m) if m.len() == 3) {
        return Err(Error::Invalid("malformed link record"));
    }
    if value.get("format").and_then(Json::as_u64) != Some(RECORD_FORMAT) {
        return Err(Error::Invalid("unsupported link record format"));
    }
    if value.get("directory").and_then(Json::as_str) != Some(directory) {
        return Err(Error::Invalid("link record belongs to another directory"));
    }
    let Some(Json::Array(list)) = value.get("links") else {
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

/// Open the link directory. Its ancestors follow the state-path rules; the
/// directory itself must belong to the caller and not be group/other writable.
/// A missing directory is None unless `create` (created 0700).
pub fn open_dir(path: &str, create: bool) -> Result<Option<Fd>> {
    let (parent, leaf) = path
        .rsplit_once('/')
        .filter(|(_, leaf)| valid_name(leaf))
        .ok_or(Error::Invalid("invalid ~/.local/bin path"))?;
    let parent = match fs::absolute_with(if parent.is_empty() { "/" } else { parent }, create, Policy::Private, false) {
        Ok(fd) => fd,
        Err(Error::Io(ffi::ENOENT)) if !create => return Ok(None),
        Err(e) => return Err(e),
    };
    let fd = match parent.dir(leaf) {
        Ok(fd) => fd,
        Err(Error::Io(ffi::ENOENT)) if create => parent.mkdir_mode(leaf, 0o700)?,
        Err(Error::Io(ffi::ENOENT)) => return Ok(None),
        Err(e) => return Err(e),
    };
    let st = fd.stat()?;
    if st.st_uid != fs::uid() || st.st_mode & 0o022 != 0 {
        return Err(Error::Invalid(
            "~/.local/bin must belong to the caller and not be group/other writable",
        ));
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

/// Read the record from the profile directory; a missing record is empty.
pub fn read_record(profile: &Fd, directory: &str) -> Result<BTreeSet<String>> {
    match profile.read(RECORD, MAX_RECORD, true) {
        Ok(bytes) => parse_record(&bytes, directory),
        Err(Error::Io(ffi::ENOENT)) => Ok(BTreeSet::new()),
        Err(e) => Err(e),
    }
}

/// Replace the record atomically (write, sync, rename, sync the directory).
pub fn write_record(
    profile: &Fd,
    directory: &str,
    names: &BTreeSet<String>,
    policy: Policy,
) -> Result<()> {
    match profile.unlink(PENDING) {
        Ok(()) | Err(Error::Io(ffi::ENOENT)) => {}
        Err(e) => return Err(e),
    }
    profile.write_new_mode(PENDING, &encode_record(directory, names), policy.file_mode())?;
    profile.rename(PENDING, profile, RECORD)?;
    profile.sync()
}

/// Remove links that are still exactly SPAM's; anything else is left alone and
/// reported as tampered.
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
        Refusal::Tampered(n) => Error::Dirty(format!(
            "{}/{} (a link created by spam was changed or replaced)",
            directory, n
        )),
    }
}

/// A planned ~/.local/bin update for one database.
pub struct LinkSync {
    pub directory: String,
    pub plan: Plan,
    state: String,
    pub recorded: BTreeSet<String>,
    pub desired: BTreeSet<String>,
}
impl LinkSync {
    /// Observe the directory and decide. Without state (a dry run on a missing
    /// profile) pass an empty record.
    pub fn plan(
        directory: &str,
        state: &str,
        recorded: BTreeSet<String>,
        db: &Database,
    ) -> Result<Self> {
        let desired = desired(db)?;
        let mut observed = BTreeMap::new();
        if let Some(dir) = open_dir(directory, false)? {
            for name in recorded.union(&desired) {
                observed.insert(name.clone(), observe(&dir, name, state)?);
            }
        }
        let plan = decide(&recorded, &desired, &observed)
            .map_err(|r| refusal(directory, r))?;
        Ok(Self {
            directory: directory.to_string(),
            plan,
            state: state.to_string(),
            recorded,
            desired,
        })
    }
    pub fn record_intent(&self, profile: &Fd, policy: Policy) -> Result<()> {
        let intent: BTreeSet<String> =
            self.recorded.union(&self.desired).cloned().collect();
        if intent != self.recorded {
            write_record(profile, &self.directory, &intent, policy)?;
        }
        Ok(())
    }
    pub fn apply(&self, profile: &Fd, policy: Policy, hook: Hook) -> Result<()> {
        let dir = open_dir(&self.directory, !self.plan.add.is_empty())?;
        if let Some(dir) = &dir {
            remove(dir, &self.plan.remove, &self.state)?;
        }
        hook("links-removed")?;
        if let Some(dir) = &dir {
            add(dir, &self.plan.add, &self.state)?;
        }
        hook("links-added")?;
        write_record(profile, &self.directory, &self.desired, policy)?;
        hook("links-recorded")
    }
    /// The plan entries for the transaction output.
    pub fn changes(&self) -> Vec<crate::json::Json> {
        let entry = |action: &str, name: &String| {
            crate::database::object(&[
                ("action", crate::json::Json::String(action.to_string())),
                ("name", crate::json::Json::String(name.clone())),
                (
                    "path",
                    crate::json::Json::String(format!("{}/{}", scope::normal(&self.directory), name)),
                ),
            ])
        };
        let mut out: Vec<_> = self.plan.remove.iter().map(|n| entry("unlink", n)).collect();
        out.extend(self.plan.add.iter().map(|n| entry("link", n)));
        out
    }
}
pub fn links_error(e: Error) -> Error {
    match e {
        Error::Io(n) => Error::LinksIncomplete(n),
        _ => Error::LinksIncomplete(ffi::EIO),
    }
}
