//! Profile lockfiles: `spam lock` and `spam unlock` (Stage 8 #12 part 3, D-135).
//!
//! Owners' answer 8 (relayed by the project member who forwards the owners'
//! decisions, 2026-12-06): `spam lock` writes a lockfile with exact versions and
//! hashes of the profile; while it exists, installs and upgrades may only use
//! those versions; `spam unlock` removes it. Everything else here is the
//! agent's choice awaiting the owners, recorded in D-135.
//!
//! The lockfile is `STATE/profiles/NAME/lock.json`, one per profile of a scope,
//! owned by the scope's owner with the scope's file mode (0600 user, 0644
//! system). Its exact bytes (format 1, no other form is accepted):
//!
//! ```text
//! {"format":1,"packages":[{"archive":"<64 hex>","name":"NAME","version":"VERSION"},…]}\n
//! ```
//!
//! One entry for every installed record of the profile when it was locked
//! (explicit and dependency, every installed version), sorted by name and then
//! version order, at most `database::MAX_PACKAGES`; `archive` is the lowercase
//! SHA-256 of the signed archive (the store object's name). Parsing is strict:
//! exactly these keys, valid names and versions, no duplicates, and the bytes
//! must be the canonical encoding of what they parse to.
//!
//! While a lockfile exists, every record an operation would add to the profile
//! (one that is not already installed with the same name, version and archive)
//! must be one of its entries, or the whole operation is refused with the code
//! `locked` before anything is written. The rule is applied where install,
//! upgrade and import choose versions (repository offers outside the lock are
//! not considered), again on the finished plan, and once more in
//! `Store::publish`, the single place every change of a profile commits.
//! Removing records, marks, protection, `use` and `pin` add no record and are
//! not affected. A lockfile that cannot be used (a symbolic link, another owner
//! or mode, too large, not exactly the format) refuses every operation that
//! would add a record until `spam unlock` (or the user) removes it.
use crate::{
    database::{self, Database, Record, MAX_PACKAGES},
    fs::{self, Error, Fd, Policy, Result},
    json::{self, Json},
    repos::{self, Unusable},
    store::Hook,
    version::Version,
    versions,
};
use alloc::{
    format,
    string::{String, ToString},
    vec::Vec,
};
use sloplibc::ffi;

/// The lockfile's name in the profile directory.
pub const FILE: &str = "lock.json";
/// The only lockfile format this version reads and writes.
pub const FORMAT: u64 = 1;
/// The largest lockfile read: 256 entries of the longest name, version and
/// digest fit with room to spare.
pub const MAX_LOCK: usize = 128 * 1024;

/// One locked record.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Entry {
    pub name: String,
    pub version: String,
    /// The archive's SHA-256, 64 lowercase hex digits.
    pub archive: String,
}

/// A parsed lockfile.
#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct Lock {
    pub entries: Vec<Entry>,
}

fn order(a: &Entry, b: &Entry) -> core::cmp::Ordering {
    a.name.cmp(&b.name).then_with(|| match (Version::parse(&a.version), Version::parse(&b.version)) {
        (Ok(x), Ok(y)) => x.cmp(&y),
        _ => a.version.cmp(&b.version),
    })
}

fn hex64(s: &str) -> bool {
    s.len() == 64 && s.bytes().all(|b| b.is_ascii_digit() || (b'a'..=b'f').contains(&b))
}

impl Lock {
    /// The lock of every installed record of `db`.
    pub fn of(db: &Database) -> Lock {
        let mut entries: Vec<Entry> = db
            .packages
            .iter()
            .map(|r| Entry {
                name: r.name.clone(),
                version: r.version.clone(),
                archive: r.archive.clone(),
            })
            .collect();
        entries.sort_by(order);
        Lock { entries }
    }

    /// The canonical bytes.
    pub fn encode(&self) -> Vec<u8> {
        let packages = self
            .entries
            .iter()
            .map(|e| {
                database::object(&[
                    ("archive", Json::String(e.archive.clone())),
                    ("name", Json::String(e.name.clone())),
                    ("version", Json::String(e.version.clone())),
                ])
            })
            .collect();
        let value = database::object(&[("format", Json::from_u64(FORMAT)), ("packages", Json::Array(packages))]);
        let mut bytes = json::to_string(&value).into_bytes();
        bytes.push(b'\n');
        bytes
    }

    /// Parse a lockfile strictly (see the module documentation).
    pub fn parse(bytes: &[u8]) -> core::result::Result<Lock, &'static str> {
        if bytes.len() > MAX_LOCK {
            return Err("it is larger than 128 KiB");
        }
        let value = json::parse(bytes).map_err(|_| "it is not valid JSON")?;
        if !matches!(&value, Json::Object(m) if m.len() == 2) {
            return Err("it must be an object with exactly format and packages");
        }
        if value.get("format").and_then(Json::as_u64) != Some(FORMAT) {
            return Err("its format is not 1");
        }
        let list = value
            .get("packages")
            .and_then(Json::as_array)
            .ok_or("packages must be an array")?;
        if list.len() > MAX_PACKAGES {
            return Err("it locks more than 256 packages");
        }
        let mut entries: Vec<Entry> = Vec::with_capacity(list.len());
        for item in list {
            if !matches!(item, Json::Object(m) if m.len() == 3) {
                return Err("each package must be an object with exactly archive, name and version");
            }
            let field = |key: &str| item.get(key).and_then(Json::as_str).ok_or("a package field is not a string");
            let (name, version, archive) = (field("name")?, field("version")?, field("archive")?);
            if !database::identifier(name) {
                return Err("a package name is not valid");
            }
            if Version::parse(version).is_err() || versions::check_component(name, version).is_err() {
                return Err("a package version is not valid");
            }
            if !hex64(archive) {
                return Err("an archive digest is not 64 lowercase hex digits");
            }
            let entry = Entry {
                name: name.to_string(),
                version: version.to_string(),
                archive: archive.to_string(),
            };
            if let Some(last) = entries.last() {
                match order(last, &entry) {
                    core::cmp::Ordering::Less => {}
                    core::cmp::Ordering::Equal => return Err("a package is locked twice"),
                    core::cmp::Ordering::Greater => return Err("packages are not sorted by name and version"),
                }
            }
            entries.push(entry);
        }
        let lock = Lock { entries };
        if lock.encode() != bytes {
            return Err("it is not in the canonical form spam lock writes");
        }
        Ok(lock)
    }

    /// Whether `name@version` with archive `archive` is locked.
    pub fn allows(&self, name: &str, version: &str, archive: &str) -> bool {
        self.entries
            .iter()
            .any(|e| e.name == name && e.version == version && e.archive == archive)
    }

    /// The locked versions of `name`, in version order.
    pub fn versions(&self, name: &str) -> Vec<&str> {
        self.entries.iter().filter(|e| e.name == name).map(|e| e.version.as_str()).collect()
    }
}

/// The shown path of a profile's lockfile.
pub fn shown(profile_dir: &str) -> String {
    format!("{}/{}", profile_dir, FILE)
}

fn unusable(path: &str, why: &str) -> Error {
    repos::error(
        "invalid",
        format!(
            "the lockfile {} cannot be used: {}; nothing that adds a package is done while it exists (spam unlock removes it)",
            path, why
        ),
    )
}

/// Read the lockfile of the profile directory `home`; None when there is none.
/// It must be a single-link regular file of the scope's owner with the scope's
/// file mode, at most `MAX_LOCK` bytes, opened without following a link.
pub fn read(home: &Fd, policy: Policy, path: &str) -> Result<Option<Lock>> {
    match repos::read_checked(home, FILE, MAX_LOCK, policy) {
        Ok(bytes) => Lock::parse(&bytes).map(Some).map_err(|why| unusable(path, why)),
        Err(Unusable::Missing) => Ok(None),
        Err(u) => Err(unusable(path, u.text())),
    }
}

/// The records of `new` that `old` does not hold with the same name, version
/// and archive: the ones a change would add.
pub fn added<'a>(old: &Database, new: &'a Database) -> Vec<&'a Record> {
    new.packages
        .iter()
        .filter(|r| {
            !old.packages
                .iter()
                .any(|o| o.name == r.name && o.version == r.version && o.archive == r.archive)
        })
        .collect()
}

/// The refusal for a record outside the lock.
pub fn refused(record_name: &str, version: &str, archive: Option<&str>, lock: &Lock, path: &str) -> Error {
    let locked = lock.versions(record_name);
    let why = if locked.contains(&version) {
        format!(
            "{} is locked with another archive (sha256 {}) than this one{}",
            versions::identity(record_name, version),
            lock.entries
                .iter()
                .find(|e| e.name == record_name && e.version == version)
                .map_or("", |e| e.archive.as_str()),
            archive.map_or(String::new(), |a| format!(" (sha256 {})", a))
        )
    } else if locked.is_empty() {
        format!("{} is not in the lockfile", record_name)
    } else {
        format!(
            "{} is not in the lockfile (locked: {})",
            versions::identity(record_name, version),
            locked.join(", ")
        )
    };
    repos::error(
        "locked",
        format!(
            "{}: the profile is locked by {}, so install, upgrade and import use only its versions and archives; nothing was changed (spam unlock removes the lock)",
            why, path
        ),
    )
}

/// Refuse a change from `old` to `new` that adds a record outside `lock`.
pub fn check(lock: Option<&Lock>, old: &Database, new: &Database, path: &str) -> Result<()> {
    let Some(lock) = lock else {
        return Ok(());
    };
    for r in added(old, new) {
        if !lock.allows(&r.name, &r.version, &r.archive) {
            return Err(refused(&r.name, &r.version, Some(&r.archive), lock, path));
        }
    }
    Ok(())
}

/// The lock rule on one profile directory: read the lockfile only when the
/// change adds a record (so a damaged lockfile never blocks a removal), then
/// `check`.
pub fn guard(home: &Fd, policy: Policy, path: &str, old: &Database, new: &Database) -> Result<()> {
    if added(old, new).is_empty() {
        return Ok(());
    }
    check(read(home, policy, path)?.as_ref(), old, new, path)
}

fn uncertain(e: Error) -> Error {
    match e {
        Error::Io(n) => Error::CommitUncertain(n),
        _ => Error::CommitUncertain(ffi::EIO),
    }
}

/// Whether anything exists at the lockfile's name (a plain file or not).
pub fn present(home: &Fd) -> Result<bool> {
    match fs::lstat(home, FILE) {
        Ok(_) => Ok(true),
        Err(Error::Io(ffi::ENOENT)) => Ok(false),
        Err(e) => Err(e),
    }
}

/// `spam lock`: write `lock` as the profile's lockfile. Refused when anything
/// exists at its name. Written to a new `.tmp-` file (checkpoint
/// `lock-written`), then renamed into place (the commit point, after
/// `before-commit`; `committed` and `commit-synced` follow).
pub fn write(home: &Fd, policy: Policy, path: &str, lock: &Lock, hook: Hook) -> Result<()> {
    if present(home)? {
        return Err(repos::error(
            "exists",
            format!("the profile is already locked ({} exists); spam unlock removes the lock first", path),
        ));
    }
    let bytes = lock.encode();
    Lock::parse(&bytes).map_err(|_| Error::Invalid("the lockfile would not read back"))?;
    home.replace(FILE, &bytes, policy.file_mode(), &|| {
        hook("lock-written")?;
        hook("before-commit")
    })?;
    hook("committed").map_err(uncertain)?;
    home.sync().map_err(uncertain)?;
    hook("commit-synced").map_err(uncertain)
}

/// `spam unlock`: remove the profile's lockfile. Its content is not read (a
/// damaged lockfile can be removed), but it must be a single-link regular file
/// of the scope's owner: anything else is left alone and reported. The unlink
/// is the commit point (after `before-commit`).
pub fn remove(home: &Fd, policy: Policy, path: &str, dry: bool, hook: Hook) -> Result<()> {
    let st = match fs::lstat(home, FILE) {
        Ok(st) => st,
        Err(Error::Io(ffi::ENOENT)) => {
            return Err(repos::error("not-found", format!("the profile is not locked ({} does not exist)", path)))
        }
        Err(e) => return Err(e),
    };
    if st.st_mode & ffi::S_IFMT != ffi::S_IFREG || st.st_nlink != 1 || st.st_uid != policy.owner() {
        return Err(repos::error(
            "invalid",
            format!(
                "{} is not a lockfile of spam (not a single-link regular file of the scope's owner); it was left alone",
                path
            ),
        ));
    }
    if dry {
        return Ok(());
    }
    hook("before-commit")?;
    home.unlink(FILE)?;
    hook("committed").map_err(uncertain)?;
    home.sync().map_err(uncertain)?;
    hook("commit-synced").map_err(uncertain)
}

/// `spam check` on a profile directory: interrupted lockfile writes (`.tmp-`
/// files) are removed by a writer (`repair`); the lockfile, when present, must
/// be usable. Returns the removed names.
pub fn check_profile(home: &Fd, policy: Policy, profile_dir: &str, repair: bool) -> Result<Vec<String>> {
    let mut removed = Vec::new();
    for name in home.children(profile_dir)? {
        if repos::leftover(&name) {
            repos::remove_leftover(home, &name, profile_dir, policy, repair, crate::store::no_fault)?;
            if repair {
                removed.push(format!("{}/{}", profile_dir, name));
            }
        }
    }
    read(home, policy, &shown(profile_dir))?;
    Ok(removed)
}
