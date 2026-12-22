//! Where a directory lies inside its filesystem, from `/proc/self/mountinfo`
//! (proc(5)), so the build sandbox can refuse a build area and an input that are the
//! same tree or nested, also when one is reached through a bind mount of a
//! subdirectory of the other (D-112). Pure code: the caller supplies the text.
//!
//! mountinfo is treated as untrusted-format input: every line and field is bounded,
//! octal escapes (`\040` for a space, ...) are decoded and checked, and a line that
//! does not have the documented shape is refused rather than guessed at.

use alloc::{string::String, vec::Vec};

/// Bytes of mountinfo the sandbox reads at most.
pub const MAX_MOUNTINFO: usize = 1 << 20;
/// Longest path field accepted (PATH_MAX).
const MAX_FIELD: usize = 4096;

/// One mount, as far as the overlap check needs it.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Mount {
    pub id: u64,
    /// Device major and minor of the filesystem.
    pub dev: (u32, u32),
    /// The directory of the filesystem that is the root of this mount.
    pub root: String,
    /// Where the mount is in the mount namespace.
    pub point: String,
    pub fstype: String,
}

/// Decodes a mountinfo path field: `\ooo` octal escapes (three digits, at most 0377).
/// The result must be an absolute path without NUL.
pub fn unescape(field: &str) -> Option<String> {
    if field.len() > MAX_FIELD * 4 {
        return None;
    }
    let bytes = field.as_bytes();
    let mut out = Vec::with_capacity(bytes.len());
    let mut i = 0;
    while i < bytes.len() {
        if bytes[i] == b'\\' {
            let digits = bytes.get(i + 1..i + 4)?;
            let mut value: u32 = 0;
            for d in digits {
                if !(b'0'..=b'7').contains(d) {
                    return None;
                }
                value = value * 8 + u32::from(d - b'0');
            }
            if value == 0 || value > 0xff {
                return None;
            }
            out.push(value as u8);
            i += 4;
        } else {
            out.push(bytes[i]);
            i += 1;
        }
    }
    if out.len() > MAX_FIELD || out.first() != Some(&b'/') {
        return None;
    }
    String::from_utf8(out).ok()
}

enum Entry {
    Path(Mount),
    Namespace(u64),
}

// nsfs reports a namespace handle such as net:[4026532861] instead of a path.
fn namespace_root(root: &str) -> bool {
    let Some((kind, number)) = root.strip_suffix(']').and_then(|s| s.split_once(":[")) else {
        return false;
    };
    matches!(kind, "net" | "mnt" | "uts" | "ipc" | "pid" | "user" | "cgroup" | "time")
        && matches!(number.as_bytes().first(), Some(b'1'..=b'9'))
        && number.parse::<u32>().is_ok()
}

/// Parses `ID PARENT MAJ:MIN ROOT POINT OPTIONS [OPTIONAL...] - TYPE SOURCE SUPER`.
fn parse_entry(line: &str) -> Option<Entry> {
    if line.len() > MAX_FIELD * 8 {
        return None;
    }
    let fields: Vec<&str> = line.split(' ').collect();
    if fields.len() < 10 || fields.len() > 64 {
        return None;
    }
    let id = fields[0].parse::<u64>().ok()?;
    fields[1].parse::<u64>().ok()?;
    let (major, minor) = fields[2].split_once(':')?;
    let dev = (major.parse::<u32>().ok()?, minor.parse::<u32>().ok()?);
    let point = unescape(fields[4])?;
    let separator = fields[6..].iter().position(|f| *f == "-")? + 6;
    let fstype = *fields.get(separator + 1)?;
    if fstype.is_empty() || fields.len() < separator + 4 {
        return None;
    }
    if fstype == "nsfs" && fields[3].len() <= MAX_FIELD && namespace_root(fields[3]) {
        if fields.len() != separator + 4 || fields[5..].contains(&"") {
            return None;
        }
        return Some(Entry::Namespace(id));
    }
    let root = unescape(fields[3])?;
    Some(Entry::Path(Mount { id, dev, root, point, fstype: String::from(fstype) }))
}

/// Only path-backed entries can be used for directory overlap checks.
pub fn parse_line(line: &str) -> Option<Mount> {
    match parse_entry(line)? {
        Entry::Path(mount) => Some(mount),
        Entry::Namespace(_) => None,
    }
}

/// Finds the mount with `id`; None when absent or when a line is malformed (the
/// whole text is refused, not only the line).
pub fn find(text: &str, id: u64) -> Option<Mount> {
    if text.len() > MAX_MOUNTINFO {
        return None;
    }
    let mut found = None;
    for line in text.lines() {
        match parse_entry(line)? {
            Entry::Namespace(ns_id) if ns_id == id => return None,
            Entry::Path(mount) if mount.id == id => {
                if found.is_some() {
                    return None;
                }
                found = Some(mount);
            }
            _ => {}
        }
    }
    found
}

/// The `mnt_id:` value of a `/proc/self/fdinfo/N` text.
pub fn fdinfo_mount_id(text: &str) -> Option<u64> {
    text.lines()
        .find_map(|l| l.strip_prefix("mnt_id:"))
        .and_then(|v| v.trim().parse::<u64>().ok())
}

fn components(path: &str) -> Vec<&str> {
    path.split('/').filter(|c| !c.is_empty()).collect()
}

/// The directory's path inside its filesystem: the mount's root joined with the part
/// of `path` (the directory's path in the mount namespace, from readlink of
/// `/proc/self/fd/N`) below the mount point. None when `path` is not at or below the
/// mount point, or contains "." or ".." (which readlink never produces).
pub fn filesystem_path(mount: &Mount, path: &str) -> Option<String> {
    if !path.starts_with('/') || path.len() > MAX_FIELD {
        return None;
    }
    let below = components(path);
    let point = components(&mount.point);
    if below.len() < point.len() || below[..point.len()] != point[..] {
        return None;
    }
    let mut out = String::new();
    for c in components(&mount.root).into_iter().chain(below[point.len()..].iter().copied()) {
        if c == "." || c == ".." {
            return None;
        }
        out.push('/');
        out.push_str(c);
    }
    if out.is_empty() {
        out.push('/');
    }
    Some(out)
}

/// True when two in-filesystem paths are equal or one lies inside the other.
pub fn nested(a: &str, b: &str) -> bool {
    let (a, b) = (components(a), components(b));
    let n = a.len().min(b.len());
    a[..n] == b[..n]
}
