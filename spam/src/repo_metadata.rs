//! Signed repository metadata documents (Stage 8 #9, D-091; format in docs/spam/README.md,
//! "Repository metadata"). The four roles follow The Update Framework's model: root
//! (identity and keys), timestamp (freshness), snapshot (consistent repository
//! version) and targets (packages). This module parses and writes the documents;
//! `repo_sign` handles their signature envelopes and `repo_trust` the client workflow.
//!
//! Input is hostile: every document is size-bounded before parsing, every object must
//! have exactly the documented fields, every count is bounded, and every failure is a
//! defined `Error`. Nothing here panics on any input.
use crate::{
    json::{self, Json},
    package,
    repository::FetchError,
    version::Version,
};
use alloc::{
    collections::{BTreeMap, BTreeSet},
    string::{String, ToString},
    vec::Vec,
};

/// Format version written in every document's `spec` field.
pub const SPEC: u64 = 1;
/// Upper bounds on whole metadata files (envelope included), in bytes.
pub const MAX_ROOT: usize = 64 * 1024;
pub const MAX_TIMESTAMP: usize = 16 * 1024;
pub const MAX_SNAPSHOT: usize = 16 * 1024;
pub const MAX_TARGETS: usize = 8 * 1024 * 1024;
/// Keys a role may list, signatures an envelope may carry, publisher keys per package.
pub const MAX_ROLE_KEYS: usize = 32;
pub const MAX_SIGNATURES: usize = 64;
pub const MAX_PUBLISHER_KEYS: usize = 8;
/// Package entries in a targets document, strings per dependency array, and dependency,
/// provides and conflicts strings across one whole targets document.
pub const MAX_PACKAGES: usize = 16384;
pub const MAX_ARRAY: usize = 4096;
pub const MAX_STRINGS: usize = 131_072;
pub const MAX_URL: usize = 2048;
/// The `kind` of a binary package entry.
pub const KIND_PACKAGE: &str = "package";
/// The architecture identifier of a package that runs on every architecture (the
/// `.slpkg` rule that `install` applies).
pub const ANY_ARCHITECTURE: &str = "any";
/// Signed build recipe references (D-139). Unversioned placeholders remain opaque.
pub const KIND_RECIPE: &str = "recipe";

/// An Ed25519 public key.
pub type Key = [u8; 32];

#[derive(Clone, Copy, Debug, PartialEq, Eq, PartialOrd, Ord)]
pub enum Role {
    Root,
    Timestamp,
    Snapshot,
    Targets,
}

impl Role {
    pub fn name(self) -> &'static str {
        match self {
            Role::Root => "root",
            Role::Timestamp => "timestamp",
            Role::Snapshot => "snapshot",
            Role::Targets => "targets",
        }
    }

    /// The largest file of this role a reader accepts.
    pub fn max_size(self) -> usize {
        match self {
            Role::Root => MAX_ROOT,
            Role::Timestamp => MAX_TIMESTAMP,
            Role::Snapshot => MAX_SNAPSHOT,
            Role::Targets => MAX_TARGETS,
        }
    }
}

/// Every defined result of reading, verifying or using repository metadata.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Error {
    /// The file or its document is not valid for this role: syntax, fields, bounds.
    Malformed(Role),
    /// The requested name is listed only in entries of a kind this version does
    /// not read (`recipe`, reserved for Stage 8 #11, or unknown); they are skipped.
    TargetKind,
    /// Fewer distinct listed keys made valid signatures than the role's threshold.
    Signature(Role),
    /// A new root lacks the threshold of the root trusted before it.
    RootRotation,
    /// Bootstrap found no root version whose file has the supplied SHA-256.
    Anchor,
    /// The trust anchor names another repository than the one the caller expects.
    RepositoryName,
    /// The document names another repository than the trusted root.
    Repository(Role),
    /// The version is not the one required (root N+1, the listed snapshot/targets).
    Version(Role),
    /// The version is older than one already trusted (rollback attack).
    Rollback(Role),
    /// Length or SHA-256 differs from the signed listing of this file.
    Binding(Role),
    /// The current time is at or after the document's expiry.
    Expired(Role),
    /// The current time is earlier than trusted metadata allows (wrong clock).
    Clock,
    /// A required file does not exist in the repository.
    Missing(Role),
    /// More root versions than one update or bootstrap may walk.
    TooManyRoots,
    /// Reading the file of this role failed.
    Transport(Role, FetchError),
    /// The serialised trusted state is malformed or inconsistent.
    State,
    /// The trusted state has no complete verified metadata yet (run an update).
    NoMetadata,
    /// The archive's length differs from the signed targets entry.
    PackageLength,
    /// The archive's SHA-256 differs from the signed targets entry.
    PackageDigest,
    /// No publisher key named by the targets entry made the archive's signature.
    PackageKey,
    /// The package's own signed metadata differs from its targets entry.
    PackageMismatch,
    /// The archive itself is invalid (it verified with a named key but is malformed).
    Package(package::Error),
    /// Reading the archive failed.
    PackageTransport(FetchError),
    /// The archive's location is an absolute URL, which this transport cannot read.
    Location,
}

/// Fields every document has.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Header {
    pub repository: String,
    pub version: u64,
    /// Seconds since the Unix epoch (UTC) when the document was signed.
    pub issued: u64,
    /// Seconds since the Unix epoch (UTC); the document is valid while `now < expires`.
    pub expires: u64,
}

/// The keys of one role and how many of them must sign.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct RoleKeys {
    pub keys: Vec<Key>,
    pub threshold: u64,
}

impl RoleKeys {
    pub fn key_set(&self) -> BTreeSet<Key> {
        self.keys.iter().copied().collect()
    }
}

#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Root {
    pub header: Header,
    pub root: RoleKeys,
    pub timestamp: RoleKeys,
    pub snapshot: RoleKeys,
    pub targets: RoleKeys,
}

impl Root {
    pub fn keys(&self, role: Role) -> &RoleKeys {
        match role {
            Role::Root => &self.root,
            Role::Timestamp => &self.timestamp,
            Role::Snapshot => &self.snapshot,
            Role::Targets => &self.targets,
        }
    }
}

/// A signed reference to another metadata file: its version, exact length and digest.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct MetaRef {
    pub version: u64,
    pub length: u64,
    pub sha256: [u8; 32],
}

impl MetaRef {
    /// The reference that describes `bytes` as version `version`.
    pub fn describe(version: u64, bytes: &[u8]) -> MetaRef {
        MetaRef {
            version,
            length: bytes.len() as u64,
            sha256: package::sha256(bytes),
        }
    }

    pub fn matches(&self, bytes: &[u8]) -> bool {
        bytes.len() as u64 == self.length && package::sha256(bytes) == self.sha256
    }
}

#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Timestamp {
    pub header: Header,
    pub snapshot: MetaRef,
}

#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Snapshot {
    pub header: Header,
    pub targets: MetaRef,
}

/// One downloadable binary package archive: a targets entry of kind `package`.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Target {
    pub name: String,
    pub version: String,
    /// The package's own `description` (repeated so `spam search` can match it
    /// without fetching archives; Stage 8 #9 part 2, D-114).
    pub description: String,
    pub architecture: Vec<String>,
    /// A relative path inside the repository, or an absolute `http://`/`https://` URL.
    pub url: String,
    pub length: u64,
    pub sha256: [u8; 32],
    /// Publisher keys allowed to sign this archive (decision 2 of D-091).
    pub keys: Vec<Key>,
    pub runtime: Vec<String>,
    pub build: Vec<String>,
    pub optional: Vec<String>,
    pub provides: Vec<String>,
    pub conflicts: Vec<String>,
}

/// Where a target's archive is.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Location<'a> {
    Path(&'a str),
    Url(&'a str),
}

impl Target {
    /// Whether the entry can be installed on `architecture`: it lists it, or `any`.
    pub fn usable_on(&self, architecture: &str) -> bool {
        self.architecture.iter().any(|a| a == architecture || a == ANY_ARCHITECTURE)
    }

    pub fn location(&self) -> Location<'_> {
        if self.url.starts_with("http://") || self.url.starts_with("https://") {
            Location::Url(&self.url)
        } else {
            Location::Path(&self.url)
        }
    }
}

/// A recipe archive reference signed by the targets role. The archive is
/// separate from the binary and has its own allowed publisher keys.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct RecipeTarget {
    pub name: String,
    pub version: String,
    pub architecture: String,
    pub length: u64,
    pub sha256: [u8; 32],
    pub keys: Vec<Key>,
}

impl RecipeTarget {
    pub fn path(&self) -> String {
        alloc::format!("recipes/{}.slrecipe", hex(&self.sha256))
    }

    pub fn to_json(&self) -> Json {
        object(alloc::vec![
            ("kind", Json::String(KIND_RECIPE.to_string())),
            ("recipe_format", Json::from_u64(1)),
            ("name", Json::String(self.name.clone())),
            ("version", Json::String(self.version.clone())),
            ("architecture", strings_json(core::slice::from_ref(&self.architecture))),
            ("url", Json::String(self.path())),
            ("length", Json::from_u64(self.length)),
            ("sha256", Json::String(hex(&self.sha256))),
            ("keys", keys_json(&self.keys)),
        ])
    }
}

/// A targets entry of a kind or format this version does not read.
/// Owner decision (D-091): it is skipped, so the file stays usable; it is kept only
/// so that requesting its name is a defined error and the document re-writes whole.
/// It is never installable and never shadows or changes a `package` entry.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Unread {
    pub kind: String,
    /// Its `name` member, when that is a string valid under the package-name rule.
    pub name: Option<String>,
    value: Json,
}

impl Unread {
    /// Whether the entry's JSON text contains `text` anywhere (`spam repo
    /// clean` keeps an archive an unread entry may name).
    pub fn mentions(&self, text: &str) -> bool {
        json::to_string(&self.value).contains(text)
    }
}

/// A package entry removed by `spam repo unpublish` (D-130): its name, version,
/// architectures and archive SHA-256, and the publisher's reason. The targets
/// document keeps every record, so the name and version are never published
/// again and clients can say why the package is gone. Records of one name and
/// version (equal precedence) come from one run; no package entry has a
/// removed name and version.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Removed {
    pub name: String,
    pub version: String,
    pub architecture: Vec<String>,
    pub sha256: [u8; 32],
    /// 1–4,096 bytes without control characters (the description rule); hostile
    /// text on a client, printed only through the terminal-safe output.
    pub reason: String,
}

impl Removed {
    /// The record of a removed entry.
    pub fn of(entry: &Target, reason: &str) -> Removed {
        Removed {
            name: entry.name.clone(),
            version: entry.version.clone(),
            architecture: entry.architecture.clone(),
            sha256: entry.sha256,
            reason: reason.to_string(),
        }
    }

    /// Whether the record is for `name` at a version of equal precedence to
    /// `version` (build metadata aside); an unparsable version compares as text.
    pub fn covers(&self, name: &str, version: &str) -> bool {
        if self.name != name {
            return false;
        }
        match (Version::parse(&self.version), Version::parse(version)) {
            (Ok(a), Ok(b)) => a.precedence(&b).is_eq(),
            _ => self.version == version,
        }
    }
}

#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Targets {
    pub header: Header,
    pub packages: Vec<Target>,
    pub recipes: Vec<RecipeTarget>,
    pub unread: Vec<Unread>,
    /// The removed entries (D-130), oldest first; the member `removed` is
    /// written only when there is one, and a document without it has none.
    pub removed: Vec<Removed>,
}

impl Targets {
    /// Every entry for `name`, newest version first (ties in document order).
    pub fn versions(&self, name: &str) -> Vec<&Target> {
        let mut found: Vec<(Version, &Target)> = self
            .packages
            .iter()
            .filter(|t| t.name == name)
            .filter_map(|t| Version::parse(&t.version).ok().map(|v| (v, t)))
            .collect();
        found.sort_by(|a, b| b.0.cmp(&a.0));
        found.into_iter().map(|(_, t)| t).collect()
    }

    pub fn has(&self, name: &str) -> bool {
        self.packages.iter().any(|t| t.name == name)
    }

    /// Preserve the binary client's first-repository rule for non-binary entries.
    pub fn lists_unread(&self, name: &str) -> bool {
        self.recipes.iter().any(|r| r.name == name) || self.unread.iter().any(|u| u.name.as_deref() == Some(name))
    }

    pub fn recipe_for(&self, name: &str, version: &str, arch: &str) -> Option<&RecipeTarget> {
        self.recipes.iter().find(|r| r.name == name && r.version == version
            && (r.architecture == arch || r.architecture == ANY_ARCHITECTURE))
    }

    /// Whether an entry for `name` is usable on `architecture`.
    pub fn lists(&self, name: &str, architecture: &str) -> bool {
        self.packages.iter().any(|t| t.name == name && t.usable_on(architecture))
    }

    /// The removal records of `name` (D-130), oldest first.
    pub fn removed_of(&self, name: &str) -> Vec<&Removed> {
        self.removed.iter().filter(|r| r.name == name).collect()
    }

    /// The removal record covering `name` at `version` (equal precedence), if any.
    pub fn removal(&self, name: &str, version: &str) -> Option<&Removed> {
        self.removed.iter().find(|r| r.covers(name, version))
    }

    /// Every entry for `name` usable on `architecture`, newest version first.
    pub fn versions_for(&self, name: &str, architecture: &str) -> Vec<&Target> {
        let mut found = self.versions(name);
        found.retain(|t| t.usable_on(architecture));
        found
    }
}

/// A role document: parsed from and written to its exact JSON text.
pub trait Document: Sized + Clone {
    const ROLE: Role;
    fn from_json(value: &Json) -> Result<Self, Error>;
    fn to_json(&self) -> Json;
    fn header(&self) -> &Header;

    /// Parses the document text (the signed bytes of an envelope).
    fn parse(text: &str) -> Result<Self, Error> {
        let value = json::parse(text.as_bytes()).map_err(|_| Error::Malformed(Self::ROLE))?;
        Self::from_json(&value)
    }

    /// The document's deterministic compact JSON text. Fails, rather than writing a
    /// document the reader would refuse, if the value breaks a rule or a bound.
    fn document(&self) -> Result<String, Error>
    where
        Self: PartialEq,
    {
        let text = json::to_string(&self.to_json());
        if text.len() >= Self::ROLE.max_size() {
            return Err(Error::Malformed(Self::ROLE));
        }
        match Self::parse(&text) {
            Ok(back) if back == *self => Ok(text),
            _ => Err(Error::Malformed(Self::ROLE)),
        }
    }
}

// ------------------------------------------------------------------ field helpers

const HEX: &[u8; 16] = b"0123456789abcdef";

pub fn hex(bytes: &[u8]) -> String {
    let mut out = String::with_capacity(bytes.len() * 2);
    for &b in bytes {
        out.push(char::from(HEX[usize::from(b >> 4)]));
        out.push(char::from(HEX[usize::from(b & 15)]));
    }
    out
}

/// Lowercase hexadecimal of exactly `N` bytes.
pub fn unhex<const N: usize>(text: &str) -> Option<[u8; N]> {
    let bytes = text.as_bytes();
    if bytes.len() != N * 2 {
        return None;
    }
    let digit = |b: u8| match b {
        b'0'..=b'9' => Some(b - b'0'),
        b'a'..=b'f' => Some(b - b'a' + 10),
        _ => None,
    };
    let mut out = [0u8; N];
    for (i, [high, low]) in bytes.as_chunks::<2>().0.iter().enumerate() {
        *out.get_mut(i)? = digit(*high)? << 4 | digit(*low)?;
    }
    Some(out)
}

/// The members of `value` if it is an object with exactly the fields `names`.
pub(crate) fn exact<'a>(
    value: &'a Json,
    names: &[&str],
    role: Role,
) -> Result<&'a BTreeMap<String, Json>, Error> {
    let members = value.as_object().ok_or(Error::Malformed(role))?;
    if members.len() != names.len() || names.iter().any(|n| !members.contains_key(*n)) {
        return Err(Error::Malformed(role));
    }
    Ok(members)
}

fn member<'a>(members: &'a BTreeMap<String, Json>, name: &str, role: Role) -> Result<&'a Json, Error> {
    members.get(name).ok_or(Error::Malformed(role))
}

pub(crate) fn integer(members: &BTreeMap<String, Json>, name: &str, role: Role) -> Result<u64, Error> {
    member(members, name, role)?
        .as_u64()
        .ok_or(Error::Malformed(role))
}

pub(crate) fn text<'a>(members: &'a BTreeMap<String, Json>, name: &str, role: Role) -> Result<&'a str, Error> {
    member(members, name, role)?
        .as_str()
        .ok_or(Error::Malformed(role))
}

fn array<'a>(members: &'a BTreeMap<String, Json>, name: &str, role: Role, max: usize) -> Result<&'a [Json], Error> {
    let items = member(members, name, role)?
        .as_array()
        .ok_or(Error::Malformed(role))?;
    if items.len() > max {
        return Err(Error::Malformed(role));
    }
    Ok(items)
}

fn digest(members: &BTreeMap<String, Json>, name: &str, role: Role) -> Result<[u8; 32], Error> {
    unhex::<32>(text(members, name, role)?).ok_or(Error::Malformed(role))
}

/// Package and repository names: 1–128 ASCII characters, alphanumeric first, then
/// alphanumerics and `._+-` (the `.slpkg` package-name rule).
pub fn valid_name(name: &str) -> bool {
    name.as_bytes()
        .first()
        .is_some_and(u8::is_ascii_alphanumeric)
        && name.len() <= 128
        && name
            .bytes()
            .all(|b| b.is_ascii_alphanumeric() || b"._+-".contains(&b))
}

/// Architecture identifiers: 1–64 ASCII alphanumerics, `_` or `-` (the `.slpkg` rule).
fn valid_architecture(arch: &str) -> bool {
    !arch.is_empty()
        && arch.len() <= 64
        && arch
            .bytes()
            .all(|b| b.is_ascii_alphanumeric() || b == b'_' || b == b'-')
}

/// A package description: the `.slpkg` rule (1–4,096 bytes, no control characters).
pub fn valid_description(text: &str) -> bool {
    !text.is_empty() && text.len() <= 4096 && !text.chars().any(char::is_control)
}

/// Dependency, provides and conflicts strings: the `.slpkg` dependency-string rule.
fn valid_relation(text: &str) -> bool {
    !text.is_empty() && text.len() <= 1024 && !text.chars().any(char::is_control)
}

/// An archive location: a relative repository path, or an absolute HTTP(S) URL of
/// printable ASCII with a host and a path and without spaces, quotes, `<>\^`{|}` or `#`.
pub fn valid_url(url: &str) -> bool {
    if url.is_empty() || url.len() > MAX_URL {
        return false;
    }
    let rest = match url.strip_prefix("https://").or_else(|| url.strip_prefix("http://")) {
        Some(rest) => rest,
        None => return package::valid_path(url),
    };
    let Some((host, path)) = rest.split_once('/') else {
        return false;
    };
    !host.is_empty()
        && !path.is_empty()
        && url
            .bytes()
            .all(|b| (0x21..0x7f).contains(&b) && !b"\"<>\\^`{|}#".contains(&b))
}

fn keys(items: &[Json], role: Role, max: usize) -> Result<Vec<Key>, Error> {
    if items.is_empty() || items.len() > max {
        return Err(Error::Malformed(role));
    }
    let mut out = Vec::with_capacity(items.len());
    for item in items {
        let key = item.as_str().and_then(unhex::<32>).ok_or(Error::Malformed(role))?;
        if out.contains(&key) {
            return Err(Error::Malformed(role));
        }
        out.push(key);
    }
    Ok(out)
}

fn keys_json(keys: &[Key]) -> Json {
    Json::Array(keys.iter().map(|k| Json::String(hex(k))).collect())
}

fn object(fields: Vec<(&str, Json)>) -> Json {
    Json::Object(fields.into_iter().map(|(k, v)| (k.to_string(), v)).collect())
}

const HEADER: [&str; 6] = ["type", "spec", "repository", "version", "issued", "expires"];

fn header(members: &BTreeMap<String, Json>, role: Role) -> Result<Header, Error> {
    let header = Header {
        repository: text(members, "repository", role)?.to_string(),
        version: integer(members, "version", role)?,
        issued: integer(members, "issued", role)?,
        expires: integer(members, "expires", role)?,
    };
    if text(members, "type", role)? != role.name()
        || integer(members, "spec", role)? != SPEC
        || !valid_name(&header.repository)
        || header.version == 0
        || header.issued >= header.expires
    {
        return Err(Error::Malformed(role));
    }
    Ok(header)
}

fn header_fields(header: &Header, role: Role) -> Vec<(&'static str, Json)> {
    alloc::vec![
        ("type", Json::String(role.name().to_string())),
        ("spec", Json::from_u64(SPEC)),
        ("repository", Json::String(header.repository.clone())),
        ("version", Json::from_u64(header.version)),
        ("issued", Json::from_u64(header.issued)),
        ("expires", Json::from_u64(header.expires)),
    ]
}

fn names_with<'a>(extra: &[&'a str]) -> Vec<&'a str> {
    let mut names: Vec<&str> = HEADER.to_vec();
    names.extend_from_slice(extra);
    names
}

fn role_keys(value: &Json) -> Result<RoleKeys, Error> {
    let members = exact(value, &["keys", "threshold"], Role::Root)?;
    let keys = keys(array(members, "keys", Role::Root, MAX_ROLE_KEYS)?, Role::Root, MAX_ROLE_KEYS)?;
    let threshold = integer(members, "threshold", Role::Root)?;
    if threshold == 0 || threshold > keys.len() as u64 {
        return Err(Error::Malformed(Role::Root));
    }
    Ok(RoleKeys { keys, threshold })
}

fn role_keys_json(keys: &RoleKeys) -> Json {
    object(alloc::vec![
        ("keys", keys_json(&keys.keys)),
        ("threshold", Json::from_u64(keys.threshold)),
    ])
}

pub(crate) fn meta_ref(value: &Json, role: Role, referenced: Role) -> Result<MetaRef, Error> {
    let members = exact(value, &["version", "length", "sha256"], role)?;
    let reference = MetaRef {
        version: integer(members, "version", role)?,
        length: integer(members, "length", role)?,
        sha256: digest(members, "sha256", role)?,
    };
    if reference.version == 0 || reference.length == 0 || reference.length > referenced.max_size() as u64 {
        return Err(Error::Malformed(role));
    }
    Ok(reference)
}

pub(crate) fn meta_ref_json(reference: &MetaRef) -> Json {
    object(alloc::vec![
        ("version", Json::from_u64(reference.version)),
        ("length", Json::from_u64(reference.length)),
        ("sha256", Json::String(hex(&reference.sha256))),
    ])
}

// ------------------------------------------------------------------ role documents

impl Document for Root {
    const ROLE: Role = Role::Root;

    fn from_json(value: &Json) -> Result<Self, Error> {
        let members = exact(value, &names_with(&["roles"]), Role::Root)?;
        let header = header(members, Role::Root)?;
        let roles = exact(
            member(members, "roles", Role::Root)?,
            &["root", "timestamp", "snapshot", "targets"],
            Role::Root,
        )?;
        Ok(Root {
            header,
            root: role_keys(member(roles, "root", Role::Root)?)?,
            timestamp: role_keys(member(roles, "timestamp", Role::Root)?)?,
            snapshot: role_keys(member(roles, "snapshot", Role::Root)?)?,
            targets: role_keys(member(roles, "targets", Role::Root)?)?,
        })
    }

    fn to_json(&self) -> Json {
        let mut fields = header_fields(&self.header, Role::Root);
        fields.push((
            "roles",
            object(alloc::vec![
                ("root", role_keys_json(&self.root)),
                ("timestamp", role_keys_json(&self.timestamp)),
                ("snapshot", role_keys_json(&self.snapshot)),
                ("targets", role_keys_json(&self.targets)),
            ]),
        ));
        object(fields)
    }

    fn header(&self) -> &Header {
        &self.header
    }
}

impl Document for Timestamp {
    const ROLE: Role = Role::Timestamp;

    fn from_json(value: &Json) -> Result<Self, Error> {
        let members = exact(value, &names_with(&["snapshot"]), Role::Timestamp)?;
        Ok(Timestamp {
            header: header(members, Role::Timestamp)?,
            snapshot: meta_ref(member(members, "snapshot", Role::Timestamp)?, Role::Timestamp, Role::Snapshot)?,
        })
    }

    fn to_json(&self) -> Json {
        let mut fields = header_fields(&self.header, Role::Timestamp);
        fields.push(("snapshot", meta_ref_json(&self.snapshot)));
        object(fields)
    }

    fn header(&self) -> &Header {
        &self.header
    }
}

impl Document for Snapshot {
    const ROLE: Role = Role::Snapshot;

    fn from_json(value: &Json) -> Result<Self, Error> {
        let members = exact(value, &names_with(&["targets"]), Role::Snapshot)?;
        Ok(Snapshot {
            header: header(members, Role::Snapshot)?,
            targets: meta_ref(member(members, "targets", Role::Snapshot)?, Role::Snapshot, Role::Targets)?,
        })
    }

    fn to_json(&self) -> Json {
        let mut fields = header_fields(&self.header, Role::Snapshot);
        fields.push(("targets", meta_ref_json(&self.targets)));
        object(fields)
    }

    fn header(&self) -> &Header {
        &self.header
    }
}

const TARGET_FIELDS: [&str; 14] = [
    "kind",
    "name",
    "version",
    "description",
    "architecture",
    "url",
    "length",
    "sha256",
    "keys",
    "runtime",
    "build",
    "optional",
    "provides",
    "conflicts",
];

fn strings(members: &BTreeMap<String, Json>, name: &str, check: fn(&str) -> bool, budget: &mut usize) -> Result<Vec<String>, Error> {
    let items = array(members, name, Role::Targets, MAX_ARRAY)?;
    *budget = budget.checked_sub(items.len()).ok_or(Error::Malformed(Role::Targets))?;
    let mut out = Vec::with_capacity(items.len());
    for item in items {
        let text = item.as_str().ok_or(Error::Malformed(Role::Targets))?;
        if !check(text) {
            return Err(Error::Malformed(Role::Targets));
        }
        out.push(text.to_string());
    }
    Ok(out)
}

fn strings_json(items: &[String]) -> Json {
    Json::Array(items.iter().map(|s| Json::String(s.clone())).collect())
}

/// The architecture rule of targets documents (D-091, docs/spam/README.md): for one package name
/// and version (versions compared as versions, so SemVer build metadata does not make
/// two versions different), the architecture sets of all `package` entries are
/// pairwise disjoint, where `any` overlaps every architecture, `any` included.
/// "Same version" means equal precedence (`Version::precedence`). Within
/// one entry the same holds: no architecture twice, and `any` only alone. Each entry
/// is `(name, version, architectures)`. Skipped entries (kinds this version does not
/// read) take no part. O(n log n) in the number of architectures listed.
pub fn disjoint_architectures<'a>(entries: impl IntoIterator<Item = (&'a str, &'a Version, &'a [String])>) -> bool {
    // One item per (entry, architecture), sorted: an overlap is then between
    // neighbours of one (name, version) group. One vector, no per-item allocation
    // (designed when sloplibc's allocator slowed with every live block, before
    // D-121).
    let mut items: Vec<(&str, Precedence, &str)> = Vec::new();
    for (name, version, architectures) in entries {
        if architectures.len() > 1 && architectures.iter().any(|a| a == ANY_ARCHITECTURE) {
            return false;
        }
        items.extend(architectures.iter().map(|a| (name, Precedence(version), a.as_str())));
    }
    items.sort_unstable();
    items.chunk_by(|a, b| a.0 == b.0 && a.1 == b.1).all(|group| {
        // `any` stands alone in its entry, so a second item is another entry.
        !(group.len() > 1 && group.iter().any(|g| g.2 == ANY_ARCHITECTURE)) && group.windows(2).all(|w| w[0].2 != w[1].2)
    })
}

/// A version ordered and compared by precedence only (`Version::precedence`), so two
/// spellings of one version (SemVer build metadata) are the same key.
#[derive(Clone, Copy)]
struct Precedence<'a>(&'a Version);

impl PartialEq for Precedence<'_> {
    fn eq(&self, other: &Self) -> bool {
        self.0.precedence(other.0).is_eq()
    }
}

impl Eq for Precedence<'_> {}

impl PartialOrd for Precedence<'_> {
    fn partial_cmp(&self, other: &Self) -> Option<core::cmp::Ordering> {
        Some(self.cmp(other))
    }
}

impl Ord for Precedence<'_> {
    fn cmp(&self, other: &Self) -> core::cmp::Ordering {
        self.0.precedence(other.0)
    }
}

/// One targets entry: a package, or an entry of a kind this version skips.
enum Entry {
    Package(alloc::boxed::Box<Target>),
    Recipe(RecipeTarget),
    Unread(Unread),
}

fn target(value: &Json, budget: &mut usize) -> Result<Entry, Error> {
    let role = Role::Targets;
    // The kind decides the remaining fields, so it is checked first.
    let kind = value
        .as_object()
        .and_then(|m| m.get("kind"))
        .and_then(Json::as_str)
        .filter(|k| valid_name(k))
        .ok_or(Error::Malformed(role))?;
    if kind == KIND_RECIPE && value.get("recipe_format").is_some() {
        let fields = value.as_object().ok_or(Error::Malformed(role))?;
        let format = integer(fields, "recipe_format", role)?;
        if format == 0 {
            return Err(Error::Malformed(role));
        }
        if format == 1 {
            let m = exact(value, &["kind", "recipe_format", "name", "version", "architecture", "url", "length", "sha256", "keys"], role)?;
            let name = text(m, "name", role)?;
            let version = text(m, "version", role)?;
            let length = integer(m, "length", role)?;
            let mut arch = strings(m, "architecture", valid_architecture, budget)?;
            if !valid_name(name) || Version::parse(version).is_err() || arch.len() != 1
                || length == 0 || length > package::MAX_PACKAGE as u64 {
                return Err(Error::Malformed(role));
            }
            let recipe = RecipeTarget {
                name: name.to_string(),
                version: version.to_string(),
                architecture: arch.pop().ok_or(Error::Malformed(role))?,
                length,
                sha256: digest(m, "sha256", role)?,
                keys: keys(array(m, "keys", role, MAX_PUBLISHER_KEYS)?, role, MAX_PUBLISHER_KEYS)?,
            };
            if text(m, "url", role)? != recipe.path() {
                return Err(Error::Malformed(role));
            }
            return Ok(Entry::Recipe(recipe));
        }
    }
    if kind != KIND_PACKAGE {
        let name = value.get("name").and_then(Json::as_str).filter(|n| valid_name(n));
        return Ok(Entry::Unread(Unread {
            kind: kind.to_string(),
            name: name.map(ToString::to_string),
            value: value.clone(),
        }));
    }
    let members = exact(value, &TARGET_FIELDS, role)?;
    let name = text(members, "name", role)?;
    let version = text(members, "version", role)?;
    let description = text(members, "description", role)?;
    let url = text(members, "url", role)?;
    let length = integer(members, "length", role)?;
    if !valid_name(name)
        || Version::parse(version).is_err()
        || !valid_description(description)
        || !valid_url(url)
        || length == 0
        || length > package::MAX_PACKAGE as u64
    {
        return Err(Error::Malformed(role));
    }
    let architecture = strings(members, "architecture", valid_architecture, budget)?;
    if architecture.is_empty() || architecture.len() > 32 {
        return Err(Error::Malformed(role));
    }
    Ok(Entry::Package(alloc::boxed::Box::new(Target {
        name: name.to_string(),
        version: version.to_string(),
        description: description.to_string(),
        architecture,
        url: url.to_string(),
        length,
        sha256: digest(members, "sha256", role)?,
        keys: keys(array(members, "keys", role, MAX_PUBLISHER_KEYS)?, role, MAX_PUBLISHER_KEYS)?,
        runtime: strings(members, "runtime", valid_relation, budget)?,
        build: strings(members, "build", valid_relation, budget)?,
        optional: strings(members, "optional", valid_relation, budget)?,
        provides: strings(members, "provides", valid_relation, budget)?,
        conflicts: strings(members, "conflicts", valid_relation, budget)?,
    })))
}

fn target_json(t: &Target) -> Json {
    object(alloc::vec![
        ("kind", Json::String(KIND_PACKAGE.to_string())),
        ("name", Json::String(t.name.clone())),
        ("version", Json::String(t.version.clone())),
        ("description", Json::String(t.description.clone())),
        ("architecture", strings_json(&t.architecture)),
        ("url", Json::String(t.url.clone())),
        ("length", Json::from_u64(t.length)),
        ("sha256", Json::String(hex(&t.sha256))),
        ("keys", keys_json(&t.keys)),
        ("runtime", strings_json(&t.runtime)),
        ("build", strings_json(&t.build)),
        ("optional", strings_json(&t.optional)),
        ("provides", strings_json(&t.provides)),
        ("conflicts", strings_json(&t.conflicts)),
    ])
}

const REMOVED_FIELDS: [&str; 5] = ["name", "version", "architecture", "sha256", "reason"];

fn removed(value: &Json, budget: &mut usize) -> Result<Removed, Error> {
    let role = Role::Targets;
    let members = exact(value, &REMOVED_FIELDS, role)?;
    let name = text(members, "name", role)?;
    let version = text(members, "version", role)?;
    let reason = text(members, "reason", role)?;
    if !valid_name(name) || Version::parse(version).is_err() || !valid_description(reason) {
        return Err(Error::Malformed(role));
    }
    let architecture = strings(members, "architecture", valid_architecture, budget)?;
    if architecture.is_empty() || architecture.len() > 32 {
        return Err(Error::Malformed(role));
    }
    Ok(Removed {
        name: name.to_string(),
        version: version.to_string(),
        architecture,
        sha256: digest(members, "sha256", role)?,
        reason: reason.to_string(),
    })
}

fn removed_json(r: &Removed) -> Json {
    object(alloc::vec![
        ("name", Json::String(r.name.clone())),
        ("version", Json::String(r.version.clone())),
        ("architecture", strings_json(&r.architecture)),
        ("sha256", Json::String(hex(&r.sha256))),
        ("reason", Json::String(r.reason.clone())),
    ])
}

/// The rules of the removed list (D-130): the records keep the architecture
/// rule among themselves (records of one version come from one removal of
/// disjoint entries), and no package entry has the name and version (equal
/// precedence) of a record. O(n log n).
fn removed_valid(packages: &[Target], versions: &[Version], removed: &[Removed]) -> Result<(), Error> {
    let gone: Vec<Version> = removed
        .iter()
        .map(|r| Version::parse(&r.version).map_err(|_| Error::Malformed(Role::Targets)))
        .collect::<Result<_, _>>()?;
    if !disjoint_architectures(removed.iter().zip(&gone).map(|(r, v)| (r.name.as_str(), v, r.architecture.as_slice()))) {
        return Err(Error::Malformed(Role::Targets));
    }
    let mut keys: Vec<(&str, Precedence, bool)> = removed.iter().zip(&gone).map(|(r, v)| (r.name.as_str(), Precedence(v), true)).collect();
    keys.extend(packages.iter().zip(versions).map(|(t, v)| (t.name.as_str(), Precedence(v), false)));
    keys.sort_unstable_by(|a, b| (a.0, a.1).cmp(&(b.0, b.1)));
    let clash = keys.chunk_by(|a, b| a.0 == b.0 && a.1 == b.1).any(|g| g.iter().any(|k| k.2) && g.iter().any(|k| !k.2));
    if clash {
        return Err(Error::Malformed(Role::Targets));
    }
    Ok(())
}

impl Document for Targets {
    const ROLE: Role = Role::Targets;

    fn from_json(value: &Json) -> Result<Self, Error> {
        // `removed` (D-130) is present only when nonempty; without it the
        // document has no removed entries (the format number stays 1).
        let with_removed = value.as_object().is_some_and(|m| m.contains_key("removed"));
        let fields: &[&str] = if with_removed { &["packages", "removed"] } else { &["packages"] };
        let members = exact(value, &names_with(fields), Role::Targets)?;
        let header = header(members, Role::Targets)?;
        let items = array(members, "packages", Role::Targets, MAX_PACKAGES)?;
        let mut budget = MAX_STRINGS;
        let mut packages = Vec::with_capacity(items.len());
        let mut recipes = Vec::new();
        let mut unread = Vec::new();
        for item in items {
            match target(item, &mut budget)? {
                Entry::Package(t) => packages.push(*t),
                Entry::Recipe(r) => recipes.push(r),
                Entry::Unread(u) => unread.push(u),
            }
        }
        let versions: Vec<Version> = packages
            .iter()
            .map(|t| Version::parse(&t.version).map_err(|_| Error::Malformed(Role::Targets)))
            .collect::<Result<_, _>>()?;
        let entries = packages.iter().zip(&versions).map(|(t, v)| (t.name.as_str(), v, t.architecture.as_slice()));
        if !disjoint_architectures(entries) {
            return Err(Error::Malformed(Role::Targets));
        }
        let recipe_versions = recipes.iter().map(|r| Version::parse(&r.version).map_err(|_| Error::Malformed(Role::Targets)))
            .collect::<Result<Vec<_>, _>>()?;
        if !disjoint_architectures(recipes.iter().zip(&recipe_versions)
            .map(|(r, v)| (r.name.as_str(), v, core::slice::from_ref(&r.architecture)))) {
            return Err(Error::Malformed(Role::Targets));
        }
        let mut gone = Vec::new();
        if with_removed {
            let items = array(members, "removed", Role::Targets, MAX_PACKAGES)?;
            if items.is_empty() {
                return Err(Error::Malformed(Role::Targets));
            }
            gone.reserve(items.len());
            for item in items {
                gone.push(removed(item, &mut budget)?);
            }
            removed_valid(&packages, &versions, &gone)?;
        }
        Ok(Targets { header, packages, recipes, unread, removed: gone })
    }

    fn to_json(&self) -> Json {
        let mut fields = header_fields(&self.header, Role::Targets);
        let entries = self.packages.iter().map(target_json).chain(self.recipes.iter().map(RecipeTarget::to_json))
            .chain(self.unread.iter().map(|u| u.value.clone()));
        fields.push(("packages", Json::Array(entries.collect())));
        if !self.removed.is_empty() {
            fields.push(("removed", Json::Array(self.removed.iter().map(removed_json).collect())));
        }
        object(fields)
    }

    fn header(&self) -> &Header {
        &self.header
    }
}
