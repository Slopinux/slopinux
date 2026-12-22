//! Signing key files for repository publishers (Stage 8 #9 part 3, D-116; D-091
//! decision 5: plain key files the user chooses, mode 0600, never inside state or
//! repository directories; the library never generates, stores or looks for
//! private keys by itself: only `spam key generate` creates one, at the path the
//! user names, and commands read only the paths the user passes).
//!
//! Formats (exact bytes):
//!
//! - private key file: the 32 ASCII bytes `slopinux-ed25519-private-key-v1` and LF,
//!   then the 32-byte RFC 8032 Ed25519 secret key (the seed `repo_sign::sign`
//!   takes) as 64 lowercase hex digits, then LF: 97 bytes;
//! - public key file (`FILE.pub`): the 32-byte Ed25519 public key as 64 lowercase
//!   hex digits and LF (the format `spam install --key` already reads; publisher
//!   commands accept it with or without the final LF, never raw bytes, so that a
//!   raw secret saved by another tool cannot be mistaken for a public key).
//!
//! Key material is held in `Seed`, which overwrites itself with `slop_wipe` when
//! dropped; every buffer that held a key file's bytes is wiped too. Copies the
//! compiler makes in registers or stack slots are outside the program's control.
//! No function here ever puts key bytes into an error or a message.
use crate::{
    fs::{self, Error, Fd, Result},
    repo_metadata::{hex, unhex, Key},
};
use alloc::{
    ffi::CString,
    format,
    string::{String, ToString},
    vec::Vec,
};
use core::ffi::CStr;
use sloplibc::ffi;

/// The first line of a private key file (with its LF).
pub const PRIVATE_HEADER: &[u8; 32] = b"slopinux-ed25519-private-key-v1\n";
/// The exact length of a private key file.
pub const PRIVATE_LENGTH: usize = 32 + 64 + 1;
/// The longest public key file (64 hex digits and LF).
pub const PUBLIC_LENGTH: usize = 65;

/// Overwrites `bytes` with zeros in a way the optimiser keeps (slopcrypto).
pub fn wipe(bytes: &mut [u8]) {
    // SAFETY: the pointer and length describe exactly this writable slice.
    unsafe { ffi::slop_wipe(bytes.as_mut_ptr().cast(), bytes.len()) }
}

/// An Ed25519 secret key (seed). Never printed; wiped when dropped.
pub struct Seed([u8; 32]);

impl Seed {
    pub fn bytes(&self) -> &[u8; 32] {
        &self.0
    }

    pub fn public(&self) -> Key {
        crate::repo_sign::public_key(&self.0)
    }

    /// Thirty-two bytes from the kernel (getrandom(2) through slopcrypto's
    /// `slop_getrandom`, which fills the whole buffer or fails); an error is fatal
    /// to the caller, never replaced by another source.
    pub fn random() -> Result<Seed> {
        let mut seed = Seed([0; 32]);
        // SAFETY: the array is writable for exactly its length.
        fs::cvt(unsafe { ffi::slop_getrandom(seed.0.as_mut_ptr().cast(), seed.0.len()) })?;
        Ok(seed)
    }

    /// Test and fixture use only: a seed from known bytes.
    pub fn from_bytes(bytes: [u8; 32]) -> Seed {
        Seed(bytes)
    }
}

/// Seeds held for one command: a vector whose capacity is fixed when it is made
/// and never grows, so no seed is ever left behind in a freed, unwiped heap
/// block by a reallocation (review round 2, R3; each `Seed` wipes itself when the
/// vector drops it). `push` refuses instead of growing.
pub struct Seeds(Vec<Seed>);

impl Seeds {
    pub fn with_capacity(n: usize) -> Seeds {
        Seeds(Vec::with_capacity(n))
    }

    /// Adds a seed without ever reallocating: refused when the capacity is used.
    pub fn push(&mut self, seed: Seed) -> Result<()> {
        if self.0.len() >= self.0.capacity() {
            return Err(Error::Invalid("too many signing keys"));
        }
        self.0.push(seed);
        Ok(())
    }

    pub fn capacity(&self) -> usize {
        self.0.capacity()
    }

    pub fn len(&self) -> usize {
        self.0.len()
    }

    pub fn is_empty(&self) -> bool {
        self.0.is_empty()
    }

    pub fn refs(&self) -> Vec<&Seed> {
        self.0.iter().collect()
    }

    pub fn contains_key(&self, key: &Key) -> bool {
        self.0.iter().any(|s| s.public() == *key)
    }
}

impl Drop for Seed {
    fn drop(&mut self) {
        wipe(&mut self.0);
    }
}

fn hex_digit(b: u8) -> Option<u8> {
    match b {
        b'0'..=b'9' => Some(b - b'0'),
        b'a'..=b'f' => Some(b - b'a' + 10),
        _ => None,
    }
}

/// Parses a private key file's bytes; None unless they are exactly the format.
pub fn parse_private(bytes: &[u8]) -> Option<Seed> {
    if bytes.len() != PRIVATE_LENGTH || !bytes.starts_with(PRIVATE_HEADER) || bytes.last() != Some(&b'\n') {
        return None;
    }
    let digits = bytes.get(PRIVATE_HEADER.len()..PRIVATE_LENGTH - 1)?;
    let mut seed = Seed([0; 32]);
    let (pairs, rest) = digits.as_chunks::<2>();
    if !rest.is_empty() {
        return None;
    }
    for (i, &[high, low]) in pairs.iter().enumerate() {
        *seed.0.get_mut(i)? = hex_digit(high)? << 4 | hex_digit(low)?;
    }
    Some(seed)
}

/// Writes a private key file's bytes into `out` (wipe it after use).
pub fn format_private(seed: &Seed, out: &mut [u8; PRIVATE_LENGTH]) {
    const HEX: &[u8; 16] = b"0123456789abcdef";
    out[..PRIVATE_HEADER.len()].copy_from_slice(PRIVATE_HEADER);
    for (i, b) in seed.0.iter().enumerate() {
        out[PRIVATE_HEADER.len() + 2 * i] = HEX[usize::from(b >> 4)];
        out[PRIVATE_HEADER.len() + 2 * i + 1] = HEX[usize::from(b & 15)];
    }
    out[PRIVATE_LENGTH - 1] = b'\n';
}

/// Parses a public key file: 64 lowercase hex digits, optionally followed by LF.
pub fn parse_public(bytes: &[u8]) -> Option<Key> {
    let digits = bytes.strip_suffix(b"\n").unwrap_or(bytes);
    unhex::<32>(core::str::from_utf8(digits).ok()?)
}

/// The public key file text of `key`.
pub fn format_public(key: &Key) -> String {
    format!("{}\n", hex(key))
}

/// An absolute path split into its directory components and its leaf; relative
/// paths are taken from the working directory. `.` components are dropped; `..`
/// and empty leaves are refused (the `--key` rule of the local install).
pub fn split(path: &str) -> Result<(Vec<String>, String)> {
    if path.is_empty() || path.ends_with('/') || path.len() > 4095 {
        return Err(Error::Invalid("a key file path must name a file"));
    }
    let absolute = if path.starts_with('/') {
        path.to_string()
    } else {
        let mut buffer = [0u8; 4096];
        // SAFETY: buffer is writable for exactly its length; getcwd returns a
        // terminated string on success or NULL on error.
        if unsafe { ffi::getcwd(buffer.as_mut_ptr().cast(), buffer.len()) }.is_null() {
            return Err(Error::Io(ffi::errno()));
        }
        let cwd = CStr::from_bytes_until_nul(&buffer)
            .map_err(|_| Error::Invalid("unterminated working directory"))?
            .to_str()
            .map_err(|_| Error::Invalid("the working directory is not UTF-8"))?;
        format!("{}/{}", cwd, path)
    };
    let mut parts: Vec<String> = absolute
        .split('/')
        .filter(|p| !p.is_empty() && *p != ".")
        .map(ToString::to_string)
        .collect();
    if parts.iter().any(|p| p == "..") {
        return Err(Error::Invalid("a key file path must not contain .. components"));
    }
    let leaf = parts.pop().ok_or(Error::Invalid("a key file path must name a file"))?;
    if leaf.len() > 255 {
        return Err(Error::Invalid("a key file name is longer than 255 bytes"));
    }
    Ok((parts, leaf))
}

fn exists_in(dir: &Fd, path: &str) -> bool {
    fs::lstat(dir, path).is_ok()
}

/// Why `dir` must not hold private keys, if it looks like a repository or a
/// SPAM state directory (D-091 decision 5). Detected: a repository root
/// (`repository.json`, `metadata/root/1.json` or a publisher's `pending/plan.json`)
/// and a SPAM state directory (`.lock` beside `profiles`, `repositories`, `store`
/// or `cache`).
fn marker(dir: &Fd) -> Option<&'static str> {
    if exists_in(dir, "repository.json") || exists_in(dir, "metadata/root/1.json") || exists_in(dir, "pending/plan.json") {
        return Some("a repository directory");
    }
    if exists_in(dir, ".lock") && ["profiles", "repositories", "store", "cache"].iter().any(|n| exists_in(dir, n)) {
        return Some("a SPAM state directory");
    }
    None
}

/// The directory of a key file, opened component by component without following
/// symbolic links and under the ancestor rule of `fs::absolute` (every component
/// owned by root or the caller and not writable by group or others, except a
/// root-owned sticky directory such as /tmp). Fails when the directory or any
/// ancestor looks like a repository or a SPAM state directory, or is `forbidden`
/// (a repository directory given by device and inode: the one a command writes).
pub fn key_directory(parts: &[String], forbidden: Option<(u64, u64)>) -> Result<Fd> {
    let path = format!("/{}", parts.join("/"));
    // The ancestor rule first (it also refuses symbolic links in the path).
    let dir = fs::absolute(&path, false)?;
    // Then every ancestor, from the root down, for repository and state markers.
    let mut fd = fs::absolute("/", false)?;
    let mut shown = String::from("/");
    let mut index = 0;
    loop {
        let st = fd.stat()?;
        if forbidden == Some((st.st_dev, st.st_ino)) {
            return Err(Error::Repo(
                "invalid",
                format!("a private key must not be inside the repository directory ({})", shown),
            ));
        }
        if let Some(what) = marker(&fd) {
            return Err(Error::Repo(
                "invalid",
                format!(
                    "a private key must not be inside {} ({}); keep keys outside repositories and SPAM state (D-091)",
                    what, shown
                ),
            ));
        }
        let Some(part) = parts.get(index) else {
            break;
        };
        fd = fd.dir(part)?;
        if index > 0 {
            shown.push('/');
        }
        shown.push_str(part);
        index += 1;
    }
    Ok(dir)
}

fn key_error(path: &str, why: &str) -> Error {
    Error::Repo("invalid", format!("unsafe private key file {}: {}", path, why))
}

/// Reads a private key file the user named. Before anything is read: the path
/// passes `key_directory` (protected ancestors, no symbolic links, not inside a
/// repository, SPAM state or the `forbidden` directory), and the file is a
/// single-link regular file of exactly the format's length, owned by the caller,
/// with mode 0600 or 0400 and no extended access ACL. The bytes are
/// wiped after parsing.
pub fn read_private(path: &str, forbidden: Option<(u64, u64)>) -> Result<Seed> {
    let (parts, leaf) = split(path)?;
    let dir = key_directory(&parts, forbidden)?;
    let fd = dir.open(&leaf, 0).map_err(|e| match e {
        Error::Io(40) => key_error(path, "it is a symbolic link"),
        Error::Io(ffi::ENOENT) => key_error(path, "it does not exist"),
        other => other,
    })?;
    let st = fd.stat()?;
    if st.st_mode & ffi::S_IFMT != ffi::S_IFREG || st.st_nlink != 1 {
        return Err(key_error(path, "it must be a regular file with a single link"));
    }
    if st.st_uid != fs::uid() {
        return Err(key_error(path, "it must be owned by the user running spam"));
    }
    fd.private_file(st.st_mode).map_err(|e| match e {
        Error::Invalid(why) => key_error(path, why),
        other => other,
    })?;
    if st.st_size != PRIVATE_LENGTH as i64 {
        return Err(key_error(path, "it is not a Slopinux private key file (made by spam key generate)"));
    }
    let mut buffer = [0u8; PRIVATE_LENGTH + 1];
    let mut filled = 0;
    let result = loop {
        let Some(free) = buffer.get_mut(filled..) else {
            break Err(Error::Invalid("private key read"));
        };
        // SAFETY: `free` is writable for exactly its length.
        let n = unsafe { ffi::read(fd.0, free.as_mut_ptr().cast(), free.len()) };
        if n < 0 {
            if ffi::errno() == ffi::EINTR {
                continue;
            }
            break Err(Error::Io(ffi::errno()));
        }
        if n == 0 {
            break Ok(());
        }
        filled += n as usize;
    };
    let seed = match result {
        Ok(()) => buffer.get(..filled).and_then(parse_private),
        Err(e) => {
            wipe(&mut buffer);
            return Err(e);
        }
    };
    wipe(&mut buffer);
    seed.ok_or_else(|| key_error(path, "it is not a Slopinux private key file (made by spam key generate)"))
}

/// Reads a public key file (64 lowercase hex digits, optional LF) under the
/// `--key` rule of the local install: protected ancestors and a single-link
/// regular file owned by root or the caller, not writable by group or others.
pub fn read_public(path: &str) -> Result<Key> {
    let bytes = fs::read_external(path, PUBLIC_LENGTH, true)?;
    parse_public(&bytes).ok_or_else(|| {
        Error::Repo(
            "invalid",
            format!("{} is not a public key file (64 lowercase hex digits, as spam key generate writes FILE.pub)", path),
        )
    })
}

/// Creates `name` in `dir` exclusively (no-follow, never replacing anything) with
/// exactly `mode`, writes `bytes` and syncs the file.
pub(crate) fn create(dir: &Fd, name: &str, bytes: &[u8], mode: u32) -> Result<()> {
    let c = CString::new(name).map_err(|_| Error::Invalid("NUL in path"))?;
    // SAFETY: terminated leaf name; exclusive create of a new regular file whose
    // initial mode already grants nothing beyond `mode & 0600`.
    let fd = Fd(fs::cvt(unsafe {
        ffi::openat(
            dir.0,
            c.as_ptr(),
            ffi::O_WRONLY | ffi::O_CREAT | ffi::O_EXCL | ffi::O_NOFOLLOW | ffi::O_CLOEXEC | ffi::O_NONBLOCK,
            0o600u32 & mode,
        )
    })?);
    // From here on the file is this call's own: any failure (no space, a short
    // write, a failed sync) removes it, by name in the same directory, so no empty
    // or partial key file is left to block a retry (review round 2, R2).
    let written = fd
        .mode(mode)
        .and_then(|()| if mode == 0o600 { fd.no_access_acl() } else { Ok(()) })
        .and_then(|()| sloplibc::io::write_all(fd.0, bytes).map_err(|e| Error::Io(e.0)))
        .and_then(|()| fd.sync());
    let closed = fd.close();
    if let Err(e) = written.and(closed) {
        let _ = dir.unlink(name);
        let _ = dir.sync();
        return Err(e);
    }
    Ok(())
}

/// `spam key generate FILE`: a new key pair from the kernel's randomness. The
/// private key is created at `path` exclusively with mode 0600 from creation
/// (never widened), the public key at `path.pub` (0644). Both must not exist.
/// The directory passes `key_directory`. Returns the public key and the public
/// key file's path. A failure after the private file was created removes it.
pub fn generate(path: &str) -> Result<(Key, String)> {
    let (parts, leaf) = split(path)?;
    let public_leaf = format!("{}.pub", leaf);
    if public_leaf.len() > 255 {
        return Err(Error::Invalid("a key file name is longer than 251 bytes"));
    }
    let dir = key_directory(&parts, None)?;
    // The public file is checked first so that no private key is written for
    // nothing; the private file itself is protected by O_EXCL alone.
    if fs::lstat(&dir, &public_leaf).is_ok() {
        return Err(Error::Repo("exists", format!("{} already exists; spam key generate never replaces a file", public_leaf)));
    }
    let seed = Seed::random()?;
    let public = seed.public();
    let mut bytes = [0u8; PRIVATE_LENGTH];
    format_private(&seed, &mut bytes);
    let written = create(&dir, &leaf, &bytes, 0o600);
    wipe(&mut bytes);
    drop(seed);
    written.map_err(|e| match e {
        Error::Io(ffi::EEXIST) => Error::Repo("exists", format!("{} already exists; spam key generate never replaces a file", leaf)),
        other => other,
    })?;
    if let Err(e) = create(&dir, &public_leaf, format_public(&public).as_bytes(), 0o644).and_then(|()| dir.sync()) {
        // Only the file this call created is removed.
        let _ = dir.unlink(&leaf);
        let _ = dir.sync();
        return Err(match e {
            Error::Io(ffi::EEXIST) => Error::Repo("exists", format!("{} already exists; spam key generate never replaces a file", public_leaf)),
            other => other,
        });
    }
    Ok((public, format!("{}.pub", path)))
}
