//! Export files: `spam export FILE` and the file `spam import FILE` reads
//! (Stage 8 #12 part 3, D-135).
//!
//! Owners' answer 9 (relayed by the project member who forwards the owners'
//! decisions, 2026-12-06): `spam export` writes a small text file of the
//! explicitly installed packages; `spam import` installs them from
//! repositories. Everything else here is the agent's choice awaiting the
//! owners, recorded in D-135.
//!
//! Exact bytes (format 1, no other form is accepted):
//!
//! ```text
//! # spam export 1\n
//! NAME@VERSION\n            one line per explicitly installed record,
//! …                         sorted by name and then version order
//! ```
//!
//! At most `database::MAX_PACKAGES` lines and `MAX_EXPORT` (65,552) bytes, the
//! largest file `export` can write; names and
//! versions follow the database rules; no blank lines, comments, spaces, CR or
//! duplicates; the bytes must be the canonical encoding of what they parse to.
//! The file is a list of names and versions, never a source of trust: `import`
//! takes each one from the configured repositories exactly as `install NAME`
//! does (selection, signed metadata, archive checks).
//!
//! The file is created at the path the user names, exclusively (never
//! replacing anything, never following a link) with mode 0600, in a directory
//! reached without symbolic links whose every component is owned by root or the
//! caller and not writable by group or others (a root-owned sticky directory
//! such as /tmp excepted). `import` reads it under the same rules, and the file
//! must be a single-link regular file owned by root or the caller, not writable
//! by group or others.
use crate::{
    database::{self, Database, Reason, MAX_PACKAGES},
    fs::{self, Error, Fd, Result},
    keyfile, repos,
    version::Version,
    versions,
};
use alloc::{
    format,
    string::{String, ToString},
    vec::Vec,
};
use sloplibc::ffi;

/// The first line of every export file (with its LF).
pub const HEADER: &str = "# spam export 1\n";
/// The largest export file read: exactly the largest file `export` writes,
/// the header and `MAX_PACKAGES` lines of the longest NAME@VERSION and its line
/// feed (16 + 256 × 256 = 65,552 bytes; review of D-135, P3-1).
pub const MAX_EXPORT: usize = HEADER.len() + MAX_PACKAGES * (versions::MAX_COMPONENT + 1);
/// The mode an export file is created with.
pub const MODE: u32 = 0o600;

/// One exported record.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Line {
    pub name: String,
    pub version: String,
}

fn order(a: &Line, b: &Line) -> core::cmp::Ordering {
    a.name.cmp(&b.name).then_with(|| match (Version::parse(&a.version), Version::parse(&b.version)) {
        (Ok(x), Ok(y)) => x.cmp(&y),
        _ => a.version.cmp(&b.version),
    })
}

/// The explicitly installed records of `db`, in file order.
pub fn lines(db: &Database) -> Vec<Line> {
    let mut list: Vec<Line> = db
        .packages
        .iter()
        .filter(|r| r.reason == Reason::Explicit)
        .map(|r| Line {
            name: r.name.clone(),
            version: r.version.clone(),
        })
        .collect();
    list.sort_by(order);
    list
}

/// The canonical bytes of `lines`.
pub fn encode(lines: &[Line]) -> Vec<u8> {
    let mut text = String::from(HEADER);
    for l in lines {
        text.push_str(&versions::identity(&l.name, &l.version));
        text.push('\n');
    }
    text.into_bytes()
}

/// Parse an export file strictly (see the module documentation).
pub fn parse(bytes: &[u8]) -> core::result::Result<Vec<Line>, &'static str> {
    if bytes.len() > MAX_EXPORT {
        return Err("it is larger than 65,552 bytes (256 lines of the longest NAME@VERSION)");
    }
    let text = core::str::from_utf8(bytes).map_err(|_| "it is not UTF-8 text")?;
    let body = text.strip_prefix(HEADER).ok_or("its first line is not # spam export 1")?;
    let mut list: Vec<Line> = Vec::new();
    if !body.is_empty() {
        let body = body.strip_suffix('\n').ok_or("its last line does not end with a line feed")?;
        for item in body.split('\n') {
            if list.len() >= MAX_PACKAGES {
                return Err("it lists more than 256 packages");
            }
            let (name, version) = item.split_once('@').ok_or("a line is not NAME@VERSION")?;
            if !database::identifier(name) {
                return Err("a package name is not valid");
            }
            if Version::parse(version).is_err() || versions::check_component(name, version).is_err() {
                return Err("a package version is not valid");
            }
            let line = Line {
                name: name.to_string(),
                version: version.to_string(),
            };
            if let Some(last) = list.last() {
                match order(last, &line) {
                    core::cmp::Ordering::Less => {}
                    core::cmp::Ordering::Equal => return Err("a package is listed twice"),
                    core::cmp::Ordering::Greater => return Err("the lines are not sorted by name and version"),
                }
            }
            list.push(line);
        }
    }
    if encode(&list) != bytes {
        return Err("it is not in the canonical form spam export writes");
    }
    Ok(list)
}

fn refused(path: &str, why: &str) -> Error {
    repos::error("invalid", format!("export file {}: {}", path, why))
}

/// Why opening the file's directory or the file itself failed, in words.
fn reason(e: &Error) -> Option<&'static str> {
    match e {
        Error::Invalid(fs::SYMLINK_COMPONENT) | Error::Io(fs::ELOOP | fs::ENOTDIR) => {
            Some("it or a directory above it is a symbolic link or not a directory")
        }
        Error::Invalid("unsafe state path ancestor") => {
            Some("a directory above it is owned by another user or writable by group or others")
        }
        Error::Invalid("unsafe file owner or permissions") => {
            Some("it must be owned by you or root and not writable by group or others")
        }
        Error::Invalid("expected a bounded single-link regular file") => {
            Some("it must be a single-link regular file of at most 65,552 bytes")
        }
        Error::Io(fs::EACCES) => Some("permission denied"),
        _ => None,
    }
}

/// The directory (opened under the ancestor rule) and the file name of `path`.
fn locate(path: &str) -> Result<(Fd, String)> {
    if path.is_empty() || path.ends_with('/') || path.len() > 4095 {
        return Err(refused(path, "the path must name a file"));
    }
    if path.split('/').any(|p| p == "..") {
        return Err(refused(path, "the path must not contain .. components"));
    }
    let (parts, leaf) = keyfile::split(path).map_err(|e| match e {
        Error::Invalid(_) => refused(path, "the path must name a file of at most 255 bytes"),
        other => other,
    })?;
    let dir = fs::absolute(&format!("/{}", parts.join("/")), false).map_err(|e| match (&e, reason(&e)) {
        (Error::Io(ffi::ENOENT), _) => refused(path, "its directory does not exist"),
        (_, Some(why)) => refused(path, why),
        _ => e,
    })?;
    Ok((dir, leaf))
}

/// Create the export file at `path` with `bytes` (exclusively, mode 0600).
/// Only bytes `parse` accepts are written: a file `export` writes can always be
/// imported (review of D-135, P3-1).
pub fn write(path: &str, bytes: &[u8]) -> Result<()> {
    parse(bytes).map_err(|_| Error::Invalid("the export file would not read back"))?;
    let (dir, leaf) = locate(path)?;
    keyfile::create(&dir, &leaf, bytes, MODE).map_err(|e| match e {
        Error::Io(ffi::EEXIST) => repos::error(
            "exists",
            format!("export file {}: it already exists; spam export never replaces a file", path),
        ),
        Error::Io(fs::ELOOP) => refused(path, "it is a symbolic link"),
        other => other,
    })
}

/// Read and parse the export file at `path`.
pub fn read(path: &str) -> Result<Vec<Line>> {
    let (dir, leaf) = locate(path)?;
    let bytes = dir.read(&leaf, MAX_EXPORT, true).map_err(|e| match (&e, reason(&e)) {
        (Error::Io(ffi::ENOENT), _) => repos::error("not-found", format!("export file {}: it does not exist", path)),
        (Error::Io(fs::ELOOP), _) => refused(path, "it is a symbolic link"),
        (Error::Io(fs::ENXIO), _) => refused(path, "it must be a single-link regular file of at most 65,552 bytes"),
        (_, Some(why)) => refused(path, why),
        _ => e,
    })?;
    parse(&bytes).map_err(|why| refused(path, why))
}
