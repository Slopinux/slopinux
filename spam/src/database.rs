//! Versioned, deterministic generation database. Parsed state is bounded and
//! structurally validated; store auditing compares it with signed package archives.
use crate::{
    fs::{Error, Result},
    json::{self, Json},
    package::{self, Content, Entry, VerifiedPackage},
    toml,
    version::Version,
};
use alloc::{
    collections::BTreeMap,
    string::{String, ToString},
    vec::Vec,
};
pub const MAX_DATABASE: usize = 8 * 1024 * 1024;
pub const MAX_PACKAGES: usize = 256;
pub const MAX_FILES: usize = 4096;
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
}
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Database {
    pub id: String,
    pub packages: Vec<Record>,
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
        ])
    }
    fn parse(v: &Json, format: usize) -> Result<Self> {
        shape(v, if format == 1 { 7 } else { 8 })?;
        let with_optional = if format == 1 {
            false
        } else {
            v.get("with_optional")
                .and_then(Json::as_bool)
                .ok_or(Error::Invalid("database optional flag"))?
        };
        let name = field(v, "name")?;
        let version = field(v, "version")?;
        if !identifier(name) || Version::parse(version).is_err() {
            return Err(Error::Invalid("database package identity"));
        }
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
        })
    }
}
impl Database {
    pub fn empty() -> Self {
        Self {
            id: String::new(),
            packages: Vec::new(),
        }
    }
    pub fn json(&self) -> Json {
        object(&[
            ("format", Json::from_u64(2)),
            ("id", s(&self.id)),
            (
                "packages",
                Json::Array(self.packages.iter().map(Record::json).collect()),
            ),
        ])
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
        shape(&v, 3)?;
        let format = number(&v, "format")?;
        if !matches!(format, 1 | 2) || !generation(field(&v, "id")?) {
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
        let mut count = 0usize;
        for item in list {
            let record = Record::parse(item, format)?;
            if packages
                .last()
                .is_some_and(|p: &Record| p.name >= record.name)
            {
                return Err(Error::Invalid("database names not unique and sorted"));
            }
            count += record.files.len();
            if count > MAX_FILES {
                return Err(Error::Invalid("too many installed files"));
            }
            packages.push(record);
        }
        let db = Self {
            id: field(&v, "id")?.to_string(),
            packages,
        };
        db.owners()?;
        Ok(db)
    }
    /// Directories may be shared only with identical permissions; every other
    /// path has exactly one owner. A file cannot be another package's ancestor.
    pub fn owners(&self) -> Result<BTreeMap<&str, (&Record, &File)>> {
        let mut paths: BTreeMap<&str, (&Record, &File)> = BTreeMap::new();
        for p in &self.packages {
            for f in &p.files {
                if let Some((_, old)) = paths.get(f.path.as_str()) {
                    if old.kind != "directory" || f.kind != "directory" || old.mode != f.mode {
                        return Err(Error::Conflict(f.path.clone()));
                    }
                } else {
                    paths.insert(f.path.as_str(), (p, f));
                }
            }
        }
        for path in paths.keys() {
            if let Some((parent, _)) = path.rsplit_once('/') {
                if !matches!(paths.get(parent),Some((_,f)) if f.kind=="directory") {
                    return Err(Error::Conflict((*path).to_string()));
                }
            }
        }
        let structural: Vec<Entry> = paths
            .iter()
            .map(|(path, (_, f))| Entry {
                path: (*path).to_string(),
                mode: f.mode,
                content: match f.kind.as_str() {
                    "directory" => Content::Directory,
                    "symlink" => Content::Symlink(f.target.clone()),
                    _ => Content::File(Vec::new()),
                },
            })
            .collect();
        package::validate_entries(&structural)?;
        Ok(paths)
    }
}
