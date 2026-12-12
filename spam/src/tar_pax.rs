//! pax extended header records (POSIX.1-2008 `pax`, "pax Extended Header"), for
//! source archives (D-129). A record is `LENGTH SP KEY=VALUE LF`, where LENGTH is
//! the decimal byte count of the whole record, itself included. Written from the
//! specification; the input is hostile and every length is checked.
use alloc::collections::BTreeSet;
use alloc::string::{String, ToString};
use alloc::vec::Vec;

/// The largest extended header (its data, not counting the 512-byte block).
pub const MAX_PAX: usize = 64 * 1024;
/// The value `hdrcharset` may have: the names are UTF-8 (every name must be).
const UTF8: &[u8] = b"ISO-IR 10646 2000 UTF-8";

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Error {
    /// More than `MAX_PAX` bytes.
    Limit,
    /// A record's length field is missing, has a leading zero, or does not
    /// end exactly at the record's line feed.
    Length,
    /// No space after the length, no `=`, an empty key or a key that is not
    /// printable ASCII.
    Syntax,
    /// A key appears twice in one header.
    Duplicate,
    /// A key SPAM does not know (sparse files, ACLs, other vendors' fields) or a
    /// `hdrcharset` other than UTF-8; or a key that a global header may not set.
    Key,
    /// `path`, `linkpath` or `size` with an empty value, a value that is not UTF-8
    /// or contains NUL, or a size that is not a plain decimal number.
    Value,
}

/// One record, borrowed from the header's data.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct Record<'a> {
    pub key: &'a str,
    pub value: &'a [u8],
}

/// The keys SPAM uses from an extended header. Everything else it accepts is
/// ignored (see `IGNORED`).
#[derive(Debug, Clone, Default, PartialEq, Eq)]
pub struct Extended {
    pub path: Option<String>,
    pub linkpath: Option<String>,
    pub size: Option<u64>,
}

/// Keys accepted and ignored: times (SPAM sets its own), owners (never restored,
/// D-096), comments and the character set of values.
const IGNORED: &[&str] = &["atime", "ctime", "mtime", "uid", "gid", "uname", "gname", "comment", "charset"];
/// Extended attributes are never restored (D-096); these vendor prefixes name them.
const IGNORED_PREFIXES: &[&str] = &["SCHILY.xattr.", "LIBARCHIVE.xattr."];

/// Split `data` into records. Every byte must belong to a record.
pub fn records(data: &[u8]) -> Result<Vec<Record<'_>>, Error> {
    if data.len() > MAX_PAX {
        return Err(Error::Limit);
    }
    let mut out = Vec::new();
    let mut pos = 0;
    while pos < data.len() {
        let rest = &data[pos..];
        let digits = rest.iter().take_while(|b| b.is_ascii_digit()).count();
        if digits == 0 || digits > 6 || rest[0] == b'0' {
            return Err(Error::Length);
        }
        let mut length = 0usize;
        for &b in &rest[..digits] {
            length = length * 10 + usize::from(b - b'0');
        }
        // The shortest record is "N K=\n" with a one-byte key.
        if length < digits + 4 || length > rest.len() || rest[length - 1] != b'\n' {
            return Err(Error::Length);
        }
        let record = &rest[digits..length - 1];
        let Some(body) = record.strip_prefix(b" ") else {
            return Err(Error::Syntax);
        };
        let equals = body.iter().position(|&b| b == b'=').ok_or(Error::Syntax)?;
        let key = &body[..equals];
        if key.is_empty() || !key.iter().all(|b| b.is_ascii_graphic()) {
            return Err(Error::Syntax);
        }
        let key = core::str::from_utf8(key).map_err(|_| Error::Syntax)?;
        out.push(Record { key, value: &body[equals + 1..] });
        pos += length;
    }
    Ok(out)
}

fn text(value: &[u8]) -> Result<String, Error> {
    if value.is_empty() || value.contains(&0) {
        return Err(Error::Value);
    }
    core::str::from_utf8(value).map(ToString::to_string).map_err(|_| Error::Value)
}

fn ignored(key: &str) -> bool {
    IGNORED.contains(&key) || IGNORED_PREFIXES.iter().any(|p| key.len() > p.len() && key.starts_with(p))
}

/// Interpret an extended header (type `x`, applies to the next entry), or with
/// `global` a global header (type `g`), which may hold only ignored keys.
pub fn parse(data: &[u8], global: bool) -> Result<Extended, Error> {
    let records = records(data)?;
    let mut seen = BTreeSet::new();
    let mut out = Extended::default();
    for r in &records {
        if !seen.insert(r.key) {
            return Err(Error::Duplicate);
        }
        match r.key {
            "path" | "linkpath" | "size" if global => return Err(Error::Key),
            "path" => out.path = Some(text(r.value)?),
            "linkpath" => out.linkpath = Some(text(r.value)?),
            "size" => {
                let v = r.value;
                if v.is_empty() || v.len() > 19 || !v.iter().all(u8::is_ascii_digit) || (v[0] == b'0' && v.len() > 1) {
                    return Err(Error::Value);
                }
                let mut n = 0u64;
                for &b in v {
                    n = n * 10 + u64::from(b - b'0');
                }
                out.size = Some(n);
            }
            "hdrcharset" if r.value == UTF8 => {}
            key if ignored(key) => {}
            _ => return Err(Error::Key),
        }
    }
    Ok(out)
}
