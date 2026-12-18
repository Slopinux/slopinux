//! SPAM's configuration files (Stage 8 #12 part 4, D-132).
//!
//! Two files in the documented TOML subset (owners' answer 12 of item 12):
//! `/etc/spam/config.toml` (system) and `~/.config/spam/config.toml` (user). The
//! only settings are the three per-attempt download time limits of owners'
//! answer 174.b, in one table:
//!
//! ```toml
//! [download]
//! connect_timeout_ms = 15000    # name lookup and connect
//! idle_timeout_ms = 30000       # without any byte sent or received
//! attempt_timeout_ms = 3600000  # one whole attempt on one server
//! ```
//!
//! Which files a command reads ([`places`]): a user-scope command the system file
//! and then the user file (the user file wins for a key both set); a system-scope
//! command the system file only; with `--root DIR` none (an independent state is
//! never configured from the host's files, as it never touches `~/.local/bin`).
//! A missing file (or directory) means "nothing set", and so does a directory on
//! the path that spam does not trust (a symbolic link, writable by group or
//! others) when nothing exists where the configuration directory (`spam`) would
//! be below it; anything there keeps the refusal. A file is trusted only when
//! it and its directory belong to the expected owner (root for the system file,
//! the caller for the user file) and are not writable by group or others, the
//! file is a single-link regular file of at most [`MAX_BYTES`] and no component of
//! its path is a symbolic link. Unknown keys, wrong types and values outside
//! 1 ms to 24 h are refused with `FILE:LINE`. Every command that would use a file
//! that cannot be used refuses to run; `spam config` shows what is wrong.
//!
//! `spam config set` changes one file with the scope's file mode (user 0600,
//! system 0644) through a synced temporary file and a rename, under a lock on the
//! configuration directory, and only when the file can be rewritten faithfully:
//! the result must parse to exactly the old settings with one value changed,
//! with every other byte (comments, order, spacing) kept.
use crate::{
    fs::{self, Error, Fd, Result},
    http::{self, Limits},
    scope::Kind,
    store::Hook,
    toml,
};
use alloc::{
    boxed::Box,
    format,
    string::{String, ToString},
    vec::Vec,
};
use core::sync::atomic::{AtomicPtr, AtomicU32, Ordering};
use sloplibc::ffi;

/// The system file (owners' answer 12).
pub const SYSTEM_FILE: &str = "/etc/spam/config.toml";
/// The user file, below `$HOME` (owners' answer 12).
pub const USER_FILE: &str = ".config/spam/config.toml";
/// The largest configuration file read.
pub const MAX_BYTES: usize = 64 * 1024;
/// The one table of the files.
pub const TABLE: &str = "download";
/// The smallest and largest value of every setting, in milliseconds (1 ms, 24 h:
/// the download library's bounds).
pub const MIN: u32 = 1;
pub const MAX: u32 = http::MAX_LIMIT_MS;

/// One setting: its full name (`download.LEAF`), its key in the table and its
/// default.
pub struct Setting {
    pub key: &'static str,
    pub leaf: &'static str,
    pub default: u32,
    /// What it limits, for the human output.
    pub about: &'static str,
}

/// Every setting there is, in display order.
pub const SETTINGS: [Setting; 3] = [
    Setting {
        key: "download.connect_timeout_ms",
        leaf: "connect_timeout_ms",
        default: http::DEFAULT_CONNECT_MS,
        about: "name lookup and connect, per attempt",
    },
    Setting {
        key: "download.idle_timeout_ms",
        leaf: "idle_timeout_ms",
        default: http::DEFAULT_IDLE_MS,
        about: "time without any byte sent or received, per attempt",
    },
    Setting {
        key: "download.attempt_timeout_ms",
        leaf: "attempt_timeout_ms",
        default: http::DEFAULT_TOTAL_MS,
        about: "one whole attempt on one server",
    },
];

/// The values one file sets, by index into [`SETTINGS`].
pub type Values = [Option<u32>; 3];

/// Why a file's text is refused: its line and column (0 when not known) and
/// the message.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Problem {
    pub line: u32,
    pub column: u32,
    pub message: String,
}

impl Problem {
    /// `PATH:LINE:COLUMN: message` (or `PATH:LINE:` without a column).
    pub fn at(&self, path: &str) -> String {
        match (self.line, self.column) {
            (0, _) => format!("{}: {}", path, self.message),
            (line, 0) => format!("{}:{}: {}", path, line, self.message),
            (line, column) => format!("{}:{}:{}: {}", path, line, column, self.message),
        }
    }
}

/// The index of a setting by its full name.
pub fn index(key: &str) -> Option<usize> {
    SETTINGS.iter().position(|s| s.key == key)
}

/// The names of all settings, for messages.
pub fn known() -> String {
    SETTINGS.iter().map(|s| s.key).collect::<Vec<_>>().join(", ")
}

/// A value given on the command line: decimal digits only (no sign, no leading
/// zero, no `_`, no unit), from [`MIN`] to [`MAX`] milliseconds.
pub fn value(text: &str) -> core::result::Result<u32, String> {
    let digits = !text.is_empty() && text.bytes().all(|b| b.is_ascii_digit());
    if !digits || (text.len() > 1 && text.starts_with('0')) {
        return Err(format!(
            "VALUE must be a whole number of milliseconds written with the digits 0-9 only (no sign, unit or leading zero), not {}",
            crate::display::line(text)
        ));
    }
    match text.parse::<u32>() {
        Ok(v) if (MIN..=MAX).contains(&v) => Ok(v),
        _ => Err(format!("VALUE must be between {} and {} milliseconds (24 hours), not {}", MIN, MAX, text)),
    }
}

/// Parse and check the text of one configuration file (pure; hostile input).
/// The first problem in document order is reported.
pub fn parse(text: &[u8]) -> core::result::Result<Values, Problem> {
    let (root, located) = toml::parse_located(text).map_err(|e| Problem {
        line: e.line,
        column: e.column,
        message: format!("{}", e.kind),
    })?;
    let mut values: Values = [None; 3];
    let mut found: Vec<Found> = Vec::new();
    for (key, value) in &root {
        if key != TABLE {
            found.push(Found { key, leaf: None, why: Why::Unknown, line: 0 });
            continue;
        }
        let Some(table) = value.as_table() else {
            found.push(Found { key, leaf: None, why: Why::NotTable, line: 0 });
            continue;
        };
        for (leaf, value) in table {
            let refused = |why| Found { key, leaf: Some(leaf), why, line: 0 };
            let Some(i) = SETTINGS.iter().position(|s| s.leaf == leaf) else {
                found.push(refused(Why::Unknown));
                continue;
            };
            match value.as_integer() {
                None => found.push(refused(Why::NotInteger)),
                Some(n) => match u32::try_from(n) {
                    Ok(v) if (MIN..=MAX).contains(&v) => values[i] = Some(v),
                    _ => found.push(refused(Why::Range(n))),
                },
            }
        }
    }
    place(&mut found, &located);
    match found.into_iter().min_by_key(|f| f.line) {
        Some(f) => Err(Problem { line: f.line, column: 0, message: f.message() }),
        None => Ok(values),
    }
}

/// Why [`parse`] refuses a key; the message is built only for the problem it
/// reports (a hostile file has thousands).
enum Why {
    Unknown,
    NotTable,
    NotInteger,
    Range(i64),
}

/// A refused key: `key` at the top, or `leaf` in the table `key` ([`TABLE`]),
/// and the line of the statement that defines it.
struct Found<'a> {
    key: &'a str,
    leaf: Option<&'a str>,
    why: Why,
    line: u32,
}

impl Found<'_> {
    fn message(&self) -> String {
        let full = match self.leaf {
            Some(leaf) => format!("{}.{}", TABLE, shown(leaf)),
            None => shown(self.key),
        };
        match self.why {
            Why::Unknown => format!("unknown key {} (spam config knows {})", full, known()),
            Why::NotTable => format!("{} must be a table ([{}])", TABLE, TABLE),
            Why::NotInteger => format!("{} must be an integer (milliseconds)", full),
            Why::Range(n) => {
                format!("{} must be between {} and {} milliseconds (24 hours), not {}", full, MIN, MAX, n)
            }
        }
    }
}

/// Set the line of every refused key, in one pass over the statements with no
/// allocation per statement (a hostile file has thousands): the first statement
/// inside the key (its own key line or a header below it), else, for a key of
/// the table, the last statement that is the table itself (an inline table),
/// else 0.
fn place(found: &mut [Found], located: &toml::Located) {
    let mut keys: Vec<(&str, usize)> = Vec::new();
    let mut leaves: Vec<(&str, usize)> = Vec::new();
    for (i, f) in found.iter().enumerate() {
        match f.leaf {
            None => keys.push((f.key, i)),
            Some(leaf) => leaves.push((leaf, i)),
        }
    }
    keys.sort_unstable();
    leaves.sort_unstable();
    let find = |list: &[(&str, usize)], name: &str| {
        list.binary_search_by(|(n, _)| (*n).cmp(name)).ok().map(|at| list[at].1)
    };
    let mut table_line = 0;
    for (path, line) in located {
        let Some(key) = path.first() else { continue };
        let mut first = |i: Option<usize>| {
            if let Some(f) = i.and_then(|i| found.get_mut(i)) {
                if f.line == 0 {
                    f.line = *line;
                }
            }
        };
        first(find(&keys, key));
        if key == TABLE {
            match path.get(1) {
                None => table_line = *line,
                Some(leaf) => first(find(&leaves, leaf)),
            }
        }
    }
    for f in found.iter_mut().filter(|f| f.line == 0 && f.leaf.is_some()) {
        f.line = table_line;
    }
}

/// A key as shown in a message: printable, at most 64 characters.
fn shown(key: &str) -> String {
    let mut text = crate::display::line(key);
    if text.chars().count() > 64 {
        text = text.chars().take(64).collect::<String>() + "...";
    }
    text
}

/// Where a value comes from.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Source {
    Default,
    System,
    User,
}

impl Source {
    pub fn text(self) -> &'static str {
        match self {
            Self::Default => "default",
            Self::System => "system",
            Self::User => "user",
        }
    }
}

/// The settings in effect and where each comes from.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Effective {
    pub values: [u32; 3],
    pub sources: [Source; 3],
}

/// Combine files in order: a later file wins for every key it sets.
pub fn combine(files: &[(Source, Values)]) -> Effective {
    let mut e = Effective {
        values: [SETTINGS[0].default, SETTINGS[1].default, SETTINGS[2].default],
        sources: [Source::Default; 3],
    };
    for (source, values) in files {
        for (i, v) in values.iter().enumerate() {
            if let Some(v) = v {
                e.values[i] = *v;
                e.sources[i] = *source;
            }
        }
    }
    e
}

impl Effective {
    /// The per-attempt limits these settings give.
    pub fn limits(&self) -> Limits {
        Limits { connect_ms: self.values[0], idle_ms: self.values[1], total_ms: self.values[2] }
    }
}

/// One configuration file a command reads.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Place {
    pub source: Source,
    pub path: String,
}

/// The files a command reads, in order (pure). `root`: an explicit `--root`
/// (none). `home`: `$HOME`, needed for the user file.
pub fn places(kind: Kind, root: bool, home: Option<&str>, system: &str) -> Vec<Place> {
    let mut out = Vec::new();
    if root {
        return out;
    }
    out.push(Place { source: Source::System, path: system.to_string() });
    if kind == Kind::User {
        if let Some(home) = home.filter(|h| h.starts_with('/') && crate::scope::normal(h) != "/") {
            out.push(Place { source: Source::User, path: user_file(home) });
        }
    }
    out
}

/// `$HOME/.config/spam/config.toml`.
pub fn user_file(home: &str) -> String {
    format!("{}/{}", crate::scope::normal(home), USER_FILE)
}

// The system file and its owner. Only the test-only `spam-fault` program
// changes them (`set_system_file`), so host suites never read `/etc/spam`;
// `spam` itself always uses `SYSTEM_FILE` owned by root.
static SYSTEM_PATH: AtomicPtr<String> = AtomicPtr::new(core::ptr::null_mut());
static SYSTEM_OWNER: AtomicU32 = AtomicU32::new(0);

/// Use another system file, owned by `owner`, for this process (test-only).
pub fn set_system_file(path: &str, owner: u32) {
    let leaked = Box::into_raw(Box::new(path.to_string()));
    SYSTEM_PATH.store(leaked, Ordering::Relaxed);
    SYSTEM_OWNER.store(owner, Ordering::Relaxed);
}

/// The system file in use.
pub fn system_file() -> String {
    let p = SYSTEM_PATH.load(Ordering::Relaxed);
    if p.is_null() {
        SYSTEM_FILE.to_string()
    } else {
        // SAFETY: a non-null pointer was leaked by `set_system_file` and is never freed.
        unsafe { (*p).clone() }
    }
}

/// The uid that must own a file of `source` and its directory.
fn owner(source: Source) -> u32 {
    match source {
        Source::System => SYSTEM_OWNER.load(Ordering::Relaxed),
        _ => fs::uid(),
    }
}

fn who(source: Source) -> String {
    match owner(source) {
        0 => "root".to_string(),
        uid => format!("uid {}", uid),
    }
}

/// What reading one file gave.
#[derive(Clone, Debug, PartialEq, Eq)]
pub enum Read {
    /// The file (or its directory) does not exist: it sets nothing.
    Missing,
    Values(Values),
    /// The file cannot be used: the message names it (and the line).
    Broken(String),
}

/// The directory and leaf of an absolute file path.
fn split(path: &str) -> Option<(&str, &str)> {
    let (dir, leaf) = path.rsplit_once('/')?;
    (!leaf.is_empty() && path.starts_with('/')).then_some((if dir.is_empty() { "/" } else { dir }, leaf))
}

/// Check an opened configuration directory: the expected owner, not writable by
/// group or others.
fn check_dir(dir: &Fd, path: &str, source: Source) -> core::result::Result<(), String> {
    let st = dir.stat().map_err(|e| failed(path, &e))?;
    if st.st_uid != owner(source) || st.st_mode & 0o022 != 0 {
        return Err(format!(
            "{}: the directory must be owned by {} and not writable by group or others",
            path,
            who(source)
        ));
    }
    Ok(())
}

fn failed(path: &str, e: &Error) -> String {
    match e {
        Error::Io(n) => format!("{}: cannot be read: {} (errno {})", path, fs::errno_text(*n), n),
        Error::Invalid("unsafe state path ancestor") => format!(
            "{}: a directory on its path is not owned by root or the caller, or is writable by group or others",
            path
        ),
        Error::Invalid(m) if *m == fs::SYMLINK_COMPONENT => format!(
            "{}: a component of the path is a symbolic link or not a directory (spam never follows symbolic links to its configuration)",
            path
        ),
        Error::Invalid(m) => format!("{}: {}", path, m),
        other => format!("{}: {:?}", path, other),
    }
}

/// Read and check one file in an opened directory. `Ok(None)`: missing.
fn read_in(dir: &Fd, path: &str, leaf: &str, source: Source) -> core::result::Result<Option<Vec<u8>>, String> {
    let fd = match dir.open(leaf, 0) {
        Ok(fd) => fd,
        Err(Error::Io(ffi::ENOENT)) => return Ok(None),
        Err(Error::Io(fs::ELOOP)) => {
            return Err(format!("{}: is a symbolic link (spam never follows links to its configuration)", path))
        }
        Err(e) => return Err(failed(path, &e)),
    };
    let st = fd.stat().map_err(|e| failed(path, &e))?;
    if st.st_mode & ffi::S_IFMT != ffi::S_IFREG {
        return Err(format!("{}: is not a regular file", path));
    }
    if st.st_nlink != 1 {
        return Err(format!("{}: has more than one hard link", path));
    }
    if st.st_uid != owner(source) || st.st_mode & 0o022 != 0 {
        return Err(format!(
            "{}: must be owned by {} and not writable by group or others",
            path,
            who(source)
        ));
    }
    if st.st_size < 0 || st.st_size as u64 > MAX_BYTES as u64 {
        return Err(format!("{}: is larger than {} bytes", path, MAX_BYTES));
    }
    let bytes = fd.read_to_end(MAX_BYTES).map_err(|e| match e {
        Error::Invalid(_) => format!("{}: is larger than {} bytes", path, MAX_BYTES),
        e => failed(path, &e),
    })?;
    Ok(Some(bytes))
}

/// Open the directory of a configuration file without creating anything.
/// `Ok(None)`: a component is missing, or a directory on the path is one spam
/// does not trust (a symbolic link, writable by group or others) and nothing at
/// all exists where the configuration directory would be (D-132 question 8):
/// then there is no file to trust or refuse. Anything there (a directory, a
/// file, a link), and any other answer than "no such file", keeps the refusal.
fn open_dir(dir: &str, path: &str, source: Source) -> core::result::Result<Option<Fd>, String> {
    let fd = match fs::absolute(dir, false) {
        Ok(fd) => fd,
        Err(Error::Io(ffi::ENOENT)) => return Ok(None),
        Err(e @ Error::Invalid(m)) if m == fs::SYMLINK_COMPONENT || m == "unsafe state path ancestor" => {
            return if absent(dir) { Ok(None) } else { Err(failed(path, &e)) };
        }
        Err(e) => return Err(failed(path, &e)),
    };
    check_dir(&fd, path, source)?;
    Ok(Some(fd))
}

/// Whether nothing exists at the absolute path `dir`. The lookup goes through
/// the ancestors `fs::absolute` refused (it follows their links; the last
/// component is not followed), and only `ENOENT` counts: nothing is read
/// through them, and the only answer taken from them is "nothing configured".
fn absent(dir: &str) -> bool {
    let Ok(root) = fs::absolute("/", false) else { return false };
    matches!(fs::lstat(&root, dir), Err(Error::Io(ffi::ENOENT)))
}

/// Read one configuration file.
pub fn read(place: &Place) -> Read {
    let Some((dir, leaf)) = split(&place.path) else {
        return Read::Broken(format!("{}: not an absolute file path", place.path));
    };
    let bytes = match open_dir(dir, &place.path, place.source) {
        Ok(None) => return Read::Missing,
        Ok(Some(fd)) => read_in(&fd, &place.path, leaf, place.source),
        Err(m) => return Read::Broken(m),
    };
    match bytes {
        Ok(None) => Read::Missing,
        Ok(Some(bytes)) => match parse(&bytes) {
            Ok(values) => Read::Values(values),
            Err(p) => Read::Broken(p.at(&place.path)),
        },
        Err(m) => Read::Broken(m),
    }
}

/// Every file a command reads, what each gave and the settings in effect (the
/// broken files contribute nothing).
pub struct Report {
    pub files: Vec<(Place, Read)>,
    pub effective: Effective,
}

impl Report {
    /// The first file that cannot be used, with the reason.
    pub fn broken(&self) -> Option<&str> {
        self.files.iter().find_map(|(_, r)| match r {
            Read::Broken(m) => Some(m.as_str()),
            _ => None,
        })
    }
}

/// Read the files of a command (see [`places`]).
pub fn load(kind: Kind, root: bool, home: Option<&str>) -> Report {
    let files: Vec<(Place, Read)> = places(kind, root, home, &system_file())
        .into_iter()
        .map(|p| {
            let r = read(&p);
            (p, r)
        })
        .collect();
    let used: Vec<(Source, Values)> = files
        .iter()
        .filter_map(|(p, r)| match r {
            Read::Values(v) => Some((p.source, *v)),
            _ => None,
        })
        .collect();
    Report { effective: combine(&used), files }
}

/// The refusal of a command that would use a file that cannot be used.
pub fn refusal(message: &str) -> Error {
    Error::Repo(
        "invalid",
        format!(
            "configuration file cannot be used: {}; spam refuses to run commands that download until it is fixed (spam config shows the files)",
            message
        ),
    )
}

/// At the start of a command that may download: read the files and put the
/// configured time limits in place. Only configured keys change the limits in
/// use, so a test program's own limits stay when no file sets a key.
pub fn apply(kind: Kind, root: bool, home: Option<&str>) -> Result<Effective> {
    let report = load(kind, root, home);
    if let Some(m) = report.broken() {
        return Err(refusal(m));
    }
    let e = report.effective;
    let mut limits = crate::repo_http::limits();
    let fields = [&mut limits.connect_ms, &mut limits.idle_ms, &mut limits.total_ms];
    for (i, field) in fields.into_iter().enumerate() {
        if e.sources[i] != Source::Default {
            *field = e.values[i];
        }
    }
    limits.validate().map_err(|_| Error::Invalid("time limit out of range"))?;
    crate::repo_http::set_limits(limits);
    Ok(e)
}

// ---------------------------------------------------------------- spam config set

/// A key line or header of a configuration file as `rewrite` recognises it.
enum Line {
    /// `[NAME]` with a bare name.
    Header(String),
    /// A header in any other form (quoted, dotted, `[[…]]`).
    OtherHeader,
    /// `KEY = VALUE` with bare (dotted) keys: the key's parts and the byte range
    /// of the value in the line.
    Key(Vec<String>, usize, usize),
    Other,
}

fn bare(b: u8) -> bool {
    b.is_ascii_alphanumeric() || b == b'_' || b == b'-'
}

fn spaces(s: &[u8], mut i: usize) -> usize {
    while i < s.len() && (s[i] == b' ' || s[i] == b'\t') {
        i += 1;
    }
    i
}

fn classify(line: &str) -> Line {
    let s = line.as_bytes();
    let mut i = spaces(s, 0);
    if i == s.len() || s[i] == b'#' || s[i] == b'\r' || s[i] == b'\n' {
        return Line::Other;
    }
    if s[i] == b'[' {
        if s.get(i + 1) == Some(&b'[') {
            return Line::OtherHeader;
        }
        i = spaces(s, i + 1);
        let start = i;
        while i < s.len() && bare(s[i]) {
            i += 1;
        }
        let name = &line[start..i];
        i = spaces(s, i);
        return if !name.is_empty() && s.get(i) == Some(&b']') {
            Line::Header(name.to_string())
        } else {
            Line::OtherHeader
        };
    }
    let mut parts = Vec::new();
    loop {
        let start = i;
        while i < s.len() && bare(s[i]) {
            i += 1;
        }
        if start == i {
            return Line::Other;
        }
        parts.push(line[start..i].to_string());
        i = spaces(s, i);
        if s.get(i) == Some(&b'.') {
            i = spaces(s, i + 1);
            continue;
        }
        break;
    }
    if s.get(i) != Some(&b'=') {
        return Line::Other;
    }
    let start = spaces(s, i + 1);
    let mut end = start;
    while end < s.len() && !matches!(s[end], b' ' | b'\t' | b'#' | b'\r' | b'\n') {
        end += 1;
    }
    Line::Key(parts, start, end)
}

/// The text of a configuration file with setting `index` set to `value`, every
/// other byte kept (pure). `None` when the change cannot be made that way; the
/// caller still checks the result with [`parse`] ([`set_text`]).
pub fn rewrite(text: &str, index: usize, value: u32) -> Option<String> {
    let leaf = SETTINGS.get(index)?.leaf;
    let eol = if text.contains("\r\n") { "\r\n" } else { "\n" };
    // The current table: Some(name) after a recognised header, Some("") before
    // any header, None after a header of another form.
    let mut table: Option<String> = Some(String::new());
    let mut header_end: Option<usize> = None;
    let mut offset = 0;
    for line in text.split_inclusive('\n') {
        match classify(line) {
            Line::Header(name) => {
                if name == TABLE && header_end.is_none() {
                    header_end = Some(offset + line.len());
                }
                table = Some(name);
            }
            Line::OtherHeader => table = None,
            Line::Key(parts, start, end) => {
                let hit = match table.as_deref() {
                    Some(t) if t == TABLE => parts.len() == 1 && parts[0] == leaf,
                    Some("") => parts.len() == 2 && parts[0] == TABLE && parts[1] == leaf,
                    _ => false,
                };
                if hit {
                    let mut out = String::with_capacity(text.len() + 10);
                    out.push_str(&text[..offset + start]);
                    out.push_str(&value.to_string());
                    out.push_str(&text[offset + end..]);
                    return Some(out);
                }
            }
            Line::Other => {}
        }
        offset += line.len();
    }
    let added = format!("{} = {}{}", leaf, value, eol);
    let mut out = String::with_capacity(text.len() + added.len() + 16);
    match header_end {
        Some(at) => {
            out.push_str(&text[..at]);
            if !text[..at].ends_with('\n') {
                out.push_str(eol);
            }
            out.push_str(&added);
            out.push_str(&text[at..]);
        }
        None => {
            out.push_str(text);
            if !text.is_empty() {
                if !text.ends_with('\n') {
                    out.push_str(eol);
                }
                out.push_str(eol);
            }
            out.push('[');
            out.push_str(TABLE);
            out.push(']');
            out.push_str(eol);
            out.push_str(&added);
        }
    }
    Some(out)
}

/// The new text of a file whose current text is `old` (empty when missing)
/// with setting `index` set to `value`, checked: the result must parse to
/// exactly the old settings with that one value changed, and be at most
/// [`MAX_BYTES`] (a larger file would be refused by every later read). The
/// error says why the file cannot be changed (pure).
pub fn set_text(old: &[u8], index: usize, value: u32) -> core::result::Result<(Values, String), String> {
    let before = parse(old).map_err(|p| p.at("FILE"))?;
    let text = core::str::from_utf8(old).map_err(|_| "not UTF-8".to_string())?;
    let mut expected = before;
    *expected.get_mut(index).ok_or("unknown setting")? = Some(value);
    let new = rewrite(text, index, value).ok_or_else(|| "unknown setting".to_string())?;
    if new.len() > MAX_BYTES {
        return Err(format!(
            "{} = {} would make the file larger than {} bytes, the most spam reads",
            SETTINGS[index].key, value, MAX_BYTES
        ));
    }
    match parse(new.as_bytes()) {
        Ok(after) if after == expected => Ok((before, new)),
        _ => Err(format!(
            "{} is written in a form spam config set does not change without touching other content",
            SETTINGS[index].key
        )),
    }
}

/// The result of `spam config set`.
pub struct Changed {
    pub path: String,
    pub source: Source,
    pub previous: Option<u32>,
    pub changed: bool,
    /// Leftover temporary files of interrupted writes that were removed.
    pub removed: Vec<String>,
}

/// Open (creating 0700/0755 when missing) the directory chain `names` below the
/// existing directory `base`, checking each for the expected owner and that
/// group and others cannot write it.
fn make_dirs(base: &str, names: &[&str], path: &str, source: Source, mode: u32) -> Result<Fd> {
    let mut fd = fs::absolute(base, false).map_err(|e| config_error(failed(path, &e)))?;
    for name in names {
        fd = match fd.dir(name) {
            Ok(next) => next,
            Err(Error::Io(ffi::ENOENT)) => match fd.mkdir_mode(name, mode) {
                Ok(next) => next,
                Err(Error::Io(ffi::EEXIST)) => fd.dir(name).map_err(|e| config_error(failed(path, &e)))?,
                Err(e) => return Err(config_error(failed(path, &e))),
            },
            Err(Error::Io(fs::ELOOP | fs::ENOTDIR)) => {
                return Err(config_error(failed(path, &Error::Invalid(fs::SYMLINK_COMPONENT))))
            }
            Err(e) => return Err(config_error(failed(path, &e))),
        };
        check_dir(&fd, path, source).map_err(config_error)?;
    }
    Ok(fd)
}

fn config_error(message: String) -> Error {
    Error::Repo("invalid", message)
}

/// `spam config set KEY VALUE` in the file of `kind` (`home`: `$HOME` for the
/// user file). Checkpoints: `locked`, `config-written` (the temporary file is
/// synced), `committed` (renamed), `commit-synced`.
pub fn set(kind: Kind, home: Option<&str>, index: usize, value: u32, hook: Hook) -> Result<Changed> {
    if index >= SETTINGS.len() {
        return Err(Error::Invalid("unknown setting"));
    }
    let (source, path, base, names, mode) = match kind {
        Kind::System => {
            let path = system_file();
            let (dir, _) = split(&path).ok_or(Error::Invalid("system configuration path"))?;
            let (base, last) = split(dir).ok_or(Error::Invalid("system configuration path"))?;
            (Source::System, path.clone(), base.to_string(), alloc::vec![last.to_string()], 0o644)
        }
        Kind::User => {
            let home = home
                .filter(|h| h.starts_with('/') && crate::scope::normal(h) != "/")
                .ok_or(Error::Invalid("set HOME to change the user configuration file"))?;
            let home = crate::scope::normal(home);
            (
                Source::User,
                user_file(&home),
                home,
                alloc::vec![".config".to_string(), "spam".to_string()],
                0o600,
            )
        }
    };
    let dir_mode = if mode == 0o644 { 0o755 } else { 0o700 };
    let names: Vec<&str> = names.iter().map(String::as_str).collect();
    let dir = make_dirs(&base, &names, &path, source, dir_mode)?;
    // One `spam config set` at a time per directory: a lock on the directory
    // itself, so no lock file is left behind.
    // SAFETY: an open directory descriptor; LOCK_EX|LOCK_NB never blocks.
    if unsafe { ffi::flock(dir.0, 6) } != 0 {
        return Err(if ffi::errno() == ffi::EAGAIN {
            Error::Repo("busy", format!("another spam config set is changing {}", path))
        } else {
            Error::Io(ffi::errno())
        });
    }
    hook("locked")?;
    let (dir_shown, leaf) = split(&path).ok_or(Error::Invalid("configuration path"))?;
    let removed = remove_leftovers(&dir, dir_shown, source)?;
    let old = read_in(&dir, &path, leaf, source)
        .map_err(|m| config_error(format!("{}; spam config set changes only a file it can use", m)))?
        .unwrap_or_default();
    let (before, new) = set_text(&old, index, value).map_err(|why| {
        config_error(match parse(&old) {
            Err(p) => format!(
                "{}; spam config set changes only a valid file: correct it by hand first",
                p.at(&path)
            ),
            Ok(_) => format!("{}: {}; edit the file by hand", path, why),
        })
    })?;
    let previous = before[index];
    if previous == Some(value) {
        return Ok(Changed { path, source, previous, changed: false, removed });
    }
    dir.replace(leaf, new.as_bytes(), mode, &|| hook("config-written"))?;
    let uncertain = |e: Error| {
        Error::Repo(
            "commit-uncertain",
            format!(
                "{} may already be replaced ({}); run spam config to see the value in effect",
                path,
                match e {
                    Error::Io(n) => format!("errno {}", n),
                    _ => "interrupted".to_string(),
                }
            ),
        )
    };
    hook("committed").and_then(|()| dir.sync()).map_err(uncertain)?;
    hook("commit-synced").map_err(uncertain)?;
    Ok(Changed { path, source, previous, changed: true, removed })
}

/// Remove the temporary files (`.tmp-<32 hex>`) interrupted writes left in the
/// configuration directory: only plain single-link files of the owner.
fn remove_leftovers(dir: &Fd, shown: &str, source: Source) -> Result<Vec<String>> {
    let mut removed = Vec::new();
    for name in dir.children(shown)? {
        if !crate::repos::leftover(&name) {
            continue;
        }
        let st = fs::lstat(dir, &name)?;
        if st.st_mode & ffi::S_IFMT == ffi::S_IFREG && st.st_nlink == 1 && st.st_uid == owner(source) {
            dir.unlink(&name)?;
            removed.push(name);
        }
    }
    if !removed.is_empty() {
        dir.sync()?;
    }
    Ok(removed)
}
