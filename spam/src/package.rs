//! Native indexed .slpkg v1 container (D-096, docs/spam/README.md). Verification is a
//! separate phase with no filesystem access; only its immutable result extracts.
use crate::{
    gzip,
    json::{self, Json},
    toml,
    version::Version,
};
use alloc::collections::{BTreeMap, VecDeque};
use alloc::string::{String, ToString};
use alloc::vec::Vec;
use sloplibc::ffi;

pub const MAGIC: &[u8; 8] = b"SLPKG\0\r\n";
pub const MAX_PACKAGE: usize = 128 * 1024 * 1024;
pub const MAX_INDEX: usize = 1024 * 1024;
pub const MAX_UNPACKED: usize = 256 * 1024 * 1024;
pub const MAX_ENTRIES: usize = 4096;
const DOMAIN: &[u8] = b"Slopinux .slpkg v1\0";

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Error {
    Header,
    Version,
    Limit,
    Length,
    Signature,
    Index,
    Metadata,
    Path,
    Mode,
    EntryType,
    Order,
    Parent,
    Offset,
    Checksum,
    Symlink,
    Compression(gzip::Error),
}
impl Error {
    /// A short description for messages.
    pub fn text(&self) -> &'static str {
        match self {
            Error::Header => "the archive header is invalid",
            Error::Version => "the archive format version is not supported",
            Error::Limit => "the archive exceeds a size or count bound",
            Error::Length => "the archive length is inconsistent",
            Error::Signature => "the archive signature does not verify",
            Error::Index => "the archive index is invalid",
            Error::Metadata => "the package metadata is invalid",
            Error::Path => "a path in the archive is invalid",
            Error::Mode => "a file mode in the archive is not allowed",
            Error::EntryType => "an entry type in the archive is not allowed",
            Error::Order => "the archive entries are out of order",
            Error::Parent => "an archive entry lacks its parent directory",
            Error::Offset => "the archive file offsets are inconsistent",
            Error::Checksum => "an archive file checksum does not match",
            Error::Symlink => "a symbolic link in the archive is unsafe",
            Error::Compression(_) => "an archive file stream is not valid gzip",
        }
    }
}
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum Content {
    File(Vec<u8>),
    Directory,
    Symlink(String),
}
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Entry {
    pub path: String,
    pub mode: u32,
    pub content: Content,
}
/// Constructed only after signature, structure, checksums and decompression pass.
/// Its fields cannot be changed between verification and extraction.
#[derive(Debug)]
pub struct VerifiedPackage {
    metadata: String,
    entries: Vec<Entry>,
}
impl VerifiedPackage {
    pub fn metadata(&self) -> &str {
        &self.metadata
    }
    pub fn entries(&self) -> &[Entry] {
        &self.entries
    }
}

pub fn sha256(bytes: &[u8]) -> [u8; 32] {
    let mut result = [0; 32];
    // SAFETY: input and digest slices are valid for the specified sizes.
    unsafe {
        ffi::slop_sha256(bytes.as_ptr().cast(), bytes.len(), result.as_mut_ptr());
    }
    result
}
pub fn public_key(seed: &[u8; 32]) -> [u8; 32] {
    let mut key = [0; 32];
    // SAFETY: both arrays have the C API's fixed size.
    unsafe {
        ffi::slop_ed25519_public_key(seed.as_ptr(), key.as_mut_ptr());
    }
    key
}
fn signed_message(bytes: &[u8]) -> Vec<u8> {
    let mut message = DOMAIN.to_vec();
    message.extend_from_slice(&sha256(bytes));
    message
}
fn hex(bytes: &[u8]) -> String {
    let mut out = String::new();
    const DIGITS: &[u8; 16] = b"0123456789abcdef";
    for &b in bytes {
        out.push(DIGITS[usize::from(b >> 4)] as char);
        out.push(DIGITS[usize::from(b & 15)] as char);
    }
    out
}
fn text<'a>(v: &'a Json, key: &str) -> Result<&'a str, Error> {
    v.get(key).and_then(Json::as_str).ok_or(Error::Index)
}
fn number(v: &Json, key: &str) -> Result<usize, Error> {
    usize::try_from(v.get(key).and_then(Json::as_u64).ok_or(Error::Index)?)
        .map_err(|_| Error::Limit)
}
/// A canonical relative UTF-8 path. No empty, dot, dot-dot or control components.
pub fn valid_path(path: &str) -> bool {
    !path.is_empty()
        && path.len() <= 4095
        && !path.chars().any(char::is_control)
        && path.split('/').count() <= 128
        && path
            .split('/')
            .all(|c| !c.is_empty() && c != "." && c != ".." && c.len() <= 255)
}
fn metadata(input: &str) -> Result<(), Error> {
    if input.len() > 65536 {
        return Err(Error::Limit);
    }
    let table = toml::parse(input.as_bytes()).map_err(|_| Error::Metadata)?;
    let package = table
        .get("package")
        .and_then(toml::Value::as_table)
        .ok_or(Error::Metadata)?;
    for field in ["name", "version", "description", "license", "maintainer"] {
        let value = package
            .get(field)
            .and_then(toml::Value::as_str)
            .ok_or(Error::Metadata)?;
        if value.is_empty() || value.len() > 4096 || value.chars().any(char::is_control) {
            return Err(Error::Metadata);
        }
    }
    let name = package["name"].as_str().ok_or(Error::Metadata)?;
    if name.len() > 128
        || !name.as_bytes()[0].is_ascii_alphanumeric()
        || !name
            .bytes()
            .all(|b| b.is_ascii_alphanumeric() || b"._+-".contains(&b))
    {
        return Err(Error::Metadata);
    }
    Version::parse(package["version"].as_str().ok_or(Error::Metadata)?)
        .map_err(|_| Error::Metadata)?;
    let arch = package
        .get("architecture")
        .and_then(toml::Value::as_array)
        .ok_or(Error::Metadata)?;
    if arch.is_empty() || arch.len() > 32 {
        return Err(Error::Metadata);
    }
    for a in arch {
        let a = a.as_str().ok_or(Error::Metadata)?;
        if a.is_empty()
            || a.len() > 64
            || !a
                .bytes()
                .all(|b| b.is_ascii_alphanumeric() || b"_-".contains(&b))
        {
            return Err(Error::Metadata);
        }
    }
    let deps = table
        .get("dependencies")
        .and_then(toml::Value::as_table)
        .ok_or(Error::Metadata)?;
    for key in ["runtime", "build", "optional"] {
        let items = deps
            .get(key)
            .and_then(toml::Value::as_array)
            .ok_or(Error::Metadata)?;
        if items.len() > MAX_ENTRIES {
            return Err(Error::Limit);
        }
        for item in items {
            let s = item.as_str().ok_or(Error::Metadata)?;
            if s.is_empty() || s.len() > 1024 || s.chars().any(char::is_control) {
                return Err(Error::Metadata);
            }
        }
    }
    Ok(())
}
pub(crate) fn validate_entries(entries: &[Entry]) -> Result<(), Error> {
    let views: Vec<View> = entries.iter().map(Entry::view).collect();
    resolve_links(&views).map(|_| ())
}
/// What the structural checks need of one entry, borrowed: merged trees are
/// validated without copying every path (Stage 8 #7 alias trees).
#[derive(Clone, Copy)]
pub(crate) enum Shape<'a> {
    File(usize),
    Directory,
    Symlink(&'a str),
}
pub(crate) struct View<'a> {
    pub path: &'a str,
    pub mode: u32,
    pub shape: Shape<'a>,
}
impl Entry {
    fn view(&self) -> View<'_> {
        View {
            path: &self.path,
            mode: self.mode,
            shape: match &self.content {
                Content::File(data) => Shape::File(data.len()),
                Content::Directory => Shape::Directory,
                Content::Symlink(target) => Shape::Symlink(target),
            },
        }
    }
}
/// `validate_entries` over borrowed views.
pub(crate) fn validate_views(views: &[View]) -> Result<(), Error> {
    resolve_links(views).map(|_| ())
}
/// The checks of `validate_entries`, plus the path of the first symlink (in entry
/// order) that does not resolve to an existing entry: a component of its
/// resolution is missing. Used for alias trees (Stage 8 #7, D-090), whose links
/// must resolve inside the tree; packages and the active tree may contain them.
pub(crate) fn dangling<'a>(views: &[View<'a>]) -> Result<Option<&'a str>, Error> {
    resolve_links(views)
}
fn resolve_links<'a>(entries: &[View<'a>]) -> Result<Option<&'a str>, Error> {
    if entries.len() > MAX_ENTRIES {
        return Err(Error::Limit);
    }
    let mut map: BTreeMap<&str, Shape> = BTreeMap::new();
    let mut total = 0usize;
    for (i, entry) in entries.iter().enumerate() {
        if !valid_path(entry.path) {
            return Err(Error::Path);
        }
        if i > 0 && entries[i - 1].path >= entry.path {
            return Err(Error::Order);
        }
        if entry.mode & !0o777 != 0 {
            return Err(Error::Mode);
        }
        if let Some((parent, _)) = entry.path.rsplit_once('/') {
            if !matches!(map.get(parent), Some(Shape::Directory)) {
                return Err(Error::Parent);
            }
        }
        let len = match entry.shape {
            Shape::File(len) => len,
            Shape::Directory => 0,
            Shape::Symlink(target) => {
                if entry.mode != 0o777
                    || target.is_empty()
                    || target.len() > 4095
                    || target.starts_with('/')
                    || target.chars().any(char::is_control)
                    || target.split('/').any(|p| p.is_empty() || p.len() > 255)
                {
                    return Err(Error::Symlink);
                }
                target.len()
            }
        };
        total = total.checked_add(len).ok_or(Error::Limit)?;
        if total > MAX_UNPACKED {
            return Err(Error::Limit);
        }
        map.insert(entry.path, entry.shape);
    }
    // Resolve links as the kernel does, expanding links BEFORE handling '..'.
    // Lexically normalising first would permit a -> '.'; b -> 'a/../outside'.
    let mut dangling = None;
    for e in entries {
        if let Shape::Symlink(target) = e.shape {
            let mut resolved: Vec<&str> = e
                .path
                .rsplit_once('/')
                .map_or(Vec::new(), |(p, _)| p.split('/').collect());
            let mut pending: VecDeque<&str> = target.split('/').collect();
            let mut hops = 0;
            let mut steps = 0;
            while let Some(part) = pending.pop_front() {
                steps += 1;
                if steps > 8192 {
                    return Err(Error::Symlink);
                }
                match part {
                    "." => {}
                    ".." => {
                        if resolved.pop().is_none() {
                            return Err(Error::Symlink);
                        }
                    }
                    _ => {
                        resolved.push(part);
                        if resolved.len() > 128
                            || resolved.iter().map(|s| s.len() + 1).sum::<usize>() > 4096
                        {
                            return Err(Error::Symlink);
                        }
                        let path = resolved.join("/");
                        match map.get(path.as_str()) {
                            Some(Shape::Symlink(to)) => {
                                hops += 1;
                                if hops > 40 {
                                    return Err(Error::Symlink);
                                }
                                resolved.pop();
                                for c in to.split('/').rev() {
                                    pending.push_front(c);
                                }
                            }
                            Some(Shape::File(_)) if !pending.is_empty() => {
                                return Err(Error::Symlink)
                            }
                            Some(_) => {}
                            None => {
                                dangling.get_or_insert(e.path);
                            }
                        }
                    }
                }
            }
        }
    }
    Ok(dangling)
}
fn object(fields: &[(&str, Json)]) -> Json {
    Json::Object(
        fields
            .iter()
            .map(|(k, v)| (k.to_string(), v.clone()))
            .collect(),
    )
}
/// Build from in-memory metadata and entries. Sorting and validation precede
/// compression; callers retain the seed and are responsible for wiping it.
pub fn build(package_toml: &str, entries: &[Entry], seed: &[u8; 32]) -> Result<Vec<u8>, Error> {
    metadata(package_toml)?;
    let mut sorted = entries.to_vec();
    sorted.sort_by(|a, b| a.path.cmp(&b.path));
    validate_entries(&sorted)?;
    let mut payload = Vec::new();
    let mut index_entries = Vec::new();
    for e in &sorted {
        let (kind, size, offset, length, digest, target) = match &e.content {
            Content::File(data) => {
                let offset = payload.len();
                let packed = gzip::encode(data);
                if packed.len() > MAX_PACKAGE - payload.len() {
                    return Err(Error::Limit);
                }
                payload.extend_from_slice(&packed);
                ("file", data.len(), offset, packed.len(), sha256(data), "")
            }
            Content::Directory => ("directory", 0, 0, 0, sha256(b""), ""),
            Content::Symlink(target) => (
                "symlink",
                target.len(),
                0,
                0,
                sha256(target.as_bytes()),
                target.as_str(),
            ),
        };
        index_entries.push(object(&[
            ("path", Json::String(e.path.clone())),
            ("kind", Json::String(kind.to_string())),
            ("mode", Json::from_u64(u64::from(e.mode))),
            ("size", Json::from_u64(size as u64)),
            ("offset", Json::from_u64(offset as u64)),
            ("length", Json::from_u64(length as u64)),
            ("sha256", Json::String(hex(&digest))),
            ("target", Json::String(target.to_string())),
        ]));
    }
    let index = json::to_string(&object(&[
        ("package", Json::String(package_toml.to_string())),
        ("files", Json::Array(index_entries)),
    ]));
    if index.len() > MAX_INDEX || 32 + index.len() + payload.len() + 64 > MAX_PACKAGE {
        return Err(Error::Limit);
    }
    let mut out = MAGIC.to_vec();
    out.extend_from_slice(&1u32.to_le_bytes());
    out.extend_from_slice(&0u32.to_le_bytes());
    out.extend_from_slice(&(index.len() as u64).to_le_bytes());
    out.extend_from_slice(&(payload.len() as u64).to_le_bytes());
    out.extend_from_slice(index.as_bytes());
    out.extend_from_slice(&payload);
    let message = signed_message(&out);
    let mut signature = [0; 64];
    // SAFETY: seed and signature sizes match the C API; message is a valid slice.
    unsafe {
        ffi::slop_ed25519_sign(
            seed.as_ptr(),
            message.as_ptr().cast(),
            message.len(),
            signature.as_mut_ptr(),
        );
    }
    out.extend_from_slice(&signature);
    Ok(out)
}
/// Verify against ONE externally trusted key. No embedded key grants trust.
/// Exact total length, including the signature, is required; no trailing bytes.
pub fn verify(bytes: &[u8], key: &[u8; 32]) -> Result<VerifiedPackage, Error> {
    verify_any(bytes, core::slice::from_ref(key)).map(|(verified, _)| verified)
}

/// Verify against the first of several externally trusted keys whose signature is
/// valid, hashing the archive once; returns that key's position. `Signature` if no
/// key made the signature; every other error is the archive's own, as for `verify`.
pub fn verify_any(bytes: &[u8], keys: &[[u8; 32]]) -> Result<(VerifiedPackage, usize), Error> {
    if bytes.len() > MAX_PACKAGE {
        return Err(Error::Limit);
    }
    if bytes.len() < 96 || &bytes[..8] != MAGIC {
        return Err(Error::Header);
    }
    if bytes[8..12] != 1u32.to_le_bytes() {
        return Err(Error::Version);
    }
    if bytes[12..16] != [0; 4] {
        return Err(Error::Header);
    }
    let read = |at| -> Result<usize, Error> {
        let array: [u8; 8] = bytes[at..at + 8].try_into().map_err(|_| Error::Length)?;
        usize::try_from(u64::from_le_bytes(array)).map_err(|_| Error::Limit)
    };
    let index_len = read(16)?;
    let payload_len = read(24)?;
    if index_len > MAX_INDEX {
        return Err(Error::Limit);
    }
    let end = 32usize
        .checked_add(index_len)
        .and_then(|n| n.checked_add(payload_len))
        .ok_or(Error::Length)?;
    if end.checked_add(64) != Some(bytes.len()) {
        return Err(Error::Length);
    }
    let message = signed_message(&bytes[..end]);
    let signed = |key: &[u8; 32]| {
        // SAFETY: key and signature have exactly the C API's fixed sizes; message is valid.
        let status = unsafe {
            ffi::slop_ed25519_verify(
                key.as_ptr(),
                message.as_ptr().cast(),
                message.len(),
                bytes[end..].as_ptr(),
            )
        };
        status == 1
    };
    let Some(which) = keys.iter().position(signed) else {
        return Err(Error::Signature);
    };
    let index = json::parse(&bytes[32..32 + index_len]).map_err(|_| Error::Index)?;
    if !matches!(&index, Json::Object(m) if m.len() == 2) {
        return Err(Error::Index);
    }
    let package_toml = text(&index, "package")?;
    metadata(package_toml)?;
    let list = index
        .get("files")
        .and_then(Json::as_array)
        .ok_or(Error::Index)?;
    if list.len() > MAX_ENTRIES {
        return Err(Error::Limit);
    }
    let payload = &bytes[32 + index_len..end];
    let mut offset = 0usize;
    let mut total = 0usize;
    let mut entries = Vec::new();
    for v in list {
        if !matches!(v, Json::Object(m) if m.len() == 8) {
            return Err(Error::Index);
        }
        let size = number(v, "size")?;
        total = total.checked_add(size).ok_or(Error::Limit)?;
        if total > MAX_UNPACKED {
            return Err(Error::Limit);
        }
        let at = number(v, "offset")?;
        let length = number(v, "length")?;
        let target = text(v, "target")?;
        let (content, hash) = match text(v, "kind")? {
            "file" => {
                if at != offset || !target.is_empty() {
                    return Err(Error::Offset);
                }
                offset = offset.checked_add(length).ok_or(Error::Offset)?;
                let packed = payload.get(at..offset).ok_or(Error::Offset)?;
                let data = gzip::decode(packed, size).map_err(Error::Compression)?;
                if data.len() != size {
                    return Err(Error::Length);
                }
                let hash = sha256(&data);
                (Content::File(data), hash)
            }
            "directory" if at == 0 && length == 0 && size == 0 && target.is_empty() => {
                (Content::Directory, sha256(b""))
            }
            "symlink" if at == 0 && length == 0 && size == target.len() => (
                Content::Symlink(target.to_string()),
                sha256(target.as_bytes()),
            ),
            "directory" | "symlink" => return Err(Error::Offset),
            _ => return Err(Error::EntryType),
        };
        if text(v, "sha256")? != hex(&hash) {
            return Err(Error::Checksum);
        }
        entries.push(Entry {
            path: text(v, "path")?.to_string(),
            mode: u32::try_from(number(v, "mode")?).map_err(|_| Error::Mode)?,
            content,
        });
    }
    if offset != payload.len() {
        return Err(Error::Offset);
    }
    validate_entries(&entries)?;
    Ok((
        VerifiedPackage {
            metadata: package_toml.to_string(),
            entries,
        },
        which,
    ))
}
