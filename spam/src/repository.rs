//! Repositories (Stage 8 #9, D-091): the file layout, a minimal transport abstraction
//! with a local-directory implementation, package trust checks (decision 2 of D-091)
//! and the multi-repository selection rule (decision 7).
//!
//! Layout below a repository root (docs/spam/README.md, "Repository metadata"):
//!
//! - `repository.json`: the timestamp role, the only file without a version in its
//!   name and the entry point of every update;
//! - `metadata/root/N.json`: root role version N, for N = 1, 2, …;
//! - `metadata/snapshot/N.json` and `metadata/targets/N.json`: snapshot and targets
//!   role version N, named by version so that a reader never mixes two repository
//!   versions;
//! - package archives anywhere the targets entries point (relative path or URL).
//!
//! The library knows nothing about where client state or configuration live.
use crate::{
    fs::{self, Fd},
    package::{self, VerifiedPackage},
    repo_metadata::{Error, Key, Location, Removed, Target, Targets},
    toml,
};
use alloc::{
    format,
    string::{String, ToString},
    vec::Vec,
};
use sloplibc::ffi;

pub const TIMESTAMP_PATH: &str = "repository.json";

pub fn root_path(version: u64) -> String {
    format!("metadata/root/{}.json", version)
}

pub fn snapshot_path(version: u64) -> String {
    format!("metadata/snapshot/{}.json", version)
}

pub fn targets_path(version: u64) -> String {
    format!("metadata/targets/{}.json", version)
}

/// Why a transport could not deliver a file.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum FetchError {
    /// The file does not exist.
    NotFound,
    /// The file is larger than the caller's bound.
    TooLarge,
    /// The path or the object is not acceptable (symlink, not a regular file, …).
    Refused,
    /// An I/O error (errno).
    Io(i32),
    /// The file has another length or SHA-256 than its signed listing (an HTTP
    /// transport checks that itself, D-118; every server gave a wrong file).
    Mismatch,
    /// A network transfer failed (HTTP transports, D-118).
    Network(Net),
}

/// Why a network transfer failed, as stored in a repository's `result` code
/// (D-118). The transport keeps the hosts and the detailed reasons for messages.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Net {
    /// The host name did not resolve.
    Resolve,
    /// No address accepted a connection, or connecting took too long.
    Connect,
    /// The connection failed while data was exchanged (for example a reset).
    Connection,
    /// Nothing arrived within the idle limit, or the attempt took longer than its
    /// total limit.
    Timeout,
    /// The server answered with this HTTP status (100 to 999).
    Status(u16),
    /// The response was malformed or unsupported (framing, ranges, a content
    /// coding other than identity).
    Protocol,
    /// A redirect could not be followed: no single `Location`, an invalid
    /// target, a loop or more than five.
    Redirect,
    /// Valid redirect, but outside this repository's configured origins.
    RedirectOrigin,
    /// A redirect to `https://` from a repository without CA certificates (an
    /// `http://` repository has no `--ca`, so it cannot verify a TLS server).
    Https,
    /// TLS to an `https://` server failed (D-120).
    Tls(Tls),
}

impl Tls {
    /// A refused server or CA certificate (as opposed to a protocol failure).
    pub fn certificate(self) -> bool {
        matches!(
            self,
            Tls::UnknownCa
                | Tls::HostName
                | Tls::Expired
                | Tls::NotYetValid
                | Tls::CaExpired
                | Tls::CaNotYetValid
                | Tls::Certificate
        )
    }
}

/// Why TLS to an `https://` server failed, as stored in a repository's `result`
/// code (D-120). The download library's text (`http::tls_text`) gives the
/// details in messages.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Tls {
    /// The server's certificate chain does not end at a CA certificate of the
    /// repository's CA file.
    UnknownCa,
    /// The server's certificate does not name the host of the URL.
    HostName,
    /// The server's certificate (or one it chains to) has expired.
    Expired,
    /// The server's certificate (or one it chains to) is not yet valid.
    NotYetValid,
    /// A CA certificate of the repository's CA file has expired.
    CaExpired,
    /// A CA certificate of the repository's CA file is not yet valid.
    CaNotYetValid,
    /// Another certificate refusal (an algorithm, key size or extension that
    /// D-115 does not accept).
    Certificate,
    /// The server does not support TLS 1.3.
    Version,
    /// The connection ended without close_notify before the response was
    /// complete.
    Truncated,
    /// A redirect from `https://` to `http://` (refused as a downgrade, D-119).
    Downgrade,
    /// Any other TLS failure (an alert, a protocol error, a handshake timeout is
    /// `Net::Timeout`).
    Other,
}

/// Reads repository files. Paths are relative, `/`-separated and already validated
/// by the caller against `package::valid_path`; `max` bounds the returned length.
/// Transports provide bytes only; all trust decisions are made from signatures.
pub trait Transport {
    fn fetch(&mut self, path: &str, max: usize) -> Result<Vec<u8>, FetchError>;

    /// A file whose exact length and SHA-256 a signed listing gives (snapshot and
    /// targets metadata). The caller checks the result against the listing
    /// whatever the transport does; a transport that can use the expected
    /// content (HTTP: a wrong file fails that server and the next mirror is
    /// tried, D-092) may return `Mismatch` when no server had it. The default
    /// reads at most `length` bytes.
    fn fetch_listed(&mut self, path: &str, length: u64, sha256: &[u8; 32]) -> Result<Vec<u8>, FetchError> {
        let _ = sha256;
        let max = usize::try_from(length).map_err(|_| FetchError::TooLarge)?;
        self.fetch(path, max)
    }
}

/// A repository in a local directory. Every component of its absolute path and of
/// each file path is opened without following symlinks; only bounded regular files
/// are read (hard links included, owner decision in D-091), each through the one
/// descriptor its checks used. No ownership is required: the content is untrusted.
pub struct LocalDirectory {
    root: Fd,
}

/// Linux errno values (sloplibc/include/errno.h) of a refused no-follow open: a
/// symlink as the final component, or a non-directory (or symlink) as a parent.
const ENOTDIR: i32 = 20;
const ELOOP: i32 = 40;

fn fetch_error(e: fs::Error) -> FetchError {
    match e {
        fs::Error::Io(ffi::ENOENT) => FetchError::NotFound,
        fs::Error::Io(ELOOP | ENOTDIR) => FetchError::Refused,
        fs::Error::Io(errno) => FetchError::Io(errno),
        _ => FetchError::Refused,
    }
}

impl LocalDirectory {
    pub fn open(path: &str) -> Result<LocalDirectory, FetchError> {
        if !path.starts_with('/') || path.len() > 4095 || path.split('/').any(|c| c == "." || c == "..") {
            return Err(FetchError::Refused);
        }
        let root = fs::cstr("/").map_err(fetch_error)?;
        // SAFETY: fixed terminated path, read-only directory flags.
        let mut fd = Fd(fs::cvt(unsafe {
            ffi::openat(ffi::AT_FDCWD, root.as_ptr(), ffi::O_DIRECTORY | ffi::O_CLOEXEC | ffi::O_NOFOLLOW)
        })
        .map_err(fetch_error)?);
        for component in path.split('/').filter(|c| !c.is_empty()) {
            fd = fd.dir(component).map_err(fetch_error)?;
        }
        Ok(LocalDirectory { root: fd })
    }

    /// A transport over a directory the caller already opened (the publisher
    /// commands read through the descriptor of the directory they locked).
    pub fn from_fd(root: Fd) -> LocalDirectory {
        LocalDirectory { root }
    }
}

impl Transport for LocalDirectory {
    fn fetch(&mut self, path: &str, max: usize) -> Result<Vec<u8>, FetchError> {
        if !package::valid_path(path) {
            return Err(FetchError::Refused);
        }
        let mut parts: Vec<&str> = path.split('/').collect();
        let leaf = parts.pop().ok_or(FetchError::Refused)?;
        let mut held: Option<Fd> = None;
        for part in parts {
            let next = held.as_ref().unwrap_or(&self.root).dir(part).map_err(fetch_error)?;
            held = Some(next);
        }
        let dir = held.as_ref().unwrap_or(&self.root);
        // One no-follow, non-blocking open; the checks and the read use that object.
        let fd = dir.open(leaf, 0).map_err(fetch_error)?;
        let st = fd.stat().map_err(fetch_error)?;
        if st.st_mode & ffi::S_IFMT != ffi::S_IFREG || st.st_size < 0 {
            return Err(FetchError::Refused);
        }
        if st.st_size as u64 > max as u64 {
            return Err(FetchError::TooLarge);
        }
        match fd.read_to_end(max) {
            Ok(bytes) => Ok(bytes),
            Err(fs::Error::Invalid("file exceeds limit")) => Err(FetchError::TooLarge),
            Err(e) => Err(fetch_error(e)),
        }
    }
}

/// The fields of a package's own signed metadata that its targets entry repeats.
#[derive(Debug, PartialEq, Eq)]
struct Fields {
    name: String,
    version: String,
    description: String,
    architecture: Vec<String>,
    runtime: Vec<String>,
    build: Vec<String>,
    optional: Vec<String>,
    provides: Vec<String>,
    conflicts: Vec<String>,
}

fn string_list(table: &toml::Value, key: &str, required: bool) -> Option<Vec<String>> {
    match table.get(key) {
        None if !required => Some(Vec::new()),
        None => None,
        Some(value) => value
            .as_array()?
            .iter()
            .map(|v| v.as_str().map(ToString::to_string))
            .collect(),
    }
}

/// Reads the repeated fields from a verified package's TOML metadata.
fn fields(metadata: &str) -> Option<Fields> {
    let table = toml::parse(metadata.as_bytes()).ok()?;
    let p = table.get("package")?;
    let deps = table.get("dependencies")?;
    Some(Fields {
        name: p.get("name")?.as_str()?.to_string(),
        version: p.get("version")?.as_str()?.to_string(),
        description: p.get("description")?.as_str()?.to_string(),
        architecture: string_list(p, "architecture", true)?,
        runtime: string_list(deps, "runtime", true)?,
        build: string_list(deps, "build", true)?,
        optional: string_list(deps, "optional", true)?,
        provides: string_list(p, "provides", false)?,
        conflicts: string_list(p, "conflicts", false)?,
    })
}

fn target_fields(t: &Target) -> Fields {
    Fields {
        name: t.name.clone(),
        version: t.version.clone(),
        description: t.description.clone(),
        architecture: t.architecture.clone(),
        runtime: t.runtime.clone(),
        build: t.build.clone(),
        optional: t.optional.clone(),
        provides: t.provides.clone(),
        conflicts: t.conflicts.clone(),
    }
}

/// Verifies with the first of `keys` whose signature is valid, hashing the archive
/// once. No valid signature is `PackageKey`; any other failure means the archive
/// itself is invalid.
fn verify_with(archive: &[u8], keys: &[Key]) -> Result<(VerifiedPackage, Key), Error> {
    match package::verify_any(archive, keys) {
        Ok((verified, i)) => keys.get(i).map(|key| (verified, *key)).ok_or(Error::PackageKey),
        Err(package::Error::Signature) => Err(Error::PackageKey),
        Err(e) => Err(Error::Package(e)),
    }
}

/// Decision 2 of D-091: an archive is trusted only if its length and SHA-256 equal
/// the signed targets entry AND its own `.slpkg` signature verifies with one of the
/// publisher keys that entry names. Its signed package metadata must also repeat the
/// entry's name, version, architectures and dependency information exactly.
/// Returns the verified package and the publisher key that signed it.
pub fn check_package(target: &Target, archive: &[u8]) -> Result<(VerifiedPackage, Key), Error> {
    if archive.len() as u64 != target.length {
        return Err(Error::PackageLength);
    }
    if package::sha256(archive) != target.sha256 {
        return Err(Error::PackageDigest);
    }
    let (verified, key) = verify_with(archive, &target.keys)?;
    if fields(verified.metadata()) != Some(target_fields(target)) {
        return Err(Error::PackageMismatch);
    }
    Ok((verified, key))
}

/// Reads a target's archive through `transport` and checks it with `check_package`.
/// A full URL is refused (`Error::Location`): archives come only from the
/// repository itself (D-118); the commands download an HTTP repository's archives
/// themselves, below its URL and mirrors (`repo_transport::archive_source`).
pub fn fetch_package<T: Transport + ?Sized>(
    transport: &mut T,
    target: &Target,
) -> Result<(VerifiedPackage, Key), Error> {
    let Location::Path(path) = target.location() else {
        return Err(Error::Location);
    };
    let max = usize::try_from(target.length).map_err(|_| Error::PackageLength)?;
    let archive = match transport.fetch(path, max) {
        Ok(bytes) => bytes,
        Err(FetchError::TooLarge) => return Err(Error::PackageLength),
        Err(e) => return Err(Error::PackageTransport(e)),
    };
    check_package(target, &archive)
}

/// Builds the targets entry for an archive (repository tooling). The archive must
/// verify with one of `keys`; its metadata supplies every repeated field.
pub fn describe(archive: &[u8], url: &str, keys: &[Key]) -> Result<Target, Error> {
    let (verified, _) = verify_with(archive, keys)?;
    let f = fields(verified.metadata()).ok_or(Error::PackageMismatch)?;
    Ok(Target {
        name: f.name,
        version: f.version,
        description: f.description,
        architecture: f.architecture,
        url: url.to_string(),
        length: archive.len() as u64,
        sha256: package::sha256(archive),
        keys: keys.to_vec(),
        runtime: f.runtime,
        build: f.build,
        optional: f.optional,
        provides: f.provides,
        conflicts: f.conflicts,
    })
}

/// One configured repository as `select` sees it.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Source<'a> {
    /// Its trusted metadata is complete and unexpired (`TrustedState::targets`).
    Verified(&'a Targets),
    /// Its update failed or its trusted metadata is unusable (`reason`). `last` is the
    /// last targets document it accepted, if any (`TrustedState::last_targets`).
    Unavailable { reason: Error, last: Option<&'a Targets> },
}

/// The result of `select`.
#[derive(Clone, Debug, PartialEq, Eq)]
pub enum Selection<'a> {
    /// The repository at this position wins: its entries for the name, newest first.
    Found(usize, Vec<&'a Target>),
    /// No repository lists the name.
    Absent,
    /// The first repository that has the name lists it only in entries of a kind
    /// this version does not read (`recipe`, unknown): `Error::TargetKind`.
    Unsupported(usize),
    /// The repository at this position is unavailable for `Error`, and the policy
    /// says it may decide this name: no later repository may supply it.
    Unavailable(usize, Error),
    /// The first repository that has the name has removed every version of it:
    /// its signed removal records (D-130, review finding P2-2; the agent's
    /// choice, awaiting the owners) keep the name, so no later repository may
    /// supply it.
    Removed(usize, Vec<&'a Removed>),
}

/// Whether an unavailable repository blocks `name` for the repositories after it
/// (owner decision, D-091): it blocks the names its last trusted targets listed for
/// `architecture`, which are used only to learn the names, never to install from.
/// A name it listed only in a skipped entry (a kind this version does not read)
/// counts too. Without last trusted targets its names are unknown (an assumption
/// recorded in D-091), so it blocks every name.
fn unavailable_blocks(last: Option<&Targets>, name: &str, architecture: &str) -> bool {
    last.is_none_or(|targets| targets.lists(name, architecture) || targets.lists_unread(name))
}

/// Decision 7 of D-091 with the owner's architecture rule: over the configured
/// repositories in order, the first one whose verified targets list `name` for
/// `architecture` (an entry naming it or `any`) wins entirely. Returns its position
/// and its entries for `name` usable on `architecture`, newest first; later
/// repositories are never consulted for that name, so versions are never mixed
/// across repositories. Only real package names count, not `provides`.
/// An unavailable repository before the winner ends the selection with
/// `Unavailable` when `unavailable_blocks` says so, instead of falling through.
/// A repository whose removal records name `name` (on any architecture) and
/// that offers no usable version of it ends the selection with `Removed`
/// (D-130). An unavailable repository's removal records do not block (D-130
/// open question 3).
pub fn select<'a>(repositories: &[Source<'a>], name: &str, architecture: &str) -> Selection<'a> {
    for (i, source) in repositories.iter().enumerate() {
        match source {
            Source::Verified(targets) => {
                let found = targets.versions_for(name, architecture);
                if !found.is_empty() {
                    return Selection::Found(i, found);
                }
                if targets.lists_unread(name) {
                    return Selection::Unsupported(i);
                }
                let gone = targets.removed_of(name);
                if !gone.is_empty() {
                    return Selection::Removed(i, gone);
                }
            }
            Source::Unavailable { reason, last } => {
                if unavailable_blocks(*last, name, architecture) {
                    return Selection::Unavailable(i, *reason);
                }
            }
        }
    }
    Selection::Absent
}
