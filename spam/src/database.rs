//! Versioned, deterministic generation database. Parsed state is bounded and
//! structurally validated; store auditing compares it with signed package archives.
//! Format 3 (Stage 8 #7, D-090) keeps several versions per name and a selection
//! (default version and pin) per name. Format 4 (Stage 8 #9 part 2, D-114) adds
//! each record's source repository. Format 5 also freezes strict requirements
//! when a generation needs them for reproducible graph reconstruction (D-197).
use crate::{
    fs::{Error, Result},
    json::{self, Json},
    package::{self, Content, Entry, VerifiedPackage},
    toml,
    version::Version,
};
use alloc::{
    collections::{BTreeMap, BTreeSet},
    string::{String, ToString},
    vec::Vec,
};
pub const MAX_DATABASE: usize = 8 * 1024 * 1024;
pub const MAX_PACKAGES: usize = 256;
pub const MAX_FILES: usize = 4096;
/// The database format this build writes (D-114). Format 3 (D-090) is still
/// read: its records predate repositories and have no source repository.
pub const FORMAT: u64 = 4;
const FORMAT_STRICT: u64 = 5;
const FORMAT_WITHOUT_SOURCES: u64 = 3;
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Reason {
    Explicit,
    Dependency,
}
impl Reason {
    pub fn text(self) -> &'static str {
        match self {
            Self::Explicit => "explicit",
            Self::Dependency => "dependency",
        }
    }
}
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct File {
    pub path: String,
    pub kind: String,
    pub mode: u32,
    pub size: usize,
    pub hash: String,
    pub target: String,
}
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Record {
    pub name: String,
    pub version: String,
    pub archive: String,
    pub key: String,
    pub reason: Reason,
    pub protected: bool,
    pub with_optional: bool,
    pub files: Vec<File>,
    /// The configured repository this archive was installed from (format 4);
    /// None for a local archive (`install FILE --key KEY`) and format 3 records.
    pub repository: Option<String>,
}
/// Per name: the default version (merged into the active tree) and its pin.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Selection {
    pub name: String,
    pub default: String,
    pub pinned: bool,
}
/// A merged tree: every path with the record that provides it (Stage 8 #5–#7).
pub type Tree<'a> = BTreeMap<&'a str, (&'a Record, &'a File)>;
/// Why a set of records cannot form one merged tree.
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum Clash {
    /// Two records provide `path`, and not both as directories with equal modes.
    Path {
        path: String,
        first: String,
        second: String,
    },
    /// `path` of `owner` lies below a non-directory of `parent`.
    Parent {
        path: String,
        owner: String,
        parent: String,
    },
    /// The merged link graph escapes the tree, loops or uses a file as a directory.
    Links(package::Error),
    /// (`links_inside` only) the link `path` of `owner` does not resolve to an
    /// entry of the merged tree.
    Dangling { path: String, owner: String },
}
/// Merge records into one tree and validate it: directories may be shared only
/// with identical permissions, every other path has exactly one owner, a file is
/// never another record's ancestor, and the merged link graph is safe. With
/// `links_inside` every link must also resolve to an entry of the tree. The
/// active tree (default versions) and every alias tree use this one check.
pub fn merge<'a>(
    records: impl IntoIterator<Item = &'a Record>,
    links_inside: bool,
) -> core::result::Result<Tree<'a>, Clash> {
    let paths = merge_paths(records)?;
    check_links(&paths, links_inside)?;
    Ok(paths)
}
/// The path part of `merge`: owners, shared directories and parents.
pub fn merge_paths<'a>(
    records: impl IntoIterator<Item = &'a Record>,
) -> core::result::Result<Tree<'a>, Clash> {
    let mut paths: Tree<'a> = BTreeMap::new();
    for p in records {
        for f in &p.files {
            if let Some((owner, old)) = paths.get(f.path.as_str()) {
                if old.kind != "directory" || f.kind != "directory" || old.mode != f.mode {
                    return Err(Clash::Path {
                        path: f.path.clone(),
                        first: owner.identity(),
                        second: p.identity(),
                    });
                }
            } else {
                paths.insert(f.path.as_str(), (p, f));
            }
        }
    }
    for (path, (owner, _)) in &paths {
        if let Some((parent, _)) = path.rsplit_once('/') {
            match paths.get(parent) {
                Some((_, f)) if f.kind == "directory" => {}
                above => {
                    return Err(Clash::Parent {
                        path: (*path).to_string(),
                        owner: owner.identity(),
                        parent: above.map_or_else(|| owner.identity(), |(r, _)| r.identity()),
                    })
                }
            }
        }
    }
    Ok(paths)
}
/// The link part of `merge`: the merged link graph is safe and, with
/// `links_inside`, every link resolves to an entry of the tree.
pub fn check_links(paths: &Tree, links_inside: bool) -> core::result::Result<(), Clash> {
    let views: Vec<package::View> = paths
        .iter()
        .map(|(path, (_, f))| package::View {
            path,
            mode: f.mode,
            shape: match f.kind.as_str() {
                "directory" => package::Shape::Directory,
                "symlink" => package::Shape::Symlink(&f.target),
                _ => package::Shape::File(0),
            },
        })
        .collect();
    if links_inside {
        if let Some(path) = package::dangling(&views).map_err(Clash::Links)? {
            let owner = paths.get(path).map(|(r, _)| r.identity()).unwrap_or_default();
            return Err(Clash::Dangling {
                path: path.to_string(),
                owner,
            });
        }
    } else {
        package::validate_views(&views).map_err(Clash::Links)?;
    }
    Ok(())
}
/// Resolve `path` (relative to the tree root) through the merged tree's links as
/// the kernel resolves it below `tree/`: a link at any component, the last one
/// included, is replaced by its target before `..` is applied. Returns the path
/// of the existing entry it names (`""` for the root), or None when a component
/// is missing, a file is used as a directory, the walk would leave the tree, or a
/// bound is exceeded (40 links, 8,192 components, 128 levels: the bounds of the
/// link check every merged tree passes). Pure: manifests only, no filesystem.
pub fn resolve(tree: &Tree, path: &str) -> Option<String> {
    resolve_within(tree, path, 40)
}
/// `resolve` with at most `links` links followed in the whole lookup (every
/// link counts once, wherever it appears, as in the kernel's one budget per
/// path lookup).
pub fn resolve_within(tree: &Tree, path: &str, links: usize) -> Option<String> {
    let mut resolved: Vec<&str> = Vec::new();
    let mut pending: alloc::collections::VecDeque<&str> = path.split('/').collect();
    let (mut hops, mut steps) = (0usize, 0usize);
    while let Some(part) = pending.pop_front() {
        steps += 1;
        if steps > 8192 {
            return None;
        }
        match part {
            "" | "." => {}
            ".." => {
                resolved.pop()?;
            }
            _ => {
                resolved.push(part);
                if resolved.len() > 128 {
                    return None;
                }
                let (_, f) = tree.get(resolved.join("/").as_str())?;
                match f.kind.as_str() {
                    "symlink" => {
                        hops += 1;
                        if hops > links {
                            return None;
                        }
                        resolved.pop();
                        for c in f.target.split('/').rev() {
                            pending.push_front(c);
                        }
                    }
                    "file" if !pending.is_empty() => return None,
                    _ => {}
                }
            }
        }
    }
    Some(resolved.join("/"))
}
/// Records are unique and sorted by (name, Version); selections by name.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Database {
    pub id: String,
    pub packages: Vec<Record>,
    pub selections: Vec<Selection>,
    pub strict: BTreeSet<String>,
}
pub fn hex(bytes: &[u8]) -> String {
    let mut s = String::new();
    for b in bytes {
        s.push_str(&alloc::format!("{:02x}", b));
    }
    s
}
pub fn unhex32(text: &str) -> Result<[u8; 32]> {
    if text.len() != 64
        || !text
            .bytes()
            .all(|b| b.is_ascii_digit() || (b'a'..=b'f').contains(&b))
    {
        return Err(Error::Invalid("expected 64 lowercase hex characters"));
    }
    let mut out = [0; 32];
    let digit = |b: u8| if b <= b'9' { b - b'0' } else { b - b'a' + 10 };
    for (i, p) in text.as_bytes().as_chunks::<2>().0.iter().enumerate() {
        out[i] = digit(p[0]) * 16 + digit(p[1]);
    }
    Ok(out)
}
pub fn identifier(s: &str) -> bool {
    !s.is_empty()
        && s.len() <= 128
        && s.as_bytes()[0].is_ascii_alphanumeric()
        && s.bytes()
            .all(|b| b.is_ascii_alphanumeric() || b"._+-".contains(&b))
}
pub fn generation(s: &str) -> bool {
    s.len() == 34
        && s.starts_with("g-")
        && s[2..]
            .bytes()
            .all(|b| b.is_ascii_digit() || (b'a'..=b'f').contains(&b))
}
pub fn object(fields: &[(&str, Json)]) -> Json {
    Json::Object(
        fields
            .iter()
            .map(|(k, v)| (k.to_string(), v.clone()))
            .collect(),
    )
}
fn s(v: &str) -> Json {
    Json::String(v.to_string())
}
fn field<'a>(v: &'a Json, key: &str) -> Result<&'a str> {
    v.get(key)
        .and_then(Json::as_str)
        .ok_or(Error::Invalid("database string field"))
}
fn number(v: &Json, key: &str) -> Result<usize> {
    usize::try_from(
        v.get(key)
            .and_then(Json::as_u64)
            .ok_or(Error::Invalid("database integer field"))?,
    )
    .map_err(|_| Error::Invalid("database integer overflow"))
}
fn shape(v: &Json, n: usize) -> Result<()> {
    if matches!(v,Json::Object(m) if m.len()==n) {
        Ok(())
    } else {
        Err(Error::Invalid("database object shape"))
    }
}
impl Record {
    /// `name@version`, the unique key of a record.
    pub fn identity(&self) -> String {
        crate::versions::identity(&self.name, &self.version)
    }
    pub fn from_package(p: &VerifiedPackage, archive: &str, key: &str) -> Result<Self> {
        let meta =
            toml::parse(p.metadata().as_bytes()).map_err(|_| Error::Invalid("package metadata"))?;
        let table = meta
            .get("package")
            .and_then(toml::Value::as_table)
            .ok_or(Error::Invalid("package table"))?;
        let get = |key| {
            table
                .get(key)
                .and_then(toml::Value::as_str)
                .map(ToString::to_string)
                .ok_or(Error::Invalid("package identity"))
        };
        let files = p
            .entries()
            .iter()
            .map(|e| {
                let (kind, size, hash, target) = match &e.content {
                    Content::File(data) => (
                        "file",
                        data.len(),
                        hex(&package::sha256(data)),
                        "".to_string(),
                    ),
                    Content::Directory => {
                        ("directory", 0, hex(&package::sha256(b"")), "".to_string())
                    }
                    Content::Symlink(target) => (
                        "symlink",
                        target.len(),
                        hex(&package::sha256(target.as_bytes())),
                        target.clone(),
                    ),
                };
                File {
                    path: e.path.clone(),
                    kind: kind.to_string(),
                    mode: e.mode,
                    size,
                    hash,
                    target,
                }
            })
            .collect();
        Ok(Self {
            name: get("name")?,
            version: get("version")?,
            archive: archive.to_string(),
            key: key.to_string(),
            reason: Reason::Explicit,
            protected: false,
            with_optional: false,
            files,
            repository: None,
        })
    }
    fn json(&self) -> Json {
        let files = self
            .files
            .iter()
            .map(|f| {
                object(&[
                    ("path", s(&f.path)),
                    ("kind", s(&f.kind)),
                    ("mode", Json::from_u64(u64::from(f.mode))),
                    ("size", Json::from_u64(f.size as u64)),
                    ("sha256", s(&f.hash)),
                    ("target", s(&f.target)),
                ])
            })
            .collect();
        object(&[
            ("name", s(&self.name)),
            ("version", s(&self.version)),
            ("archive", s(&self.archive)),
            ("key", s(&self.key)),
            ("reason", s(self.reason.text())),
            ("protected", Json::Bool(self.protected)),
            ("with_optional", Json::Bool(self.with_optional)),
            ("files", Json::Array(files)),
            (
                "repository",
                self.repository.as_deref().map_or(Json::Null, s),
            ),
        ])
    }
    /// One record; `sources` (format 4) requires the `repository` field.
    fn parse(v: &Json, sources: bool) -> Result<Self> {
        shape(v, if sources { 9 } else { 8 })?;
        let repository = if sources {
            match v.get("repository") {
                Some(Json::Null) => None,
                Some(Json::String(name)) if crate::repo_metadata::valid_name(name) => {
                    Some(name.clone())
                }
                _ => return Err(Error::Invalid("database repository field")),
            }
        } else {
            None
        };
        let with_optional = v
            .get("with_optional")
            .and_then(Json::as_bool)
            .ok_or(Error::Invalid("database optional flag"))?;
        let name = field(v, "name")?;
        let version = field(v, "version")?;
        if !identifier(name) || Version::parse(version).is_err() {
            return Err(Error::Invalid("database package identity"));
        }
        crate::versions::check_component(name, version)?;
        let archive = field(v, "archive")?;
        let key = field(v, "key")?;
        unhex32(archive)?;
        unhex32(key)?;
        let reason = match field(v, "reason")? {
            "explicit" => Reason::Explicit,
            "dependency" => Reason::Dependency,
            _ => return Err(Error::Invalid("database reason")),
        };
        let protected = v
            .get("protected")
            .and_then(Json::as_bool)
            .ok_or(Error::Invalid("database protection flag"))?;
        let list = v
            .get("files")
            .and_then(Json::as_array)
            .ok_or(Error::Invalid("database files"))?;
        if list.len() > package::MAX_ENTRIES {
            return Err(Error::Invalid("too many package files"));
        }
        let mut files = Vec::new();
        let mut structural = Vec::new();
        let mut total = 0usize;
        for f in list {
            shape(f, 6)?;
            let path = field(f, "path")?.to_string();
            let kind = field(f, "kind")?.to_string();
            let mode = u32::try_from(number(f, "mode")?)
                .map_err(|_| Error::Invalid("database file mode"))?;
            let size = number(f, "size")?;
            let hash = field(f, "sha256")?.to_string();
            unhex32(&hash)?;
            let target = field(f, "target")?.to_string();
            total = total
                .checked_add(size)
                .ok_or(Error::Invalid("database size overflow"))?;
            if total > package::MAX_UNPACKED {
                return Err(Error::Invalid("database package too large"));
            }
            // File content is not loaded by the database parser. This empty
            // vector validates ONLY topology, modes and link graphs, not hashes.
            let content = match kind.as_str() {
                "file" if target.is_empty() => Content::File(Vec::new()),
                "directory"
                    if target.is_empty() && size == 0 && hash == hex(&package::sha256(b"")) =>
                {
                    Content::Directory
                }
                "symlink"
                    if size == target.len() && hash == hex(&package::sha256(target.as_bytes())) =>
                {
                    Content::Symlink(target.clone())
                }
                _ => return Err(Error::Invalid("database entry kind or fields")),
            };
            structural.push(Entry {
                path: path.clone(),
                mode,
                content,
            });
            files.push(File {
                path,
                kind,
                mode,
                size,
                hash,
                target,
            });
        }
        package::validate_entries(&structural)?;
        Ok(Self {
            name: name.to_string(),
            version: version.to_string(),
            archive: archive.to_string(),
            key: key.to_string(),
            reason,
            protected,
            with_optional,
            files,
            repository,
        })
    }
}
impl Database {
    pub fn empty() -> Self {
        Self {
            id: String::new(),
            packages: Vec::new(),
            selections: Vec::new(),
            strict: BTreeSet::new(),
        }
    }
    pub fn json(&self) -> Json {
        let format = if self.strict.is_empty() { FORMAT } else { FORMAT_STRICT };
        let mut value = object(&[
            ("format", Json::from_u64(format)),
            ("id", s(&self.id)),
            (
                "packages",
                Json::Array(self.packages.iter().map(Record::json).collect()),
            ),
            (
                "selections",
                Json::Array(
                    self.selections
                        .iter()
                        .map(|x| {
                            object(&[
                                ("name", s(&x.name)),
                                ("default", s(&x.default)),
                                ("pinned", Json::Bool(x.pinned)),
                            ])
                        })
                        .collect(),
                ),
            ),
        ]);
        if let Json::Object(fields) = &mut value {
            if !self.strict.is_empty() {
                fields.insert("strict".into(), Json::Array(self.strict.iter().map(|r| s(r)).collect()));
            }
        }
        value
    }
    /// The selection of an installed name.
    pub fn selection(&self, name: &str) -> Option<&Selection> {
        self.selections.iter().find(|s| s.name == name)
    }
    /// True for the record whose files form its name's part of the active tree.
    pub fn is_default(&self, record: &Record) -> bool {
        self.selection(&record.name)
            .is_some_and(|s| s.default == record.version)
    }
    pub fn is_pinned(&self, record: &Record) -> bool {
        self.selection(&record.name)
            .is_some_and(|s| s.pinned && s.default == record.version)
    }
    /// Canonical record order: name, then Version order (total, equal to text).
    pub fn sort(&mut self) {
        self.packages.sort_by(|a, b| {
            a.name.cmp(&b.name).then_with(|| {
                match (Version::parse(&a.version), Version::parse(&b.version)) {
                    (Ok(x), Ok(y)) => x.cmp(&y),
                    _ => a.version.cmp(&b.version),
                }
            })
        });
        self.selections.sort_by(|a, b| a.name.cmp(&b.name));
    }
    /// Validate the record/file bounds shared by parsing and planning.
    pub fn check_limits(&self) -> Result<()> {
        if self.packages.len() > MAX_PACKAGES {
            return Err(Error::Invalid("package limit"));
        }
        if self.packages.iter().map(|p| p.files.len()).sum::<usize>() > MAX_FILES {
            return Err(Error::Invalid("installed file limit"));
        }
        Ok(())
    }
    pub fn encode(&self) -> Result<Vec<u8>> {
        let bytes = json::to_string(&self.json()).into_bytes();
        if bytes.len() > MAX_DATABASE {
            Err(Error::Invalid("database exceeds size limit"))
        } else {
            Ok(bytes)
        }
    }
    pub fn parse(bytes: &[u8]) -> Result<Self> {
        if bytes.len() > MAX_DATABASE {
            return Err(Error::Invalid("database exceeds size limit"));
        }
        let v = json::parse(bytes).map_err(|_| Error::Invalid("invalid database JSON"))?;
        // The format is checked first so an older development database gives this
        // one explicit error, never a shape error or a silent reinterpretation.
        if !matches!(v, Json::Object(_)) {
            return Err(Error::Invalid("database object shape"));
        }
        let format = v.get("format").and_then(Json::as_u64);
        if !matches!(format, Some(FORMAT | FORMAT_WITHOUT_SOURCES | FORMAT_STRICT)) {
            return Err(Error::Invalid(
                "unsupported database format: only formats 3, 4 and 5 are read; older development formats are not converted",
            ));
        }
        let sources = format != Some(FORMAT_WITHOUT_SOURCES);
        let mut strict = BTreeSet::new();
        if format == Some(FORMAT_STRICT) {
            shape(&v, 5)?;
            let entries = v.get("strict").and_then(Json::as_array)
                .ok_or(Error::Invalid("strict requirements"))?;
            if entries.is_empty() || entries.len() > crate::resolver::MAX_EDGES {
                return Err(Error::Invalid("strict requirement count"));
            }
            for entry in entries {
                let text = entry.as_str().ok_or(Error::Invalid("strict requirement"))?;
                if strict.last().is_some_and(|last: &String| last.as_str() >= text)
                    || !crate::resolver::Requirement::parse(text).is_ok_and(|r| r.text() == text)
                {
                    return Err(Error::Invalid("strict requirement"));
                }
                strict.insert(text.to_string());
            }
        } else {
            shape(&v, 4)?;
        }
        if !generation(field(&v, "id")?) {
            return Err(Error::Invalid("database format or generation"));
        }
        let list = v
            .get("packages")
            .and_then(Json::as_array)
            .ok_or(Error::Invalid("database packages"))?;
        if list.len() > MAX_PACKAGES {
            return Err(Error::Invalid("too many installed packages"));
        }
        let mut packages = Vec::new();
        let mut previous: Option<Version> = None;
        let mut count = 0usize;
        for item in list {
            let record = Record::parse(item, sources)?;
            let version =
                Version::parse(&record.version).map_err(|_| Error::Invalid("database package identity"))?;
            if packages.last().is_some_and(|p: &Record| {
                p.name > record.name
                    || (p.name == record.name && previous.as_ref().is_some_and(|v| *v >= version))
            }) {
                return Err(Error::Invalid(
                    "database versions not unique and sorted",
                ));
            }
            previous = Some(version);
            count += record.files.len();
            if count > MAX_FILES {
                return Err(Error::Invalid("too many installed files"));
            }
            packages.push(record);
        }
        let list = v
            .get("selections")
            .and_then(Json::as_array)
            .ok_or(Error::Invalid("database selections"))?;
        let mut selections: Vec<Selection> = Vec::new();
        for item in list {
            shape(item, 3)?;
            let name = field(item, "name")?;
            let default = field(item, "default")?;
            let pinned = item
                .get("pinned")
                .and_then(Json::as_bool)
                .ok_or(Error::Invalid("database pin flag"))?;
            if selections.last().is_some_and(|s| s.name.as_str() >= name) {
                return Err(Error::Invalid("database selections not unique and sorted"));
            }
            if !packages
                .iter()
                .any(|p| p.name == name && p.version == default)
            {
                return Err(Error::Invalid(
                    "database default is not an installed version",
                ));
            }
            selections.push(Selection {
                name: name.to_string(),
                default: default.to_string(),
                pinned,
            });
        }
        // Exactly one selection per installed name: every record's name is selected.
        if packages
            .iter()
            .any(|p| !selections.iter().any(|s| s.name == p.name))
        {
            return Err(Error::Invalid("installed name without a selection"));
        }
        let db = Self {
            id: field(&v, "id")?.to_string(),
            packages,
            selections,
            strict,
        };
        db.owners()?;
        Ok(db)
    }
    /// The active tree merges only default versions. Directories may be shared
    /// only with identical permissions; every other path has exactly one owner.
    /// A file cannot be another package's ancestor.
    pub fn owners(&self) -> Result<Tree<'_>> {
        merge(self.packages.iter().filter(|p| self.is_default(p)), false).map_err(|c| match c {
            Clash::Path { path, .. } | Clash::Parent { path, .. } | Clash::Dangling { path, .. } => {
                Error::Conflict(path)
            }
            Clash::Links(e) => Error::Package(e),
        })
    }
}
