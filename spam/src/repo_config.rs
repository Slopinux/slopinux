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
use crate::{
    json::{self, Json},
    repo_metadata::{self, Error, Role},
    repository::FetchError,
    scope,
};
use alloc::{
    collections::BTreeMap,
    format,
    string::{String, ToString},
    vec::Vec,
};

/// The list format written: 2 adds `retained` (owners' answer of 2026-12-07:
/// `repo remove` keeps the trusted state for a later `repo add`).
pub const FORMAT: u64 = 2;
/// The format before `retained`; still read (as having no retained states).
pub const FORMAT_1: u64 = 1;
/// Retained states of removed repositories per scope; the oldest is dropped
/// (its rollback protection forgotten) when a removal would exceed it.
pub const MAX_RETAINED: usize = 16;
/// Repositories per scope. Each one's trusted state is read by every install,
/// search and info, so the number is kept small.
pub const MAX_REPOSITORIES: usize = 16;
/// The largest list file read.
pub const MAX_LIST: usize = 64 * 1024;
/// The longest repository URL (a local directory path; PATH_MAX - 1).
pub const MAX_URL: usize = 4095;
/// `result` of an update that completed.
pub const OK: &str = "ok";

/// One configured repository.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Entry {
    /// The expected repository name (D-091 decision 3); also its identity here.
    pub name: String,
    /// The normalised absolute local directory (owner decision 10 of D-114).
    pub url: String,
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

/// The trusted state of a removed repository, kept so that `repo add` of the
/// same name with the same root fingerprint resumes from it (its rollback
/// protection is not forgotten).
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Retained {
    pub name: String,
    /// The `root_sha256` of the removed entry: `repo add` must give the same.
    pub root_sha256: [u8; 32],
    pub state: String,
    pub state_sha256: [u8; 32],
}

#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct List {
    pub entries: Vec<Entry>,
    /// Oldest removal first.
    pub retained: Vec<Retained>,
}

/// A state file name: `s-` and 32 lowercase hex digits.
pub fn valid_state(name: &str) -> bool {
    name.len() == 34
        && name.starts_with("s-")
        && name[2..].bytes().all(|b| b.is_ascii_digit() || (b'a'..=b'f').contains(&b))
}

/// Why a repository URL is refused. `Unavailable` names a scheme that a later
/// work item adds (HTTP: #10, HTTPS: #13); it is refused now, never treated as
/// a path (owner decision 10 of D-114).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Refused {
    Unavailable(&'static str),
    Invalid(&'static str),
}

/// Validate a repository URL and return the form stored: a local directory
/// given as an absolute path, normalised (single slashes, no trailing one).
pub fn location(url: &str) -> Result<String, Refused> {
    if url.starts_with("http://") {
        return Err(Refused::Unavailable(
            "http:// repositories are not available yet (HTTP arrives with Stage 8 work item 10); give the repository as an absolute local directory path",
        ));
    }
    if url.starts_with("https://") {
        return Err(Refused::Unavailable(
            "https:// repositories are not available yet (HTTPS arrives with TLS, Stage 8 work items 10 and 13); give the repository as an absolute local directory path",
        ));
    }
    if url.contains("://") {
        return Err(Refused::Invalid(
            "unsupported repository URL scheme; give the repository as an absolute local directory path",
        ));
    }
    if !url.starts_with('/') {
        return Err(Refused::Invalid(
            "a repository URL must be an absolute local directory path",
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
    }
}

fn fetch_of(text: &str) -> Option<FetchError> {
    match text {
        "not-found" => Some(FetchError::NotFound),
        "too-large" => Some(FetchError::TooLarge),
        "refused" => Some(FetchError::Refused),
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
            "the archive location is a URL; HTTP downloads arrive with Stage 8 work item 10".to_string()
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
const RETAINED_FIELDS: [&str; 4] = ["name", "root_sha256", "state", "state_sha256"];

impl List {
    /// Parse a list file. Every rule of `encode` is checked: format, exact
    /// fields, names, URLs, digests, state names, results, uniqueness, bounds.
    pub fn parse(bytes: &[u8]) -> Result<List, &'static str> {
        const BAD: &str = "the repository list is damaged (run spam check)";
        if bytes.len() > MAX_LIST {
            return Err("the repository list exceeds 64 KiB");
        }
        let value = json::parse(bytes).map_err(|_| BAD)?;
        let format = value
            .as_object()
            .and_then(|m| m.get("format"))
            .and_then(Json::as_u64);
        let top = match format {
            Some(FORMAT) => exact(&value, &["format", "repositories", "retained"]).ok_or(BAD)?,
            Some(FORMAT_1) => exact(&value, &["format", "repositories"]).ok_or(BAD)?,
            Some(_) => return Err("unsupported repository list format"),
            None => return Err(BAD),
        };
        let items = top.get("repositories").and_then(Json::as_array).ok_or(BAD)?;
        if items.len() > MAX_REPOSITORIES {
            return Err("the repository list has more than 16 repositories");
        }
        let mut entries: Vec<Entry> = Vec::with_capacity(items.len());
        for item in items {
            let m = exact(item, &FIELDS).ok_or(BAD)?;
            let name = string(m, "name").ok_or(BAD)?;
            let url = string(m, "url").ok_or(BAD)?;
            let state = string(m, "state").ok_or(BAD)?;
            let result = string(m, "result").ok_or(BAD)?;
            let root_sha256 = string(m, "root_sha256").and_then(digest).ok_or(BAD)?;
            let state_sha256 = string(m, "state_sha256").and_then(digest).ok_or(BAD)?;
            let checked = m.get("checked").and_then(Json::as_u64).ok_or(BAD)?;
            if !repo_metadata::valid_name(name)
                || location(url).ok().as_deref() != Some(url)
                || !valid_state(state)
                || (result != OK && parse_code(result).is_none())
                || entries.iter().any(|e| e.name == name || e.state == state)
            {
                return Err(BAD);
            }
            entries.push(Entry {
                name: name.to_string(),
                url: url.to_string(),
                root_sha256,
                state: state.to_string(),
                state_sha256,
                checked,
                result: result.to_string(),
            });
        }
        let kept = match top.get("retained") {
            None => &[][..],
            Some(v) => v.as_array().ok_or(BAD)?,
        };
        if kept.len() > MAX_RETAINED {
            return Err("the repository list has more than 16 retained states");
        }
        let mut retained: Vec<Retained> = Vec::with_capacity(kept.len());
        for item in kept {
            let m = exact(item, &RETAINED_FIELDS).ok_or(BAD)?;
            let name = string(m, "name").ok_or(BAD)?;
            let state = string(m, "state").ok_or(BAD)?;
            let root_sha256 = string(m, "root_sha256").and_then(digest).ok_or(BAD)?;
            let state_sha256 = string(m, "state_sha256").and_then(digest).ok_or(BAD)?;
            if !repo_metadata::valid_name(name)
                || !valid_state(state)
                || entries.iter().any(|e| e.state == state || (e.name == name && e.root_sha256 == root_sha256))
                || retained.iter().any(|r| r.state == state || (r.name == name && r.root_sha256 == root_sha256))
            {
                return Err(BAD);
            }
            retained.push(Retained {
                name: name.to_string(),
                root_sha256,
                state: state.to_string(),
                state_sha256,
            });
        }
        Ok(List { entries, retained })
    }

    /// The deterministic file text. Refuses a list `parse` would refuse.
    pub fn encode(&self) -> Result<Vec<u8>, &'static str> {
        let items = self
            .entries
            .iter()
            .map(|e| {
                Json::Object(
                    [
                        ("name", Json::String(e.name.clone())),
                        ("url", Json::String(e.url.clone())),
                        ("root_sha256", Json::String(repo_metadata::hex(&e.root_sha256))),
                        ("state", Json::String(e.state.clone())),
                        ("state_sha256", Json::String(repo_metadata::hex(&e.state_sha256))),
                        ("checked", Json::from_u64(e.checked)),
                        ("result", Json::String(e.result.clone())),
                    ]
                    .into_iter()
                    .map(|(k, v)| (k.to_string(), v))
                    .collect(),
                )
            })
            .collect();
        let kept = self
            .retained
            .iter()
            .map(|r| {
                Json::Object(
                    [
                        ("name", Json::String(r.name.clone())),
                        ("root_sha256", Json::String(repo_metadata::hex(&r.root_sha256))),
                        ("state", Json::String(r.state.clone())),
                        ("state_sha256", Json::String(repo_metadata::hex(&r.state_sha256))),
                    ]
                    .into_iter()
                    .map(|(k, v)| (k.to_string(), v))
                    .collect(),
                )
            })
            .collect();
        let value = Json::Object(
            [
                ("format".to_string(), Json::from_u64(FORMAT)),
                ("repositories".to_string(), Json::Array(items)),
                ("retained".to_string(), Json::Array(kept)),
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

    /// The retained state of a removed repository with this name and root.
    pub fn retained_for(&self, name: &str, root_sha256: &[u8; 32]) -> Option<usize> {
        self.retained
            .iter()
            .position(|r| r.name == name && r.root_sha256 == *root_sha256)
    }

    /// Every state file name the list refers to (configured and retained).
    pub fn states(&self) -> impl Iterator<Item = &str> {
        self.entries
            .iter()
            .map(|e| e.state.as_str())
            .chain(self.retained.iter().map(|r| r.state.as_str()))
    }
}
