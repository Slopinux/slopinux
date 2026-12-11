//! Source archives for the build system (Stage 8 #11 part 2, D-129): POSIX ustar
//! (POSIX.1-2008 `pax`, "ustar Interchange Format") with pax extended headers, and
//! the GNU long-name extension, plain or gzip-compressed. Written from those
//! specifications and the GNU tar manual's format description.
//!
//! Like `.slpkg` packages (D-096), reading is a separate phase with no filesystem
//! access: the whole archive is checked first (paths, entry types, links, modes,
//! limits), and only a checked `Archive` is unpacked, into a NEW private directory,
//! by the same code that extracts packages. A refused archive creates nothing.
use crate::extract::{self, Item, Node};
use crate::package::{self, Shape, View};
use crate::{gzip, tar_pax};
use alloc::collections::BTreeMap;
use alloc::string::{String, ToString};
use alloc::vec::Vec;

/// The largest archive: the compressed input, and the tar stream itself. Room for
/// D-096's 256 MiB of contents plus their headers.
pub const MAX_ARCHIVE: usize = 320 * 1024 * 1024;
/// The largest GNU long name or long link name, its terminating NUL included.
pub const MAX_LONG_NAME: usize = 4096;
/// Header blocks of any type: an entry may have an `x`, an `L` and a `K` header.
pub const MAX_HEADERS: usize = 4 * package::MAX_ENTRIES;
const BLOCK: usize = 512;

/// How the caller says the archive is stored (from the source's file name).
/// The content is never used to guess it.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Compression {
    None,
    Gzip,
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Error {
    /// Archive, entry, header or total-size limit exceeded (D-096 limits).
    Limit,
    /// The gzip layer is invalid.
    Compression(gzip::Error),
    /// The input ends inside a header or its data, or before the end marker; or
    /// its length is not a multiple of 512.
    Truncated,
    /// A header's checksum (unsigned byte sum) does not match.
    Checksum,
    /// Not a POSIX ustar (`ustar\0` `00`) or GNU (`ustar  \0`) header.
    Magic,
    /// A numeric field that SPAM reads (mode, size, checksum) is not octal digits
    /// followed by NUL or space padding (base-256 and signs are refused).
    Number,
    /// An entry type other than file, directory, symbolic and hard link: devices,
    /// FIFOs, contiguous files, GNU sparse, volume, multi-volume, incremental and
    /// unknown types.
    EntryType,
    /// A malformed or unsupported pax extended header.
    Pax(tar_pax::Error),
    /// A malformed GNU long name (`L`) or long link name (`K`).
    LongName,
    /// An `x`, `L` or `K` header repeated or not followed by an entry, both a pax
    /// name and a GNU long name for one entry, or a link name on a non-link.
    Meta,
    /// A name that is not a canonical relative UTF-8 path (D-096 `valid_path`):
    /// absolute, `..`, `.`, empty components, control characters, too long; or a
    /// trailing `/` on anything but a directory.
    Path,
    /// A directory or link with a non-zero size.
    Size,
    /// Permission bits beyond 0o777: set-user-ID, set-group-ID, sticky (D-096).
    Mode,
    /// A hard link whose target is not an earlier regular file of the archive.
    HardLink,
    /// A symbolic link that is absolute, malformed, or resolves outside the tree
    /// (D-096 link rules).
    Symlink,
    /// The same path twice.
    Duplicate,
    /// An entry whose parent is not a directory entry of the archive (missing, or
    /// a file or symbolic link).
    Parent,
    /// Non-zero bytes after the end-of-archive marker.
    TrailingData,
    /// The destination name or the time is invalid.
    Destination,
    /// A filesystem error while unpacking (errno).
    Io(i32),
}

impl From<tar_pax::Error> for Error {
    fn from(e: tar_pax::Error) -> Self {
        Self::Pax(e)
    }
}

/// One checked entry. File data is borrowed from the tar stream; a hard link
/// is an independent copy of its target (the same bytes and mode).
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum Content<'a> {
    File(&'a [u8]),
    Directory,
    Symlink(String),
}
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Entry<'a> {
    pub path: String,
    pub mode: u32,
    pub content: Content<'a>,
}

/// A checked archive: entries sorted by path, validated by D-096's rules.
#[derive(Debug)]
pub struct Archive<'a> {
    entries: Vec<Entry<'a>>,
}

/// The fields of one 512-byte header that SPAM reads.
struct Header<'a> {
    name: &'a [u8],
    prefix: &'a [u8],
    link: &'a [u8],
    mode: u64,
    size: u64,
    kind: u8,
}

/// Up to the first NUL (or the whole field).
fn cstr(field: &[u8]) -> &[u8] {
    field.iter().position(|&b| b == 0).map_or(field, |n| &field[..n])
}

/// An octal field: at least one digit, then only NUL or space.
pub fn octal(field: &[u8]) -> Result<u64, Error> {
    let digits = field.iter().take_while(|b| (b'0'..=b'7').contains(b)).count();
    if digits == 0 || !field[digits..].iter().all(|&b| b == 0 || b == b' ') {
        return Err(Error::Number);
    }
    let mut n = 0u64;
    for &b in &field[..digits] {
        n = n.checked_mul(8).and_then(|n| n.checked_add(u64::from(b - b'0'))).ok_or(Error::Number)?;
    }
    Ok(n)
}

/// Parse and check one header block.
pub fn header(block: &[u8]) -> Result<(), Error> {
    parse_header(block).map(|_| ())
}

fn parse_header(block: &[u8]) -> Result<Header<'_>, Error> {
    let block: &[u8; BLOCK] = block.try_into().map_err(|_| Error::Truncated)?;
    let stored = octal(&block[148..156])?;
    let sum: u64 = block
        .iter()
        .enumerate()
        .map(|(i, &b)| if (148..156).contains(&i) { u64::from(b' ') } else { u64::from(b) })
        .sum();
    if stored != sum {
        return Err(Error::Checksum);
    }
    let gnu = match (&block[257..263], &block[263..265]) {
        (b"ustar\0", b"00") => false,
        (b"ustar ", b" \0") => true,
        _ => return Err(Error::Magic),
    };
    Ok(Header {
        name: cstr(&block[..100]),
        // The GNU format keeps other fields where ustar has the prefix.
        prefix: if gnu { b"" } else { cstr(&block[345..500]) },
        link: cstr(&block[157..257]),
        mode: octal(&block[100..108])?,
        size: octal(&block[124..136])?,
        kind: block[156],
    })
}

fn utf8(bytes: &[u8]) -> Result<String, Error> {
    core::str::from_utf8(bytes).map(ToString::to_string).map_err(|_| Error::Path)
}

/// A GNU `L` or `K` header's data: the name and exactly one terminating NUL.
pub fn long_name(data: &[u8]) -> Result<String, Error> {
    if data.len() > MAX_LONG_NAME {
        return Err(Error::Limit);
    }
    match data.split_last() {
        Some((0, name)) if !name.is_empty() && !name.contains(&0) => {
            core::str::from_utf8(name).map(ToString::to_string).map_err(|_| Error::LongName)
        }
        _ => Err(Error::LongName),
    }
}

/// The meta headers seen since the last entry.
#[derive(Default)]
struct Pending {
    pax: Option<tar_pax::Extended>,
    name: Option<String>,
    link: Option<String>,
}

enum Raw<'a> {
    File(&'a [u8]),
    Directory,
    Symlink(String),
    /// Index of the earlier regular file whose bytes and mode it copies.
    HardLink(usize),
}

fn is_zero(block: &[u8]) -> bool {
    block.iter().all(|&b| b == 0)
}

fn map_package(e: package::Error) -> Error {
    match e {
        package::Error::Order => Error::Duplicate,
        package::Error::Parent => Error::Parent,
        package::Error::Symlink => Error::Symlink,
        package::Error::Mode => Error::Mode,
        package::Error::Path => Error::Path,
        _ => Error::Limit,
    }
}

impl<'a> Archive<'a> {
    /// Check a complete uncompressed tar stream. No filesystem access.
    pub fn parse(input: &'a [u8]) -> Result<Self, Error> {
        if input.len() > MAX_ARCHIVE {
            return Err(Error::Limit);
        }
        if !input.len().is_multiple_of(BLOCK) {
            return Err(Error::Truncated);
        }
        let mut raws: Vec<(String, u32, Raw<'a>)> = Vec::new();
        let mut index: BTreeMap<String, usize> = BTreeMap::new();
        let mut pending = Pending::default();
        let mut headers = 0usize;
        let mut pos = 0usize;
        loop {
            let block = input.get(pos..pos + BLOCK).ok_or(Error::Truncated)?;
            if is_zero(block) {
                // End of archive: two zero blocks, then only zero padding.
                let second = input.get(pos + BLOCK..pos + 2 * BLOCK).ok_or(Error::Truncated)?;
                if !is_zero(second) {
                    return Err(Error::Truncated);
                }
                if pending.pax.is_some() || pending.name.is_some() || pending.link.is_some() {
                    return Err(Error::Meta);
                }
                if !is_zero(&input[pos + 2 * BLOCK..]) {
                    return Err(Error::TrailingData);
                }
                break;
            }
            headers += 1;
            if headers > MAX_HEADERS {
                return Err(Error::Limit);
            }
            let h = parse_header(block)?;
            let is_entry = matches!(h.kind, b'0' | 0 | b'1' | b'2' | b'5');
            let size = match (&pending.pax, is_entry) {
                (Some(tar_pax::Extended { size: Some(size), .. }), true) => *size,
                _ => h.size,
            };
            let size = usize::try_from(size).map_err(|_| Error::Limit)?;
            if size > MAX_ARCHIVE {
                return Err(Error::Limit);
            }
            let start = pos + BLOCK;
            let data = input.get(start..start + size).ok_or(Error::Truncated)?;
            // Data is padded to whole blocks; MAX_ARCHIVE keeps this from overflowing.
            pos = start + size.div_ceil(BLOCK) * BLOCK;
            if pos > input.len() {
                return Err(Error::Truncated);
            }
            match h.kind {
                b'x' | b'g' if size > tar_pax::MAX_PAX => return Err(Error::Limit),
                b'x' => {
                    if pending.pax.is_some() {
                        return Err(Error::Meta);
                    }
                    pending.pax = Some(tar_pax::parse(data, false)?);
                }
                b'g' => {
                    if pending.pax.is_some() || pending.name.is_some() || pending.link.is_some() {
                        return Err(Error::Meta);
                    }
                    tar_pax::parse(data, true)?;
                }
                b'L' | b'K' => {
                    let slot = if h.kind == b'L' { &mut pending.name } else { &mut pending.link };
                    if slot.is_some() {
                        return Err(Error::Meta);
                    }
                    *slot = Some(long_name(data)?);
                }
                b'0' | 0 | b'1' | b'2' | b'5' => {
                    let meta = core::mem::take(&mut pending);
                    let pax = meta.pax.unwrap_or_default();
                    let name = match (pax.path, meta.name) {
                        (Some(_), Some(_)) => return Err(Error::Meta),
                        (Some(p), None) | (None, Some(p)) => p,
                        (None, None) if h.prefix.is_empty() => utf8(h.name)?,
                        (None, None) => {
                            let mut p = utf8(h.prefix)?;
                            p.push('/');
                            p.push_str(&utf8(h.name)?);
                            p
                        }
                    };
                    let link = match (pax.linkpath, meta.link) {
                        (Some(_), Some(_)) => return Err(Error::Meta),
                        (Some(l), None) | (None, Some(l)) => Some(l),
                        (None, None) if h.link.is_empty() => None,
                        (None, None) => Some(utf8(h.link)?),
                    };
                    let path = match name.strip_suffix('/') {
                        Some(dir) if h.kind == b'5' => dir.to_string(),
                        Some(_) => return Err(Error::Path),
                        None => name,
                    };
                    if !package::valid_path(&path) {
                        return Err(Error::Path);
                    }
                    if h.kind != b'2' && h.mode > 0o777 {
                        return Err(Error::Mode);
                    }
                    let mode = h.mode as u32 & 0o777;
                    if h.kind != b'0' && h.kind != 0 && size != 0 {
                        return Err(Error::Size);
                    }
                    let raw = match (h.kind, link) {
                        (b'0' | 0, None) => Raw::File(data),
                        (b'5', None) => Raw::Directory,
                        (b'2', Some(target)) => Raw::Symlink(target),
                        (b'2', None) => return Err(Error::Symlink),
                        (b'1', Some(target)) => match index.get(&target) {
                            Some(&i) if matches!(raws[i].2, Raw::File(_) | Raw::HardLink(_)) => {
                                Raw::HardLink(match raws[i].2 {
                                    Raw::HardLink(j) => j,
                                    _ => i,
                                })
                            }
                            _ => return Err(Error::HardLink),
                        },
                        (b'1', None) => return Err(Error::HardLink),
                        _ => return Err(Error::Meta),
                    };
                    if index.contains_key(&path) {
                        return Err(Error::Duplicate);
                    }
                    if raws.len() >= package::MAX_ENTRIES {
                        return Err(Error::Limit);
                    }
                    index.insert(path.clone(), raws.len());
                    raws.push((path, mode, raw));
                }
                _ => return Err(Error::EntryType),
            }
        }
        let mut entries: Vec<Entry<'a>> = Vec::with_capacity(raws.len());
        for (path, mode, raw) in &raws {
            let (mode, content) = match raw {
                Raw::File(data) => (*mode, Content::File(data)),
                Raw::Directory => (*mode, Content::Directory),
                // Linux keeps no permissions on a link; D-096 records them as 0o777.
                Raw::Symlink(target) => (0o777, Content::Symlink(target.clone())),
                Raw::HardLink(j) => match &raws[*j] {
                    (_, m, Raw::File(data)) => (*m, Content::File(data)),
                    _ => return Err(Error::HardLink),
                },
            };
            entries.push(Entry { path: path.clone(), mode, content });
        }
        entries.sort_by(|a, b| a.path.cmp(&b.path));
        let views: Vec<View> = entries
            .iter()
            .map(|e| View {
                path: &e.path,
                mode: e.mode,
                shape: match &e.content {
                    Content::File(data) => Shape::File(data.len()),
                    Content::Directory => Shape::Directory,
                    Content::Symlink(target) => Shape::Symlink(target),
                },
            })
            .collect();
        package::validate_views(&views).map_err(map_package)?;
        Ok(Self { entries })
    }

    /// The checked entries, sorted by path.
    pub fn entries(&self) -> &[Entry<'a>] {
        &self.entries
    }

    /// Unpack into a NEW directory `leaf` (one name that does not exist) below the
    /// caller's directory `parent`; the new root is private (0700). Every entry and
    /// the root get `time` (seconds since the epoch) as access and modification time.
    /// Paths are opened one component at a time without following symbolic links;
    /// files are created exclusively. No owners, set-ID bits or extended attributes.
    pub fn unpack_at(&self, parent: i32, leaf: &str, time: u64) -> Result<(), Error> {
        let nodes: Vec<Node> = self
            .entries
            .iter()
            .map(|e| Node {
                path: &e.path,
                mode: e.mode,
                item: match &e.content {
                    Content::File(data) => Item::File(data),
                    Content::Directory => Item::Directory,
                    Content::Symlink(target) => Item::Symlink(target),
                },
            })
            .collect();
        extract::extract_nodes(&nodes, parent, leaf, Some(time)).map_err(|e| match e {
            extract::Error::Destination => Error::Destination,
            extract::Error::Io(n) => Error::Io(n),
        })
    }
}

/// Decompress (when the caller says it is gzip) with the archive limit.
pub fn decompress(input: &[u8]) -> Result<Vec<u8>, Error> {
    if input.len() > MAX_ARCHIVE {
        return Err(Error::Limit);
    }
    gzip::decode(input, MAX_ARCHIVE).map_err(|e| match e {
        gzip::Error::OutputLimit => Error::Limit,
        e => Error::Compression(e),
    })
}

/// Check and unpack a whole source archive: `Archive::parse` then `unpack_at`.
pub fn unpack(input: &[u8], compression: Compression, parent: i32, leaf: &str, time: u64) -> Result<(), Error> {
    match compression {
        Compression::None => Archive::parse(input)?.unpack_at(parent, leaf, time),
        Compression::Gzip => {
            let plain = decompress(input)?;
            Archive::parse(&plain)?.unpack_at(parent, leaf, time)
        }
    }
}
