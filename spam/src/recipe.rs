//! Build recipes (Stage 8 #11 part 3, D-133): the build tables of a recipe's
//! `package.toml`, command-line options and the build cache key. Pure code: no
//! filesystem or network access, so every rule is tested on any host and fuzzed.
//!
//! A recipe is a directory with `package.toml`, the build script it names, a
//! `patches/` directory and a `sources/` directory (specification §7). Its
//! `package.toml` is a package's metadata (D-096: `[package]`, `[dependencies]`)
//! plus these tables, the shapes awaiting the owners (D-133):
//!
//! ```toml
//! [source]                     # or [[source]], once per source, in order
//! url = "http://example.com/xyz-1.2.3.tar.gz"   # or: file = "xyz-1.2.3.tar.gz"
//! sha256 = "<64 lowercase hex digits>"
//! patches = ["fix-build.patch"]                  # optional, applied in this order
//!
//! [build]
//! script = "./build.sh"
//!
//! [options]                    # optional: NAME = "default"
//! GREETING = "hello"
//! ```
use crate::package;
use crate::tar::Compression;
use crate::toml::{self, Table, Value};
use crate::url::{Url, UrlError};
use alloc::collections::BTreeMap;
use alloc::format;
use alloc::string::{String, ToString};
use alloc::vec::Vec;

/// The most sources one recipe lists.
pub const MAX_SOURCES: usize = 16;
/// The most patches of one recipe, over all its sources.
pub const MAX_PATCHES: usize = 64;
/// The most options one recipe declares.
pub const MAX_OPTIONS: usize = 64;
/// The longest option name and value.
pub const MAX_OPTION_NAME: usize = 64;
pub const MAX_OPTION_VALUE: usize = 256;
/// The largest `package.toml` (D-096's metadata limit).
pub const MAX_RECIPE: usize = 64 * 1024;
/// The largest build script.
pub const MAX_SCRIPT: usize = 1024 * 1024;
/// The table a build adds to the package metadata; a recipe may not have it.
pub const BUILT_TABLE: &str = "local-build";

/// Why a recipe, an option or a set of options is refused. The text says which
/// part and why; `Source` and `Patch` count sources from 1.
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum Error {
    /// Not the TOML subset (D-067), with the parser's line and column.
    Toml(toml::Error),
    /// `[package]` or `[dependencies]` fail the package metadata rules (D-096).
    Metadata(package::Error),
    /// A dependency that the resolver would refuse at install time.
    Dependency,
    /// A top-level key or table that is not part of the recipe format, or the
    /// reserved `[local-build]` table.
    Table(String),
    /// The architecture list is not exactly one entry (the build's target).
    Target,
    /// Source number N and why.
    Source(usize, &'static str),
    /// Source number N is `https://`: refused, because no option of `spam build`
    /// names the CA certificates that would verify it (SPAM ships none, D-094; D-133).
    Https(usize),
    /// A patch of source number N and why.
    Patch(usize, &'static str),
    /// The `[build]` table or its script name.
    Script(&'static str),
    /// A declared option or a `--option` and why.
    Option(String, &'static str),
}

impl Error {
    /// A sentence for the command's error message. Keys come from the recipe (or
    /// the command line) and are shown escaped (`build_text::shown`).
    pub fn message(&self) -> String {
        match self {
            Self::Toml(e) => format!("package.toml: {}", e),
            Self::Metadata(_) => "package.toml: [package] and [dependencies] do not meet the package metadata rules (name, version, description, license, maintainer, architecture; runtime, build and optional arrays)".to_string(),
            Self::Dependency => "package.toml: a dependency is not NAME or NAME@CONSTRAINT".to_string(),
            Self::Table(name) if name == BUILT_TABLE => format!("package.toml: [{}] is written by spam build and may not appear in a recipe or package input", BUILT_TABLE),
            Self::Table(name) => format!(
                "package.toml: unknown top-level key or table '{}' (a recipe has package, dependencies, source, build and options)",
                crate::build_text::shown(name)
            ),
            Self::Target => "package.toml: architecture must list exactly one entry, the build's target".to_string(),
            Self::Source(n, why) => format!("package.toml: source {}: {}", n, why),
            Self::Https(n) => format!("package.toml: source {}: https:// sources are refused: spam build has no option yet to name the CA certificates that verify them (SPAM ships none, D-094); use http:// (the SHA-256 is what makes a source trusted) or a file in sources/", n),
            Self::Patch(n, why) => format!("package.toml: a patch of source {}: {}", n, why),
            Self::Script(why) => format!("package.toml: [build] script: {}", why),
            Self::Option(name, why) => format!("option {}: {}", crate::build_text::shown(name), why),
        }
    }
}

/// Where a source comes from.
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum Origin {
    /// Downloaded over `http://` before the build starts.
    Url(Url),
    /// A file of the recipe's `sources/` directory (no download).
    File(String),
}

/// One source archive and the patches applied to its tree, in order.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Source {
    pub origin: Origin,
    pub sha256: [u8; 32],
    pub compression: Compression,
    /// File names in the recipe's `patches/` directory.
    pub patches: Vec<String>,
}

/// A checked recipe.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Recipe {
    pub name: String,
    pub version: String,
    /// The single `architecture` entry (owners' answer 66.a: passed on as
    /// `SPAM_TARGET`, nothing else).
    pub target: String,
    pub sources: Vec<Source>,
    /// The build script's file name in the recipe directory.
    pub script: String,
    /// Declared options and their defaults, sorted by name.
    pub options: BTreeMap<String, String>,
    /// `[dependencies] build`, as declared; `build_deps::resolve` finds them in the
    /// configured repositories (D-139).
    pub build_dependencies: Vec<String>,
}

/// A file name in a recipe directory: 1-255 bytes of ASCII letters, digits, `.`,
/// `_`, `+` and `-`, not starting with `.` or `-`. One component, never a path.
pub fn valid_file_name(name: &str) -> bool {
    let b = name.as_bytes();
    !b.is_empty()
        && b.len() <= 255
        && b[0] != b'.'
        && b[0] != b'-'
        && b.iter().all(|c| c.is_ascii_alphanumeric() || b"._+-".contains(c))
}

/// The compression a source's file name says (`.tar` or `.tar.gz`); the content
/// is never used to guess (D-129 T3).
pub fn compression(name: &str) -> Option<Compression> {
    if name.len() > 7 && name.ends_with(".tar.gz") {
        Some(Compression::Gzip)
    } else if name.len() > 4 && name.ends_with(".tar") {
        Some(Compression::None)
    } else {
        None
    }
}

/// An option name: an ASCII capital letter, then capitals, digits or `_`, at
/// most 64 bytes; the script sees it as `SPAM_OPT_NAME`.
pub fn valid_option_name(name: &str) -> bool {
    let b = name.as_bytes();
    !b.is_empty()
        && b.len() <= MAX_OPTION_NAME
        && b[0].is_ascii_uppercase()
        && b.iter().all(|c| c.is_ascii_uppercase() || c.is_ascii_digit() || *c == b'_')
}

/// An option value: at most 256 bytes of printable ASCII (space included).
pub fn valid_option_value(value: &str) -> bool {
    value.len() <= MAX_OPTION_VALUE && value.bytes().all(|c| (0x20..0x7f).contains(&c))
}

fn unhex(text: &str) -> Option<[u8; 32]> {
    let b = text.as_bytes();
    if b.len() != 64 {
        return None;
    }
    let mut out = [0u8; 32];
    for (i, pair) in b.chunks(2).enumerate() {
        let digit = |c: u8| match c {
            b'0'..=b'9' => Some(c - b'0'),
            b'a'..=b'f' => Some(c - b'a' + 10),
            _ => None,
        };
        out[i] = digit(pair[0])? << 4 | digit(pair[1])?;
    }
    Some(out)
}

fn source(n: usize, value: &Value) -> Result<Source, Error> {
    let t = value.as_table().ok_or(Error::Source(n, "must be a table"))?;
    for key in t.keys() {
        if !matches!(key.as_str(), "url" | "file" | "sha256" | "patches") {
            return Err(Error::Source(n, "unknown key (a source has url or file, sha256 and patches)"));
        }
    }
    let text = |key: &str| -> Result<Option<&str>, Error> {
        match t.get(key) {
            None => Ok(None),
            Some(v) => v.as_str().map(Some).ok_or(Error::Source(n, "url, file and sha256 must be strings")),
        }
    };
    let (origin, name) = match (text("url")?, text("file")?) {
        (Some(_), Some(_)) => return Err(Error::Source(n, "has both url and file")),
        (None, None) => return Err(Error::Source(n, "needs url or file")),
        (Some(u), None) => {
            let url = match Url::parse(u) {
                Ok(url) if url.scheme() == "https" => return Err(Error::Https(n)),
                Ok(url) => url,
                Err(UrlError::UnsupportedScheme) => return Err(Error::Source(n, "only http:// URLs are supported")),
                Err(_) => return Err(Error::Source(n, "invalid URL")),
            };
            // The file name is the last segment of the path (without the query).
            let target = url.target();
            let path = target.split('?').next().unwrap_or("");
            let name = path.rsplit('/').next().unwrap_or("").to_string();
            (Origin::Url(url), name)
        }
        (None, Some(f)) => {
            if !valid_file_name(f) {
                return Err(Error::Source(n, "file must be one file name in sources/ (letters, digits, . _ + -)"));
            }
            (Origin::File(f.to_string()), f.to_string())
        }
    };
    let compression =
        compression(&name).ok_or(Error::Source(n, "the file name must end in .tar or .tar.gz"))?;
    let sha256 = unhex(text("sha256")?.ok_or(Error::Source(n, "needs sha256"))?)
        .ok_or(Error::Source(n, "sha256 must be 64 lowercase hexadecimal digits"))?;
    let mut patches = Vec::new();
    if let Some(list) = t.get("patches") {
        for p in list.as_array().ok_or(Error::Patch(n, "patches must be an array of file names"))? {
            let p = p.as_str().ok_or(Error::Patch(n, "patches must be an array of file names"))?;
            if !valid_file_name(p) {
                return Err(Error::Patch(n, "a patch must be one file name in patches/ (letters, digits, . _ + -)"));
            }
            patches.push(p.to_string());
        }
    }
    Ok(Source { origin, sha256, compression, patches })
}

impl Recipe {
    /// Check a recipe's `package.toml`. Everything is checked before anything is
    /// read, fetched or built; the error names the first problem.
    pub fn parse(input: &[u8]) -> Result<Recipe, Error> {
        if input.len() > MAX_RECIPE {
            return Err(Error::Metadata(package::Error::Limit));
        }
        let table = toml::parse(input).map_err(Error::Toml)?;
        let text = core::str::from_utf8(input).map_err(|_| Error::Metadata(package::Error::Metadata))?;
        for key in table.keys() {
            if !matches!(key.as_str(), "package" | "dependencies" | "source" | "build" | "options") {
                return Err(Error::Table(key.clone()));
            }
        }
        let (name, version, target) = package_identity(text, &table)?;
        let mut sources = Vec::new();
        match table.get("source") {
            None => return Err(Error::Source(1, "a recipe needs at least one [source] or [[source]]")),
            Some(v @ Value::Table(_)) => sources.push(source(1, v)?),
            Some(Value::Array(list)) => {
                if list.is_empty() || list.len() > MAX_SOURCES {
                    return Err(Error::Source(list.len(), "a recipe lists 1 to 16 sources"));
                }
                for (i, v) in list.iter().enumerate() {
                    sources.push(source(i + 1, v)?);
                }
            }
            Some(_) => return Err(Error::Source(1, "source must be [source] or [[source]] tables")),
        }
        let mut patches = 0usize;
        for (i, s) in sources.iter().enumerate() {
            patches += s.patches.len();
            if patches > MAX_PATCHES {
                return Err(Error::Patch(i + 1, "a recipe has at most 64 patches"));
            }
            for (j, other) in sources[..i].iter().enumerate() {
                if other.origin == s.origin {
                    return Err(Error::Source(i + 1, "the same url or file appears twice"));
                }
                if other.sha256 == s.sha256 {
                    return Err(Error::Source(i + 1, "the same sha256 appears twice"));
                }
                if other.patches.iter().any(|p| s.patches.contains(p)) {
                    return Err(Error::Patch(j + 1, "the same patch is listed twice"));
                }
            }
            for (k, p) in s.patches.iter().enumerate() {
                if s.patches[..k].contains(p) {
                    return Err(Error::Patch(i + 1, "the same patch is listed twice"));
                }
            }
        }
        let build = table
            .get("build")
            .ok_or(Error::Script("a recipe needs a [build] table with script"))?
            .as_table()
            .ok_or(Error::Script("build must be a table"))?;
        if build.keys().any(|k| k != "script") {
            return Err(Error::Script("unknown key in [build] (it has script only)"));
        }
        let script = build
            .get("script")
            .ok_or(Error::Script("missing"))?
            .as_str()
            .ok_or(Error::Script("must be a string"))?;
        let script = script.strip_prefix("./").unwrap_or(script);
        if !valid_file_name(script) {
            return Err(Error::Script("must be one file name in the recipe directory, optionally starting with ./"));
        }
        let mut options = BTreeMap::new();
        if let Some(v) = table.get("options") {
            let t = v.as_table().ok_or(Error::Option("[options]".to_string(), "must be a table"))?;
            if t.len() > MAX_OPTIONS {
                return Err(Error::Option("[options]".to_string(), "a recipe declares at most 64 options"));
            }
            for (k, v) in t {
                if !valid_option_name(k) {
                    return Err(Error::Option(k.clone(), "names are A-Z, then A-Z, 0-9 or _, at most 64 bytes"));
                }
                let d = v.as_str().ok_or(Error::Option(k.clone(), "the default must be a string"))?;
                if !valid_option_value(d) {
                    return Err(Error::Option(k.clone(), "values are at most 256 bytes of printable ASCII"));
                }
                options.insert(k.clone(), d.to_string());
            }
        }
        let build_dependencies = table
            .get("dependencies")
            .and_then(|d| d.get("build"))
            .and_then(Value::as_array)
            .unwrap_or(&[])
            .iter()
            .filter_map(Value::as_str)
            .map(ToString::to_string)
            .collect();
        Ok(Recipe { name, version, target, sources, script: script.to_string(), options, build_dependencies })
    }

    /// The options the script gets: the declared defaults with the command line's
    /// `NAME=VALUE` settings applied. An undeclared or repeated name is refused.
    pub fn resolve_options(&self, given: &[(String, String)]) -> Result<BTreeMap<String, String>, Error> {
        let mut out = self.options.clone();
        for (i, (name, value)) in given.iter().enumerate() {
            if given[..i].iter().any(|(n, _)| n == name) {
                return Err(Error::Option(name.clone(), "given twice"));
            }
            match out.get_mut(name) {
                Some(slot) => *slot = value.clone(),
                None => return Err(Error::Option(name.clone(), "the recipe declares no such option")),
            }
        }
        Ok(out)
    }
}

/// `[package]` and `[dependencies]` of a recipe or of `spam package`'s input: the
/// package metadata rules (D-096), dependencies the resolver accepts, no
/// `[local-build]` table and exactly one architecture. Returns name, version and
/// the architecture.
pub fn package_identity(text: &str, table: &Table) -> Result<(String, String, String), Error> {
    if table.contains_key(BUILT_TABLE) {
        return Err(Error::Table(BUILT_TABLE.to_string()));
    }
    package::metadata(text).map_err(Error::Metadata)?;
    crate::resolver::Package::parse(text, true).map_err(|_| Error::Dependency)?;
    let p = table.get("package");
    let field = |key: &str| p.and_then(|p| p.get(key));
    let arch = field("architecture").and_then(Value::as_array).unwrap_or(&[]);
    if arch.len() != 1 {
        return Err(Error::Target);
    }
    let s = |v: Option<&Value>| v.and_then(Value::as_str).unwrap_or("").to_string();
    Ok((s(field("name")), s(field("version")), s(arch.first())))
}

/// One `--option NAME=VALUE` argument.
pub fn parse_option(argument: &str) -> Result<(String, String), Error> {
    let (name, value) = argument
        .split_once('=')
        .ok_or_else(|| Error::Option(argument.to_string(), "expected NAME=VALUE"))?;
    if !valid_option_name(name) {
        return Err(Error::Option(name.to_string(), "names are A-Z, then A-Z, 0-9 or _, at most 64 bytes"));
    }
    if !valid_option_value(value) {
        return Err(Error::Option(name.to_string(), "values are at most 256 bytes of printable ASCII"));
    }
    Ok((name.to_string(), value.to_string()))
}

/// The package file name `NAME-VERSION-ARCH.slpkg` (owners' answer 63.a); None if
/// it would be longer than one file name may be.
pub fn package_file_name(name: &str, version: &str, arch: &str) -> Option<String> {
    let file = format!("{}-{}-{}.slpkg", name, version, arch);
    (file.len() <= 255).then_some(file)
}

/// A TOML basic string for a value `valid_option_value` accepts.
fn quoted(value: &str) -> String {
    let mut out = String::from("\"");
    for c in value.chars() {
        if c == '"' || c == '\\' {
            out.push('\\');
        }
        out.push(c);
    }
    out.push('"');
    out
}

/// The metadata of a package built from `recipe_toml`: the recipe's text,
/// unchanged, followed by a `[local-build]` table with the target and the
/// options this build used (agent's choice, D-133: how a locally built package
/// is told apart, specification §8).
pub fn built_metadata(recipe_toml: &str, target: &str, options: &BTreeMap<String, String>) -> String {
    let mut out = String::from(recipe_toml);
    if !out.is_empty() && !out.ends_with('\n') {
        out.push('\n');
    }
    out.push_str(&format!("\n[{}]\ntarget = {}\n", BUILT_TABLE, quoted(target)));
    if !options.is_empty() {
        out.push_str(&format!("\n[{}.options]\n", BUILT_TABLE));
        for (k, v) in options {
            out.push_str(&format!("{} = {}\n", k, quoted(v)));
        }
    }
    out
}

/// What a build cache entry depends on (owners' answer 62.a: recipe, sources,
/// build dependencies and target). Sources and build dependencies are pinned by
/// what `package.toml` declares; the signing key decides which key the cached
/// package is signed with.
pub struct CacheInput<'a> {
    pub package_toml: &'a [u8],
    pub script: &'a [u8],
    /// Every patch's bytes, in the order they are applied.
    pub patches: &'a [&'a [u8]],
    pub options: &'a BTreeMap<String, String>,
    pub target: &'a str,
    pub public_key: &'a [u8; 32],
    /// The archive SHA-256 of every package the build shows (the declared build
    /// dependencies and the runtime dependencies they pull in, D-139), in any
    /// order: the key sorts them.
    pub build_dependencies: &'a [[u8; 32]],
}

/// The cache key: SHA-256 over a fixed domain and every input, each with its
/// length, so no two different inputs share an encoding. Lowercase hex.
pub fn cache_key(input: &CacheInput) -> String {
    let mut data = Vec::new();
    let mut field = |tag: &str, bytes: &[u8]| {
        data.extend_from_slice(format!("{}:{}:", tag, bytes.len()).as_bytes());
        data.extend_from_slice(bytes);
        data.push(b'\n');
    };
    field("domain", b"spam build cache 1");
    field("package.toml", input.package_toml);
    field("script", input.script);
    for p in input.patches {
        field("patch", p);
    }
    for (k, v) in input.options {
        field("option-name", k.as_bytes());
        field("option-value", v.as_bytes());
    }
    field("target", input.target.as_bytes());
    // The shown packages' archive digests, sorted, 32 bytes each: one fixed-size
    // encoding per set, whatever order they were resolved in (owners' answer
    // 62.a, D-139). No dependencies is the empty field of D-133, so earlier
    // cache entries keep their keys.
    let mut digests = input.build_dependencies.to_vec();
    digests.sort_unstable();
    digests.dedup();
    field("build-dependencies", &digests.concat());
    field("signing-key", input.public_key);
    crate::database::hex(&package::sha256(&data))
}
