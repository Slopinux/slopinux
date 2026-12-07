//! Version selection policy (Stage 8 #7, D-090): `NAME[@SPEC]` arguments, the
//! newest-version rule, the automatic alias table and the default-version policy.
//! Pure functions without I/O; aliases.rs puts the computed table on disk.
use crate::{
    database::{self, Database, Record, Selection},
    fs::{Error, Result},
    version::Version,
};
use alloc::{
    collections::BTreeMap,
    format,
    string::{String, ToString},
    vec::Vec,
};

/// NAME_MAX: every alias entry, `name@version` included, is one path component.
pub const MAX_COMPONENT: usize = 255;

/// A package argument: `NAME` or `NAME@SPEC`, where SPEC is an exact version or a
/// partial SemVer series (`1`, `1.2`) resolved by the alias rules.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Spec {
    pub name: String,
    pub version: Option<String>,
}
impl Spec {
    pub fn parse(text: &str) -> Result<Self> {
        let (name, version) = match text.split_once('@') {
            Some((name, version)) => (name, Some(version)),
            None => (text, None),
        };
        if !database::identifier(name) {
            return Err(Error::Invalid("invalid package name"));
        }
        if let Some(version) = version {
            if Version::parse(version).is_err() {
                return Err(Error::Invalid("invalid version in NAME@VERSION"));
            }
        }
        Ok(Self {
            name: name.to_string(),
            version: version.map(ToString::to_string),
        })
    }
    pub fn text(&self) -> String {
        match &self.version {
            Some(v) => identity(&self.name, v),
            None => self.name.clone(),
        }
    }
}

/// The one printed form of an installed record: `name@version`.
pub fn identity(name: &str, version: &str) -> String {
    format!("{}@{}", name, version)
}

/// Reject an identity that cannot be one alias directory entry.
pub fn check_component(name: &str, version: &str) -> Result<()> {
    if name.len() + 1 + version.len() > MAX_COMPONENT {
        Err(Error::Invalid(
            "name@version exceeds the 255-byte alias entry limit",
        ))
    } else {
        Ok(())
    }
}

/// The newest of `members`, preferring releases: a pre-release is chosen only
/// when no release is among them. Version order is total, so there are no ties.
pub fn newest(versions: &[Version], members: impl Iterator<Item = usize>) -> Option<usize> {
    let mut any: Option<usize> = None;
    let mut release: Option<usize> = None;
    for i in members {
        if any.is_none_or(|j| versions[i] > versions[j]) {
            any = Some(i);
        }
        if !versions[i].is_prerelease() && release.is_none_or(|j| versions[i] > versions[j]) {
            release = Some(i);
        }
    }
    release.or(any)
}

/// The partial alias keys of a SemVer version: its major and major.minor series.
/// Generic (non-SemVer) versions only have their exact entry.
fn series(v: &Version) -> Option<[String; 2]> {
    v.semver_numbers()
        .map(|n| [format!("{}", n[0]), format!("{}.{}", n[0], n[1])])
}

/// Resolve SPEC by the alias rules: an exact version wins; otherwise `M`/`M.m`
/// selects the newest member of that SemVer series, a pre-release only if the
/// series has no release.
pub fn select(versions: &[Version], spec: &str) -> Option<usize> {
    if let Some(i) = versions.iter().position(|v| v.as_str() == spec) {
        return Some(i);
    }
    newest(versions, members(versions, spec))
}

/// The versions in the SemVer series `spec` (`M` or `M.m`), pre-releases included.
fn members<'a>(versions: &'a [Version], spec: &'a str) -> impl Iterator<Item = usize> + 'a {
    (0..versions.len()).filter(move |&i| series(&versions[i]).is_some_and(|keys| keys.iter().any(|k| k == spec)))
}

/// Where an alias entry points.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Target {
    /// The immutable store root of `versions[i]` (exact `name@version` entries).
    Root(usize),
    /// The exact entry of `versions[i]` (bare and partial entries).
    Entry(usize),
}

/// The alias table of one name, keyed by entry name: `name` -> default,
/// `name@M` and `name@M.m` -> newest in that series, `name@V` -> store root.
pub fn aliases(name: &str, versions: &[Version], default: usize) -> BTreeMap<String, Target> {
    let mut out = BTreeMap::new();
    out.insert(name.to_string(), Target::Entry(default));
    for (i, v) in versions.iter().enumerate() {
        out.insert(identity(name, v.as_str()), Target::Root(i));
    }
    for v in versions {
        for key in series(v).into_iter().flatten() {
            // An installed exact version with the same text wins over a series.
            if let alloc::collections::btree_map::Entry::Vacant(e) = out.entry(identity(name, &key)) {
                if let Some(i) = select(versions, &key) {
                    e.insert(Target::Entry(i));
                }
            }
        }
    }
    out
}

fn parsed(record: &Record) -> Result<Version> {
    Version::parse(&record.version).map_err(|_| Error::Invalid("database package identity"))
}

/// Record indices and parsed versions installed under `name`, in database order.
pub fn installed(db: &Database, name: &str) -> Result<(Vec<usize>, Vec<Version>)> {
    let mut indices = Vec::new();
    let mut versions = Vec::new();
    for (i, r) in db.packages.iter().enumerate().filter(|(_, r)| r.name == name) {
        indices.push(i);
        versions.push(parsed(r)?);
    }
    Ok((indices, versions))
}

/// How a bare NAME or a series is resolved: queries and marks mean the default
/// version and the alias target of a series; remove requires the bare NAME or the
/// series to match exactly one installed version (D-090 decision 6, answer B).
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Bare {
    Default,
    Unique,
}

fn ambiguous(spec: &Spec, versions: &[Version], matching: &[usize]) -> Error {
    let list: Vec<&str> = matching.iter().map(|&i| versions[i].as_str()).collect();
    let what = match &spec.version {
        Some(_) => format!("several installed versions of {} match {}", spec.name, spec.text()),
        None => format!("several versions of {} are installed", spec.name),
    };
    Error::Ambiguous(format!("{} ({}); name one as {}@VERSION", what, list.join(", "), spec.name))
}

/// The database record named by `spec`.
pub fn find(db: &Database, spec: &Spec, bare: Bare) -> Result<usize> {
    let (indices, versions) = installed(db, &spec.name)?;
    if indices.is_empty() {
        return Err(Error::Missing(spec.text()));
    }
    let pick = match &spec.version {
        // An exact version wins over a series with the same text (answer E).
        Some(v) if bare == Bare::Unique && !versions.iter().any(|x| x.as_str() == v) => {
            let matching: Vec<usize> = members(&versions, v).collect();
            if matching.len() > 1 {
                return Err(ambiguous(spec, &versions, &matching));
            }
            matching.first().copied()
        }
        Some(v) => select(&versions, v),
        None if bare == Bare::Unique && indices.len() > 1 => {
            let all: Vec<usize> = (0..versions.len()).collect();
            return Err(ambiguous(spec, &versions, &all));
        }
        None => db
            .selection(&spec.name)
            .and_then(|s| versions.iter().position(|v| v.as_str() == s.default)),
    };
    pick.map(|i| indices[i])
        .ok_or_else(|| Error::Missing(spec.text()))
}

/// The default-version policy (D-090) after the installed records changed:
/// a pinned selection never moves and its version must stay installed; an
/// explicitly requested version becomes its name's default; otherwise a default
/// that is still installed stays, and a new or removed default becomes the newest
/// remaining version, release preferred. Names without records lose their entry,
/// except that removing a pinned version is refused even when it is the last one.
pub fn reselect(
    old: &[Selection],
    records: &[Record],
    explicit: Option<(&str, &str)>,
) -> Result<Vec<Selection>> {
    for s in old.iter().filter(|s| s.pinned) {
        if !records.iter().any(|r| r.name == s.name && r.version == s.default) {
            return Err(Error::Pinned(format!(
                "{} is pinned; run spam unpin {} first",
                identity(&s.name, &s.default),
                s.name
            )));
        }
    }
    let mut names: BTreeMap<&str, Vec<Version>> = BTreeMap::new();
    for r in records {
        names.entry(r.name.as_str()).or_default().push(parsed(r)?);
    }
    let mut out = Vec::new();
    for (name, versions) in names {
        let has = |v: &str| versions.iter().any(|x| x.as_str() == v);
        let previous = old.iter().find(|s| s.name == name);
        let (default, pinned) = match previous {
            Some(s) if s.pinned => (s.default.clone(), true),
            _ if explicit.is_some_and(|(n, v)| n == name && has(v)) => {
                (explicit.map(|(_, v)| v.to_string()).unwrap_or_default(), false)
            }
            Some(s) if has(&s.default) => (s.default.clone(), false),
            _ => {
                let i = newest(&versions, 0..versions.len())
                    .ok_or(Error::Invalid("empty version set"))?;
                (versions[i].as_str().to_string(), false)
            }
        };
        out.push(Selection {
            name: name.to_string(),
            default,
            pinned,
        });
    }
    Ok(out)
}

/// What an alias entry on disk links to.
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum Link {
    /// The store object's extracted root, by archive digest.
    Store(String),
    /// Another entry in the same aliases directory.
    Entry(String),
}

/// The complete alias directory of a database: every installed name and version.
pub fn table(db: &Database) -> Result<BTreeMap<String, Link>> {
    let mut out = BTreeMap::new();
    for s in &db.selections {
        let (indices, versions) = installed(db, &s.name)?;
        let default = versions
            .iter()
            .position(|v| v.as_str() == s.default)
            .ok_or(Error::Invalid("database default version"))?;
        for (alias, target) in aliases(&s.name, &versions, default) {
            let link = match target {
                Target::Root(i) => Link::Store(db.packages[indices[i]].archive.clone()),
                Target::Entry(i) => Link::Entry(identity(&s.name, versions[i].as_str())),
            };
            out.insert(alias, link);
        }
    }
    Ok(out)
}
