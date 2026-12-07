//! A scope's repository list (Stage 8 #9 part 2, D-114): the configured
//! repositories in the order they were added, each with its trust anchor, the
//! file holding its trusted metadata state and the result of its last update.
//! Pure: parsing, encoding and validation. The file is changed only by
//! `spam repo add|remove|update` (owner decision 3 of D-114) and is untrusted
//! input when read: exact fields, bounded, every value checked.
//!
//! `STATE/repositories/list.json` (format 1):
//! `{"format":1,"repositories":[{"name":N,"url":U,"root_sha256":H,"state":S,"state_sha256":D,
//! "checked":T,"result":R},…]}`, where S names `STATE/repositories/S.json`.
//!
//! Format 2 (Stage 8 #10 part 2, D-118) is written only when a repository is
//! reached over HTTP or HTTPS: every entry then also has `"mirrors":[URL,…]` (in
//! the order to try them after `url`) and `"ca"`. A list with only local
//! directories stays format 1, byte for byte what Stage 8 #9 wrote, so older
//! versions keep reading it; they refuse format 2 as unsupported.
//!
//! `ca` (Stage 8 #13 part 6, D-120) is `null` except for an `https://`
//! repository, where it is `{"file":F,"sha256":D}`: F names
//! `STATE/repositories/F.pem` (`c-` and 32 lowercase hex digits), the copy of the
//! CA file given to `repo add --ca`, and D its SHA-256, checked on every use, so
//! the list names one exact set of CA certificates (as `state_sha256` names one
//! state). The version of D-118 refuses a non-null `ca` with a message naming
//! the CA file, so no format change was needed.
use crate::{
    json::{self, Json},
    repo_metadata::{self, Error, Role},
    repository::{FetchError, Net, Tls},
    scope,
};
use alloc::{
    collections::BTreeMap,
    format,
    string::{String, ToString},
    vec::Vec,
};

pub const FORMAT: u64 = 1;
/// The list format once a repository is reached over HTTP (D-118).
pub const FORMAT_REMOTE: u64 = 2;
/// Mirrors per repository, besides its URL (D-118: the download library takes
/// at most 16 URLs per file; 8 keeps a full list of long URLs readable).
pub const MAX_MIRRORS: usize = 8;
/// Repositories per scope. Each one's trusted state is read by every install,
/// search and info, so the number is kept small.
pub const MAX_REPOSITORIES: usize = 16;
/// The largest list file read.
pub const MAX_LIST: usize = 64 * 1024;
/// The longest repository URL (a local directory path: PATH_MAX - 1; an
/// `http://` URL as stored).
pub const MAX_URL: usize = 4095;
/// `result` of an update that completed.
pub const OK: &str = "ok";

/// One configured repository.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Entry {
    /// The expected repository name (D-091 decision 3); also its identity here.
    pub name: String,
    /// The normalised absolute local directory (owner decision 10 of D-114),
    /// `http://` URL (D-118) or `https://` URL (D-120).
    pub url: String,
    /// Further base URLs of the URL's scheme serving the same repository, tried
    /// in this order after `url` (owner answer of 2026-12-07, D-118); empty for
    /// a local directory.
    pub mirrors: Vec<String>,
    /// The stored CA certificates of an `https://` repository (D-120); `None`
    /// for every other repository.
    pub ca: Option<Ca>,
    /// The SHA-256 of the root metadata file trusted at `repo add`.
    pub root_sha256: [u8; 32],
    /// The trusted-state file: `s-` and 32 lowercase hex digits.
    pub state: String,
    /// The SHA-256 of that file, checked on every load: the list names one
    /// exact state, so another or an older state file put in its place is
    /// refused as damaged (review of PR #124, suspicion a).
    pub state_sha256: [u8; 32],
    /// When the last update (by `repo add` or `repo update`) ran, Unix seconds.
    pub checked: u64,
    /// `ok`, or the code (`code`) of the error that ended the last update.
    pub result: String,
}

/// The CA certificates stored for an `https://` repository at `repo add`
/// (D-120): the file `STATE/repositories/{file}.pem` and its SHA-256.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Ca {
    /// `c-` and 32 lowercase hex digits.
    pub file: String,
    pub sha256: [u8; 32],
}

#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct List {
    pub entries: Vec<Entry>,
}

/// A state file name: `s-` and 32 lowercase hex digits.
pub fn valid_state(name: &str) -> bool {
    name.len() == 34
        && name.starts_with("s-")
        && name[2..].bytes().all(|b| b.is_ascii_digit() || (b'a'..=b'f').contains(&b))
}

/// A stored CA file name: `c-` and 32 lowercase hex digits.
pub fn valid_ca(name: &str) -> bool {
    name.len() == 34
        && name.starts_with("c-")
        && name[2..].bytes().all(|b| b.is_ascii_digit() || (b'a'..=b'f').contains(&b))
}

/// Why a repository URL is refused. `Unavailable` names what this command does
/// not support (publishing over HTTP); it is refused, never treated as a path
/// (owner decision 10 of D-114).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Refused {
    Unavailable(&'static str),
    Invalid(&'static str),
}

/// Whether a stored or given URL names an HTTP repository (any case of the
/// scheme, as RFC 3986 allows).
pub fn is_http(url: &str) -> bool {
    url.get(..7).is_some_and(|p| p.eq_ignore_ascii_case("http://"))
}

/// Whether a stored or given URL names an HTTPS repository (any case of the
/// scheme). Such a repository is reached only over TLS, verified against its
/// stored CA certificates (D-120).
pub fn is_https(url: &str) -> bool {
    url.get(..8).is_some_and(|p| p.eq_ignore_ascii_case("https://"))
}

/// Whether a repository is reached over the network (`http://` or `https://`).
pub fn is_remote(url: &str) -> bool {
    is_http(url) || is_https(url)
}

/// Validate a repository URL and return the form stored: a local directory
/// given as an absolute path, normalised (single slashes, no trailing one), or
/// an `http://` or `https://` URL (`web`).
pub fn location(url: &str) -> Result<String, Refused> {
    if is_remote(url) {
        return web(url);
    }
    if url.contains("://") {
        return Err(Refused::Invalid(
            "unsupported repository URL scheme; give an http:// or https:// URL or an absolute local directory path",
        ));
    }
    if !url.starts_with('/') {
        return Err(Refused::Invalid(
            "a repository URL must be an http:// or https:// URL or an absolute local directory path",
        ));
    }
    if url.len() > MAX_URL || url.chars().any(char::is_control) {
        return Err(Refused::Invalid(
            "a repository path must be at most 4,095 bytes without control characters",
        ));
    }
    if url.split('/').any(|c| c == "." || c == "..") {
        return Err(Refused::Invalid(
            "a repository path must not contain . or .. components",
        ));
    }
    Ok(scope::normal(url))
}

/// A local repository directory only (the publisher commands, D-116: they
/// write a directory; publishing over HTTP is not supported): `location`'s
/// rules, with `http://` and `https://` refused.
pub fn directory(url: &str) -> Result<String, Refused> {
    if is_remote(url) {
        return Err(Refused::Unavailable(
            "a repository directory must be an absolute local path; publishing over HTTP is not supported",
        ));
    }
    location(url)
}

/// An `http://` (D-118) or `https://` (D-120) repository URL: the HTTP
/// client's URL rules (D-092: a DNS name, dotted IPv4 or bracketed IPv6
/// address, an optional port, no user information), and a path that is a
/// directory of the repository: no query or fragment (they could not be
/// combined with the file paths below it), no `.`, `..` or empty segments.
/// Stored as the client writes it (scheme and host in lower case, the default
/// port omitted) without a trailing slash, except the root path `http://host/`.
fn web(url: &str) -> Result<String, Refused> {
    use crate::url::{Url, UrlError};
    if url.len() > MAX_URL {
        return Err(Refused::Invalid("a repository URL must be at most 4,095 bytes"));
    }
    if url.contains('?') || url.contains('#') {
        return Err(Refused::Invalid(
            "a repository URL must not have a query (?) or fragment (#): it names a directory",
        ));
    }
    let parsed = Url::parse(url).map_err(|e| {
        Refused::Invalid(match e {
            UrlError::Userinfo => "user information (user@host) is not supported in repository URLs",
            UrlError::BadHost => "a repository URL needs a valid host: a DNS name, a dotted IPv4 address or a bracketed IPv6 address",
            UrlError::BadPort => "a repository URL has an invalid port (1 to 65535)",
            UrlError::BadCharacter => "a repository URL has a character or %-escape that is not allowed in a URL path",
            other => other.text(),
        })
    })?;
    let path = parsed.target();
    let inner = path.strip_prefix('/').unwrap_or(&path);
    let inner = inner.strip_suffix('/').unwrap_or(inner);
    if !inner.is_empty() && inner.split('/').any(|c| c.is_empty()) {
        return Err(Refused::Invalid("a repository URL path must not contain empty segments (//)"));
    }
    // The raw text is checked too: the client removes dot segments when parsing.
    let scheme = if is_https(url) { 8 } else { 7 };
    let raw = url.get(scheme..).unwrap_or("");
    let raw_path = raw.find('/').map_or("", |at| &raw[at..]);
    if raw_path.split('/').any(|c| c == "." || c == "..") {
        return Err(Refused::Invalid("a repository URL path must not contain . or .. segments"));
    }
    let mut text = parsed.to_text();
    if text.ends_with('/') && path != "/" {
        text.pop();
    }
    if text.len() > MAX_URL {
        return Err(Refused::Invalid("a repository URL must be at most 4,095 bytes"));
    }
    Ok(text)
}

/// A mirror of an HTTP or HTTPS repository (D-118, D-120): a URL of the
/// repository URL's scheme (`https`) under the same rules; never a local
/// directory (the download library fetches only over the network), and never
/// the other scheme: an `https://` repository is reached only over TLS, and an
/// `http://` one has no CA certificates (the conservative answer to D-119 open
/// question 2, kept at `repo add`).
pub fn mirror(url: &str, https: bool) -> Result<String, Refused> {
    match (is_http(url), is_https(url), https) {
        (true, _, false) | (_, true, true) => web(url),
        (true, _, true) => Err(Refused::Invalid(
            "a mirror of an https:// repository must be an https:// URL (no plain-HTTP mirror of an HTTPS repository)",
        )),
        (_, true, false) => Err(Refused::Invalid(
            "a mirror of an http:// repository must be an http:// URL (it has no CA file, so it cannot use https://)",
        )),
        _ if https => Err(Refused::Invalid("a mirror must be an https:// URL")),
        _ => Err(Refused::Invalid("a mirror must be an http:// URL")),
    }
}

/// The mirrors of a repository: only for an `http://` or `https://` URL, at
/// most `MAX_MIRRORS`, each valid and of the URL's scheme, none equal to the URL
/// or to another mirror (as stored). Returns them in the stored form, in the
/// given order.
pub fn mirrors(url: &str, given: &[String]) -> Result<Vec<String>, Refused> {
    if given.is_empty() {
        return Ok(Vec::new());
    }
    if !is_remote(url) {
        return Err(Refused::Invalid("mirrors need an http:// or https:// repository URL"));
    }
    if given.len() > MAX_MIRRORS {
        return Err(Refused::Invalid("at most 8 mirrors per repository"));
    }
    let mut out: Vec<String> = Vec::with_capacity(given.len());
    for m in given {
        let m = mirror(m, is_https(url))?;
        if m == url || out.contains(&m) {
            return Err(Refused::Invalid(
                "a mirror is given twice, or equals the repository URL",
            ));
        }
        out.push(m);
    }
    Ok(out)
}

/// Parse 64 lowercase hex digits (the root metadata file's SHA-256).
pub fn digest(text: &str) -> Option<[u8; 32]> {
    if text.bytes().any(|b| b.is_ascii_uppercase()) {
        return None;
    }
    repo_metadata::unhex::<32>(text)
}

fn role_name(role: Role) -> &'static str {
    role.name()
}

fn role_of(text: &str) -> Option<Role> {
    [Role::Root, Role::Timestamp, Role::Snapshot, Role::Targets]
        .into_iter()
        .find(|r| r.name() == text)
}

fn fetch_code(e: FetchError) -> String {
    match e {
        FetchError::NotFound => "not-found".to_string(),
        FetchError::TooLarge => "too-large".to_string(),
        FetchError::Refused => "refused".to_string(),
        FetchError::Io(n) => format!("io-{}", n),
        FetchError::Mismatch => "mismatch".to_string(),
        FetchError::Network(n) => match n {
            Net::Resolve => "net-resolve".to_string(),
            Net::Connect => "net-connect".to_string(),
            Net::Connection => "net-connection".to_string(),
            Net::Timeout => "net-timeout".to_string(),
            Net::Status(code) => format!("net-status-{}", code),
            Net::Protocol => "net-protocol".to_string(),
            Net::Redirect => "net-redirect".to_string(),
            Net::Https => "net-https".to_string(),
            Net::Tls(t) => format!("net-tls-{}", tls_code(t)),
        },
    }
}

/// The TLS failures in stored codes (`net-tls-NAME`), in one table so that
/// `fetch_code` and `fetch_of` cannot disagree.
const TLS_CODES: [(Tls, &str); 11] = [
    (Tls::UnknownCa, "unknown-ca"),
    (Tls::HostName, "host-name"),
    (Tls::Expired, "expired"),
    (Tls::NotYetValid, "not-yet-valid"),
    (Tls::CaExpired, "ca-expired"),
    (Tls::CaNotYetValid, "ca-not-yet-valid"),
    (Tls::Certificate, "certificate"),
    (Tls::Version, "version"),
    (Tls::Truncated, "truncated"),
    (Tls::Downgrade, "downgrade"),
    (Tls::Other, "other"),
];

fn tls_code(t: Tls) -> &'static str {
    TLS_CODES.iter().find(|(k, _)| *k == t).map_or("other", |(_, name)| name)
}

fn fetch_of(text: &str) -> Option<FetchError> {
    match text {
        "not-found" => Some(FetchError::NotFound),
        "too-large" => Some(FetchError::TooLarge),
        "refused" => Some(FetchError::Refused),
        "mismatch" => Some(FetchError::Mismatch),
        "net-resolve" => Some(FetchError::Network(Net::Resolve)),
        "net-connect" => Some(FetchError::Network(Net::Connect)),
        "net-connection" => Some(FetchError::Network(Net::Connection)),
        "net-timeout" => Some(FetchError::Network(Net::Timeout)),
        "net-protocol" => Some(FetchError::Network(Net::Protocol)),
        "net-redirect" => Some(FetchError::Network(Net::Redirect)),
        "net-https" => Some(FetchError::Network(Net::Https)),
        _ if text.starts_with("net-tls-") => {
            let name = &text["net-tls-".len()..];
            TLS_CODES.iter().find(|(_, n)| *n == name).map(|(t, _)| FetchError::Network(Net::Tls(*t)))
        }
        _ if text.starts_with("net-status-") => {
            let n = &text["net-status-".len()..];
            if n.len() != 3 || !n.bytes().all(|b| b.is_ascii_digit()) || n.starts_with('0') {
                return None;
            }
            n.parse::<u16>().ok().map(|code| FetchError::Network(Net::Status(code)))
        }
        _ => {
            let n = text.strip_prefix("io-")?;
            if n.is_empty() || n.len() > 4 || !n.bytes().all(|b| b.is_ascii_digit()) || n.starts_with('0') {
                return None;
            }
            n.parse::<i32>().ok().map(FetchError::Io)
        }
    }
}

/// The stable text of a repository metadata error, kept in `result`.
pub fn code(e: Error) -> String {
    let with = |what: &str, role: Role| format!("{}:{}", what, role_name(role));
    match e {
        Error::Malformed(r) => with("malformed", r),
        Error::TargetKind => "target-kind".to_string(),
        Error::Signature(r) => with("signature", r),
        Error::RootRotation => "root-rotation".to_string(),
        Error::Anchor => "anchor".to_string(),
        Error::RepositoryName => "repository-name".to_string(),
        Error::Repository(r) => with("repository", r),
        Error::Version(r) => with("version", r),
        Error::Rollback(r) => with("rollback", r),
        Error::Binding(r) => with("binding", r),
        Error::Expired(r) => with("expired", r),
        Error::Clock => "clock".to_string(),
        Error::Missing(r) => with("missing", r),
        Error::TooManyRoots => "too-many-roots".to_string(),
        Error::Transport(r, f) => format!("transport:{}:{}", role_name(r), fetch_code(f)),
        Error::State => "state".to_string(),
        Error::NoMetadata => "no-metadata".to_string(),
        Error::PackageLength => "package-length".to_string(),
        Error::PackageDigest => "package-digest".to_string(),
        Error::PackageKey => "package-key".to_string(),
        Error::PackageMismatch => "package-mismatch".to_string(),
        // Never the result of an update; kept only as a message.
        Error::Package(_) => "package".to_string(),
        Error::PackageTransport(f) => format!("package-transport:{}", fetch_code(f)),
        Error::Location => "location".to_string(),
    }
}

/// The error a `result` code names (the inverse of `code`, except that
/// `package` has lost its detail and is refused).
pub fn parse_code(text: &str) -> Option<Error> {
    let simple = match text {
        "target-kind" => Some(Error::TargetKind),
        "root-rotation" => Some(Error::RootRotation),
        "anchor" => Some(Error::Anchor),
        "repository-name" => Some(Error::RepositoryName),
        "clock" => Some(Error::Clock),
        "too-many-roots" => Some(Error::TooManyRoots),
        "state" => Some(Error::State),
        "no-metadata" => Some(Error::NoMetadata),
        "package-length" => Some(Error::PackageLength),
        "package-digest" => Some(Error::PackageDigest),
        "package-key" => Some(Error::PackageKey),
        "package-mismatch" => Some(Error::PackageMismatch),
        "location" => Some(Error::Location),
        _ => None,
    };
    if simple.is_some() {
        return simple;
    }
    let (what, rest) = text.split_once(':')?;
    match what {
        "transport" => {
            let (role, fetch) = rest.split_once(':')?;
            Some(Error::Transport(role_of(role)?, fetch_of(fetch)?))
        }
        "package-transport" => Some(Error::PackageTransport(fetch_of(rest)?)),
        _ => {
            let role = role_of(rest)?;
            Some(match what {
                "malformed" => Error::Malformed(role),
                "signature" => Error::Signature(role),
                "repository" => Error::Repository(role),
                "version" => Error::Version(role),
                "rollback" => Error::Rollback(role),
                "binding" => Error::Binding(role),
                "expired" => Error::Expired(role),
                "missing" => Error::Missing(role),
                _ => return None,
            })
        }
    }
}

fn fetch_text(e: FetchError) -> String {
    match e {
        FetchError::NotFound => "the file does not exist".to_string(),
        FetchError::TooLarge => "the file exceeds its size bound".to_string(),
        FetchError::Refused => {
            "the path is refused (a symbolic link, or not a regular file or directory)".to_string()
        }
        FetchError::Io(n) => format!("I/O error {}", n),
        FetchError::Mismatch => {
            "no server gave the file with the length and SHA-256 its signed listing names".to_string()
        }
        FetchError::Network(n) => match n {
            Net::Resolve => "the server's host name did not resolve".to_string(),
            Net::Connect => "the server could not be reached".to_string(),
            Net::Connection => "the connection failed during the transfer".to_string(),
            Net::Timeout => "the server did not answer in time".to_string(),
            Net::Status(code) => format!("the server answered HTTP status {}", code),
            Net::Protocol => "the server's response is malformed or unsupported".to_string(),
            Net::Redirect => {
                "a redirect could not be followed (no target, a loop, or more than 5)".to_string()
            }
            Net::Https => {
                "the server redirected to https://, which an http:// repository cannot follow (it has no CA file)".to_string()
            }
            Net::Tls(t) => tls_text(t).to_string(),
        },
    }
}

/// A TLS failure in words a user can act on (D-120).
fn tls_text(t: Tls) -> &'static str {
    match t {
        Tls::UnknownCa => "the server's certificate is not issued by a CA of the repository's CA file (unknown CA)",
        Tls::HostName => "the server's certificate does not match the host name",
        Tls::Expired => "the server's certificate has expired (or a certificate it chains to)",
        Tls::NotYetValid => "the server's certificate is not yet valid (check the system clock)",
        Tls::CaExpired => {
            "a CA certificate of the repository's CA file has expired (remove the repository and add it again with a current --ca FILE)"
        }
        Tls::CaNotYetValid => {
            "a CA certificate of the repository's CA file is not yet valid (check the system clock)"
        }
        Tls::Certificate => "the server's certificate was refused (an algorithm, key or extension that is not accepted)",
        Tls::Version => "the server does not support TLS 1.3 (only TLS 1.3 is accepted)",
        Tls::Truncated => "the TLS connection ended before the response was complete (possible truncation)",
        Tls::Downgrade => "the server redirected from https:// to http://, which is refused as a downgrade",
        Tls::Other => "the TLS connection failed",
    }
}

/// A human-readable description of a repository metadata error.
pub fn describe(e: Error) -> String {
    let r = |role: Role| role_name(role);
    match e {
        Error::Malformed(role) => format!("malformed {} metadata", r(role)),
        Error::TargetKind => {
            "the name is listed only in entries of a kind this version does not read (such as build recipes)".to_string()
        }
        Error::Signature(role) => format!("{} metadata lacks its threshold of valid signatures", r(role)),
        Error::RootRotation => {
            "a new root metadata version lacks the threshold of the root trusted before it".to_string()
        }
        Error::Anchor => {
            "no root metadata file has the given SHA-256 (check --root-sha256 and the repository)".to_string()
        }
        Error::RepositoryName => {
            "the trusted root metadata names another repository than the one added".to_string()
        }
        Error::Repository(role) => format!("{} metadata names another repository", r(role)),
        Error::Version(role) => format!("{} metadata has an unexpected version", r(role)),
        Error::Rollback(role) => format!(
            "{} metadata is older than the trusted version (rollback refused)",
            r(role)
        ),
        Error::Binding(role) => format!(
            "{} metadata does not match the length and SHA-256 its signed listing gives",
            r(role)
        ),
        Error::Expired(role) => format!("{} metadata has expired", r(role)),
        Error::Clock => {
            "the system clock is earlier than trusted metadata allows (wrong clock)".to_string()
        }
        Error::Missing(role) => format!("{} metadata is missing from the repository", r(role)),
        Error::TooManyRoots => "too many root metadata versions in one update".to_string(),
        Error::Transport(role, f) => format!("reading {} metadata failed: {}", r(role), fetch_text(f)),
        Error::State => {
            "its saved trusted metadata state cannot be used (spam repo list names the file; remove the repository and add it again, which forgets its rollback protection)".to_string()
        }
        Error::NoMetadata => {
            "no complete verified metadata (run spam repo update)".to_string()
        }
        Error::PackageLength => "the archive's length differs from the signed metadata".to_string(),
        Error::PackageDigest => "the archive's SHA-256 differs from the signed metadata".to_string(),
        Error::PackageKey => {
            "the archive is not signed by a publisher key the signed metadata names".to_string()
        }
        Error::PackageMismatch => {
            "the archive's own metadata differs from the signed metadata".to_string()
        }
        Error::Package(p) => format!("the archive is invalid: {}", p.text()),
        Error::PackageTransport(f) => format!("reading the archive failed: {}", fetch_text(f)),
        Error::Location => {
            "the archive location is an absolute URL, which this transport cannot read".to_string()
        }
    }
}

fn exact<'a>(value: &'a Json, fields: &[&str]) -> Option<&'a BTreeMap<String, Json>> {
    let members = value.as_object()?;
    (members.len() == fields.len() && fields.iter().all(|f| members.contains_key(*f))).then_some(members)
}

fn string<'a>(members: &'a BTreeMap<String, Json>, key: &str) -> Option<&'a str> {
    members.get(key).and_then(Json::as_str)
}

const FIELDS: [&str; 7] = ["name", "url", "root_sha256", "state", "state_sha256", "checked", "result"];
/// Format 2 (D-118): format 1's fields, `mirrors` and `ca` (D-120).
const FIELDS_REMOTE: [&str; 9] =
    ["name", "url", "mirrors", "ca", "root_sha256", "state", "state_sha256", "checked", "result"];

/// A format-2 entry's `ca`: `null`, or exactly `{"file":F,"sha256":D}` with a
/// valid file name and digest. The outer None means the value is invalid.
fn ca_of(value: Option<&Json>) -> Option<Option<Ca>> {
    match value? {
        Json::Null => Some(None),
        other => {
            let m = exact(other, &["file", "sha256"])?;
            let file = string(m, "file").filter(|f| valid_ca(f))?;
            let sha256 = string(m, "sha256").and_then(digest)?;
            Some(Some(Ca { file: file.to_string(), sha256 }))
        }
    }
}

impl List {
    /// Parse a list file. Every rule of `encode` is checked: format, exact
    /// fields, names, URLs, digests, state names, results, uniqueness, bounds.
    pub fn parse(bytes: &[u8]) -> Result<List, &'static str> {
        const BAD: &str = "the repository list is damaged (run spam check)";
        if bytes.len() > MAX_LIST {
            return Err("the repository list exceeds 64 KiB");
        }
        let value = json::parse(bytes).map_err(|_| BAD)?;
        let top = exact(&value, &["format", "repositories"]).ok_or(BAD)?;
        let format = top.get("format").and_then(Json::as_u64);
        if format != Some(FORMAT) && format != Some(FORMAT_REMOTE) {
            return Err("unsupported repository list format");
        }
        let remote = format == Some(FORMAT_REMOTE);
        let items = top.get("repositories").and_then(Json::as_array).ok_or(BAD)?;
        if items.len() > MAX_REPOSITORIES {
            return Err("the repository list has more than 16 repositories");
        }
        let mut entries: Vec<Entry> = Vec::with_capacity(items.len());
        for item in items {
            let m = if remote { exact(item, &FIELDS_REMOTE) } else { exact(item, &FIELDS) }.ok_or(BAD)?;
            let ca = if remote { ca_of(m.get("ca")).ok_or(BAD)? } else { None };
            let given: Vec<String> = if remote {
                m.get("mirrors")
                    .and_then(Json::as_array)
                    .ok_or(BAD)?
                    .iter()
                    .map(|v| v.as_str().map(str::to_string).ok_or(BAD))
                    .collect::<Result<_, _>>()?
            } else {
                Vec::new()
            };
            let name = string(m, "name").ok_or(BAD)?;
            let url = string(m, "url").ok_or(BAD)?;
            let state = string(m, "state").ok_or(BAD)?;
            let result = string(m, "result").ok_or(BAD)?;
            let root_sha256 = string(m, "root_sha256").and_then(digest).ok_or(BAD)?;
            let state_sha256 = string(m, "state_sha256").and_then(digest).ok_or(BAD)?;
            let checked = m.get("checked").and_then(Json::as_u64).ok_or(BAD)?;
            if !repo_metadata::valid_name(name)
                || location(url).ok().as_deref() != Some(url)
                || (!remote && is_remote(url))
                || mirrors(url, &given).ok().as_ref() != Some(&given)
                || is_https(url) != ca.is_some()
                || !valid_state(state)
                || (result != OK && parse_code(result).is_none())
                || entries.iter().any(|e| {
                    e.name == name
                        || e.state == state
                        || (e.ca.is_some() && e.ca.as_ref().map(|c| &c.file) == ca.as_ref().map(|c| &c.file))
                })
            {
                return Err(BAD);
            }
            entries.push(Entry {
                name: name.to_string(),
                url: url.to_string(),
                mirrors: given,
                ca,
                root_sha256,
                state: state.to_string(),
                state_sha256,
                checked,
                result: result.to_string(),
            });
        }
        Ok(List { entries })
    }

    /// The deterministic file text. Refuses a list `parse` would refuse.
    /// Format 1 while every repository is a local directory, else format 2.
    pub fn encode(&self) -> Result<Vec<u8>, &'static str> {
        let remote = self.entries.iter().any(|e| is_remote(&e.url) || !e.mirrors.is_empty());
        let items = self
            .entries
            .iter()
            .map(|e| {
                let mut fields = alloc::vec![
                    ("name", Json::String(e.name.clone())),
                    ("url", Json::String(e.url.clone())),
                    ("root_sha256", Json::String(repo_metadata::hex(&e.root_sha256))),
                    ("state", Json::String(e.state.clone())),
                    ("state_sha256", Json::String(repo_metadata::hex(&e.state_sha256))),
                    ("checked", Json::from_u64(e.checked)),
                    ("result", Json::String(e.result.clone())),
                ];
                if remote {
                    fields.push((
                        "mirrors",
                        Json::Array(e.mirrors.iter().map(|m| Json::String(m.clone())).collect()),
                    ));
                    fields.push((
                        "ca",
                        e.ca.as_ref().map_or(Json::Null, |ca| {
                            Json::Object(
                                [
                                    ("file".to_string(), Json::String(ca.file.clone())),
                                    ("sha256".to_string(), Json::String(repo_metadata::hex(&ca.sha256))),
                                ]
                                .into_iter()
                                .collect(),
                            )
                        }),
                    ));
                }
                Json::Object(fields.into_iter().map(|(k, v)| (k.to_string(), v)).collect())
            })
            .collect();
        let value = Json::Object(
            [
                ("format".to_string(), Json::from_u64(if remote { FORMAT_REMOTE } else { FORMAT })),
                ("repositories".to_string(), Json::Array(items)),
            ]
            .into_iter()
            .collect(),
        );
        let mut bytes = json::to_string(&value).into_bytes();
        bytes.push(b'\n');
        match List::parse(&bytes) {
            Ok(back) if back == *self => Ok(bytes),
            Ok(_) => Err("the repository list would not read back"),
            Err(e) => Err(e),
        }
    }

    pub fn find(&self, name: &str) -> Option<usize> {
        self.entries.iter().position(|e| e.name == name)
    }
}
